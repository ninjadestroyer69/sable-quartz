# Clean-room specification — Special effects: backfires, tyre marks, smoke, dust, sparks, wall marks, rubber (rFactor 1.255)

Survey of 13–14 November 2026 on the copy `p1_susp\rf.i64` (database closed without saving after each visit) and on the player's files, read only. Everything below is written in my own words; the `sub_XXXXXX`, addresses and offsets are **landmarks**. Certainty: **H** high (read in the code and cross-checked), **M** medium (read, part of the path not followed), **B** low (deduced).

Neighbouring notes, to read with this one: `spec_circuits.md` §3 (TDF, `Reaction=`), `spec_meteo.md` §4 (drops, sprays, wet band), `spec_modeles_voiture.md` §3.4–3.8 (instance `BACKFIRE`), `spec_annexes_physique.md` §2 (engine life, P₁ to P₃), `spec_perf.md` §3.7 (`Special FX`), `spec_collisions_joueur.md` §11 and `spec_contact.md` §10 (sparks, wall marks), `spec_replay.md` §3.4 (events), `spec_shaders.md` §6 (buckets, depth bias).

Notations: u = uniform draw over [0; 1]; ν = uniform draw over [−1; 1]; n = roughly normal draw N(0; 1) (§2.6). "Step of 40 Hz" = the pass of the cars made one physics step out of nine (`spec_perf.md` §2.3).

---

## 0. The essentials

1. **A single system** (`SpecialFX`, global object `unk_AAE248`) carries all the effects. Each `Reaction=` line of the TDF becomes a **reaction**: a type, a texture, parameters, and a **circular pool** of `Max` × F quads, F being the factor of the option `Special FX` (0; 0.216; 0.36; 0.6; 1). The oldest place is reused when the pool is full. Rubber, wet band and wall marks do not take the factor.
2. **Who emits**: at each step of 40 Hz, each car on track computes per wheel two intensities drawn from the tyre's **grip share g** (σ = 1 − √g): A = clamp[0; 1]((σ − 0.6)/0.3) (tyre smoke, hard marks) and B = clamp[0; 1](2(σ − 0.4)) (dirt, soft marks), plus the wheel's speed (dust) and the wetness W (spray, wet marks). The engine has three intensities: **P₁ = white smoke, P₂ = black smoke, P₃ = flames**.
3. **Smoke** (dust, dirt, tyre smoke, white smoke, black smoke, flames): one quad per particle, put on the ground, which grows by `Growth` metres per second, with an alpha envelope attack / sustain / decay read at the time g·age (g drawn from a table of 32 values). The emission is spaced in time **or** in distance depending on `Special FX` (0.05 s / 0.8 m at level 4). On the wet, tyre smoke and dust are cut (not the dirt).
4. **Tyre marks**: segments laid **at each frame**, wheel by wheel, as soon as the wheel has moved forward more than 0.1 m. Width = 0.735 × the width of the tyre's mesh. Alpha of each end = 254·A (`skid`), 254·B (`softskid`), 63.5·W (`wetskid`). The hard and soft marks **never fade**: only the circular pool replaces them. The wet marks fade in `Duration`. They are laid `Overlay Height` (0.04 m) above the ground, with a depth bias `Overlay Z Bias`.
5. **Backfire**: an **event** posted by the physics during a **downshift** with **brake > 0**, fuel in the tank and revs above half the limiter, at most **once every 2.5 s** per car. It animates the model's `BACKFIRE` instance (pictures `<base>NN` of its texture, at `Backfire Anim Speed` pictures per second for 32/`Backfire Anim Speed` s) and plays one of the three sounds `VS_BACKFIRE_1…3` at random. At rest, the instance is **drawn with picture 0** (empty in the installed files): the game does not remove it.
6. **Sparks**: requests of 15 sparks (scraping of the floor) or 8 (contact of a feeler with a wall or a car), multiplied by F; they fall under gravity and bounce on the ground (×0.5). **Wall marks**: a quad of `Scale` (3.25 × 1.10 m at Brianza) stuck to the wall, posted by event.
7. **Rubber** (`groove`): a static band along the dry line, one quad per waypoint, alpha per waypoint = `wp_galpha` of the AIW. Created at loading **only if the option `Groove` is 1** (the wet band too).
8. **Replay**: backfires, wall marks and hits are **recorded events**; smoke, marks and sparks are **recomputed** in playback from a compact state of the intensities (3 bits per wheel, etc.).
9. **Port**: the effects are ported (`vfx.c`, `particles.c`; manual "Special effects: backfires, skid marks, smoke, dust, sparks, wall marks, rubber", 14 November 2026). Corrected on 22 November 2026: this said "none of this exists apart from the rain, sprays and wet band; `BACKFIRE` is hidden", the port before that work. The plan and the costs are in §19.

---

## 1. Landmarks and rate

| Moment | Landmark | What is done | § |
|---|---|---|---|
| Loading of the track | `sub_49EEB0` (`SpecialFX::Init`) | reading of the TDF; shared reactions; three passes creating the pools (`sub_49C5E0`); global reactions; rubber (`sub_41FBB0`) | 2, 11 |
| Loading of a car | `sub_590CB0` | instance `BACKFIRE` (graphics +0xAE8); half-width of the marks per wheel (0.3675 × width of the tyre) | 7, 8.2 |
| Repair of a car | `sub_590210` | backfire off, duration 32/`Backfire Anim Speed`; spark requests emptied | 7 |
| **Step of 40 Hz** (`sub_4625A0`, one step of 1/360 s out of nine) | `sub_5A7BD0` then `sub_59B9E0` for each car | contacts: sounds, sparks, wall marks (event); intensities per wheel and of the engine, emission of the smoke, dust, dirt, spray, sparks | 3, 4, 6, 9, 10 |
| Each physics step of the player | `sub_577170` (gearbox, engine) | the player's backfire (event) | 7.1 |
| Gear shift of an AI | `sub_5952D0` | the AI's backfire (event) | 7.1 |
| **Each frame** (`sub_463F90`) | `sub_4420A0` → `sub_59F260` per car | tyre marks (ground under each wheel); rolling and skid sounds of the remote cars and of the replay | 8 |
| Each frame | `sub_492E30` → `sub_491C60` | events: backfire (class 1, subtype 0), hits (7), wall marks (9) | 7, 9 |
| Each frame | `sub_49FC90` | drops; update of all the reactions (`sub_49EE40`) | 5, 10 |
| Each frame (view of the vehicle) | `sub_58D890` | current picture of `BACKFIRE` | 7.2 |
| Each frame (sounds of the vehicle) | `sub_480F30` → `sub_59CD80` | sound `VS_ON_FIRE` at the volume of the flames | 6.4 |
| Drawing | rendering of the scene | particle systems in the bucket of the transparent objects, in the order of creation | 2.4 |

**Correction of the rate**: `sub_59B9E0` is **not** called at each frame (as `spec_meteo.md` §1 and §0 point 5 say) but in the 40 Hz pass of the catch-up (§18). The emitters know it: each call covers the 25 ms elapsed in **4 sub-steps** of 6.25 ms (§4.1). A car emits nothing if it is not on track (vehicle flag +0x5F08, set when it is put on track, `sub_47FB90`). **H**

---

## 2. The common system

### 2.1 Reactions (`sub_49BD00`, defaults `sub_4982F0` and `sub_49B110`)

Completes `spec_circuits.md` §3.6, which gives the names and the list of the keys.

| Field | Key | Default | Remark |
|---|---|---|---|
| type | `Reaction=` | — | 0 `dust` … 15 `wallskid`. Unknown name: message "Unrecognized reaction", the type is not set **M** |
| F | — | set at creation | factor `Special FX` (§14) |
| `Scale` x, y, z | `Scale` | 1; 1; 1 | starting size (m) |
| `Growth` x, y, z | `Growth` | 0 | growth in **metres per second** (§5.2) |
| `GrowthVel` | `GrowthVel` | 0 | sprays only |
| `Duration` | `Duration` | 10 s | replaced by A + S + D if `ASDEnvelope` is given |
| A, S, D | `ASDEnvelope` | 3; 3; 3 | attack, sustain, decay (s); × 0.3 for the sprays if the display has fewer than 24 bits |
| `Distrib` | `Distrib` | 0; 1 | two values clamped to [0; 1] (§2.2) |
| `Power` | `Power` | 0.25 | sprays |
| `RampSpeed` | `RampSpeed` | 16 | ≥ 1; sprays |
| `OffsetVel` | `OffsetVel` | 0 | sprays |
| `Max` | `Max` | 0 | a number, or `NumWaypoints` = number of waypoints of the AIW (Brianza_JR: 622) |
| texture | `Tex` | — | `.BMP` added without an extension; also `Mat`, `GMT` (`.GMT` added), `EMap` |
| shading | `Shader` | **`AlphaChannel` alone** | `NoShade` 4, `FlatShade` 8, `GouraudShade` 0x10, `AlphaChannel` 0x20, `Specular` 0x40, `EnvirMap` 0x80, `GlobalShadow` 0x4000 |
| pixel | `Pixel` | none | `NoReduceDetail` 1 (texture exempted from the detail reduction), `ChromaKey` 0x80 |
| colour | `Color` | 0x80FFFFFF | used only for the model quad: each particle receives its own colour (§5, §8) **M** |
| shape | `Particle` | **`Plane`+`Stamps`+`SingleSided`** | `Plane` 1, `Box` 2, `Cross` 4, `GMTFile` 8, `Stamps` 0x10, `Billboards` 0x20, `Deformable` 0x200, `SingleSided` 0x800 |
| blending | `SrcBlend`, `DestBlend` | not set | all the installed files give `SrcAlpha` / `InvSrcAlpha` |

