# Clean-room specification — Remaining visual effects: sparks, thrown pieces, flow, shape of the quads, sprays, uncertainties of `spec_effets` §17 (rFactor 1.255)

Survey of 16 November 2026 (sub-work item `g6` of the rendering) on the copy `p2_g6\rf.i64` (database never saved) and on
the player's files, read only. Everything is written in my own words; the `sub_XXXXXX`, addresses and offsets are
**landmarks**. Certainty: **H** high (read in the code and cross-checked), **M** medium, **B** low. Completes `spec_effets.md`
(§2, §3, §8 to §13, §17), `spec_meteo.md` §4 and §12.11, `spec_contact.md` §10.1; does not rewrite them: the corrections are
in §11.

Notations: u = reading of the game's uniform table [0; 1], ν = reading of the uniform table [−1; 1] (one common counter,
`spec_effets` §2.6); "rand" = the `rand()` of the game's C library (the game's sequence, `gamerand.h` in the port).
G = a car's graphics object (vehicle + 0xAB0).

---

## 0. The essentials

1. **Sparks**: each car has **29 request places**: 0 to 12 = the 13 feelers (contacts), 13 to 24 = the 12
   points of the floor (`Undertray`), 25 to 28 = the 4 wheels (rim). The position of a place is **fixed in the car's
   frame** (end of the feeler, point of the floor, lowered wheel centre), transformed by the car's pose at the time of the
   effects pass; a request carries only number, spread and speed.
2. **Contacts** (track, wall, car): 8 sparks, spread 8, if the **relative tangential** speed exceeds 3.5 m/s;
   starting speed = ½ × **full speed of the point** (of the car, + that of the other car for a hit between
   cars) + ½ n + (0; 2; 0). Between cars: **both** `BodySparks` of the `…cockpitinfo.ini` (NSC06 and 22 RallyWorld
   cars).
3. **Floor of the AI**: heights of the floor at the front and at the rear interpolated along the wheelbase; below −3.3 mm and at
   more than 5 m/s, 15 sparks (spread 10) at the front left or right point (`rand() % 2`, front wheel on `Sparks`) or
   rear left or right (`2 + rand() % 2`, **without** a material test).
4. **Rim** (player only): when the rim touches (loaded radius below `Rim[0]`) on a `Sparks` block and the tangential
   speed of the contact point exceeds `Rim[3]`: 15 sparks, spread 10, speed ½ v_t + (0; 2; 0), at the
   wheel centre lowered by 0.15 m.
5. **Replay**: a **compact state of 16 bytes** per car (intensities, disc glow, engine, number and spread of the
   sparks, mask of the 29 places, coded speed) goes out as an **event** (class 1, subtype 2) at most every
   0.125 s (+ ν/32), only if it has changed, or every 4 s; in playback, the sparks are emitted again at each pass
   of 40 Hz as long as the state carries them.
6. **Thrown pieces** (`particle`, 12): **dead in 1.255** — the car's reaction pointer is never set,
   and a `Reaction=particle` line of a TDF creates a pool that nothing feeds.
7. **Flow** ("Flow"): read in §5, fully ported: sphere under the point `FlowCenter` of each car for the
   smoke and sprays, box of the car for the sparks and the drops.
8. **Shape**: a `Stamps` quad (smoke, dust, dirt, flames, sprays) is the model quad turned by **the inverse of the
   camera's rotation** (facing the screen, roll included); `Billboards` keeps only the heading (an upright quad); `Plane`
   alone keeps the world's XY plane. `Box` or `Cross` without `Plane`: no pool.
9. **Light**: without `NoShade`, colour = vertex colour × sat(ambient + diffuse of the scene) (no direction term);
   linear radial fog like everything else; the blended effects are drawn **at the end of the view**, after bucket 7.

---

## 1. The spark places

### 1.1 Storage (`sub_5A1630`, `sub_5A7BD0`, `sub_5880E0`) **H**

- G keeps 29 entries of 28 bytes at G + 0xD18: number (byte), spread (byte), position (3 floats, the car's
  frame), speed (3 floats, world); a flag G + 0xD15 "requests present"; the byte G + 0xD14 = `BodySparks`.
