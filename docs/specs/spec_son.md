# Clean-room specification — The sound of rFactor 1.255: cars, tyres, engine, ambience, music, interface, settings

Source: `rFactor.exe` 1.255 (private copy of the IDA base `p1_trans`), files of the game (`default.sfx`, `.sfx` of the cars, `.SCN`, PLR). This note describes a behaviour in my own words; the `sub_XXXXXX`, addresses and offsets are **landmarks**, not code. Degree of certainty: **H** read instruction by instruction or cross-checked, **M** read in the decompilation without cross-check, **B** deduced.

Neighbouring notes (not repeated): `spec_effets.md` §7 (backfire), §6.4 (fire), §8.5 (tyres of the replayed cars); `spec_circuits.md` §3.5 (sounds of the TDF blocks); `spec_meteo.md` §5 (wet sounds, thunder); `spec_commandes.md` (limiter, launch control, horn, seat, mirror); `spec_collisions_joueur.md` §11.2 (hits); `spec_freins_moteur.md` §2.6 (starter).

---

## 0. Summary

1. **Each car has its sound object** (61 numbered sounds, two sets of samples: inside and outside). At each frame, the game's code **requests** sounds (number, priority, volume, pitch, sometimes a point); then the manager (`sub_54AFC0` → `sub_5B2180` for **each** vehicle) computes the engine and passes the requests on to the voices. **All the cars sound** (engine, gearbox, shifts, backfires, hits, horn, fire, starter), each at its place, with distance attenuation, panning and Doppler.
2. **The tyre sounds, the wind and the brakes are requested only for the watched car** (the one the camera follows). The cars of a replay (and the remote cars of multiplayer) have a separate tyre rule, simpler.
3. **Skid**: per wheel, volume = (threshold − g) × Fmax × `Vehicle Skidding VolMult`, where g is the grip fraction of the tyre (1 as long as it holds) and Fmax its available force. Threshold **0.83** for the car on the player's physics, **0.5** for the others. Nothing sounds as long as g stays above the threshold.
4. **Voices**: a pool of `Maximum Effects` voices (PLR, default 16). When it is full, a new request steals the voice of lowest score (gain × 2^priority / distance²) if this score is lower than its own; otherwise it is lost.
5. **Volumes**: engine × `Engine Volume`; all the other car sounds × `SoundFX Volume`; everything × `Player Volume Ratio` (player's car) or `Other Volume Ratio` (the others). Traction control (sound 58) × `Traction Control` × engine volume.
6. **Ambience**: sounds laid on objects of the scene marked `Special2=(N)` in the `.SCN` (1 crowd, 2 foghorns, 6 announcer, 7 pit horn, 5 echo zone). In the installation, **only Lienz** has crowd regions (25 instances `CrowdRegionNN` over 5 layouts), and the file they play is in fact the noise of a wheel gun (§7); the files of the horns, of the announcer, of the pit horn and of the helicopter are missing. On the other tracks, **no crowd**.
7. **Music**: list of the `.wav` then of the `.mp3` of `MusicDir`, played in order starting from a track drawn at random; fade in of 3 s at the first menu, fade out of 1 s during the loading of a track, stop on the track. The PLR key `Music` has no reader; only `Music Volume` > 0 counts.

---

## 1. The 61 sounds of a vehicle (`sub_5B0380`, reader of the `.sfx`)

Keys `VS_INSIDE_<name>` and `VS_OUTSIDE_<name>`, value `file` or `gain, file` (the gain multiplies the volume, 1 by default). The line is put in capitals before being compared (the other keys of the file, written in mixed case, are compared with strings in capitals): case does not matter (`VS_outSIDE_…` is read). The value is read by `%f, %s` then `%s`: the file name stops at the first blank. **M**

| No. | Name | Loop | Group |
|---|---|---|---|
| 0–4 | `COAST_ENGINE_1…5` | yes | Engine |
| 5–9 | `POWER_ENGINE_1…5` | yes | Engine |
| — | `ENGINE_1…5`: alias (reading **M**: same file for coast and power) | | |
| 10, 11 | `COAST_TRANNY_1`, `_2` | yes | Shift |
| 12, 13 | `POWER_TRANNY_1`, `_2` | yes | Shift |
| 14 | `WIND_NOISE` | yes | Other |
| 15, 16 | `BRAKES_LOW`, `BRAKES_HIGH` | yes | Other |
| 17–22 | `ROADNOISE_DRY`, `_WET`, `_GRASS`, `_DIRT`, `_GRAVEL`, `_RUMBLESTRIP` | yes | Other |
| 23 | (road of the track itself: `InsideRoad` / `OutsideRoad` of the TDF) | yes | Other |
| 24–26 | `SHIFT_UP_1…3` | no | Shift |
| 27–29 | `SHIFT_DOWN_1…3` | no | Shift |
| 30–32 | `BACKFIRE_1…3` | no | Shift |
| 33 | `TIRE_SCRUB` | yes | Other |
| 34–38 | `SKID_DRY`, `_WET`, `_GRASS`, `_DIRT`, `_GRAVEL` | yes | Other |
| 39 | `SCRAPING` | yes | Other |
| 40–44 | `HIT_WALL_1…5` | no | Other |
| 45–49 | `HIT_OTHERCAR_1…5` | no | Other |
| 50 | `HIT_CONE` | no | Other |
| 51 | (hit of the track itself: `InsideColl` / `OutsideColl` of the TDF) | no | Other |
| 52 | `ENGINE_STARTING` | **yes** | Shift |
| 53 | `ENGINE_STARTER` | no | Shift |
| 54 | `SPEED_LIMITER_TOGGLE` | no | Shift |
| 55 | `LAUNCH_CONTROL_TOGGLE` | no | Shift |
| 56 | `ON_FIRE` | yes | Other |
| 57 | `HORN` | yes | Engine |
| 58 | `TRACTION_CONTROL` | yes | Shift |
| 59, 60 | `MIRROR`, `SEAT` | yes | Other |

Loop or not: table `sub_5AF750` (**H**, disassembly). Groups: `sub_5AF9C0` (**H**). The names beyond (`SHIFT_UP_4`, `RAIN_NOISE`…) are not read.

**Loading** (`sub_5B2460`): `default.sfx` (folder of the vehicles) is read **only once** into two tables of 61 entries; for each vehicle, these tables are copied then the `.sfx` of the car, followed by the `SFX=` lines of its upgrade levels, is read over them (§19: `default.sfx` is `<VehiclesDir>default.sfx`, read until one is read; an empty value keeps the sound). A sound that none of them names **does not exist**: no fallback file is coded in the exe (no `starter.wav`, `scrape.wav`, `windrush`, `conehit`, `haybale`: none of these strings is in it). **H**. The four files of the TDF (own road and hit, inside and outside) are stored after the reading (sounds 23 and 51). **M**

**Other keys of the `.sfx`** (**H**):
- `EngineRange / Shape / Ambient`, `ShiftRange…`, `OtherRange…`: **global variables** (defaults 75 / 0.5 / 2.5; 70 / 0.5 / 2.5; 20 / 0.5 / 2.5; `default.sfx` gives 70 / 1 / 14, 70 / 1 / 14, 20 / 1 / 6). They are read at the loading of each vehicle, after its `.sfx`: a `.sfx` that does not give them keeps those of the **last file read** (that of the car loaded before, or `default.sfx` for the first).
- `playerEngineVolumeMinimum / ThrottleFraction / RevFraction` and `non-player…`: defaults 0.35 / 0.40 / 0.25 (both); `default.sfx`: 0.3 / 0.5 / 0.2.
- `EngineLoadBlendInside` / `Outside` = (a, b): if a ≥ b, a ← (a + b)/2 and b ← a + 0.001.
- Rpm tables, per layer 0–4: `EngRPM…=(i, min, max, natural)` or blocks `EngineRPM<Coast|Power|Sound><Inside|Outside>=i { MinimumRPM, MaximumRPM, NaturalRPM }`. The variants without `Coast` / `Power` count for both, without `Inside` / `Outside` for both views; `EngineRPMSound…` = `Power`. Rpm values in rpm, converted to rad/s.
- `TrannyCoastBlendRPM…`, `TrannyPowerBlendRPM…` (start, end), `Tranny<Coast|Power><1|2>RPMTorque…` (natural rpm, torque of full volume), `TrannyInitialRampRPM` (≥ 1).
- `BrakeRampSpeed`, `BrakeBlendSpeeds`, `BrakeFadeSpeeds`: multiplied by 3.3333 at the reading (1/0.3: a linear speed becomes a rotation of a wheel of 0.3 m radius), compared with the **wheel rotation in rad/s**; `BrakePressure` (> 0).

**Player or not** (end of `sub_5B0380`): for the player's car, engine priority 3, volume factor = `Player Volume Ratio`, "player" fractions; for the others, priority 2, `Other Volume Ratio`, "non-player" fractions. Set **at loading**. **H**

---

## 2. Requests, manager, voices

### 2.1 Requesting a sound (`sub_5AFDA0`, `sub_5AFE20`)

A request = (number, priority p, volume, pitch) and, for `sub_5AFE20`, a point **in the car's frame**. The volume stored is volume × factor of the vehicle (ratio player / others). The priority is **p + 1 if the vehicle is of type 0** (the car on the player's physics), bounded to 3. A new request of the same number in the frame **replaces** the previous one. **H**

### 2.2 Each frame (`sub_54AFC0`, called by the frame loop `sub_463F90`)