- The header comment of the TDF announces other defaults (`Shader=AlphaChannel+GouraudShade+GlobalShadow`, `DestBlend=InvSrcColor SrcBlend=One`): **the code sets only `AlphaChannel`**. No consequence on the installed content, which writes its keys. **H**
- Keys of the mods **without a reader in 1.255** (ignored): `TopSpeed` on a `Reaction=` line (it is a key of the **block**, `spec_circuits.md` §3.2, used for the dust), `DistBetweenParticles`, `ASDDEnvelope` (a typo of RallyWorld: the envelope stays 3; 3; 3 and `Duration` 10 s), `BackfireAmount` and `SplutterAmount` of the RallyWorld `.sfx`, `Vehicle Sparks` (cited by the comment of the TDF). **H**
- `shard`/`shards` (7 TDF of RallyWorld): unknown reaction. **M** on what is left of it.
- **Sharing**: two lines whose values read are all equal make only one reaction (`sub_49AE90`), even between `[FEEDBACK]` and `[LOOSE]`. Brianza_JR: the 9 identical `tiresmoke` lines make **one** pool of 1,024, the 9 `skid` **one** of 2,500. **H**

### 2.2 Pool and places (`sub_49C5E0`, `sub_498060`, `sub_498350`)

- At creation: `Max` ← round(`Max` × F) (§14), except rubber, wet band and wall marks (§2.3). `Max` = 0: no pool, and the emission does nothing.
- Each place is prepared once, with its own draws:
  - duration d = (1 + 0.2ν)·`Duration`; A′ = (1 + 0.2ν)·A, S′ = (1 + 0.2ν)·S, D′ = (1 + 0.2ν)·D, each ν drawn separately;
  - if u < `Distrib`[0]: d, S′ and D′ (not A′) are multiplied by `Distrib`[1];
  - envelope stored: end of attack A′, end of sustain A′ + S′, end A′ + S′ + D′, inverses 1/A′ and 1/D′ (0 if zero);
  - base alpha 214 + 40ν (drops); **growth factor** k_g = 1 + 0.2ν; a unit axis at random; a subtype among 16.