- **Fixed positions**, set at the loading of the car: entries 0 to 12 = the 13 vectors of the feelers (end of the feeler,
  frame of the CG); entries 13 to 24 = the 12 points of the floor (`FLUndertray`… / `UndertrayNN`, attached as for the
  physics). Entries 25 to 28: computed at the emission (§1.3).
- The physics puts its requests into 16 cells of its own (0 to 11: points of the floor; 12 to 15: wheels); at the start of each
  40 Hz contact pass, the non-empty cells are copied (number, spread, speed) into the entries 13 to 28 then
  emptied; the contacts of the same pass write the entries 0 to 12 directly (number of the feeler). Several requests
  of the same cell in the interval: the last one wins.
- The effects pass (§1.3) emits all the non-empty entries; they are emptied at the start of the next contact pass
  (`sub_587B70`).

### 1.2 The requests

| Source | Entry | Number | Spread | Starting speed | Condition | Landmark |
|---|---|---|---|---|---|---|
| Contact of a feeler with the track | k (0–12) | 8 | 8 | ½ u_A + ½ n + (0; 2; 0) | ‖w_t‖² > 12.25, feeler ≥ 0, block of the face with `Sparks` | `sub_5A7BD0` |
| Contact between cars | k | 8 | 8 | ½ (u_A + u_B) + ½ n + (0; 2; 0) | ‖w_t‖² > 12.25, `BodySparks` of **both** cars | `sub_5A7BD0` |
| Floor of the player | 13 + j | 15 | 10 | ½ v_j + (0; 3; 0) | point j below the ground, block `Sparks`, ‖v_j‖² > 25 | `sub_577A50` |
| Floor of the AI, front | 13 + (rand % 2) | 15 | 10 | ½ v + (0; 3; 0) | H_av < −0.0033, ‖v‖² > 25, front left **or** right wheel on `Sparks` | `sub_597FB0` |
| Floor of the AI, rear | 13 + 2 + (rand % 2) | 15 | 10 | ½ v + (0; 3; 0) | H_ar < −0.0033, ‖v‖² > 25 (**no material test**) | `sub_597FB0` |
| Rim (player) | 25 + i | 15 | 10 | ½ v_t + (0; 2; 0) | rim in contact, block `Sparks`, ‖v_t‖² > `Rim[3]`² | `sub_56DD80` |

- w_t (contact record +0x48) = **relative tangential** speed at the contact point (u_A − u_B without its
  component along n). u_A, u_B (+0x54) = **full** speeds of the two cars at the same point (v + ω × r, without the surface
  speed of the wheels); against the track, u_B does not exist. **H** (`sub_59DD00`, `sub_594AF0`).
- The other types of record (objects, signs) request nothing.
- AI: H_av, H_ar = heights of the floor at the front and rear points: the mean remaining travel of the rear axle H_r
  plus f × (H_f − H_r), H_f, H_r the moving averages over 4 passes of `spec_ia_suspension` §3.4; f_av =
  (½ (z₀ + z₁) − z_r) / (z_f − z_r), f_ar = (½ (z₂ + z₃) − z_r) / (z_f − z_r), z of the first four points of the floor and of the
  middles of the axles (1 and 1 if z_f = z_r) (`sub_5A1630`, fields +0x3298, +0x329C). Brought back to 0 afterwards, without force.
  v = speed of the CG. The draw rand % 2 is made **in the AI's physics pass** (the game's sequence). **H**
- Rim (`sub_56DD80`): when e = `Rim[0]` − (r − d) > 0 (the rim spring acts), if the triangle's block has `Sparks`:
  point P′ = P − d n (P the contact point of the lens), speed v_C + ω × (P′ − C), its tangential part v_t; a request if
  ‖v_t‖² > `Rim[3]`² (field +0x558, stored squared). The AI has no rim sparks. **H**

### 1.3 Emission (`sub_5880E0`, live; `sub_59B9E0` cases 2 and 3, replay) **H**

- Only if the global reaction `spark` exists. For each non-empty entry, in the order 0 to 28:
  - local position = that of the entry (0 to 24); for 25 + i: **centre of wheel i** (the car's frame, the one where the
    wheel is drawn) **lowered by 0.15 m** (G + 0x1044…0x1050, set to 0.15 at loading, never changed);
  - put into the world by the car's pose of the pass; `spark` shower (`spec_effets` §10.2) with the entry's number, spread,
    speed.