- Nothing for the vehicles if the session is in replay pause (mode 6), or at the monitor with `Realtime In Monitor` = 0, or global cut flag. **M**
- Otherwise, for **each vehicle** (`sub_5B2180`):
  1. body scraping (39) requested if its volume ≠ 0 (priority 1, at the contact point);
  2. if the car is on the track: engine volume (§4.1), engine layers (§4.2), gearbox (§4.4);
  3. for each sound 10–60 "touched": if it has a request, the voice receives (priority, position, speed, volume × `SoundFX Volume`, pitch); sound 58 is first multiplied by `Traction Control` × engine volume and bounded to [0; 1]; otherwise, if it is a loop, it is **stopped**. A sound without a loop plays to the end.
- Then the system applies the voices (§2.3), and the ambience moves on (§7).

### 2.3 A voice (`sub_549700`, `sub_549200`, `sub_547DB0`, `sub_547E00`, `sub_548380`)

- Requested volume < 1/512 → 0 → the voice is stopped. Volume bounded to 1 (× master volume, 1). **H**
- **Distance** d from the point to the listener; x = 1 + (d − Ambient)/Range; if x ≥ 1: attenuation = (1 − Shape)/x + Shape/x³, otherwise 1. Gain = attenuation × gain of the file × volume. **H**
- **Panning**: right share = (0.6·(u·D) + 1)/2, u = unit direction listener → source, D = horizontal right of the listener (its heading alone); left = gain × (1 − share), right = gain × share. **H**
- **Pitch** = requested pitch × frequency of the file; **Doppler** only for a **loop already playing**: × √((1 − v)/(1 + v)), v = (source speed − listener speed)·u / `Speed Of Sound`, denominator ≥ 0.001, result bounded to [1/64; 64]. A sound without a loop and the first frame of a loop have no Doppler. **H**
- A loop requested each frame goes on; a sound without a loop **starts again from the beginning at each request**. **H**
- **Pool** (`sub_547ED0`): `Maximum Effects` handles. A voice without a handle takes a free one; otherwise it compares its score s = gain × 2^priority / d² with that of each voice in place and takes the handle of the **lowest** if it is lower than its own; otherwise the request is lost. **H** (d = 0 for a sound at the ear: infinite score.)
- A finished voice without a loop gives back its handle at the next frame.

### 2.4 Listener

Position and angles of the camera; the right depends only on the heading. Speed: the one given with the camera (0 for a fixed camera). **M**

### 2.5 Inside / outside

A byte of the vehicle chooses the set of samples; at the change (`sub_5AFAB0`), all the requests are cleared and the **loops** of the set left are stopped. The TV cockpit view takes the inside sounds (`sounds.txt` of the game). **M**

---

## 3. Tyres (watched car: `sub_5A0430`)

### 3.1 What the sound reads

Per wheel, in the vehicle: the point of the wheel, the slip speed of the contact v_c, the available force Fmax, the grip fraction g, and the TDF block under the wheel (its road noise and skid numbers, `spec_circuits` §3.5). For the player's car, these values are **copied from the full physics at the 40 Hz tick** (`sub_593310`: v_c = wheel+0x14C, Fmax = wheel+0x154, g = wheel+0x15C of `spec_pneu_joueur`); for an AI, it is its simplified tyre that writes them (g = 1 up to the peak, Fmax/F beyond; v_c = norm of the slip speed). **H**

The function runs only if the vehicle is **the one the camera follows**. It first lists the distinct skid numbers then the distinct road noise numbers under the four wheels.

### 3.2 Skid (`sub_59FCA0`, one call per skid number)

- Threshold s = 0.83 if the vehicle is of type 0, otherwise 0.5.
- Wheel on this number and g < s: v = (s − g) × Fmax × `Vehicle Skidding VolMult`; pitch h = v_c × `…FreqSpeed` + g × `…FreqGrip` + 1.05.
- Volume = max of the v (bounded to 1); pitch and point = means weighted by v. Requested if the volume > 0.001, priority 2, with the point. **H**

### 3.3 Friction (`sub_59FAD0`, sound 33)

Called from the skid **only** for type 0 and number 34 (dry skid). Wheel on 34 with −0.22 < g < 0.81: bell c = ½(1 − cos φ), φ = (0.47 − g)·4.5530329 + π if g ≤ 0.47, otherwise (0.81 − g)·9.2399788; v = c × Fmax × `Vehicle Scrubbing VolMult`; same form of pitch with its keys. Max, weighted means, threshold 0.001, priority 2. On a wet track (34 become 35 everywhere) it is therefore never called. **H**

### 3.4 Road noise (`sub_5A00F0`, one call per road noise number)

Wheel on this number: v = min(V, `Vehicle Roadnoise VolSpeed`) × Fmax × `…VolMult`, V = speed of the car; pitch = `…FreqMult` × V + `…FreqMin`. Max, means, threshold 0.001, priority 1. Requested **after** the skids: on a block whose road noise and skid have the same number (wall 40, tyre wall 45), the road noise replaces the skid. These numbers 40 and 45 are sounds without a loop: they start again at each frame as long as the wheel is on them. **H**

### 3.5 Cars of a replay and remote cars (`sub_59F260`, types 2 and 3, all of them, watched or not)

Per wheel: contact c = bound[0; 1](10 × (ground + radius + 0.05 − height of the wheel)); skid of the block: volume min(1, V) × A × c (A = intensity of the hard mark of the compact state, `spec_effets` §3.3), requested if > 0.01 and stronger than the request already set, pitch 1, priority 2; road noise of the block: c × min(V, 32)/64 if > 0.01, pitch V/256 + 0.8, priority 1. **M**

---

## 4. Engine, gearbox, shifts

### 4.1 Engine volume (`sub_5B2180`)

ω = rpm (rad/s), ω₀ = 0.94 × idle of the engine, ω₁ = 1.02 × limiter (set at loading, `sub_5A1630`). r = bound[0; 1]((ω − ω₀)/(ω₁ − ω₀)). If ω > 0: V = bound[0; 1]((Min + throttle × ThrottleFraction + r × RevFraction) × ratio × `Engine Volume`); otherwise 0. The throttle is the one the car applies (player: command after the filters; AI: its command). **H** (identity of the throttle: **M**)

### 4.2 Load then rpm (`sub_5AF560`, `sub_5AF330`)

- Load (a, b = `EngineLoadBlend` of the view): throttle ≤ a → coast alone at volume V; throttle ≥ b → power alone; between: t = (throttle − a)/(b − a), coast at (1 − t)·V, power at t·V. **H**
- In a set of layers (coast or power): the **first** layer i such that min_i ≤ ω ≤ max_i plays; if layer i+1 exists and ω ≥ min_{i+1}: fade t = (ω − min_{i+1}) × k_{i+1}, layer i at (1 − t), layer i+1 at t; pitch of each layer = ω / natural. The other layers are stopped; below the min of the first layer, everything is stopped. **H**
- **The finished table** (`sub_5AF2C0`, called twice per view by `sub_5AF4F0` from `sub_5B2890`, once the samples of the vehicle are loaded by `sub_5B2460`) — **corrected on 18 November 2026** (the earlier reading, "the last layer also has a max", was wrong) **H**:
  - the number of layers = the layers **whose sample the `.sfx` names**, counted from the first and stopped at the first gap (5 at most); the ranges read in the `.sfx` beyond do not serve. A named sample that cannot be read still counts, as a silent layer: `sub_5AF900` makes the slot's entry for any name that is not empty (the sound system's method +104, `sub_549B30`), the file is read afterwards (the entry's method +20, `sub_549180`), and `sub_5B2460` ignores a failure (**corrected on 28 November 2026**, copy `p2_sstrcar`: SSTR's `SaleenRaptor`, whose `..._IN_ONIDLE` holds a zlib stream, not a WAV, and which Miles does not read either: its file callbacks `sub_548FB0` / `sub_5490A0` / `sub_549120`, registered by `sub_54A140`, open and read the file as it is);
  - for each layer i ≥ 1: k_i = 1/(max_{i−1} − min_i) if this gap is positive, **0** otherwise (the fade then stays on layer i − 1);
  - then the max of the **last** layer is replaced by **FLT_MAX** (3.4028235·10³⁸): beyond its `MaximumRPM` the last layer goes on playing, at ω / natural. Example: NSCRS 2006 (`NSC06_Centennial.sfx`), last layer 5299/5748–8000 rpm, limiter 9,600 rpm: layer 5 plays up to the limiter (pitch 1.37 at 9,600).
  - The rpm values of the file are converted to rad/s at the reading (`sub_5AF110` for the blocks `MinimumRPM` / `MaximumRPM` / `NaturalRPM`, `sub_5AF270` for `EngRPM…=(i, min, max, natural)`); the natural one is stored as 1/natural (0 if natural ≤ 0: pitch 0, which the voice bounds to 1/64). A table without a line is worth 0 everywhere (`sub_5AF0C0`).
- Priority 3 (player) or 2, position and speed of the vehicle. The engine is not multiplied by `SoundFX Volume`.

### 4.3 Shifts (`sub_5AFE80` upshift, `sub_5AFFF0` downshift; player `sub_56C330`, AI `sub_5952D0`)

- f_v = bound[0; 1](|mean rotation of the driven wheels| / (limiter / longest gear)): the fraction of the maximum speed. f_ω = bound[0; 1](rpm / limiter).
- Upshift: volume 0.7·f_ω + 0.3 + 0.05ν; downshift: 0.7·f_v + 0.3 + 0.05ν; pitch (both): (f_v − 0.25)/2 + 1 + 0.05ν′. ν, ν′: uniform table [−1; 1] of the game.
- One of the three samples by `rand()`: < 10,922 No. 3, < 21,844 No. 2, otherwise No. 1. Priority 1. Recorded in the replay. **H**
- AI: no shift sound during an accelerated replay (flag). **M**