- **Taking a place**: the index advances 1 by 1 and goes back to 0 at the end of the pool; a place still alive is simply taken back (the oldest). A place taken joins the list of the living ones. **H**
- Removal of a place when the current time leaves [birth; death[ (§5); in replay playback, a mark more recent than the playback time is removed (going back). **H**

### 2.3 Order of creation, bucket, bias

- `SpecialFX::Init` creates the pools in **three passes** (`sub_49EEB0`); this order is that of the list of the systems, hence of the drawing (§2.4):
  1. marks `skid`, `softskid`, `wetskid` (with F); `groove`, `wetgroove`, `wallskid` (**without** F);
  2. `flames`, `particle`, `spark`, `rain` (with F);
  3. the rest: `dust`, `dirt`, `whitesmoke`, `tiresmoke`, `blacksmoke`, `spray` (with F). **H**
- **Global reactions** (the **last** of each type in the list, from any block; there is only one per type in the installed files): `spark` (+0x1C of the object), `rain` (+0x20), `whitesmoke` (+0x24), `blacksmoke` (+0x28), `flames` (+0x2C), `wallskid` (+0x30). The others belong to the material blocks. **H**
- The six types of ground marks (7, 8, 9, 10, 11, 15) receive the **depth bias** `Overlay Z Bias` (0 to 15; 0 = no bias) (`sub_5EB7F0`). **H**
- Particle engine (`sub_5EC0F0`): shape `Plane` only; quad of 4 vertices; 12 indices (two faces) without `SingleSided`, 6 with it. Program `L0NOLIGHTING` if `NoShade`, otherwise `L0NONDIRECTIONALT0` (non-directional lighting). A blended system (`AlphaChannel`) goes into **bucket 5** (transparent objects, `spec_shaders.md` §6.4), otherwise into bucket 3. **H** on the creation, **M** on the exact lighting of the second program.
- `Deformable`: each particle has its own four vertices (marks, drops, sparks, rubber). Without it (`Stamps`, smoke): the model quad is placed at the particle's position and scale (x, y, z). The orientation of a `Stamps` quad (facing the camera) was not followed to the drawing. **B**

### 2.4 Drawing

- The systems are in a list, in the order of creation (§2.3); all the blended systems go into bucket 5, after the opaque objects. **No sorting by distance** of the particles or of the systems was found (`spec_shaders.md` §6.4 says the same for the transparent objects). **M**
- No limit distance was found: neither at the emission (every car on track emits), nor at the update. The drawing of a system was not followed to a visibility test. **B**
- Mirror: the mirror's view receives the "particles" flag according to `Rearview Particles` (`sub_437F90` → `sub_5CC3C0`, `spec_perf.md` §1.7). Whether this flag also covers the ground marks (tyre marks, rubber) is not checked; they are the same systems. **M**
- `BACKFIRE` is not a particle: it is a mesh of the car, drawn like the others (LOD of the GEN, mirror at LOD × 0.5).

### 2.5 Textures

- Resolved through the track's file window (SCN: `COMMONMAPS.MAS` for all the installed tracks). The `[LOOSE]` can add up to three `SearchPath` and three `MASFile`, opened during the creation of the pools then closed again (`sub_49EEB0`). **No installed TDF has any** (Rallyworld included). **H**
- Files of `commonmaps.mas` (all in 32-bit TGA):

| File | Size | Role (installed TDF) |
|---|---|---|
| `SPARK.TGA` | 64 × 32 | sparks |
| `SMOKEWHITE.TGA` | 128 × 128 | tyre smoke, white smoke |
| `SMOKEBLACK.TGA` | 128 × 128 | black smoke |
| `FIRE.TGA` | 128 × 128 | flames |
| `DUSTROAD.TGA`, `DUSTBROWN.TGA` | 128 × 128 | dust |
| `SKIDHARD.TGA`, `SKIDBROWN.TGA`, `SKIDGREEN.TGA`, `SKIDWET.TGA` | 32 × 32 | hard, soft, wet marks |
| `SKIDWALL.TGA` | 128 × 64 | wall marks |
| `RACEGROOVE.TGA` | 256 × 128 | rubber |
| `WETLINE.TGA`, `RAINSPRAY.TGA`, `RAINDROP.TGA` | 128², 128², 128 × 32 | wet band, sprays, drops (`spec_meteo.md`) |
| `SMOKEWHITELOW.TGA`, `SMOKEMARBLES.TGA`, `GRAVELBROWN.TGA` (128²), `GRASSPART.TGA` (64²) | | not cited by the installed TDF |

### 2.6 Randomness (`sub_5BD200`, `sub_5BD340`)

- Two tables of 256 floats drawn at start-up (seed = clock): **u** = rand/32,767 (uniform over [0; 1], `flt_B23C54`) and **ν** = 2·rand/32,767 − 1 (**uniform** over [−1; 1], `flt_B24054`). A single common byte counter (`dword_B23C50`) advances at each reading of either. **H**
- **n** ("normal") = (number of bits at 1 in a 32-bit draw − 16 + ν/2) × 0.35355. It is not the ν of the effects. **H**
- **Table of the time factors g** (`flt_6A78E0`, 32 values, walked by a byte counter of each emitter and each type, modulo 32): 0.6; 6.1; 5.0; 6.1; 3.9; 6.1; 5.0; 6.1; 2.8; 6.1; 5.0; 6.1; 3.9; 6.1; 5.0; 6.1; 1.7; 6.1; 5.0; 6.1; 3.9; 6.1; 5.0; 6.1; 2.8; 6.1; 5.0; 6.1; 3.9; 6.1; 5.0; 6.1. Mean of 1/g: **0.2568**. **H**
- **Table of the flames** (`flt_6A7960`, 4 values, counter modulo 4): 1.7; 2.8; 1.7; 3.9. **H**

---

## 3. Intensities: what each car produces

Each car has an **effects state** (in the vehicle's graphics object): four wheel blocks, a "centre" block (spray), an "engine" block and 29 spark requests. The wheel and centre blocks carry intensities per type of reaction (tyre smoke, dust, dirt, spray) and two mark intensities (A and B), plus W.

### 3.1 Player (`sub_577A50`, from the full physics, at the step of 40 Hz)

For each wheel i (wheel block of `spec_pneu_joueur.md`):
- **In contact** if Fmax > 0 (wheel+0x154). Otherwise A = B = 0, dust and W at 0.
- **σ = 1 − √g**, g = grip share of the tyre (wheel+0x15C, ≈ 1 when it holds, decreases when it slides).
- **A = clamp[0; 1]((σ − 0.6)/0.3)**: zero as long as g ≥ 0.16, full from g ≤ 0.01. Used for the **tyre smoke** and the **hard marks**.
- **B = clamp[0; 1](2·(σ − 0.4))**: zero as long as g ≥ 0.36, full from g ≤ 0.01. Used for the **dirt** and the **soft marks**. An integer ⌊16·B⌋ is also stored (reader not found, §17).
- **Dust**: |v_wheel| − 2 (m/s), speed of the wheel body.
- **W** = wetness seen by the wheel (wheel+0x2E0).
- **If W > 0**: A, tyre smoke and dust **forced to 0**. B (dirt, soft marks) stays. **H**
- Spray: 0 for the wheels (never any spray at the wheel).
- Then emission (§4) if the wheel has a ground triangle with a TDF block (wheel+0x2D4).

Engine (engine block):
- Starting intensities = P₁, P₂, P₃ (car +0x29F4, +0x29FC, +0x2A04, `spec_annexes_physique.md` §2.5).
- **Load** λ = clamp[0; 1](γ·ω_e/ω_lim) (effective throttle, revs, setting of the limiter).
- A **negative** intensity (partial failure: P = 0.4·n − 0.1 can be negative) becomes **|P|·λ**; a positive intensity stays constant.
- **Overheating**: if the oil temperature (car +0x295C) exceeds the warning light's threshold H₀ + 3·H₁ (+0x29EC, `spec_annexes_physique.md` §2.10), the white smoke is at least min(0.3; 0.05·(T_oil − threshold))·u + 0.2·λ (u drawn at each step of 40 Hz). **H** on the rule, **M** on the identity of +0x295C (a temperature that cools towards the air in `sub_572E80`).
- All zero and no overheating: nothing is emitted.
- Point of emission: **the midpoint of the two rear wheel centres**, in the body frame, frozen at the static placement (`sub_578840`). **H**

Sparks of the floor (player): for each of the **12 body feelers** in contact (penetration < 0) with a triangle whose block has `Sparks`, if the speed of the contact point (v + ω × r) exceeds **5 m/s**, a request: 15 sparks, spread 10, speed ½·v_point + (0; 3; 0) (`sub_595160`, place = number of the feeler). **H**

Disc glow (same function, for the record): per wheel, clamp[0; 1]((T_disc − T₀)·k), wheel parameters; it is the alpha of the material `DISCGLOW`. **M**

### 3.2 AI (`sub_59B9E0`, case 1)

- Same σ, A, B from the g and the contact of the AI's wheel model; dust = |v_wheel| − 2; W = wetness of the car (side table, `spec_meteo.md` §4.3) for a wheel in contact; same cuts on the wet. The mark integer is 20. **H**
- **Contact of an AI wheel** (read on the copy `p2_skid`, 21 November 2026): the pass reads two fields of each AI wheel block (wheel 0 at vehicle +10640 and +10644, stride 488), the AI tyre's Fmax and g (`sub_592B30` writes them). A wheel with g ≥ 0.36 or Fmax ≤ 0 gets A = B = 0; dust and W only when Fmax > 0. The AI tyre, when the wheel's load is ≤ 0 (a wheel in the air, or a negative load: `spec_ia_pneus.md` §3.5), sets its sliding speed, Fmax, g, u and its forces to 0 before anything else: **a wheel unloaded at the last pass emits nothing and lays no mark**, whatever it held at the pass before. The same Fmax is read by the upshift's room (`sub_597890`) and the AI's brake estimate (`sub_593DA0`). **H**
- Engine (`sub_594E20`): intensity i = P_i of the AI (vehicle +0x3814…), except the sentinel value **−789** set by the AI's partial failure (`sub_59E800`, `spec_annexes_physique.md` §2.12): it is then **½·γ·(ω/ω_max)³** (the AI's throttle, the AI's revs over its maximum revs). At the outright failure, the sentinel is converted into fixed intensities as for the player. No overheating for the AI. **H**
- Point of emission of the engine: a point of the car (vehicle +0x3820), probably the same middle of the rear axle. **M**
- Sparks of the floor: simplified model (`sub_597FB0`): if the height of an axle goes below −3.3 mm, the speed exceeds 5 m/s and a wheel of this axle touches a `Sparks` block, a request of 15 / 10 at ½·v + (0; 3; 0), place 0 or 1 (front) or 2 or 3 (rear) at random. **H**

### 3.3 Remote cars and replay (`sub_59B9E0`, cases 2 and 3): the compact state

The intensities arrive quantised (sixteen bytes of the vehicle):
- per wheel, one byte: bits 3–5 → A = value/7 (tyre smoke and hard marks); bits 0–2 → B = value/7 (dirt and soft marks); bits 6–7 → the mark integer (0, 8, 16, 24);
- engine: white smoke on 2 bits (/3), black smoke and flames on 3 bits each (/7);
- disc glow: 4 bits per wheel (/15);
- sparks: a mask of 29 bits (25 body points, then the 4 wheels), a number and a spread on 4 bits each.

Dust: |v_wheel| − 2 if the wheel touches; W of the car; same cuts. The effects are **emitted locally** from this state. **H** on the decoding, **M** on the exact path by which the state enters the replay (events of class 1, subtype 2, or sample).

### 3.4 Centre of the car: spray

If W > 0 and a wheel touches: centre block at 0 except the spray = W; surface under the centre (sphere of 1.2 m); emission with the block's `spray` reaction (§4, `spec_meteo.md` §4.3). **One per car and per step of 40 Hz**, at the last of the four sub-steps. **H**

---

## 4. Emission of the wheel particles (`sub_49DB30`)

### 4.1 Sub-steps

At each call (step of 40 Hz), for k = 0, 1, 2, 3: time t_k = t + (k − 3)·0.00625 s and position p_k = p + v·(k − 3)·0.00625 (p, v: point and speed of the wheel). For each reaction of the TDF block under the wheel:

| Type | Intensity | Condition | Spacing ("emit if…") |
|---|---|---|---|
| `dust` 0 | min(1; (|v_wheel| − 2)/`TopSpeed` of the block) | |v_wheel| > 2 m/s | Δt > 3·T_min **or** Δd > 3·D_min |
| `dirt` 1 | B | B ≠ 0 | Δt > T_min **or** Δd > D_min |
| `tiresmoke` 3 | A | A ≠ 0 | Δt > T_min **or** Δd > D_min |
| `spray` 6 | W | W ≠ 0, k = 3 only | one per call |

- Δt and Δd (horizontal distance x, z) are counted from the last emission **of this type on this wheel**. T_min and D_min depend on `Special FX` (§14: 0.05 s and 0.8 m at level 4). **H**
- `TopSpeed`: key of the block, default 104 m/s (`spec_circuits.md` §3.2): the dust is densest at this speed.
- The other types (`whitesmoke`, `blacksmoke`, `flames` of a block; marks) are not emitted here. **H**

### 4.2 A wheel particle (`sub_4986A0`, "wheel" mode)

- Birth t_k; factor g of the table (§2.6), counter of the type and of the wheel; **death = birth + (A′ + S′ + D′)/g**.
- Start: p_k + (0.25ν; 0; 0.25ν), put on the ground (probe of radius 0.25 m; without ground: 0.25 m lower): **centre at ground + ½·`Scale`.y**.
- Speed: 0.1 × the wheel's speed in x and z; in y, **½·k_g·`Growth`.y** (the bottom of the puff stays on the ground while it grows).
- Starting alpha α₀ = (190 + 64u) × intensity.
- White colour, alpha set at each frame (§5).
- Flow around the cars: see §13 (off by default).

---

## 5. Evolution of the smoke (`sub_49D060`, types 0 to 5, at each frame)

For each living particle, at the age a = t − birth:
- **position** = start + speed × a;
- **size** (x, y, z) = `Scale` + `Growth` × (a·k_g): the growth is in **metres per second**, unrelated to the lifetime;
- **alpha** = α₀ × envelope at the time τ = g·a: linear rise τ/A′ up to A′, full up to A′ + S′, then 1 − (τ − A′ − S′)/D′; rounded, white colour;
- removed when a leaves [0; (A′ + S′ + D′)/g[.

There is no gravity, no friction and no rotation of the smoke. **H**

**Installed values** (all the base TDF, identical):

| Reaction | Texture | `Max` | `Scale` | `Growth` (m/s) | A; S; D (s) | Mean life (1.464 × (A+S+D)/5.7) |
|---|---|---|---|---|---|---|
| `tiresmoke` | smokewhite | 1,024 | 1; 1; 1 | 4; 3; 2 | 2.0; 0.2; 3.5 | **1.46 s** (0.93 s at g = 6.1; 9.5 s at g = 0.6) |
| `dust` road | Dustroad | 128 | 1; 1; 1 | 4; 3; 2 | 2.0; 0.2; 3.5 | 1.46 s |
| `dust` grass | DustBrown | 128 | 0.75 | 2; 2; 2 | 2.0; 0.2; 3.5 | 1.46 s |
| `whitesmoke` | smokewhite | 256 | 1 | 2; 2; 2 | 2.0; 0.2; 3.5 | 1.46 s |
| `blacksmoke` | smokeblack | 1,024 | 1 | 2; 2; 2 | 2.0; 0.2; 3.5 | 1.46 s |
| `flames` | fire | 256 | 0.40 | 1.5 | 0.15; 0.17; 0.4 | 0.72/g: 0.18 to 0.42 s |
| `dirt` | (commented out everywhere in the base) | 128 | 0.5 | 0.8 | 2.0; 0.2; 3.5 | — |

RallyWorld: `dirt` active in 65 TDF (`DIRTGRAVEL.tga`, `Max` 256, `Scale` 1.5; 1.2; 1, `Growth` 0.8, envelope not read → 3; 3; 3).

---

## 6. Engine smoke and flames (`sub_49E210`)

### 6.1 Attribution, established

| Intensity of the engine block | Global reaction | Source for the player | Source for the AI |
|---|---|---|---|
| 1 | `whitesmoke` | **P₁**, and the overheating | P₁ or ½·γ·(ω/ω_max)³ |
| 2 | `blacksmoke` | **P₂** | P₂ or the same |
| 3 | `flames` | **P₃** | P₃ or the same |

Reminder of `spec_annexes_physique.md` §2.5: at the partial failure, the effect set is P₁ (u′ < 0.3), P₂ (< 0.4) or P₃; at the outright failure, P₁ ≈ 1 − 0.3u, sometimes P₂, etc. Dying out: P₁ and P₂ halved, P₃ = 0 below L < −26.4; everything at 0 below −36.4 (car almost stopped). **H**

### 6.2 Emission

The same cutting into 4 sub-steps as §4.1, at the engine's point (§3.1), speed of the body:
- **white and black smoke**: if the intensity ≠ 0 and the reaction exists; spacing T_min / D_min (§14); start + (0.25ν; 0; 0.25ν); factor g of the table of 32;
- **flames**: spacing **0.3·T_min and 0.3·D_min** (3.3 times closer); start + (0.15ν; 0; 0.15ν); factor g of the table of the flames (4 values);
- particle in "engine" mode: speed 0.1·v + (0; 0.25; 0); the centre is raised at least to ground + ½·`Scale`.y, and the vertical speed brought at least to ½·k_g·`Growth`.y − (height above this floor)/life; α₀ = (190 + 64u) × intensity. **H**
- No cut on the wet for the engine.

### 6.3 Two flow settings

`Engine Emitter Flow` (default 0): see §13.

### 6.4 Related sound

`VS_ON_FIRE` (sound 56) is played (mode 2) **at the volume of the flames' intensity**, at each frame as long as it is > 0 (`sub_59CD80`). The smoke has no sound. **H**

---

## 7. Backfires

### 7.1 Trigger: an event (`sub_5950E0`)

Event of class 1, subtype 0, without payload, at the car's time. **Posted at most once every 2.5 s per car** (last date kept in the vehicle). **H**

**Player** (`sub_577170`, at each physics step during a gear shift): during a **downshift in progress** (direction of the shift −1, car+0x2BA0), if
- the aimed gear is ≥ 1,
- the **brake command B > 0** (car+0x10),
- there is **fuel** left (car+0x358 > 0, in litres: the mass is 0.74 kg/l),
- ω_e > **0.5 × ω_lim** (revs above half the setting of the limiter).

**AI** (`sub_5952D0`, at the shift command): at a **downshift** (aimed gear ≤ current gear, aimed ≥ 1), if the AI's brake > 0, the fuel > 0 and the revs > 0.5 × its maximum revs. Upshifts never make a backfire. **H**

A broken engine does not prevent the backfire (only the fuel counts). No other source: no lift of the foot alone, no limiter, no upshift, no misfire. **H**

### 7.2 Effect, for each car (`sub_491C60` → `sub_589190`; `sub_58D890`)

When the event is received (live for any car that is not of replay type; in replay playback for the replay's cars):
1. **starting date** t₀ = current time (the replay's time in playback);
2. **sound**: one of the three sounds at random, with equal shares (`rand` < 10,922: `VS_BACKFIRE_3`; < 21,844: `VS_BACKFIRE_2`; otherwise `VS_BACKFIRE_1`), sounds 30 to 32 of the `.sfx` (`VS_INSIDE_` or `VS_OUTSIDE_` depending on the camera), mode 2, volume 1, pitch 1.

At each frame, if the instance `BACKFIRE` exists:
- Δ = t − t₀; **duration** T = **32 / `Backfire Anim Speed`** (1.067 s at 30);
- if 0 < Δ < T: picture **k = round(Δ·S + 0.5)** (S = `Backfire Anim Speed`): 1 from the start, then +1 every 1/S s, up to 32; otherwise picture 0;
- when k changes, it is set on all the animated materials of the instance (`sub_5D1960` → `sub_5D0950`), **but only if k < number of pictures of the material**: beyond, the picture stays the last one set;
- at Δ ≥ T, picture 0 is set again.

**Consequence on the installed files** (S = 30):

| Car | Pictures (`<base>NN`) | Shown | Last picture held |
|---|---|---|---|
| AE86 (`AE86_BACKFIRE.DDS`, 256², DXT5) | 00 to 09 (00: 8 × 8 empty) | 1 to 9 from 0 to 0.30 s | picture 09 (mean alpha 30/255) until 1.067 s |
| FBMW07 (`BACKFIRE00…11.DDS` of `BMW2007.MAS`, 64², DXT5; GMT not reread) | 00 to 11 | 1 to 11 from 0 to 0.37 s | 11 until 1.067 s |
| Hammer (`backfire.tga`, `cmaps.mas`, 32 × 128) | 00 to 03 | 1 to 3 from 0 to 0.10 s | **03, the most opaque** (mean alpha 79) until 1.067 s |

**H** on the rule "k < number of pictures"; to be confirmed visually on the PC (§17).

### 7.3 What the game does with the instance

- The model looks for `BACKFIRE` by **exact name** (`sub_5D3370`, strict comparison) in the car's scene (`sub_590CB0`). Absent: no visual effect (the sound plays anyway).
- The instance is **loaded and drawn like an ordinary mesh** (LOD of the GEN: AE86 0–200 m, Hammer 0–100 m, Panoz 0–100/120 m, RallyWorld 0–70 or 0–200 m), with the current animated picture; at rest picture 0 (empty in all the files surveyed), hence invisible. No particle, no light.
- Cockpit of one's own car: instance off (`spec_modeles_voiture.md` §3.8); opponents and outside views: drawn.
- A `BACKFIRE` material **without** animation (a single picture) is never changed: it stays visible all the time. It is the game's behaviour.
- AE86: the instance is declared `BACKFIRE<Upnumber>` outside the block of the upgrades; the game finds it only if this token gives `BACKFIRE` exactly (§17).

### 7.4 Setting

`Backfire Anim Speed` (PLR, `[ Graphic Options ]`): default 30, minimum 1. Read at each frame (rate) and at the repair (duration).

---

## 8. Tyre marks

### 8.1 Laying (`sub_59F260` → `sub_49B390`, **at each frame**, each car on track)

For each wheel:
1. Contact point of the wheel (car frame) put into the world; **vertical probe of radius 0.1 m**: ground triangle and its normal. No triangle: nothing for this wheel this frame (the kept point does not move).
2. The point is put at **ground height + `Overlay Height`** (0.04 m by default).
3. If the point has moved forward **more than 0.1 m** since the last kept point:
   - **half-width** = h × (normal × direction of the segment), normalised: a horizontal vector across, h = half-width of the wheel (§8.2);
   - if the segment is **shorter than 20 m** (otherwise: teleport, no quad): for each reaction of the TDF block under the wheel:
     - `skid` 7: alpha of the end = round(254·**A**);
     - `softskid` 8: alpha = round(254·**B**);
     - `wetskid` 9: alpha = round(63.5·**W**) (25 % at most, **without sliding**: the wheel leaves a trail of water);
     - if the alpha of the previous end and this one are both zero: nothing; otherwise **one quad** from the previous edge (centre ± half-width kept) to the new edge, each end with its alpha (white colour): the mark starts and dies out in a gradient;
   - the point, its half-width and the three alphas become the kept edge.
4. The intensities A, B, W are those of the last step of 40 Hz (§3).

**H**. The length of a segment is therefore the distance covered in one frame (at least 0.1 m): 0.33 m at 20 m/s and 60 frames/s.

### 8.2 Width (`sub_590CB0`)

At the loading of the car, for each wheel: **h = 0.3675 × the extent in x** of the box of the tyre's meshes (wheel instance, meshes of `LODIn` = 0). Width of the mark = **0.735 × width of the tyre's mesh**. **H** (link of the field with `sub_49B390` checked through the offsets of the two objects).

### 8.3 Life and disappearance

- `skid`, `softskid`: death = never (+∞). The mark stays until the circular pool takes its place back (`Max` × F quads per reaction, shared by all the wheels and all the cars). No fade with age or distance. **H**
- `wetskid` (`sub_49B1E0`, `sub_499E00`): death = birth + `Duration`; alpha of each end = 254 × (a_end − age/`Duration`), a_end = alpha set/127 (≤ 0.5): the mark fades linearly in a_end·`Duration` s; removed when both its ends are at 0. Model line of the TDF: `Duration` 0.40 s, `Max` 1,024 (commented out in the base; active in 39 TDF of RallyWorld, 13 of them with `Duration` 10 and `Max` 4,096). **H**
- In replay playback, going back removes the marks more recent than the playback time (§2.2). **H**

### 8.4 Look

- Quad `Deformable` + `SingleSided`, texture of the TDF stretched over the segment (the model quad goes from 0 to 1 in u and v), blending `SrcAlpha` / `InvSrcAlpha`, bias `Overlay Z Bias`, non-directional lighting (no `NoShade` in the TDF). **M** on the texture coordinates.
- Brianza_JR: `skid` (`skidhard`, 2,500) on the road, bumps, kerbs, patches; `softskid` `skidbrown` (1,024) on verges and gravel, `skidgreen` (1,024) on the grass.

### 8.5 Related sounds

- Local cars: skid (`VS_SKID_DRY` 34 … `GRAVEL` 38, through the block's `Sound=`) and friction (`VS_TIRE_SCRUB` 33) come from the tyres' sound model (`Vehicle Skidding …`, `Vehicle Scrubbing …` of the PLR), not followed here.
- Remote cars and replay (`sub_59F260`): contact c = clamp[0; 1](10·(ground + radius + 0.05 − wheel height)); skid at the volume min(1; |v|)·A·c if > 0.01 (the block's skid sound); rolling at the volume c·min(|v|; 32)/64, pitch 0.8 + |v|/256. **M**

---

## 9. Marks on the walls

- **Condition** (`sub_5A7BD0`, `spec_collisions_joueur.md` §11.4): corner feeler (0 to 3), impulse J > `WallSkidThresh` of the damage file (3,000 N·s for the NSC), block of the wall with `WallSkids`. Intensity min(1; (J − T)/max(1; 2T)).
- **Event** of class 1, subtype 9, 28 bytes: position (x and z to 1/64 m, height coded), normal (bytes /127), intensity (byte /255). Recorded in the replay. **H**
- **Quad** (`sub_499A90`): centre = contact point + normal × `Overlay Height`; axis 1 = (reference × normal) normalised, reference (0; 1; 0) if |n_y| ≤ 0.99, otherwise (1; 0; 0): on a vertical wall, a horizontal axis along the wall; axis 2 = axis 1 × normal; half-lengths ½·`Scale`.x and ½·`Scale`.y (3.25 × 1.10 m at Brianza); alpha round(254 × intensity), white; death never; pool `Max` (128) **without** the factor F. **H**
- No sound of its own (the sound of the hit is that of the contact, `spec_circuits.md` §3.5).

---

## 10. Sparks

### 10.1 Requests

| Source | Place | Number | Spread | Starting speed | Threshold | Landmark |
|---|---|---|---|---|---|---|
| Floor of the player | feeler 0–11 | 15 | 10 | ½·v_point + (0; 3; 0) | \|v_point\| > 5 m/s, block `Sparks` | `sub_577A50` |
| Floor of the AI | 0–1 (front) or 2–3 (rear) at random | 15 | 10 | ½·v + (0; 3; 0) | axle below −3.3 mm, \|v\| > 5 m/s, wheel on `Sparks` | `sub_597FB0` |
| Contact of a feeler (track, wall, car) | number of the feeler | **8** | **8** | ½·w + ½·n + (0; 2; 0) | \|w\|² > 12.25, `Sparks` of the block (cars: `BodySparks` of both, `spec_contact.md` §10.1) | `sub_5A7BD0` |
| Rim | places 25–28 | ? | ? | ? | `Rim`[3] m/s, block `Sparks` (`spec_physique_inventaire.md` §4.13.13) | not followed |

- The requests of a step are copied into the vehicle's 29 places then emptied (`sub_5A7BD0`), and emitted by the effects pass (`sub_5880E0`) with the global reaction `spark`. Places 0–24: body points; 25–28: wheel centres. **H**
- `BodySparks` (file `…_cockpitinfo.ini`, 23 cars): "both cars must have it". `Vehicle Sparks` does not exist in 1.255.

### 10.2 A shower (`sub_4991E0`)

- Number = round(number requested × F) (15 → 15 / 9 / 5 / 3 / 0; 8 → 8 / 5 / 3 / 2 / 0 at levels 4 to 0).
- Each spark: birth = now; death = birth + duration of its place (`Duration` × (1 + 0.2ν), 0.6 s at Brianza); position = point + ½·v·Δt_frame·ν (spread along the frame's path) + ν·spread/128 per axis; raised above the ground plane if it is below; speed = v + ν·spread/64 per axis. **H**

### 10.3 Life (`sub_49D6C0`, each frame)

- position += v·Δt; v_y −= 9.81·Δt;
- below the ground plane: put back on the plane, speed reflected (v − 2(v·n)n) then **× 0.5**;
- shape: a streak of (v − v_camera)/32, like the drops (`spec_meteo.md` §4.1), width drawn from `Scale`; `Spark Flow` (§13). **H** on the movement, **M** on the width.
- No alpha envelope: the spark disappears at its death.

Brianza: `spark` `Max` 256, `Scale` 0.08; 0.05; 0.05, `Shader=AlphaChannel+NoShade`; Lienz `Max` 192. The scraping sound (`VS_SCRAPING` 39) is that of `Scraping`, not studied here.

---

## 11. Rubber (`groove`) and wet band

### 11.1 Construction (`sub_41FBB0` → `sub_41F720`, `sub_49B670`)

- **Only if the option `Groove` is 1** (PLR, default 1). At 0, **neither rubber nor wet band**. **H**
- At loading (and at a rebuild requested at the end of a frame, `sub_48F620`): one walk over the loop of the waypoints (nexts from the first, 12,000 at most; incomplete loop: message "Incomplete waypoint path").
- For each waypoint and its next:
  - **rubber** (type 10): edge at the waypoint = centre wp_pos + wp_perp × (`wp_path`[0] + **`wp_groove_lat`**), half-width ½·`GrooveWidth` of the AIW along wp_perp; alpha of the end = round(254 × **`wp_galpha`**) (`wp_galpha`, +0x1A0 of the waypoint);
  - one quad from the edge of this waypoint to that of the next; a segment whose two ends have a zero alpha is probably not created **M**;
  - **wet band** (type 11): centre on `wp_path`[1], half-width ½·`GrooveWidthWet`, common alpha set later (`spec_meteo.md` §4.4).
- Each edge is trimmed by 0.25 m (0.125 m per side, the texture coordinate follows) as long as one of its ends has no ground under it; height = max(ground at the left edge; mean of the two edges) + `GrooveHeightOffset` (AIW) + `Overlay Height`, the edge following the slope across. **H** on the rules, **M** on the exact choice of the height.
- `wp_marks` (+0x1A4): a waypoint marked 0x20 makes `wp_galpha` be interpolated between marks of the same group (`sub_41A820`). No installed AIW has `wp_marks`.
- Pool `NumWaypoints`, **without the factor F**, static: nothing is updated at each frame.

### 11.2 It is a frozen visual effect

The rubber of rFactor 1 **does not build up** during the session: it is a band painted by the track's maker (`wp_galpha`). Brianza_JR: 622 waypoints, 199 with `wp_galpha` > 0 (mean 0.27), `GrooveWidth` 4.5 m, `GrooveHeightOffset` 0; Lienz_GP: 879 out of 1,648 (0.39), 3.5 m, 0.04 m; Orchard_Lake_Oval: none (no visible rubber). Texture `RACEGROOVE.TGA` 256 × 128, `Shader=NoShade+AlphaChannel`, `Pixel=NoReduceDetail`. **H**

---

## 12. Thrown pieces (`particle`, type 12)

A reaction with a GMT mesh per car (field of the graphics object, updated with the other reactions): a hit received by event (class 1, subtype 7, `sub_58FB40`) dents the car and throws **20 pieces** (spread 60) in the direction of the hit + 4 m/s upwards (`sub_4995A0`), with a random rotation. **No installed TDF declares `particle`**; the origin of a car's reaction is not followed. **M**

---

## 13. Flow around the cars ("Flow")

Keys of the PLR, all **disabled** in `xfg` and by default:

| Key | Default | Effect |
|---|---|---|
| `Vehicle Flow Radius` | 4.0 m (≥ 0.1) | radius of a car's sphere |
| `Vehicle Flow Offset` | 3.1 m | centre of the sphere under the car |
| `Engine Emitter Flow` | 0 | engine smoke / flames deflect around the emitting car |
| `Tire Emitter Flow` | 0 | tyre smoke / dust deflect around the emitting car |
| `Smoke Flow` | 0 | all the smoke deflects around the non-emitting cars |
| `Raindrop Flow`, `Rainspray Flow`, `Spark Flow` | 0 | 1 = around its own car, 2 = around the others |

Rule of the label of the wheel particles: `Tire Emitter Flow` and `Smoke Flow` → all the cars; `Tire Emitter Flow` alone → the emitting car; `Smoke Flow` alone → the others; none → no flow. The deflection (`sub_498870`, `sub_4989D0`) was not detailed. **M**; without effect with the shipped values.

---

## 14. The option `Special FX` and the other options

### 14.1 `Special FX` (PLR `[ Graphic Options ]`, `dword_754AAC`)

Default of the exe 1, bounds 0 to 4, `xfg` 4. Labels of the menu "SPECIAL EFFECTS": **Off, Low, Medium, High, Full**.

| Level | F (pools, number of sparks, drops) | T_min / D_min (tyre smoke, dirt, engine smoke) | Dust (×3) | Flames (×0.3) | Sparks (15; 8) |
|---|---|---|---|---|---|
| 0 Off | **0: no pool** | (0.231 s / 3.70 m, not applicable) | — | — | 0; 0 |
| 1 Low | 0.216 | 0.2315 s / 3.704 m | 0.694 s / 11.1 m | 0.069 s / 1.11 m | 3; 2 |
| 2 Medium | 0.36 | 0.1389 s / 2.222 m | 0.417 s / 6.67 m | 0.042 s / 0.667 m | 5; 3 |
| 3 High | 0.6 | 0.0833 s / 1.333 m | 0.25 s / 4.0 m | 0.025 s / 0.40 m | 9; 5 |
| 4 Full | 1 | 0.05 s / 0.8 m | 0.15 s / 2.4 m | 0.015 s / 0.24 m | 15; 8 |

- The spacings are exactly 0.05/F s and 0.8/F m: the emission **rate** and the **pool** both follow F. **H**
- F is read **at the creation of the pools** (loading of the track); the spacings at **each emission**. Changing the option during a session changes the rate at once, the pools at the next loading. **H**
- **What the level does not change**: rubber, wet band, wall marks (full pools), backfire (mesh, sound), disc glow, sprays (one per step as long as the pool exists), shape and lifetime of the particles. **Level 0**: only rubber, wet band, wall marks and backfires remain.
- **"DISPLAY" presets** (`sub_458600`): Basic → `Special FX` 1 and `Rearview Particles` 0; Normal → 2 and 0; High → 3 and 1; **Ultra → 4** and 1; Auto → at least High, then five settings taken from the machine. **H** (Corrected on 22 November 2026: this said Ultra → 3; the register that gives `Special FX` is set at the start of the function for all the presets and only High replaces it, `spec_affichage_restes.md` §3.1 and §7; the five settings of Auto are `ObjDetail` and `TexDetail` of `Config.ini`, `spec_affichage_restes.md` §3.2.)

### 14.2 Other options that touch the effects

| Key | Default of the exe (`xfg`) | Bounds | Effect |
|---|---|---|---|
| `Rearview Particles` | 0 (1) | 0–1 | particles in the mirror (§2.4) |
| `Groove` | 1 (1) | 0–1 | rubber and wet band created or not (§11) |
| `Overlay Height` | 0.04 m (0.04) | 0–1 | height of the tyre marks, of the rubber and of the wall marks above the surface |
| `Overlay Z Bias` | 1 (1) | 0–50 (applied if ≤ 15) | depth bias of the six types of marks |
| `Backfire Anim Speed` | 30 (30) | ≥ 1 | §7 |
| `Warning Light Anim Speed` | (4) | | lights of the safety car (off topic) |
| "Flow" keys | 0 | | §13 |
| `Track Detail`, `Texture Detail` | | | textures of the effects: `Pixel=NoReduceDetail` exempts the tyre marks and the rubber from the reduction (`spec_modeles_voiture.md` §4.4, flag 0x1) **M** |

The engine also keeps the names `GraphOpt_ParticleDetail`, `…SmokeDetail`, `…SkidDetail`, `…DustDetail`, `…Groove`: **only `SPECIALFX` is in the interface** (`UI.OSC`), and no key of the PLR matches them apart from `Groove`. **H**

---

## 15. Links with the rest

### 15.1 P₁, P₂, P₃

Established (§6.1): **P₁ white smoke, P₂ black smoke, P₃ flames**, at the point in the middle of the rear axle; P₃ also plays `VS_ON_FIRE`. The HUD page that reads P₁ to P₃ (`sub_4B7170`, case 11) remains to be described elsewhere.

### 15.2 Replay

| Effect | In the replay | In playback |
|---|---|---|
| Backfire | **event** class 1/0 | replayed: animated picture and sound (cars of replay type only) |
| Wall mark | **event** class 1/9 (position, normal, intensity) | quad recreated |
| Hit (dents, pieces) | **event** class 1/7 | replayed |
| Smoke, dust, dirt, spray, sparks, tyre marks | **compact state** of the intensities (§3.3) | **recomputed** locally (40 Hz pass of the replay, `sub_44D1D0`; tyre marks at each frame) |
| Rubber | nothing (static) | — |

The marks more recent than the playback time are removed when going back. The randomness (tables u, ν) is not recorded: the replayed smoke is not identical to the frame. **M** on the exact path of the compact state (`spec_replay.md` §3.4: class 1 recorded in full).

### 15.3 Sounds

| Sound (number in the `.sfx`) | Trigger |
|---|---|
| `VS_BACKFIRE_1…3` (30–32) | backfire event, one of three at random |
| `VS_ON_FIRE` (56) | intensity of the flames > 0, volume = intensity |
| `VS_SKID_*` (34–38), `VS_TIRE_SCRUB` (33) | tyres (local: sound model; remote and replay: A, §8.5) |
| `VS_ROADNOISE_*` (17–22, 23 own) | rolling (`spec_circuits.md` §3.5) |
| `VS_SCRAPING` (39) | scraping (`Scraping`) |
| `VS_HIT_WALL_*`, `VS_HIT_OTHERCAR_*`, 51 | hits (`spec_collisions_joueur.md` §11.2) |

Numbers established by the order of the table of names (`VS_ENGINE_STARTING` 52, `…STARTER` 53, `SPEED_LIMITER_TOGGLE` 54, `LAUNCH_CONTROL_TOGGLE` 55, `ON_FIRE` 56, `HORN` 57, `TRACTION_CONTROL` 58, `MIRROR` 59, `SEAT` 60). **H**

### 15.4 Rain

The sprays (`spray`) and the drops (`rain`) are reactions like the others: same pool × F, same table g, same drawing engine. The "wet" cut is per wheel: W of the wheel > 0 → A, tyre smoke and dust at 0; B (dirt, soft marks) stays; `wetskid` takes W. On the engine's side, nothing is cut.

---

## 16. Check values

**Intensities**: g = 0.25 → A 0, B 0.2; g = 0.09 → A 0.33, B 0.6; g = 0.04 → A 0.67, B 0.8; g ≤ 0.01 → A = B = 1. Dust at 10 / 30 / 50 m/s (`TopSpeed` 104): 0.077 / 0.27 / 0.46.

**Pools of Brianza_JR** (12 reactions):

| Reaction | `Max` | FX 4 | FX 3 | FX 2 | FX 1 |
|---|---|---|---|---|---|
| `tiresmoke` | 1,024 | 1,024 | 614 | 369 | 221 |
| `skid` | 2,500 | 2,500 | 1,500 | 900 | 540 |
| `softskid` brown, green | 1,024 each | 1,024 | 614 | 369 | 221 |
| `dust` road, grass | 128 each | 128 | 77 | 46 | 28 |
| `spark`, `whitesmoke`, `flames` | 256 each | 256 | 154 | 92 | 55 |
| `blacksmoke` | 1,024 | 1,024 | 614 | 369 | 221 |
| `groove` | `NumWaypoints` | 622 | 622 | 622 | 622 |
| `wallskid` | 128 | 128 | 128 | 128 | 128 |
| **Total of the quads** | | **8,370** | **5,322** | **3,494** | **2,395** |

**Smoke of a wheel sliding at 20 m/s** (sub-steps of 0.125 m): one puff every 7 / 11 / 18 / 30 sub-steps at levels 4 / 3 / 2 / 1, that is 22.9 / 14.5 / 8.9 / 5.3 per second and about **33 / 21 / 13 / 8 living puffs** per wheel. Size at 1 s: 5 × 4 m; at 1.46 s: 6.8 × 5.4 m.

**Tyre marks**: at 60 frames/s and 20 m/s, 60 segments per second and per sliding wheel: the `skid` pool of 2,500 keeps **42 s** of sliding of one wheel at level 4, 9 s at level 1.

**Backfire**, `Backfire Anim Speed` 30: duration 1.067 s; picture k during [(k − 1)/30; k/30[; at most one every 2.5 s.

**Overheating**: 2 °C above the warning light's threshold → white smoke 0.1·u + 0.2·λ; 6 °C and more → 0.3·u + 0.2·λ.

---

## 17. Uncertainties

1. **Last picture held by the backfire** (§7.2): the rule "picture ≥ number of pictures → unchanged" is read in `sub_5D0950`; the Hammer would then show its most opaque flame for nearly a second. To be seen on the PC.
2. **`BACKFIRE<Upnumber>` of the AE86**: in a race, this token outside the block of upgrades must give an empty string for the name to be exactly `BACKFIRE`. Rule of the unknown tokens: `spec_modeles_voiture.md` §3.1.
3. **Orientation of the `Stamps` quads** (smoke): facing the camera assumed; the drawing path of the particle engine was not followed. The same for the texture coordinates of the tyre marks and of the rubber, and for the role of `Billboards`, `Cross`, `Box`.
4. **Lighting** of the effects without `NoShade`: program `L0NONDIRECTIONALT0` (ambient? omni lights?) not read; fog on the particles not checked.
5. **Particles in the mirror**: the view flag is set; whether the tyre marks and the rubber depend on it too is not checked.
6. **Sorting and visibility at the drawing**: no sorting and no distance test found; the visibility test of a whole system was not followed.
7. **Rim sparks** (places 25–28): number, spread and speed not followed (code of the tyre).
8. **Mark integer** (⌊16·B⌋ for the player, 20 for the AI, 0/8/16/24 through the compact state): no reader found.
9. **Path of the compact state** to the replay and the network (§3.3).
10. **Point of the AI's engine** (vehicle +0x3820) and **identity of +0x295C** (oil temperature).
11. **Rubber**: creation of a segment with two zero alphas; exact height.
12. **Auto preset**: the five settings taken from the machine.
13. **`particle` reaction** of a car: where it comes from.
14. **Flow** (§13): deflection law not detailed (disabled by default).
15. **`WallSkidThresh` missing from the damage file** (survey of 14 November 2026): the key is read in `[PHYSICAL]` by the reader of the damage (`sub_5A8C90`) into a field that keeps its previous value when the key is missing; this value is set by the initialisation of the damage, not followed. The 71 installed damage files all write the key (55 at 3,000, 3 at 2,500, 1 at 2,000, 12 at 1,500): the default serves no installed content. The port takes 3,000 without the key (choice noted). (Corrected on 22 November 2026: the default is FLT_MAX, no wall mark, `spec_effets_restants.md` §8; the port takes it since 16 November 2026, `physics.c`.)

---

## 18. Corrections and complements to the existing notes

Reported here, without rewriting their sections.

- **`spec_meteo.md`**
  - §1 (table "Each frame … `sub_4625A0` → `sub_59B9E0`") and §0 point 5 ("one particle per car and per **frame**"): `sub_59B9E0` runs in the **40 Hz pass** of the catch-up (one step out of nine of 1/360 s, `sub_4625A0`), not at each frame. One spray per car and **per step of 40 Hz**. The §9 (cost of the sprays) is reduced accordingly at 60 frames/s.
  - §4.3: the table of the 32 factors g is now complete (§2.6); mean life of the sprays 0.262 s (confirms 0.26).
  - §12, uncertainty 6: the **emission of the wet marks is established** (§8.1): alpha 63.5·W per end of segment, laid at each frame with the other marks.
  - Notations: ν is **uniform over [−1; 1]** (table `flt_B24054`), u uniform over [0; 1]; the note did not say so.
- **`spec_perf.md` §3.7**: `sub_49E210` is not a wheel emitter but that of the **engine** (white and black smoke, flames); `sub_49DB30` is that of the wheels (dust, dirt, tyre smoke, spray). The two effects are described in §4 and §6.
- **`spec_annexes_physique.md`** §8 point 4 and §2.7: P₁ = **white smoke**, P₂ = **black smoke**, P₃ = **flames**. A negative P (partial failure) gives an intensity |P|·clamp(γ·ω_e/ω_lim); the AI uses a sentinel −789 (intensity ½·γ·(ω/ω_max)³).
- **`spec_modeles_voiture.md` §3.4**: the sentence on the port is out of date: `spin.c` now hides the instance of exact name `BACKFIRE` (`in->backfire`), there is no more substring search `effect_name`. What the game does: §7.3.
- **`spec_circuits.md` §3.6**: defaults of the code (§2.1); `shard` and the keys of the mods alone are ignored; `SearchPath` and `MASFile` of the `[LOOSE]` serve only during the creation of the pools.
- **`spec_contact.md` §10.1**: number 8 and spread 8 for the shower of a contact (§10.1 here), × F.

---

## 19. For the port

Read-only reading of the port's code (14 November 2026). Nothing was modified.

Corrected on 22 November 2026: §19.1 and §19.2 describe the port before the porting of the effects, done the same day (manual "Special effects: backfires, skid marks, smoke, dust, sparks, wall marks, rubber"; `vfx.c`, `particles.c`); they are kept as the history of the plan.

### 19.1 What the port already does

- **`particles.c`**: reads all the `Reaction=` lines (`PartReaction`), pools `Max` × F for **`rain`** and **`spray`** only, wet band (`wetgroove`) in a fixed buffer; a vertex buffer in the processor's memory for all the particles (24 bytes per vertex), one draw per reaction, blending of the TDF, without depth write, in the mirror with `Rearview Particles` (`track.c` line 5017); textures loaded for these three types only, under `GLM_ESSENTIAL` (`track.c` line 3466). The other reactions are "read and kept" (`autres … (non portees)` in the journal).
- **`weather_fx.c`**: rain light, headlights of the AIs, wet sounds, storms, mode 4. No particle effect.
- **`race.c`**: `weather_step` (drops, once per frame) and `weather_cars` (sprays, **once per frame** and per car, AIs taken with their wheels on the ground).
- **`spin.c`**: the instance of exact name `BACKFIRE` is loaded then **hidden** (`in->backfire`, `part_hidden`).
- **`settings.c`**: `Special FX` (Off … Full) and `Rearview Particles` in the menu; `Special FX` acts on the pools of the rain and of the sprays.

### 19.2 Differences from the game

| # | Difference | Severity |
|---|---|---|
| 1 | No smoke, dust, dirt, flames, sparks, tyre marks, wall marks, dry rubber | major gap |
| 2 | `BACKFIRE` hidden instead of being drawn and animated; neither trigger nor sounds 30–32 | gap |
| 3 | Sprays emitted **at each frame** instead of each step of 40 Hz (×1.5 at 60 frames/s) | difference |
| 4 | Table g of the sprays: 6 values instead of the 32 (mean life 0.52 s instead of 0.26) | difference, can be corrected (§2.6) |
| 5 | ν drawn from a **normal** law (`rnd_n`) for the base alpha of the drops, the envelope and the offset of the sprays, instead of **uniform over [−1; 1]** | difference |
| 6 | Option `Groove` ignored: the wet band is built even at 0 | difference |
| 7 | Wet band raised by 3 cm instead of `Overlay Height` (0.04) + `GrooveHeightOffset`; no bias `Overlay Z Bias` | difference |
| 8 | Wet band drawn before the opaque cars (game: bucket of the transparent objects, after) | minor |
| 9 | Shading of the effects: ambient + sun × height (the port's reading) against `L0NONDIRECTIONALT0` | uncertain (§17.4) |
| 10 | Sprays of the AIs: wheels always on the ground (the game tests the contact of each wheel) | minor |
| 11 | Vertices sent from the processor's memory at each draw: vitaGL copies them into its circular pool of 3 MiB per frame | risk of cost (§19.4) |

### 19.3 Porting plan, effect by effect

Advised order: 1 → 2 → 3, then 4 to 9 in the order the user prefers (backfires, tyre marks and smoke are their priorities: steps 3, 4, 5).

1. **Common base** (`particles.c`, a new module of rules in standard C, for example `vfx.c`, without any `gl*` call)
   - Pools for **all the types** at loading: `Max` × F except types 10, 11, 15; sharing of the equal reactions (§2.1); order of creation in three passes (§2.3); places prepared as in §2.2 (duration, envelope, k_g, `Distrib`).
   - Tables of the game's randomness: 256 u, 256 uniform ν, common counter; tables g (32) and flames (4) copied (§2.6). Corrects the differences 4 and 5.
   - Textures of **all** the declared reactions (`particles_load_textures`), under the category of the effects (§19.5), never reduced.
   - An **effects state per car** (§3): 4 wheel blocks (A, B, W, speed, alphas of the marks, kept point, half-width, last times and positions of emission per type, g counters), a centre block, an engine block, 29 spark requests.
   - Call at **40 Hz** from `race.c` (the port already has its AI rate at 40 Hz) for all the cars on track, in the game's order: contacts, then intensities, then emission; the sprays go through it (difference 3).
2. **Physics inputs** (`physics.c`, `ai.c`): one record per car, like `PhysProbe`:
   - player: per wheel Fmax > 0, g, W, centre and speed of the wheel body, ground triangle and its block; brake B, throttle γ, ω_e, ω_lim, fuel, direction of the shift, aimed gear; P₁ to P₃, oil temperature and warning light threshold; point in the middle of the rear axle; the 12 feelers (penetration, point, speed, block);
   - AI: g and contact of the simplified wheel model, axle heights, P of the AI (sentinel −789 in the failure code, `spec_annexes_physique.md` §2.12), throttle, revs, maximum revs, brake, fuel.
3. **Backfires** (`physics.c`, `ai.c`, `race.c`, `spin.c`, `sound.c`)
   - Trigger of §7.1: in the player's shift code (at each step during a downshift) and in the AI's shift command; limit of 2.5 s per car; an event to `race.c` (and to the replay).
   - `spin.c`: remove `in->backfire` from `part_hidden`; load **all** the pictures `<base>NN` of the instance's animated material (the port already knows how to set the picture of an animated texture for the lights); per car and per frame, k = round(Δ·S + 0.5) if 0 < Δ < 32/S, otherwise 0; picture set only if k < number of pictures.
   - Sounds: one of `VS_INSIDE_/OUTSIDE_BACKFIRE_1…3` at random (rule of §7.2); `sound.c` must read these three entries of the `.sfx`.
   - A possible port choice, without changing the picture: do not submit the mesh when picture 0 is entirely transparent (to be checked picture by picture at loading), saying so.
4. **Tyre marks** (`race.c` or the module of rules, `particles.c`, `track.c`)
   - At **each frame**, each car on track, each wheel: probe of the ground (`track_surface`) at the contact point, height + `Overlay Height`, rule of §8.1; half-width 0.3675 × the extent in x of the tyre's mesh, computed by `spin.c` at loading (§8.2).
   - Pools `skid`, `softskid` (one per reaction), `wetskid` (fade §8.3); quads added in a ring, never removed except by reuse; depth bias `Overlay Z Bias` (through a function of `glview.c`, no `glPolygonOffset` outside the allowed files).
   - Read `Overlay Height`, `Overlay Z Bias` in `settings.c` (keys of the PLR).
5. **Tyre smoke, dust, dirt** (`vfx.c`, `particles.c`): emission §4 (4 sub-steps, spacings of `Special FX`, cuts of the wet), particle §4.2, evolution §5 at each frame, quad facing the camera (§17.3). The sprays go through the same path.
6. **Engine smoke and flames** (`vfx.c`, `sound.c`): §6, overheating included; sound `VS_ON_FIRE` at the volume of the flames.
7. **Sparks** (`physics.c`/`race.c` for the requests, `particles.c`): requests of §10.1 (floor of the player and of the AI, contacts of the feelers with `Sparks`, `BodySparks` of the `cockpitinfo.ini` for the cars), shower §10.2, life §10.3 (gravity, bounce × 0.5, streak like the drops).
8. **Wall marks** (code of the contacts, `particles.c`): condition and quad of §9; go through an event for the replay.
9. **Dry rubber** (`track.c`, reading of the AIW): read `wp_galpha`, `wp_groove_lat`, `GrooveWidth`, `GrooveHeightOffset`; construction of §11; **`Groove` = 0 cuts rubber and wet band** (difference 6); same height and same bias for the wet band (difference 7). Fixed buffer like the wet band.
10. **Replay** (`replay.c`): record the events "backfire", "wall mark" and the compact state of the intensities (§3.3, same quantisation); in playback, replay the events and emit again from the state; remove the more recent marks when going back.
11. "Flow" options: read and kept, without effect as long as they are 0 (shipped values).

Each step writes its cost in the `prof:` lines (emission, update, marks, drawing, number of quads per reaction).

### 19.4 Estimated cost per frame on the Vita

Bases: Cortex-A9 at 444 MHz; full-screen blending ≈ 1 ms of GPU per "screen" of pixels covered (order of magnitude of `spec_meteo.md` §9); quad = 4 vertices of 24 bytes.

| Effect | Processor | GPU | Remarks |
|---|---|---|---|
| Emission at 40 Hz (all the cars) | < 0.02 ms without sliding; + one ground probe per particle emitted (≈ 25/s per sliding wheel at level 4) | — | the spacing tests are comparisons |
| Evolution of the smoke | ≈ 0.2 µs per living particle: 0.1 ms for 500, 0.6 ms for the 3,000 places of Brianza full (FX 4) | — | NEON later, with an equivalent C version |
| **Smoke at the drawing** | 1 call per reaction | **the dangerous item**: a puff of 5 m at 10 m from the camera covers a third of the screen; a spin with 60 to 100 puffs in front of the camera = 20 to 30 screens = **20 to 30 ms** at level 4, ×0.6 at level 3, ×0.36 at level 2 | the cost does not depend on the alpha: an almost transparent puff costs as much |
| Tyre marks | ground probes: 4 per car and per frame (20 cars: 80 probes, ≈ 0.1 to 0.2 ms depending on `track_surface`); adding a quad: negligible | 5,300 quads at most at Brianza FX 4 (21,000 vertices): thin strips on the ground, < 0.3 ms | draw from a GPU buffer, not from the processor's memory |
| Rubber | 0 (static) | band of 3.5 to 6.5 m in front of the camera: 0.1 to 0.3 ms | Brianza: 622 quads at most |
| Wall marks | 0 | negligible | 128 quads |
| Sparks | ≈ 0.1 µs per spark | thin streaks, negligible | 256 at most at Brianza |
| Engine smoke, flames | like the smoke | a car on fire in front of the camera: 2 to 5 ms | only after a failure |
| Backfire | one comparison per car and per frame | a mesh of 24 triangles with an animated texture | |
| Mirror (`Rearview Particles` 1) | drawing redone | adds what the mirror sees | the game does the same |

Port choices that do not change the picture, to be labelled:
- do not send a quad whose current alpha is 0 (start of the attack, end of the decay);
- do not send a quad entirely behind the camera;
- write the vertices of the smoke once per frame for both views;
- keep the ground marks (tyre marks, rubber, wall marks) in GPU buffers, write only the new quads.

The only lever faithful to the game on the cost of the smoke is **`Special FX`**: it sets both the rate and the pool (§14.1). Offer the player level 3 (High, that of the game's High and Ultra presets) if level 4 costs too much, saying so, without changing the rule.

### 19.5 Graphics memory and budget

**Textures of the effects** (32-bit RGBA; × 4/3 with mips):

| Content | Size | With mips |
|---|---|---|
| Brianza_JR (smokewhite, smokeblack, fire, spark, 2 dusts, 3 marks 32², skidwall, racegroove) | 500 KiB | 666 KiB |
| + rain of Lienz (raindrop, wetline) | + 80 KiB | + 107 KiB |
| TDF of RallyWorld (own textures: `DIRTGRAVEL`, `RFEskidwet`, `rainspray`…) | up to 1 to 2 MiB (to be measured with `glview_tex_estimate`) | |

**Backfires** (car textures, counted in `GLM_PLAYER_TEX` / `GLM_OPP_TEX`, shared by name between cars of the same model): AE86 9 pictures 256² DXT5 with mips ≈ **0.77 MiB** per model; FBMW07 12 × 64² DXT5 ≈ 66 KiB; Hammer 4 × 32 × 128 RGBA ≈ 85 KiB. They follow the car's texture level.

**Vertex buffers** (24 bytes per vertex, 96 per quad; shared 16-bit indices, 6 per quad: 192 KiB for 16,383 quads):

| Case | Marks (fixed) | Particles (dynamic, ×2 if doubled) | Total |
|---|---|---|---|
| Brianza_JR FX 4 | 5,298 quads, 497 KiB | 3,072 quads, 288 KiB (576 KiB doubled) | **≈ 1.05 MiB** + 192 KiB of indices |
| Brianza_JR FX 3 | 3,478 quads, 326 KiB | 1,844 quads, 173 KiB (346) | ≈ 0.7 MiB + indices |
| Heaviest RallyWorld TDF (Targa Florio), FX 4 | ≈ 11,600 quads, 1.06 MiB | ≈ 17,600 quads, 1.6 MiB (3.2 doubled) | **≈ 4.3 MiB** |
| Median of the 106 installed TDF, FX 4 | | | ≈ 15,700 quads, 1.4 to 2.9 MiB |

**Proposal for the budget** (`glview.h`, PORTING "GPU memory budget"):
- A category **`GLM_EFFECTS`** (or a named share of `GLM_ESSENTIAL`), **reserved from the start of the race loading** like the essentials, and loaded in full, never reduced: textures of all the reactions of the TDF (exact size through `glview_tex_estimate`), buffers of the marks and of the particles, indices.
- **Keep the maximum margin** asked for by the user: size the reserve **at level 4 of `Special FX`, whatever the current level**, computed from the loaded TDF (Σ `Max` × 96 bytes, doubled for the particles, + textures). Changing `Special FX` in the game then never asks for more memory, and level 4 always stays possible. Order of magnitude: 2 MiB at Brianza_JR, 6 to 7 MiB for the heaviest TDF of RallyWorld. The room freed when the current level is lower goes back to the cars' textures through `glview_budget_level`, like the rest.
- The pictures of `BACKFIRE` stay in the car's categories (they are part of it in the game).
- The quads of the particles no longer go through vitaGL's circular pool of 3 MiB (difference 11): two GPU buffers alternated per frame for the smoke, a fixed ring for the marks.
- Journal: a line `budget: effects …` (pools per reaction at the current level and at level 4, textures), and in `prof:` the living quads per type.

### 19.6 Checks to make

- Brianza_JR, the user's car, hard braking with a downshift above half the limiter: one backfire at most every 2.5 s, sound at random, animated picture on the models that have `BACKFIRE` (AE86, FBMW07, Hammer, Panoz, RallyWorld).
- Wheel locking on the road: `skidhard` marks that appear when g < 0.16, graded at both ends, 0.735 × the width of the tyre; white smoke on the same wheel; nothing on the wet.
- Going off into the grass at 30 m/s: dust `DustBrown` (alpha ≈ 0.27 × 190–254), green marks `skidgreen` only if the wheel slides (g < 0.36).
- Counters of the journal at levels 4 to 1: pools of the table of §16.
- Wall at Brianza (tyre wall `twal`, `WallSkids=1`) beyond 3,000 N·s: wall mark 3.25 × 1.10 m.
- Replay: backfire and wall mark replayed; marks removed when going back.