- Shower (`sub_4991E0`), details on §10.2: the ground plane is probed at the requested point (ground at most 0.25 m above,
  unlimited depth; without ground, normal (0; 1; 0) and plane at −∞); a spark below the plane is raised by
  (distance + u × spread/128) along the normal (**the draw u happens only in this case**); order of the readings:
  ν (path), ν x, ν y, ν z (position), [u], ν x, ν y, ν z (speed).

---

## 2. Replay and remote cars: the compact state (`sub_588EE0`, `sub_594EB0`, `sub_490C90`, `sub_490EB0`) **H**

### 2.1 The 16 bytes

| Bytes | Content |
|---|---|
| 0 to 3 | one wheel per byte, wheel 0 in the high byte of the word: bits 0–2 = round(7 B), bits 3–5 = round(7 A), bits 6–7 = min(mark integer; 24) / 8 |
| 4–5 (word) | disc glow, 4 bits per wheel (wheel 0 in the high bits), round(15 × glow) |
| 6 | engine: bits 0–1 round(3 × white), bits 2–4 round(7 × black), bits 5–7 round(7 × flames) |
| 7 | sparks: min(number; 15) × 16 + min(spread; 15), of the **last** non-empty entry |
| 8 to 11 | mask of the 29 non-empty entries |
| 12 to 15 | speed of the last non-empty entry, coded (§2.2) |

"Round" = truncation of x + 0.5. Without a spark request (flag of G zero), the bytes 7 to 15 are 0.

### 2.2 Coding of the speed

Three fields, x (bits 0–10), y (11–20), z (21–31). For x and z (11 bits, bit 10 of the field = "large"): |v| ≤ 63.875:
round(8 v) on 10 signed bits, large bit at 0; 63.875 < v ≤ 191.5: round(4 (v − 63.75)) with the large bit;
−191.5 ≤ v < −63.875: round(4 (v + 63.75)) (negative: the large bit is set by the sign); beyond, saturated at ±191.5.
y (10 bits, bit 9 = large): the same with 31.875 / 95.5 / 31.75 and 9 signed bits. Decoding: v = s/8, or s/4 ± (63.75 or
31.75) depending on the bit. The game's rounding: to the nearest, even case (x87).

### 2.3 Sending and reading

- **Sending** (`sub_594EB0`, at each frame for each local car): Δ = t − t_last. If Δ ≥ 0.125: if Δ ≤ 4 s,
  the state is built and sent **only if it differs** from the last one kept (16 bytes compared); if Δ > 4 s, it is
  sent in every case. At each sending, t_last = t + ν/32 (one ν reading). Event of **class 1, subtype 2**,
  payload of 16 bytes, or of **6** when the engine byte and the mask are zero (the bytes 7 to 15 are then not
  written).
- **Reading** (`sub_59B9E0` case 2 = remote car, case 3 = replay car): at each 40 Hz pass of the replay, with
  the last state received: A, B (/7), mark integer, dust |v| − 2 and W of the car where the wheel touches (contact:
  wheel centre − radius below the ground), cuts of the wet, engine smoke (/3, /7, /7), glows (/15); then, if the mask
  is not zero, one shower per entry of the mask: position of the entry (0 to 24), or wheel centre lowered by the **rim
  radius** (`Rim[0]`, otherwise `Radius`/2; and not 0.15 m); number = byte 7 / 16, spread = byte 7 & 15, speed decoded
  (the same for all the entries).
- A state keeps its value until the next one: the sparks of a state are therefore emitted again at each pass (at least 5 passes
  between two sendings). Cleared when the playback time moves more than 10 s away from that of the state (`sub_5A7520`).

---

## 3. Thrown pieces (`particle`, type 12): dead in 1.255 (`sub_58FB40`, `sub_4995A0`, `sub_49C5E0`) **H**