### 4.4 Gearbox (`sub_5B1EB0`), if the rotation of the shaft ≠ 0

ω_a = |rotation of the output shaft| (player: from the physics; AI and replay: mean rotation of the driven wheels × gear), C = torque (player: that of the shaft; AI: engine torque, 0 in neutral; replay: bounded throttle).
- ramp R = bound[0; 1](ω_a / `TrannyInitialRampRPM`).
- C ≥ 0: power set (12, 13); C < 0: coast set (10, 11) with |C|.
- a = min(1, |C|/C₁), b = min(1, |C|/C₂). ω_a below the start of the fade: sound 1 at volume a·R; above the end: sound 2 at b·R; between, t = (ω_a − start)/(end − start): sound 1 at a·(1 − t)·R and sound 2 at b·t·R. Pitch = ω_a / natural of the sound. Priority 1. Defaults: fade 4096–8192 rpm, natural 8192, torque 256. **H**

### 4.5 Starter

- 52 (`ENGINE_STARTING`, loop), priority 2, volume 1: requested at each frame as long as the timer of the starter is **above** `StarterTiming[2]` (player and AI).
- 53 (`ENGINE_STARTER`, without a loop), priority 2: once, when the timer **passes below** `StarterTiming[2]` with the engine below idle/128 (player: and if 53 is not already playing). **H**

### 4.6 Miscellaneous

- 54 limiter, 55 launch control: volume 1 − 0.15u, pitch 1 + 0.1ν, priority 2 (`spec_commandes`). **H**
- 56 fire: volume = intensity of the flames, priority 2, all the cars. 57 horn: priority 1, volume 1, as long as it is held. 58 traction control: player, volume min(1, 4 × cut intensity), priority 1 (then × `Traction Control` × engine volume). 59 mirror, 60 seat: priority 1, at each frame of the adjustment. **H**
- 30–32 backfire: `spec_effets` §7.2. 40–51 hits: volume (J − 1000)/4000 bounded to 1, played if > 0.01 **and stronger than the request already set**, priority 2, at the contact point; 39 body scraping: volume and pitch set by the collision pass. **M**

---

## 5. Wind and brakes (watched car)

- **Wind** (14): a = |speed of the air around the car − speed of the car| (the air is that of the slipstream, zero without a car ahead); u = (a − 2)/98; if u > 0: volume min(u, 1)², pitch a/256 + 0.9, priority 1. **H**
  - Read again on 18 November 2026 (copy `p2_4`) **H**: in `sub_5A0430`, the speed is that of the vehicle (+0x28B0, world) and the air its field +0x3308 (world); this field is the **mean of the two wake samples** of the vehicle (+0x32F0 one metre ahead, +0x32FC one metre behind), written together by `sub_595F60`, called by `sub_45FA80` (the slipstream, from the general pass `sub_4625A0`) **for each vehicle** of the session, the player's parked car included (outside any wake in its garage: 0); at zero at the preparation of the car (`sub_5A1630`).
  - The wind is requested only for the car the camera follows: `sub_5A0430(a2)` with a2 = (the vehicle is that of the index `dword_756A60`, set by `sub_45F620` / `sub_45F700`); `sub_5A6500` calls it for types 0, 1 and 2, at each frame, from `sub_4420A0` of the loop `sub_463F90`, at the monitor too. The sound of what is requested is played at the monitor only if `Realtime In Monitor` (`byte_753F64`) is true (`sub_54AFC0`).
  - Then, outside the condition a2, the fire (56) and the starter (52) are requested for **any** car.
- **Brakes** (15, 16; `sub_5B1D70`): b = brake pedal (types 0 and 1) or 0.75 if the car is braking (types 2 and 3). Wheel rotations |ω_i|: M = max, S = sum; quantity q = b × (S/M) × 0.25, speed = M (rad/s). Level n = atan(q / `BrakePressure`) × 2/π. Speed < ramp: sound 15 at n × speed/ramp; < start of the blend: 15 at n; in the blend (t): 15 at n(1 − t), 16 at n·t; < start of the fade: 16 at n; in the fade: 16 at n(1 − t′); beyond: nothing. Pitch 1, priority 1. **H**

---

## 6. Settings of the PLR, `[ Sound Options ]` (`sub_446FD0` and neighbours: default, min, max)

| Key | Default | Bounds | Reader |
|---|---|---|---|
| `Net Race Warning` | `Secondary\racestart.wav` | | multiplayer |
| `Maximum Effects` | 16 | 1–64 | number of voices (§2.3) |
| `Music` | 1 | 0–1 | **none** (dead key) |
| `Track Load Commentary` | 1 | | **none** found |
| `Realtime In Monitor` | 1 | | §2.2 |
| `SoundFX Volume` | 1 | 0–1 | everything except engine, music, spotter |
| `Engine Volume` | 1 | 0–1 | §4.1 |
| `Traction Control` | 1.75 | 0–16 | sound 58 |
| `Player Volume Ratio` | 1 | 0–4 | at the loading of the car |
| `Other Volume Ratio` | 0.7 | 0–4 | likewise |
| `Music Volume` | 0.35 | 0–1 | §8 |
| `Pit Volume` | 0.5 | 0–1 | `Pit\pitSounds.mp3` at the monitor, × `SoundFX Volume` |
| `Spotter Volume` | 1 | 0–1 | stream of the spotter |
| `Sound Detail` | 0 | 0–3 | **none** (written only by the preset) |
| `Speed Of Sound` | 300 | ≥ 1 | Doppler (the system starts at 330 before the reading) |
| `Crowd Range / Shape / Ambient` | 75 / 0.75 / 2.5 | | crowd |
| `Airhorn …` | 75 / 0.75 / 2.5 | | horns |
| `Public Address …` | 50 / 0.75 / 2.5 | | announcer |
| `Pithorn …` | 30 / 0.45 / 1.5 | | pit horn |
| `Helicopter …` | 75 / 0.7 / 2.5 | | helicopter |
| `Vehicle Scrubbing VolMult / FreqGrip / FreqSpeed` | 6.1035e-5 / −0.25 / 0.001953125 | | §3.3 |
| `Vehicle Skidding …` | 1.2207e-4 / −0.25 / 0.001953125 | | §3.2 |
| `Vehicle Roadnoise VolSpeed / VolMult / FreqMin / FreqMult` | 32 / 5e-6 / 0.8 / 0.00390625 | | §3.4 |

Preset **Basic Audio** (`sub_458C20`): Low → `Maximum Effects` 12, `Sound Detail` 0; Medium → 14, 1; High → 16, 2. **H**

---

## 7. Ambience (`sub_54B080`, `sub_54AB40`)