- What the code would do: at a hit received (event class 1/7), if the car has a `particle` reaction (G + 0x10D0),
  20 GMT pieces, spread 60, speed = direction of the hit (the car's frame, normalised) + (0; 4; 0), initial
  rotation 3 × 2π ν, rotation speed 2u, ground plane + 0.03; update `sub_49E760`.
- **Why never**: G + 0x10D0 has only two writers in the whole binary, the constructor (`sub_590AF0`, 0) and the
  reset (`sub_590450`, frees then 0); `sub_4995A0` has only one caller (`sub_58FB40`, behind this test).
- A `Reaction=particle` line of a TDF: the pool is created (pass 2, `Max` × F, one GMT instance per place,
  `sub_49BC80`), updated and drawn, but **no emitter** feeds it: the emitter of the blocks handles only 0, 1, 3
  and 6 (`sub_49DB30`), and `particle` is not a global reaction. Nothing is ever visible. No installed TDF has one.
- The only trace: the preparation of the places of this pool draws, like the others, `rand() % 16` per place (§7.1).

---

## 4. `Stamps`, `Billboards`, `Cross`, `Box`: the shape of the quads (`sub_5EC0F0`, `sub_5EB920`, `sub_5C7EC0`) **H**

- "Stamps" is a **shape flag** of `Particle=` (0x10), not a ground mark: it is the default shape of the smoke
  (`Particle` absent: `Plane+Stamps+SingleSided`). The ground marks are `Deformable` (0x200).
- An internal system requires `Plane` (otherwise "Plane is the only supported type for internal particles": no pool).
  `Cross` and `Box` have no other reader. `GMTFile` (8) chooses the GMT path (`sub_5EBCB0`). `Stamps` also imposes
  `SingleSided`.
- Model quad: vertices (−½; ½; 0) uv (0; 0), (−½; −½; 0) uv (0; 1), (½; −½; 0) uv (1; 1), (½; ½; 0) uv (1; 0),
  normal (0; 1; 0); indices 0 1 2, 2 3 0 (and the back face 3 2 0, 0 2 1 without `SingleSided`); colour of the vertices =
  `Color` of the TDF (alpha 0 → 255).
- **Not deformable** (smoke…): each particle has a position, a scale (x, y, z) and a colour; at each drawing:
  - `Billboards` (has priority): rotation = the opposite of the camera's **heading** alone: an upright quad (its y stays the world's y),
    turned towards the camera around the vertical;
  - `Stamps`: rotation = the opposite of the camera's three angles, which gives exactly **the inverse of the view's
    rotation**: the quad's x follows the camera's right axis, its y the up axis (roll included);
  - neither: the particle's rotation (identity: the world's XY plane);
  - vertex = x·s_x·axis₁ + y·s_y·axis₂ + position; normal of the model unchanged; uv of the model;
  - vertex colour = colour of the particle × (rgb of `Color`, alpha = 255 × diffuse intensity of the scene's
    light) / 256, byte by byte (white and `Color` white: 254). No sorting (the engine's sorting by distance depends on a
    flag 0x40 that nothing sets).
- **Deformable**: each particle has its own four vertices (copy of the model, uv of the model), positions and colour set
  by the emitter.

### 4.1 Texture coordinates of the marks **H**

- Mark (`sub_49B1E0`), kept edge (c₀, h₀) and new edge (c₁, h₁): vertices c₀ + h₀ (0; 0), c₁ + h₁ (0; 1),
  c₁ − h₁ (1; 1), c₀ − h₀ (1; 0): v along (0 at the kept edge), u across (0 on the +h side).
- Half-width (`sub_49B390`): h = (n × d) × (half-width / ‖d‖), d the segment, **without renormalisation** (narrower
  if the normal is not perpendicular to the segment). Point of the mark: x and z of the **wheel centre**, y = ground under this
  centre (ground at most 0.1 m above) + `Overlay Height`.
- Rubber and wet band: the same function, the same uv (the trimmed u that `sub_41F720` computes are not used).
- Wall mark (`sub_499A90`): e₁ = (ref × n) normalised × ½ `Scale`.x, e₂ = (n × e₁) normalised × ½ `Scale`.y; vertices
  p + e₁ + e₂ (0; 0), p + e₁ − e₂ (0; 1), p − e₁ − e₂ (1; 1), p − e₁ + e₂ (1; 0).
- Drops and sparks (`sub_498E00`, `sub_498C40`), P the head, W the half-width, T the streak: P − W (0; 0), P + W
  (0; 1), P + W − T (1; 1), P − W − T (1; 0).

---

## 5. Flow ("Flow") (`sub_49C5E0`, `sub_4979B0`, `sub_498870`, `sub_4989D0`) **H**

- Quantities set at each creation of the pools: O = `Vehicle Flow Offset` (3.1), R = `Vehicle Flow Radius` (4.0),
  R², L = O + R, L√2.
- **Flow centre** of each car, at each frame: `FlowCenter` of the `…cockpitinfo.ini` (the car's frame,
  default (0; 0; 0)) put into the world. The cars are sorted by x + z of this centre (search of the candidates over
  [x + z − L√2; x + z + L√2], then |Δx| < L and |Δz| < L).
- **Label** of a particle (the identifier of a car, −1 none, 104 no real car): wheels (tyre
  smoke, dust, dirt): `Tire Emitter Flow` and `Smoke Flow` → 104; `Tire Emitter Flow` alone or `Smoke Flow` alone →
  the emitting car; none → −1. Engine: the same rule with `Engine Emitter Flow`. Sprays: the emitting car.
- **Smoke** (types 0 to 5, at each frame, after position and size, `sub_49D060`): label ≥ 0: with `Smoke Flow`,
  against each candidate car **except** the label's; without, against the label's car alone.
- **Sprays** (`Rainspray Flow`, `sub_49CCC0`): 1 → against the current car (that of the view); 2 → against the candidates
  except the current one; 3 → against all the candidates.
- **Deflection by a sphere** (`sub_498870`), p the position, s the size, ν the ground normal stored at the emission, F the centre:
  q = p − ½ s_x ν − (F − O ν); if ‖q‖² < R²: a = q · ν, l² = ‖q − a ν‖²; if R² − l² > 0 and k = √(R² − l²) − a > 0:
  p += k ν (x and z), m = min(½ s_x; k ν_y), s_x −= m, p_y += k ν_y − ½ m. (The particle is pushed over the sphere and
  shrinks.)
- **Sparks** (`Spark Flow`) and **drops** (`Raindrop Flow`), after the step: 1 → against the current car if |Δx| < 4
  and |Δz| < 4; 2 or 3 → against the candidates (window 4√2 on x + z) closer than 4 m, the current one only with bit 1
  (3). **Deflection by a box** (`sub_4989D0`): future position q (position + speed/32) and position p put into the car's
  frame (its reference point, its rotation, its bounding box [min; max]); if the step crosses an x plane of the
  box (entry between min.x and max.x) and q is inside the box in y and in z, p is put back into the world **on the x face nearest
  to** the middle of the step (pushed back by the distance covered beyond it), its speed unchanged.
- All the keys are 0 by default and in `xfg`: without a setting by the player, nothing in this paragraph acts.

---

## 6. Light, fog, drawing order (`spec_effets` §17.4 to §17.6, `spec_meteo` §12.11)

- `NoShade` → program `L0NOLIGHTING` (no light). Otherwise `L0NONDIRECTIONALT0` (`coreshaders.mas`,
  `VS11_NONDIRECTIONAL.VSH`): colour = vertex colour × sat(c12 + c13), c12 = ambient of the material, c13 = diffuse
  (`spec_shaders` §13.3); the material of a system is created with white ambient and diffuse, black specular and emissive
  (`sub_5D8430`): **sat(Ls·ia + Ld·id²)**, the ambient of the hour and the colour of the sun, **without** an angle factor. **H**
- **Fog**: the shader writes FOG = c9.y − c9.x × |eye → vertex|: the scene's linear radial fog, on
  all the particles (sprays, drops, smoke), `NoShade` or not. The base colour of a spray is therefore its texture ×
  light, blended towards the fog colour like the scenery. `GouraudShade` and `GlobalShadow` have no effect on an
  internal system. **H** on the shader, **M** on the fog of the internal `L0NOLIGHTING` program.
- **Mirror**: the mirror's view receives the flag 0x20 according to `Rearview Particles` (`sub_437F90`); the drawing tests this flag
  for **all** the lists of systems, marks included (`sub_6017A0`). **H**
- **Order**: a blended system (`AlphaChannel`) is filed in the list drawn **at the end of bucket 7**, after all the
  objects of the view; a system without `AlphaChannel` in the one drawn **at the start of bucket 4**; in each list, the order
  of creation; no visibility test of a system. **H**