- On entering the track, each object of the scene that carries `Special2=(N)` (instance key of the `.SCN`, `sub_5DFD30`) receives an emitter placed at the centre of its first mesh; the object of the pit horn receives type 7. Each emitter has a period and a timer (start: period + 1.5u s); when it falls due, it acts only if its object is in the current visibility groups. **M**
- **1 Crowd** (period 1 s): `Ambient\fans_normal_1.wav`, loop, start at a random position, without Doppler, `Crowd Range/Shape/Ambient`. At each due time, outside a test day: volume = crowd level × `SoundFX Volume`, priority 2. **In the installation, this `.wav` (28,372 bytes, 0.64 s) is identical byte for byte to `wheelguns_3.wav`**: it is the noise of a wheel gun that loops at the crowd regions of Lienz; the real crowd recording is `fans_normal_1.mp3`, which the exe does not name. A sample is looked for by its name as it is (`.wav` added if it is missing) from the game's folder, then in the sound folders (`sub_548C70`): no fallback to the `.mp3`. **H**
- **Crowd level** (`sub_54A6B0`, every 0.4 s, change of at most 0.05 per call): target 0.25; practice 3: 0.28; practice 4: 0.31; qualifying: 0.34 (during the player's flying lap and at the finish: formulas bounded to [0.5; 1], **M**); warm-up: 0.32; race: 0.38, grid phases 0.44, formation 0.5, lights 1 − 0.03 × (time remaining + 5), green: 0.5 + 2·(0.5 − p)², p = laps of the leader / (laps of the race − 1), bounded to [0.5; 1] (loud at the start and at the end, 0.5 at mid-race), finish: 1 − 0.003 × time elapsed, bounded to [0.5; 1]. **M**
- **2 Horns** (1 s): `Ambient\air_horns_1…3.wav`; outside a test day, if u < 0.15 × crowd level and none of the three is playing: one at random, volume `SoundFX Volume`, priority 0. Files missing from the installation.
- **6 Announcer** (5 s): `Ambient\announcer_1.wav`, loop; played again when it is not playing, except in phase 2. Missing.
- **7 Pit horn**: `Ambient\pithorn.wav`, priority 2; infinite period (trigger not found, **B**). Missing.
- **5 Echo** (0.05 s): if the listener is less than 10 m away, an effect (parameters 1; 0.01; 0.35) is put on the voices for the frame; reset at each frame. The effect is a filter of the sound library (outside the exe). No installed `.SCN` has `Special2=(5)`.
- **Helicopter**: instance `HELICOPTER` of the scene + `Ambient\helicopter.wav`, loop, priority 2. Neither one nor the other in the installation.
- **Start lights** (`sub_486D90`): at each additional light, `Ambient\startlight_red.wav`; at the green, `Ambient\startlight_greenGO.wav`; **at the point of the lights' object**, priority 3, without Doppler, default attenuation of a voice (Range 100, Ambient 2.5, Shape 0.5), volume `SoundFX Volume`. **H**
- **Pits at the monitor**: `Pit\pitSounds.mp3` in a loop, volume `SoundFX Volume` × `Pit Volume`. **H**
- **Screenshot**: `Ambient\screenshot.wav`, priority 2, `SoundFX Volume`.
- "System" sounds (`sub_54AA40`, table of 10 files under `SoundDir`, played as streams): `options\welcome.wav`, `playerJoined`, `playerLeft`, `Secondary\Horn.wav`, `options\chatMessageIn.wav`, `ambient\thunder_1…3.wav`, `click.wav`, `CoinDrop.wav`.

## 8. Music (`sub_54AC60`, `sub_54ACD0`, `sub_54AE40`, `sub_54AEB0`, `sub_54B3C0`)

- List: `*.wav` then `*.mp3` of `MusicDir`, start at an index `rand() % n`; at the end of a track, the **next** of the list (back to the start).
- It plays in the menus if `Music Volume` > 0. At the first menu: fade in of 3 s; during the loading screen of a track: fade out of 1 s; on the track: stopped; on the return to the menus: started again (next track). **M**

## 9. Interface

Each gizmo of the OSC names its sounds (`SOUND_CLICK`, `SOUND_RELEASE`, `SOUND_FOCUS`, `SOUND_LOSTFOCUS`, `SOUND_DRAG`); they play at the volume `SoundFX Volume` bounded to [0; 1], pitch 1, priority 1, without position. **H**

## 10. Spotter: the engine of the phrases (`CommMain.cpp`) and the triggers (`CommTrigger.cpp`)

Read again on 16 November 2026 in the copy `p2_4` (landmarks `sub_54E630` to `sub_551480`). Certainty **H** unless stated.

### 10.1 The file

- Search (`sub_550360`, at the initialisation of the sound): the game tries to open, in order, (1) the folder `CommentarySeries` (key of the series; without it, `CommentaryDir`) + `CommentaryFile`, (2) this folder + `Commentary.ini`, (3) `CommentaryDir` + `CommentaryFile`, (4) `CommentaryDir` + `Commentary.ini`, (5) `GameData\Commentary\CommentaryEnglish-USA.ini`, (6) `CommentaryDir` + `CommentaryEnglish-USA.ini`. The first that opens is read ("Read commentary file successfully"), otherwise "Failed to find suitable commentary file" and the spotter keeps quiet. Nothing else is tried (no search of `Commentary*.ini`). Installation: `CommentaryFile=COMMENTARYFRENCH.INI` does not exist, it is `CommentaryEnglish-USA.ini` that is read.
- Root of the file (`sub_550010`): `MAS = name` opens an archive (the name as it is, otherwise in the folder of the script; otherwise "Could not find commentary MAS file "%s""); `Event = name` reads an event (empty name: "Commentary event must have valid name", the event is thrown away); any other key: "Unknown root entry "%s" in commentary script". At the end, the events are sorted by name (`strcmp`, case included); the search of a name is a binary search that compares **without case** (`_stricmp`). The error messages go to the game's trace journal.
- An event (`sub_54F200`, `sub_54EFB0`) starts from: `Detail` 1, `Spacing` 1.0, `Priority` 1.0, `Probability` 1.0, `TTL` 10.0, `Break` 0.25, `Repeat` no, `Duration` 0, last playing −10¹⁸.

### 10.2 The labels (`sub_54F250`, recursive)

Each line of a block is compared without case, in this order:

| Label | Effect |
|---|---|
| `Detail` | integer (`atol`) |
| `Spacing`, `Priority`, `Probability`, `TTL`, `Break`, `Duration` | reals (`atof`); also read in a nested block (they then change the event) |
| `Repeat` | false for `off`, `false`, `no` or `0` (without case), true otherwise; `Repeat` and `Duration` serve nothing else |
| `Volume` | the volume of the files that follow **in this block**; a nested block starts from the current volume of its parent and its changes do not go back up |
| `Variable` | a "variable" node with the expression; its child lines are read into the node. An unknown expression: "Unknown variable "%s" in commentary script" (the node is kept) |
| `Value` | a "range" node [min; max] (below); its child lines are read into the node |
| `File` | the file is looked for **at loading**: in the open MAS (in their order, name without case), otherwise as a loose file under the game's root; found, a "file" node (path, current volume); otherwise "Could not find file "%s" from commentary script" and nothing is kept |
| `PlayEvent` | an "event" node with the name (empty: "Could not find event "%s" from commentary script"); the name is looked for only at playing |
| other | "Unknown label "%s" in commentary script", line ignored |

**Range of a `Value`.** At least one digit (or `.`, `-`, `+`, `e`, `E`) is needed in the value, otherwise "Couldn't find any numbers in "Value=%s" in commentary script" and the node is thrown away. A leading opening parenthesis is skipped. Minimum: `> x` gives the smallest double strictly above x; `>= x`, `= x` or `x` give x; otherwise −DBL_MAX and "Unknown minimum value "%s" in commentary script". Maximum: read just after the first run of numeric characters, blanks and commas skipped: `< y` gives the largest double strictly below y; `<= y`, `= y` or `y` give y; otherwise max = min. Consequences: `Value=2,9` is [2; 9]; `Value=(>=0.0,< 0.5)` is [0; 0.5[; `Value=3` is [3; 3]; `Value=(>0.5)` holds only for the double that follows 0.5; `Value=(<0.5)` never holds (min and max at −DBL_MAX).

### 10.3 The variables (`sub_54E630`)

- `RANDOM` (exactly, without case): a uniform draw in [0; 1[ (31 bits) of the game's general generator; `SESSION` (exactly): the number of the session (0 test day, 1 to 4 practice, 5 qualifying, 6 warm-up, 7 race).
- `INPUT` then a digit 1 to 3: input i of the event; behind, without case: `INTFUNC` then `" , %lf , %lf , %lf"` (x, y, z; defaults 1, 0, 0): v = (int)(x·in), then v /= (int)y if (int)y ≠ 0 (truncated integer division), then v %= (int)z if (int)z ≠ 0; `ROUNDFUNC`: the same, but x·in, y and z rounded to the nearest, **the halves to even** (`fistp`); `FLOATFUNC`: r = x·in, r /= y if y ≠ 0, r = fmod(r, z) if z ≠ 0; another suffix gives the input as it is.
- Otherwise a number (`%lf`); otherwise the value −3.71288·10⁻²³⁷ (the error of the loading), kept as it is.

### 10.4 The playing of an event (`sub_54F040`, `sub_54ED80`)

The inputs 1 to 3 of the event are set during the playing (then given back). Each top node is walked in order:
- variable: its value is computed **at each playing**, then **all** its child nodes are walked with it;
- range: if min ≤ value ≤ max, all its children are walked with the same value. **All the ranges that contain the value play**, not only the first;
- file: added to the queue of the spotter's stream (volume of the node × `Spotter Volume`); the files of one playing follow one another;
- event: looked for by name; found, its nodes are read with Input1 = the current value, Input2 and Input3 of the current event, without any check (neither detail, nor probability, nor spacing) and without changing its last playing; otherwise "Could not find commentary event "%s" played by event "%s"".

### 10.5 The queue (`sub_54FC90`, `sub_54E980`, `sub_54F0C0`)

The clock is that of the session (`dbl_9D5C80`, stopped in pause).
- **Requesting an event** (name, three inputs, "forced" flag): unknown name → "Could not find commentary event "%s"". The stale entries are first removed (now > time of the entry + `TTL`). Without the flag (or with `Spotter Detail` = 0): `Detail` > `Spotter Detail` → nothing; a uniform draw u > `Probability` → nothing. Then insertion **by decreasing priority, after the equal ones**; 16 places: an entry that would fall at the 17th is lost, a full queue loses its last one. The entry keeps the time of the request and the inputs. Then a playing is attempted.
- **Playing** (at each frame of the sound, and at each request): as long as the stream is playing, the time is noted; otherwise, if there are entries and |now − end of the last playing| ≥ `Break` of the event played last: the stale ones are removed then the entries are taken from the top; an entry whose event was played `Spacing` seconds ago or less (|now − last playing| ≤ `Spacing`) is **thrown away**; the first that passes is played (last playing = now) and its `Break` becomes the wait.
- **Start of a session** (`Sound::Restart`, `sub_54EA20`): last playing of each event at −1, end of the last playing at −1, wait 0; **the queue is not emptied**.
- **The stream and its files** (read again on 23 November 2026, copy `p2_crew`) [H]: the spotter's object (`dword_B16270`) has its stream as its first field, an object of the sound's stream class (table `off_6E0454`, made by `sub_549BE0` in `Sound::Init`). A file node adds the file to the stream's list (method +4, `sub_548440`, appending: 16 files at most, the first opened and started). The stream's stop (method +12, `sub_5485C0`) closes the open stream **and empties its list**: the files of the playing not played yet are lost. Methods +16 and +20 (`sub_547E90`, `sub_547EB0`) pause and resume the open stream.
- **The return to the monitor, the Escape menu**: the stop of all the sound (`sub_54A620`, §16, §18) stops each stream, the spotter's included (its list emptied). The queue of events stays.
- **Leaving the track** (`Sound::Post`, `sub_54B4F0`, called by the track's end `sub_4646D0` before the main menu): `sub_54FE10` destroys the spotter's stream, frees its events and sets the queue to 0; the script is read again at the next track's load (`Sound::Init`, `sub_54B260` → `sub_550360`). Nothing of the queue or of the phrase being said goes from one track to the next.
- Port (23 November 2026): `spotter_stream_stopped` (the playing's remaining files dropped at each stop of the stream by `sound_stop_all` and `sound_track_unload`), `spotter_post` (the queue emptied when the track is left; the port keeps the script it read). Before, the port kept the end of the phrase: going back to the menu while the spotter spoke made him speak again at the next race (the user). Test (PC, a window, `race drive log track=Brianza_JR rfm=SRGrandPrix05.rfm veh=ble_01.veh opponents=9 nopad cmd=Toggle_AI_Control@3 spotlog escmenu=91.0,0.3,2 redrive=5`, Restart Race chosen in the Escape menu during the lap time): before, files 2 to 6 of `PlayerLaptime` played after the restart; after, "the stream stopped, 5 files of the event dropped".
- Only the triggers below request events: `GreenFlag`, `Pending…`, `Caution…`, `PitsOpen…`, `CautionEnd…`, `PlayerLuckyDog`, `PlayerLaptime` and the phrases of the spotter, always without the "forced" flag (the flag exists only for the plugins). `CheckeredFlag` is requested by nothing.

### 10.6 Lap times (`sub_551480`)

At the end of a lap of the player's car: `Spotter Laptimes` 1 → not in a race; 2 → always; other → never. Then (outside replay playback and flag of the vehicle not set, **M**), if the time of the lap that has just finished is > 0: `PlayerLaptime` with Input1 = this time.

### 10.7 The cars around (`sub_550B90`, every 0.25 s of session)

**Conditions.** `Spotter Detail` ≠ 0; the track is an **oval**: the steward's byte is 1 by default and 0 when `TrackType` of the GDB is exactly (without case) `superspeedway`, `superspeedway oval`, `speedway`, `speedway oval`, `short track` or `short track oval` (`sub_48BD00`) — **on a road course the spotter never says anything about the cars around**; the player's car exists and is neither absent nor remote. The last phrase said is then **forgotten** (it is given back only at the end if it gets that far). Then: the car is not in the pit lane (bit 0x20000 of its state), its phase is 5 (green flag: neither formation, nor caution, nor end), its finish status is zero (**M**), its speed is at least 15 m/s and cos(angle between its speed and its nose) ≥ 0.9.

**Prediction** (`sub_550860`). For each car, two poses predicted at +0.3 s and +1.8 s by the network extrapolation (`sub_5C0B30`) applied to its compact state (speed to 1/32 m/s, vertical to 1/20; horizontal acceleration to 1/32, vertical zero; rotation to 1/64 rad/s):
- h = 0.1875 (0.3 s) or 0.2 (1.8 s); p₁ = p + dt·(v + a·h/2), plus −9.81·h/2·dt in y (the drag term on a descending vertical speed acts only under the ground, see below);
- speed of the racing line at a point (`sub_5BFC60`): from the point of the line nearest p₁, it goes back as long as the projection on the direction of the point is negative, it goes forward as long as it goes beyond the length of the segment; t = projection / length, bounded to [0; 1]; D₀ = direction(P(next) − P(previous)) × V(point), D₁ = direction(P(next of the next) − P(point)) × V(next), V the speed of the reference profile (+0xD4); result D₀ + t·(D₁ − D₀);
- k = max(0; `Path Prediction` − √(|v − D(p)|² / (|v|² + 0.01))) (`Path Prediction` of the profile's `Multiplayer.ini`, default 1, from 0 to 1); s = k·(dt − h); position = p₁ + (D(p₁) − D(p))/dt · s·dt/2; speed = v + (D(p₁) − D(p))/dt · s + a·h;
- the orientation turns by the rotation × 0.05 s and by a share of the rotation between the directions of the speed (not ported in the port, without effect on the frames below apart from the up vector, see 10.9); the height is then raised to the ground (`sub_5BF780`) if it is below.
- Frame of each pose: axis z = −(2·unit(speed) + direction of the nearest point of the racing line) made perpendicular to the up, up = predicted up + normal of the point, x = up × z.

**Box.** That of the 13 feelers, measured at the reset (`sub_5A1630`): front = max(−z) + 0.05, rear = max(z) + 0.05, left (+x) = 0.75·max(x), right = 0.75·max(−x), from the origin of the car.

**Gaps** (`sub_550A60`) of another car B seen from the frame of the player A at pose k: z and x of B in the frame of A; longitudinal gap = z − rear(A) − front(B) if z ≥ 0 (kept if it is positive, otherwise 0), z + front(A) + rear(B) if z < 0 (kept if it is negative); lateral gap likewise with left and right. B is **alongside** at pose k if its longitudinal gap is zero and its lateral gap non-zero.

**Sorting.** B counts if it is present on the track, not in the lane, and (for a remote car) updated less than `Extrapolation Time` ago. B is **near** if one lateral gap (of the two poses) is > −10 m and the other < 10 m, and if its longitudinal gaps are between −0.4·`Spotter Behind` (ahead) and `Spotter Behind` (behind) (`Spotter Behind` of the PLR, default 10 m). Without a near car, nothing is said. A near car is **kept** if it is alongside at one of the poses or if its z changes sign between the two.

**Sides.** For each car kept, at poses 0 then 1: if it is alongside (or, at pose 1, if its z changes sign), its side is set the first time: positive lateral gap (or, at the crossing, x interpolated at zero z positive): side +x ("Inside"), otherwise −x ("Outside"). The counter of the side at this pose goes from 0 to 1, or from 1 to 2 if a car kept earlier is marked on the same side at this pose with a non-zero lateral gap.

**Phrase.** If a side is empty at pose 0 but not at pose 1, the last phrase becomes "Clear", without saying anything. Otherwise: both sides at pose 0 → `Cars Both Sides`; side +x alone → `Clear Outside` if the last phrase was `Cars Both Sides`, otherwise `Car Inside` (1) or `Cars Inside` (2); side −x alone → `Clear Inside` after `Cars Both Sides`, otherwise `Car Outside` / `Cars Outside`; none → `Clear` (the test that was to choose `Clear Inside` or `Clear Outside` requires the last phrase to be both `Car Inside` and `Cars Inside`: it never passes). For `Clear` without a last phrase: the last playing of `Clear` is brought to at least now − 5.25 s and the last phrase becomes `Clear`.

**Saying.** The phrase is requested if it differs from the last one, or if its event was played at least R seconds ago (R = 3.5·(1 + 0.2ν), ν from the normal table, drawn at each phrase said), with Input1 = 1 if it is the same phrase played less than 7 s ago, otherwise 0; it becomes the last one. Event missing from the script: "Could not find commentary event "%s"".

### 10.8 Check values

- `Value=(>=0.0,< 0.5)` with Random 0.5: false; 0.4999: true. `Input1RoundFunc,10,6000,10` of a lap of 83.25 s: round(832.5) = 832 (even), 832/6000 = 0 → "0"; `Input1RoundFunc,10,600,10`: 832/600 = 1 → "1".
- Queue: `Car Inside` (priority 0.9, TTL 0.5, Spacing 2) requested while a lap time (0.5) is playing: it goes ahead, but goes stale 0.5 s after its request.
- Brianza_JR (`Permanent Road Course`): no phrase of cars around. Jacksonville500 (`Superspeedway`), Joesville (`Short Track Oval`), Orchard_Lake_Oval (`Speedway`): the spotter speaks. Orchard_Lake_RC (`Speedway/Infield Road Course`) is a road course for the game (the port took it for an oval: any `TrackType` containing "oval" or "speedway").

### 10.9 Uncertainties

1. Finish status (+0x3D24 of the vehicle) and byte +0x3DC8 of the lap time: read, writers not followed (**M**).
2. The drag term of the prediction (negative vertical speed) and the rotation of the orientation between the directions of the speed: read again, not ported; the first acts only under the ground (raised afterwards), the second changes only the up vector of the pose, of which the frame keeps only the component perpendicular to the direction (**M**).
3. Initial values of the box (+0x1FA0) before the maximum over the feelers (**M**).

## 11. Uncertainties

1. Fade factor between two rpm layers (§4.2): form read, place of the computation not read again.
2. Alias `ENGINE_n`, storage of the files of the TDF (23, 51).
3. Crowd levels of the qualifying and race phases (exact bounds).
4. Pit horn: trigger not found; echo filter: outside the exe.
5. ~~Engine of the phrases of the spotter~~: read again (§10).
6. TV cockpit view and onboard cameras: which views set the "inside" byte (read in `sounds.txt`, not in the exe).
7. ~~Volume and pitch of the body scraping (39)~~: read again (§13.2).
8. Table of the brakes and of the default gearbox ramp (`BrakeRampSpeed` 3, `BrakeBlendSpeeds` 18–21, `BrakeFadeSpeeds` 36–42, `BrakePressure` 0.125, `TrannyInitialRampRPM` 1200): values already in the port, their place in the exe was not read again here.

## 12. State of the port (rfvita, branch `son`, 16 November 2026)

**Ported** (`sound.c`, `audio.c`, `race.c`, `physics.c`, `ai.c`, `track.c`):
- §1: the 61 sounds, `default.sfx` then the `.sfx`, global distance groups, engine mix by default 0.35 / 0.40 / 0.25, no fallback file; own files of the TDF (23, 51).
- §2: requests per vehicle, priority + 1 for the player's car, manager per vehicle, voices (threshold 1/512, attenuation, panning, Doppler on a playing loop, restart of the sounds without a loop), pool of `Maximum Effects` with theft by score, listener (camera, right of the heading, speed of its moves).
- §3: skid, friction, road noise of the followed car (player: g, Fmax, v_c of the 40 Hz tick; followed AI: its tyre); tyres of the replayed cars.
- §4: engine volume, load, rpm layers, shifts (all the cars), gearbox, starter 52 / 53 (player), limiter, launch control, fire, backfires, hits of the followed car.
- §5: wind, brakes (wheel rotation).
- §6: defaults of the PLR (table of the options), preset Basic Audio.
- §7: crowd at the objects `Special2=(1)`, level per session and race phase, horns and announcer if their files exist, sounds of the lights at the point of the lights, pits at the monitor, thunder.
- §8: music (order, fades, restart). §9: sounds of the interface. §10: search order of the spotter's file (without `CommentarySeries`).

**Named differences**: `~Opponent Sound Banks`, `~Lazy Inside Sounds` (`port.h`); search of the samples widened to the folder of the `.sfx` and of the vehicle; point of the tyre sounds = centre of the wheels of the model.

**Not ported, with the reason** (Corrected on 22 November 2026: the list of 16 November 2026; several points were ported since: the spotter's engine, §10, by §14; the body scraping of the AIs relayed, §15.3; the wind through the wake of each car, the horn and traction control of type 0 and the AI's starter, §17; the listener of the track cameras, §15.3. What stays open is in §14 and §17):
- Echo zone `Special2=(5)`: the effect is a filter of the game's sound library (`mss32.dll`), missing from the exe; reproducing it would mean inventing it. No installed track has one.
- Pit horn (type 7): trigger not found, `pithorn.wav` missing. Helicopter: neither an instance `HELICOPTER` nor `helicopter.wav` in the installation.
- Hits and frictions of the cars that the camera does not follow: the port does not expose a hit event per AI (to be added on the collision side).
- Starter of the AIs (52 / 53): the AIs of the port have no starter timer.
- Horn (57) and traction control (58): the sound is ready (`SoundCarState.horn`, `.tc`), the commands and the cut value are missing (`spec_commandes`).
- Wind: the speed of the car, without the air of the slipstream.
- Pitch of the shifts of a replayed car: share of the maximum speed not known from the replay (0).
- Visibility test of the emitters (visibility groups of the object); peculiarity of the first vehicle loaded (tables of `default.sfx` written into its object alone).
- Music in `.wav`: the port's stream reads only MP3 (none in the installation).
- Engine of the phrases of the spotter: not read again.

## 13. Hits, body scraping, point of the tyres, stereo (read again on 16 November 2026, copy `p2_4`)

### 13.1 The sound of a hit (`sub_5A7BD0`, handling of the records of the collision pass) **H**

For each record (impulse J, |J| taken):
- **free object** (cone, post, sign, wheel, wing, part: types 0 to 5): sound 50; volume = (|J|·√(1/m) − 4) × 0.025, m the mass of the object (its definition keeps the mass at +0x188 and its inverse at +0x190, written together by the reading of the GDB `sub_443510`). A cone of 2.5 kg hit at 100 N·s: (63.2 − 4)/40 → capped at 1; at 10 N·s: 0.058. (The port's former reading, (0.004·J − 4)/40, made the cone silent up to 1,000 N·s.)
- **other car** (type 6): a = (|J| − 1000)/4000; sound 45 + bound[0; 3](round(3a)) + 1 if the draw ν of the normal table is positive.
- **track** (type 9): the hit sound of the TDF block of the triangle (+60 of the block: 40, 45 or 51, `spec_circuits` §3.5); without a block, 40; same volume a; 40 and 45 receive the level as above, 51 does not.
- Then: nothing if the volume ≤ 0.01; capped at 1; requested (priority 2, pitch 1, at the contact point in the axes of the car) only if it goes beyond the volume that this sound already has in the frame (`sub_5AFB20`).

**Numbers of a TDF block** (`sub_49A1E0`): `Sound=` gives (road noise, skid, hit); **then**, whatever their place on the line, `InsideRoad` / `OutsideRoad` set the road noise to 23 and `InsideColl` / `OutsideColl` the hit to 51 (and name the files of the track). A block that has `Sound=grass` and `InsideColl` therefore has the skid and the road noise of the grass and the hit 51. No installed TDF mixes the two.

### 13.2 The body scraping, sound 39 (`sub_59DD00` then `sub_5B2180`) **H**

In the collision pass, for each record **against a car**, or **against the track on a block whose `Scraping` is non-zero**: s = |v_t|/128 + J/2048 − 0.1, v_t the relative slip speed at the contact point and J the normal plastic impulse (before the sharing); if s > 0: s capped at 1; if s goes beyond the value already kept in the pass, s is kept, with the pitch |v_t|/256 + 0.875 and the point in the axes of the car. The value is set back to 0 (pitch 1) at each pass. At each frame, the sound requests 39 with this volume (if it is non-zero), priority 1, this pitch, at this point.

### 13.3 The point of the tyre sounds (`sub_59FCA0`, `sub_593310`, `sub_5A1630`) **H**

The tyre sounds of the watched car come, for each wheel, from a point kept in the wheel of the vehicle (+0x2950): x and z set at the reset (the position of the wheel of the physics), y copied at each 40 Hz tick (`sub_56BBA0`: the height of the wheel centre in the frame of the car). It is therefore **the centre of the wheel of the physics, at its height of the moment**, not the contact point on the ground (correction of the manual). Averaged by the volumes as in §3.2.

### 13.4 Stereo **H**

The game plays its voices through Miles in 2D (`AIL_set_sample_volume_levels`, no 3D call): a stereo sample keeps its two channels, the left one at the left level of the voice, the right one at the right level (§2.3). Nothing is folded down to mono.

### 13.5 Sounds without installed content

- **Echo zone `Special2=(5)`**: the frame of the ambience (`sub_54AB40`) sets back at each frame a setting of the sound object to (0; 0; 0) through a virtual method (+40), and the emitter of type 5 sets it to (1; 0.01; 0.35) when the listener is less than 10 m away (**M**). The computation of the effect is in `mss32.dll` (the Miles driver), not in `rFactor.exe`: it cannot be ported from the exe. No installed `.SCN` has `Special2=(5)`.
- **Pit horn** (type 7): its class (method table at 0x6E0758) loads `Ambient\pithorn.wav` with `Pithorn Range/Shape/Ambient`; its period is infinite and no reference to the class outside the ambience was found: it never sounds (**M**).
- **Helicopter** (`sub_5515B0`, called by the loading of the track `sub_48BD00` when the scene has an instance `HELICOPTER`): `Ambient\helicopter.wav` in a loop, gain 1, range `Helicopter Range` (75), shape `Helicopter Shape` (0.7), `Helicopter Ambient` (2.5); the animation of the instance and the material `HELI` (image 0) are set at the same place (**H**). The update per frame (position, volume) is not read again: the port requests the loop at each frame, priority 2, at the centre of the first mesh, at the volume `SoundFX Volume` (**M**).
- **`ListenerPos` / `ListenerVol`** of the CAM files: read and written again by the two camera classes (+0x98 / +0xA8 and +0xC4 / +0xD4), returned by their methods 8 and 9; the caller (indirect call) was not found. No installed file writes them.
- **Music in `.wav`**: the list takes the `.wav` then the `.mp3` (§8); a `.wav` plays like an `.mp3`.

## 14. State of the port (16 November 2026, after work item 13)

§10 whole (`spotter.c`), §13.1 to §13.4, §13.5 (helicopter, music in `.wav`, pit horn that never sounds). What remains: the echo zone (computation in `mss32.dll`), `ListenerPos` / `ListenerVol` (caller not found), and for the AIs the body scraping, which the physics sets in their state (`scr_vol`) but which the relay of `ai.c` does not pass on yet (the law of the free objects, for its part, reaches them through the equivalent impulse of the hit).

## 15. The listener of the cameras and the friction of the AIs (16 November 2026, evening, copy `p2_5`)

### 15.1 `ListenerPos` / `ListenerVol`: the caller found — H

- The two classes of track cameras (`StaticCam`, table at 0x679170, reader `sub_43DC30`; `TrackingCam`, table at 0x679478, reader `sub_440050`) read `ListenerPos` (three reals, "not set" = −FLT_MAX, value of the constructor `sub_43DB20`) and `ListenerVol` (default 1). Method 8 (`sub_43DBE0` / `sub_43FFD0`): `ListenerPos` if it is set (above −1.7·10³⁸), otherwise the position of the camera, the same as its `Position` line; method 9 (`sub_43DC00` / `sub_43FFF0`): `ListenerVol`.
- The caller is the frame of the camera manager, `sub_43C7B0`, indirect call `mov eax, [edx+20h] ; call eax` then `[edx+24h]` (0x43C942, 0x43C97A), found by a sweep of all the `call` through a register loaded from a slot +0x20 / +0x24. With the sound object (`dword_AEE0A8`):
  - current camera present: point = method 8, orientation = its angles (+0x18), speed = that of the watched car when the current camera set is that of the vehicle, otherwise that of the camera (+0x24); level = method 9;
  - otherwise: point and angles of the main view, level 1;
  - the level goes to method 22 of the sound object (+0x58 → `sub_54A090`, field +0xA4); the point, the orientation and the speed to method 8 (`sub_548990` → `sub_5480A0`).
- `ListenerVol` multiplies the level of **each voice**: `sub_547DB0` (attenuation of a voice) returns (1/x + (1/x³ − 1/x)·Shape) × gain × volume × `ListenerVol`, and without attenuation (x < 1) gain × volume × `ListenerVol`.
- `ListenerPos` goes through the same path as the position of the camera: same frame as the `Position` line of the CAM file. No installed CAM file writes it.

### 15.2 Body scraping of the AIs — H

The collision pass of each car keeps its friction (§13.2, set back to 0 and pitch 1 at the start of each pass); the sound object of each car requests sound 39 at each frame with what its last pass left (`sub_5B2180`), AIs included.

### 15.3 Port (rfvita, 16 November 2026, evening)

`race.c` reads `ListenerPos` / `ListenerVol` of the track cameras and gives them to the sound at each view prepared (`sound_listener_cam`: point, speed of the watched car for the cameras of the vehicle, level multiplying each voice in `voice_apply`); `physics.c` sets the friction back to 0 at the start of each pass (it stayed at the highest ever reached); `ai.c` relays the friction of each AI (`ai_sound`), `race.c` and `sound.c` give it to `SoundOther` and to the watched car.

## 16. Return to the monitor and car handed to the AI (18 November 2026, copy `p2_2`)

- **Return to the monitor** (`sub_4BC7C0`) **H**: the player's car reloaded (`sub_595500`, `sub_480D90`), the full model reset (`sub_581D10`), then `sub_54A620` calls the method +16 of the sound system (`unk_AEDFE0`, vtable `off_6E0478`, `sub_548820`): for each handle of the pool, its method +8 (stop); for each stream of the list, its method +12 (stop). The methods +20 and +24 (`sub_548890` and its neighbour) are the pause and the resume. `sub_54A340` calls the method +40 (`sub_547FE0`) with 0: the echo zone cut.
- **Starter of a car of type 0** (`sub_5A0430`, end) **H**: 52 requested as long as `dbl_B1D864 < dbl_B1D84C` (two fields of the player's full model, reset by `sub_581D10`); type 1 (AI): as long as its field +3195·4 is below its +3192·4 (meaning not established, **B**: an rpm below a starting threshold).
- **Type of the vehicle**: the car that the AI takes passes to the AI's type (`sub_47F710`): skid at the threshold 0.5, no friction, no priority +1 (§2.1, §3.2, §3.3). **H**

## 17. Engine beyond the last layer, wind, friction reset, sounds at the monitor (18 November 2026, copy `p2_4`)

Defects seen by the user on PC (NSCRS stock car at Orchard Lake): "the climb through the revs is bugged", "the wind sound is badly handled and does not cut off when going back to the monitor". Read in the exe before being ported.

- **Layers of the engine**: §4.2 corrected above (`sub_5AF2C0`: layers counted by the samples the `.sfx` names, read or not, 28 November 2026; k_i, **last layer without a cap**). The port kept the `MaximumRPM` of the last layer: the NSCRS went silent from 8,000 to 9,600 rpm (journal `soundlog`: `voices 0 of 16` at the limiter; after: `s9 0.993@1.373`). **H**
- **Wind**: §5 completed (air = mean of the wake of the vehicle, for each vehicle). **H**
- **Body scraping (39)**: `sub_5A7BD0`, the handling of the collision records of a vehicle, starts by setting its volume back to 0 and its pitch to 1 (sound object +0xA4 / +0xA8, that is `[vehicle+4]+0xAC` / `+0xB0`); the general pass `sub_4625A0` calls it for **each vehicle** at each 40 Hz tick (`for (k < Value) sub_5A7BD0(vehicle_k + 4)`), at the monitor included: the parked car has no contact, its friction stays 0. **H**
- **Horn (57) and traction control (58)**: `sub_5A6500`, type 0: flag of the horn = (`byte_AB8ADC` zero, that is outside the monitor) and key held; cut of the traction control = the cut of the full model × 4 (bounded to 1). Type 1 (AI): cut set to 0, flag of the horn not written (kept). **H**
- **Gear shifts**: from the events of the gearbox of each car (`sub_56C330` player, `sub_5952D0` AI, §4.3), never from a reload. **H**
- **Starter of an AI** (types 1): `sub_595480(0)` (called when the driver gets into the car, `sub_4BC3B0`) sets the timer of the AI object (+0x31E0) to ν × `StarterTiming[1]` + `StarterTiming[0]` + `StarterTiming[2]`; `sub_597890` (the AI's engine) counts it down, engine at 0 and car below 5 m/s; when it passes below `StarterTiming[2]` (+0x31EC) with the engine below idle, 53 is requested (`sub_568A50`); at 0 the engine takes the idle. 52 loops as long as the timer is above `StarterTiming[2]` (§16). The other starts of an AI are instantaneous (`sub_427C50`, `sub_47FA60`: `sub_595480(1)`, rpm at idle). The case arises when the starting driver is handed to the AI (`AI Controls Driver`). **H**
- **The lost graphics device** (`sub_5FF150`, the presentation): at `D3DERR_DEVICELOST`, `TestCooperativeLevel`; at `D3DERR_DEVICENOTRESET`, resources released (method +264), state cache cleared, `Reset`, resources given back (method +20); failure: "Device lost ;o - error 0x%X" or "Cannot reset device ;( - error 0x%X" in the trace. **H**

**Port** (rfvita, 18 November 2026): layers of the engine (last without a cap, k, pitch 0 for a zero natural), wind through the wake of each car, friction reset at each pass and at each placement, horn and traction control of type 0 outside the monitor, gear shifts tied to the car heard, starter of the AI armed when a driver handed to the AI gets into the car (`phys_ai_starter_arm`, countdown in `ai_driveline`). Not ported: the brake held by the AI during its start (+0x293C, **M**: the car stays still without torque anyway); redoing the lost graphics device (rfpc, Vulkan).

## 18. The Escape menu in the car: the session and the sounds (23 November 2026, copy `p2_crew`) [H]

- **Opening** (`sub_4BD440`, its state 0 → 1, `sub_4BBF70` makes the menu): outside multiplayer, the session's pause flag is kept (`byte_AB8AC4` = `byte_9C8154`); a session not paused is paused (`sub_4634E0(1)`) and **all the sound is paused**: `sub_54A5E0`, the sound system's method +20 (`sub_548890`): each handle of the reservoir (its method +12) and each stream of the list (its method +16, `AIL_pause_stream`) paused where it is.
- **Closing** (state 1, the choice read by `sub_4BB8D0`: 0 Exit To Monitor, 2 Restart Race, 3 Instant Replay, 4 Cancel): when the session is paused, the menu paused it (`byte_AB8AC4` zero) and the choice is not Instant Replay, the pause is lifted (`sub_4634E0(0)`, which also removes "PAUSED"). Then: **Cancel** → when the session is no longer paused, all the sound resumes where it was (`sub_54A600`, method +24, `sub_548900`); **any other choice** → all the sound is stopped (`sub_54A620`, method +16, `sub_548820`, as at the return to the monitor, §16): what the cars still ask sounds again from the start.
- **Instant Replay** chosen there: the session stays paused; at the replay's end `sub_44ACA0` puts the pause flag back as it was when the replay began and pauses the sound (a paused session) or resumes it.
- The window losing the focus (`sub_4664B0`, message 6) follows the same rule: the session and the sound paused, resumed when the focus comes back if that pause was its own.
- Port (23 November 2026, `race.c` `race_exit_request`, `exit_menu_close`, `rp_instant_end`): at the opening the session paused and the vehicle's, the ambience's and the voices' sounds paused (`sound_pause_car`); Cancel resumes them, the other choices stop them (`sound_stop_all`). Before: the port ran no step of the session while the menu was open, but neither set its pause nor touched the sound: the engine and the loops stayed frozen and heard. Test (PC, a window, `race drive log track=Brianza_JR rfm=SRGrandPrix05.rfm veh=ble_01.veh opponents=9 nopad cmd=Toggle_AI_Control@3 escmenu=20,4,0 soundrec=40`, the menu open 4 s then Cancel; the recording's RMS level per half second): before 6,789 to 7,588 during the menu; after 0, then 6,960 to 8,814 from the closing on.

## 19. A car's sounds from its upgrades, default.sfx's folder, an empty value (30 November 2026, copy `p2_carsound`) [H unless marked]

The user's report: a car sound not found or not played on some cars, the Shift Street 180SX (`Shift_Street\SP Mod\Nissan 180SX 91`) the first, in its series and in "All Tracks and Vehicles". Its `.sfx` leaves its engine layers and its starting sound empty (`VS_INSIDE_COAST_ENGINE_1=` ...); its engines (one set per engine level: SR20, VQ37, 2JZ, RB26...), their rpm tables and its horns are in its upgrade file, as `SFX=` lines of the levels of its types `Engine` and `Horns`.

### 19.1 What an upgrade level carries (`sub_586E20`, the reader of the upgrade file)

- Every line goes through the game's line normaliser (`sub_60AE60`): its leading blanks off; outside quotes, the line's end characters dropped, a `//` ends it, a blank between parentheses is dropped and every other character is upper-cased; its trailing blanks off. It answers 1 for an empty line, 2 for a line ending with `}`, 3 for a comment alone; the reader looks only at the others. Braces are not counted.
- `UpgradeType=` names the type (found again by its name, case ignored, or added at the end of the list). `UpgradeClass=` names a class: the lines after it, up to an empty one or one ending with `}`, are its own (`MaxScoreForClass`, `AILIST` and its `Type=level` lines). `DisplayClassOverride`, `BaseVehiclePrice`, `UnlockExperience`.
- In a type: `UpgradeLevel=` (the level found again by its name, or added with the number after the largest), `Instance=`, `Incremental`, `ResaleValue`.
- In a level: every line after an `UpgradeLevel` line belongs to that level until the next `UpgradeLevel` line, braces or not, even past the next `UpgradeType` line. `Picture`, `Description`, `MinimumClass`, `Price`, `ClassScore`, `IconLevel`; then four lists, each line kept as the normaliser left it, without its prefix, in the order of the file:
  - `GEN=<TOKEN>=value` (the level's list at +0x2C): a token of the GEN and its value (the race model's GEN, `sub_58C300`);
  - `SFX=` (+0x40): the sounds, below; an `SFX=` line with nothing after it is kept as an empty line;
  - `HDV=` (+0x54): the physics (`spec_physique_inventaire` §3.3);
  - `CPIT=` (+0x68, compared on its five characters): the cockpit info.
  Any other line of a level is ignored. The prefixes are compared after the upper-casing: `sfx=` or an indented `SFX=` is one.

### 19.2 How a vehicle's sounds are read (`sub_5B2460`, called by `sub_5B2890` at each vehicle's load for a session)

**Observed in the real game** (30 November 2026, the maintainer, rFactor 1.255 started directly in the Shift Street series): the Honda Civic IV 1991 (`Shift_Street\C4G\Stock`, its `C4G.sfx` naming the wall hits 1 and 2 only, levels 3 to 5 being default.sfx's `default\crash.wav` in `GameData\Vehicles`) plays its own light hits and no crash on a hard hit into a wall: the series' `VehiclesDir` has no default.sfx, as read.

1. **default.sfx**: `<VehiclesDir>default.sfx` (`sprintf("%s%s")` of the configuration's `VehiclesDir`, the string at +0x80 of the configuration object `dword_AAD678`, which the rFm's `ConfigOverrides` or `Config.ini` give; the same that bounds the search of a VEH's files, `sub_476440`), read by the sounds' reader `sub_5B0380` into two global tables of 61 entries (inside, outside: a name and a gain each). The reading is tried at each vehicle's load **until one succeeds** (`byte_B216D0`, set when `sub_5B0380` returns 0, its only writer; it is never cleared): then the tables stay for the rest of the run, whatever series follows. A series whose `VehiclesDir` holds no `default.sfx` has none, unless one was read earlier in the run. Installed: `GameData\Vehicles\default.sfx` (the game's, under `Config.ini`'s `VehiclesDir`) and 19 others in mods' folders (`F1_2000_RVR`, `F1_2000_RVR\2000`, `PaceCar\Panoz_PC`, `Shift_Street\2CV_VEHICLES`...), of which only `F1_2000_RVR`'s is a series' `VehiclesDir`: `Shift_Street` (`VehiclesDir=GameData\Vehicles\Shift_Street\`) and `RALLYWORLD4` (`GAMEDATA\VEHICLES\RALLYWORLD4.0\`) have none.
2. The two tables are copied for the vehicle (names and gains; an entry starts with the gain 1 and no name, `sub_484960`).
3. The vehicle's entry in the list of vehicles, found by its VEH's name (+0x5D10, `sub_476420`), gives its `.sfx` (the VEH's `Sounds`, found when the list is read: from the VEH's folder up to `VehiclesDir`, `.SFX` added to a name without a dot, `sub_476440`, `spec_shared` §1) and its upgrade file's object (+0x58). `sub_586000` writes a file in memory: the `.sfx` line by line (no `.sfx`: nothing; the lines below are still written), then, for each `UpgradeType` of the upgrade file in its order, when the vehicle's level of that type exists, a line end and the level's `SFX=` lines, each followed by a line end. The level: the vehicle's list at +0x5F30 (`sub_585790`: a type the list does not name is level 0; `sub_4CCF20`: a level past the type's last is none). `sub_5B0380` reads that file over the vehicle's tables, then the file is deleted (`sub_60A6F0`).
4. The reader takes the lines in order, normalised as above (`VS_outSIDE_` is `VS_OUTSIDE_`): each key sets its value, so **a later line wins**: an upgrade's `SFX=VS_INSIDE_COAST_ENGINE_1=...` replaces the `.sfx`'s name of that sound, an upgrade's `SFX=EngRPMPowerInside=(4, ...)` sets layer 4's table, an upgrade's `EngineRange` the distance group; between two types that give the same key, the type later in the upgrade file wins.
5. **A sample's value** (`sub_5AF040`): `sscanf("%f, %s")` (a gain, a comma right after it, a name) sets the gain and the name; else `sscanf("%s")` sets the name alone and **the gain stays as it was**; the name stops at its first blank. A value with no word (`VS_INSIDE_COAST_ENGINE_1=`, or a comment alone) matches neither: **the entry keeps what it had**, default.sfx's name or a line's read before. An empty value never empties a sound.
6. The slots (`sub_5AF900`) are made for each entry with a name, and the layers of the engine counted from the first (`sub_5AF2C0`, §4.2).
7. The sound object receives `VehicleSound` (the configuration's +0x18, `dword_AAD690`; its method +68) for the search of the samples (`sub_548C70`): the name with `.wav` added when it has none, opened from the game's folder, then from each folder of that list. A sample that cannot be opened is a slot without a sound; nothing replaces it (no fallback file, §1).

### 19.3 Which levels, when

- **The same list as the HDV's, the GEN's tokens and the cockpit's** (+0x5F30, `sub_47FD30`, `spec_physique_inventaire` §3.3): the vehicle's own list (the player's installed levels, the career's), an AI car's `AIUpgradeClass` (its class's `AILIST`; a type it does not name is level 0), then the track's `VehicleConfig*.ini` entry of the vehicle, else its `TrackConfig*.ini` entry (a class replaces the list, a `Type=level` list sets the types it names).
- **Replays and multiplayer** (M, the callers not followed): a vehicle's list can be set from its 8-byte upgrade code (`sub_480A90` → `sub_5866F0`, then the track's configuration); the code is the one a replay records for each vehicle (`spec_replay`), packed by `sub_585CE0`: for each type in the file's order, its level in as many bits as its levels need (`sub_585640`).
- One more path (M): `sub_480B90` (a vehicle's load for a session) loads it with `sub_47FB20` → `sub_5B2890(1)` instead of `sub_47FF90` → `sub_5B2890(0)` in multiplayer under conditions not followed (`sub_521C90`, the vehicle's +24390); `sub_5B2460(1)` then reads the sounds of the vehicle `off_734768` points to (its VEH's name and its list) when its field +0x1FB4 is not −1.
- **The showroom and the menus** load no vehicle sound: `sub_5B2890` is called only from that session's load.

### 19.4 "All Tracks and Vehicles"

`ANY_DEV_ONLY.rfm` ("All Tracks and Vehicles", `Vehicle Filter = *`) overrides no folder: `VehiclesDir`, `SoundDir` and `VehicleSound` are `Config.ini`'s (`GAMEDATA\VEHICLES\`, `GAMEDATA\SOUNDS\`). A car's `.sfx` is found from its VEH's folder up to `VehiclesDir` (its own folder's file: the same as in its series, whose `VehiclesDir` is below), its upgrade file and its levels are the same, its samples are searched from the same folders (`Shift_Street.rfm` overrides no sound folder either): **a car sounds the same in both**, but for default.sfx (step 1): "All Tracks and Vehicles" reads `GameData\Vehicles\default.sfx`; `Shift_Street` none, until a series whose `VehiclesDir` has one was opened in the run. The difference reaches only the sounds a car's `.sfx` and lines do not name (with an empty value or no line at all).

### 19.5 State of the port (30 November 2026)

Ported (`upfile.c` `upfile_load`, the upgrade file's one reading since 30 November 2026, then `physics.c`
`veh_up_levels`, `phys_sfx_text`; `sound.c` `bank_read`, `dflt_read`, `bank_get`; `sndfmt.c` `set_sample`): §19.1 (the
upgrade file read as the game reads it, no brace counted: its types, its levels, its classes and their `AILIST`, each
level's `SFX=`, `HDV=`, `CPIT=` and `GEN=` lines as the normaliser leaves them; the physics, the cockpit info, the race
models' GEN tokens and the menus read the same object since that day, `spec_physique_inventaire` §3.3), §19.2 (the file
the game reads: the `.sfx` then the levels' `SFX=` lines in the types' order; `<VehiclesDir>default.sfx`, tried until
one is read, then kept for the run; an empty value keeps the sound; a value without a gain keeps the gain; the gain 1 at
the start), §19.3 for the player's car (its installed levels), the AI cars (their `AIUpgradeClass`) and a replay's
vehicles (the levels of the upgrade code their entry records, `spec_physique_inventaire` §3.5), then the track's
configuration; a bank per `.sfx` and lines.

Until 30 November 2026 the physics and the cockpit read the upgrade file with the port's own reading, which counted the
braces (an `UpgradeType` line read only at depth 0, an `UpgradeLevel` line at depth 1): in the installation, 1,078 of
the 1,530 upgrade files have a type it skipped (a brace too many before it), 4,180 of 6,589 types, holding 89,653 `HDV=`
lines (913 of Shift_Street's 1,216 files, 153 of RallyWorld's 260, 9 of F1_2000_RVR's 12, the stock Rayzor's 3).

Not ported:
- The network's upgrade codes, the multiplayer path of §19.3 (the port has no multiplayer; what the game sends:
  `spec_physique_inventaire` §3.6).
- default.sfx's other settings written into the first vehicle's object alone (§12: every bank takes them).