---

## 7. Preparation, emission: details of the code (correct `spec_effets` §2.2, §4, §6)

### 7.1 Preparation of a place (`sub_498060`) **H**

Order of the readings: ν (duration), ν (A′), ν (S′), ν (D′), u (`Distrib`), ν (base alpha 214 + 40ν), ν (k_g), ν₁, ν₂, ν₃
(axis = (ν₃; ν₂; ν₁) normalised, **without rejection**; zero → (0; 1; 0)), then **subtype = rand() % 16** (the game's sequence, not
the table). For the drops (`sub_49C5E0`): 128 offsets, x = 20 ν, z = 20 × ((r & 0x1FFFF)/65,536 − 1) where r comes from
`sub_5BD2A0` (one u reading, one rand(), the clock `GetTickCount`: not reproducible), rejection outside the disc of 20 m; 16
subtypes: axis (ν₃; ν₂; ν₁) normalised without rejection, fall −24 − 3u. Index of the offsets advanced **before** the reading.

### 7.2 Emission **H**

- Counter of the factor g: **incremented before** the reading (first puff: g[1] = 6.1, not g[0]).
- Wheels (`sub_49DB30`), for each sub-step and each reaction of the block in order: the spacing test (|Δt|, Δd²) and
  the update of the last emission come before the emission; a second reaction of the same type in the same sub-step
  therefore always fails; the date is updated even if the pool is empty.
- Start: offset (0.25 ν; 0; 0.25 ν) (x then z), speed 0.1 v (y included), then in the particle u (alpha) before the
  ground probe (ground at most **0.25 m** above the point).
- Spray (`sub_498480`): offset (0.25 ν; 0; 0.25 ν) made by the caller, **then** `OffsetVel` along the speed,
  ground probe (0.25 m) **at this point**, then u (alpha); speed 0.1 v; ‖v‖ kept.
- Point of the engine: middle of the rear axle **+ `EngineEmission`** of the engine file ("where flames and smoke are
  emitted (relative to ref frame at rear axle)", default (0; 0.6; 0)); player (`sub_578840`) and AI (+0x3820,
  `sub_5A1630`). **H** (§3.1 of `spec_effets` forgot the offset).

### 7.3 Wet marks (`sub_49B1E0`, `sub_499E00`) **H**

The factor of each end is the **low byte** of the edge's colour (always 0xFF) / 254 = 1.0039: the wet mark
starts **opaque** (alpha 255 at the new end, 254 × (1.0039 − dt_frame/`Duration`) clamped to 1 at the kept end) and fades
linearly: alpha = round(254 × (a − age/`Duration`)), 0 beyond; W only decides whether it is laid. (The game
probably meant the high byte; this is the behaviour.)

### 7.4 Rubber and wet band (`sub_41FBB0`, `sub_41F720`) **H**

- Alpha of an end = **truncation** of 254 × `wp_galpha`. The test that was to set aside the segments with two zero ends is
  always true: **every segment is created** (invisible when both alphas are zero).
- Edge: centre and half-width (perpendicular × ½ width); probe at the centre (ground at most 1 m above); if the − side
  has no ground, width −0.25 and centre +0.125 (the + side stays in place), until ground is found; then the same for
  the + side (centre −0.125); y = max(ground at the centre; mean of the grounds of the two sides) + `GrooveHeightOffset` +
  `Overlay Height`; the half-width takes y = (ground⁺ − ground⁻)/2 (both edges follow the slope across). Centre without ground:
  nothing is adjusted (height of the waypoint, without the offsets).

---

## 8. Various findings

- `WallSkidThresh` missing from the damage file: the threshold is **FLT_MAX** (initialisation `sub_5A8B60`): no wall
  mark. **H**
- DISPLAY preset **Auto** (`sub_458600`): preset max(3; min(a + 1; b + 1)) then `Texture Detail` = b,
  `Track Detail` = a, `Player Detail` = a, `Opponent Detail` and `Pitcrew Detail` = max(a − 1; 0), a and b two levels of the
  machine (`dword_AAD7AC`, `dword_AAD7B0`). **No writer** in the binary: they are −1 (initial data). Auto =
  **High**, then the first four settings clamped to their minimum (−1 → 0) and the last two to 0: all at their
  minimum. **H** (Corrected on 22 November 2026: the two words are `ObjDetail` and `TexDetail` of `Config.ini`, defaults 1 and 1, read
  by the game; with the installed `Config.ini`, Auto gives High, then `Texture Detail` 1, `Track Detail` 1, `Player Detail`
  1, `Opponent Detail` and `Pitcrew Detail` 0; `spec_affichage_restes.md` §3.2.)
- Last picture of the backfire (`spec_effets` §17.1): reread in `sub_5D0950`: a picture is set only if its
  number is lower than the number of pictures of the stage: **H**.
- `BACKFIRE<Upnumber>` of the AE86 (§17.2): in a race, `UPNUMBER` (comparison ignoring case) writes nothing outside the showroom:
  the name is exactly `BACKFIRE` (`sub_58C300`). **H**. The port does the same (`spin.c`).
- Mark integer (§17.8): its only reader is the compact state (2 bits, §2.1), which gives it back at the decoding. No
  visible effect. **H**
- Point of the AI's engine and +0x295C (§17.10): +0x3820 = middle of the rear axle + `EngineEmission`; +0x295C is
  indeed the oil temperature (compared with the threshold +0x29EC in `sub_577A50`). **H**

---

## 9. What stays out of reach (proven)

- The z of the drops' offsets (§7.1) mixes in the clock `GetTickCount`: the game's exact value is not reproducible;
  only the law (uniform) and the draws consumed (one u reading, one `rand()`) are.
- Thrown pieces: nothing to port (§3).

---

## 10. For the port

| Point | Before | According to this note |
|---|---|---|
| Contact sparks | contact C, ½ w_t; not between cars | end of the feeler; ½ u (+ u_B); `BodySparks` of both |
| Floor of the AI | absent | §1.2 (H_av, H_ar; side by rand % 2) |
| Rim | absent | §1.2, §1.3 |
| Replay | 6 bytes per pass, the port's event, no sparks | 16 bytes, class 1/2, rate of §2.3, sparks |
| `particle` | not ported | nothing (dead); draws of the places |
| Flow | read, without effect | §5 |
| Shape | facing the camera without roll for all | `Stamps` / `Billboards` / `Plane` of §4; `Box`, `Cross` alone: nothing |
| Colour | `Color` on everything | `Color` × 255/256 on the non-deformable ones; white on the deformable ones |
| Light | ambient + sun × height | sat(ambient + sun) |
| Order | bucket 5 | end of bucket 7 (blended), start of bucket 4 (opaque) |
| uv | tyre marks, wall, streaks reversed | §4.1 |
| Tyre marks | contact point, normalised half-width | wheel centre, (n × d) × h/‖d‖ |
| Wet marks | 63.5 W then /127 | §7.3 |
| Rubber | symmetric trimming, probe +2 m, rounding | §7.4 |
| Emission | g after the reading; several reactions of one type | §7.2 |
| Engine | middle of the rear axle | + `EngineEmission` |
| `WallSkidThresh` missing | 3,000 | no mark (FLT_MAX) |
| Auto | High | High then the five details at their minimum |

---

## 11. Corrections to the existing notes

- `spec_effets.md` §3.1 (point of the engine) and §3.2: + `EngineEmission` (§7.2). §3.2: the rear of the AI's floor tests
  no material. §8.1: point = wheel centre, half-width not renormalised. §8.3: wet marks of §7.3. §9:
  `WallSkidThresh` missing → FLT_MAX. §10.1: speed of the contacts = ½ u (+ u_B), threshold on w_t; table of §1.2; places
  0–12 = feelers, 13–24 = floor, 25–28 = wheels. §11.1: §7.4. §12: §3. §13: §5. §2.2: §7.1 (axis, rand % 16). §4: §7.2.
  §17: points 1 to 15 resolved in §1 to §8 (15: FLT_MAX; 12: Auto).
- `spec_contact.md` §10.1: "half the sum of the tangential speeds": they are the **full** speeds of the
  two cars at the point (+0x54); the threshold is on the relative tangential speed (+0x48).
- `spec_meteo.md` §4.1: offsets and axes of §7.1; §12.11: resolved in §6.
