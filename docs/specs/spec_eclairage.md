# Clean-room specification — Lighting of the scene and at night: lights of the SCN, omni lights, night lamps, NIGHT_ materials, lighting registers of the shaders (rFactor 1.255)

Behaviour note (16 November 2026), IDA copy `p2_g1` (outputs `g1_*.txt`, outside the repository). Sources: the exe
(1.255), the player's files (`coreshaders.mas`: GFX, VSH, PSH read to know how the game uses each
register; SCN, GMT of the tracks and of the cars, RallyWorld included). The addresses `sub_xxxxxx` are only landmarks.
Nothing here copies the exe's code or the text of a shader: everything is described in our own words.

Certainties: **H** seen in the exe or the files; **M** deduced from several clues; **B** hypothesis.

Neighbouring notes (not modified, references): `spec_shaders.md` §3 (notations), §5.4 (omni, old summary), §13 (registers,
light block); `spec_meteo.md` §2.3 (hour of the day, brightness, day / night switch); `spec_circuits.md` §1.6
(VisGroups 512 / 1024), §1.9 (lights); `spec_ombres.md` §6.5, §7 (`sub_5D5890`, the night of the shadows);
`spec_phares.md` §8 (no light on the cars).

---

## 0. The essentials

1. The reader of the SCN takes every light: directional, omni, spot, volume. **Only the omni lights light anything**
   besides the sun: the spots are read but no installed shader computes them and no object receives a
   list of spots; the volumes are of no use to the drawing. **H**
2. An omni lights **per vertex**, in the material's vertex shader, an object whose mesh carries the GMT flag
   **0x4000000** ("receives the omni lights", set by the exporter: 4,132 track meshes out of 6,016, most of the pieces of
   cars): contribution = root(N·l) × colour × Intensity² × (1 − d / range), if d < range and N·l > 0 (without the root in
   DX7). **H**
3. Each instance has **its list of lights** (6 at most): the active omni lights whose sphere (range) touches the sphere of the
   mesh; beyond 6, the 6 nearest its centre. The list is remade **at each view**, for each visible mesh
   of the instance, and the instance's last visible mesh wins for all its meshes. **H**
4. **When the scene has no active omni**, none of this is done; **as soon as it has one**, all the DX7 / DX8 materials
   switch to their second pass (the "Omni" variant of their shader), even far from the lights. **H**
5. The **night lamps**: any light whose name starts with `NIGHTLIGHT` comes on when the sun's brightness falls
   below `NightLightThreshold` (GDB, 0.825) and goes off above it, with delays per lamp and a **tube flicker** when
   it comes on; the instance `NIGHTLIGHT<rest>GLOW` (the glow) is shown or hidden with it. The other omni lights (the
   `TunnelLight` of Sardian Heights) stay on day and night. **H**
6. **`NIGHT_` materials** (a name that *contains* `NIGHT_`, ignoring case): white emissive when the sun is below the horizon,
   black above; installed: Jacksonville only (8 materials of signs). **H**
7. `Intensity` of a directional light multiplies the materials' light block (ambient × I, diffuse × I²,
   specular × I); installed: I = 1.1 on three RallyWorld tracks (Targa Florio, Puecharnal). **H**
8. The **day factor J** touches only the sky and the clouds (`SKYBOXI`, `CLOUDS…`): no material of the scene.
   (work item g2, `spec_meteo.md` §2.4). **H**

---

## 1. The lights of the SCN (`sub_5DEA20`, `sub_5EEA10`, `sub_5EE360`) **H**

### 1.1 Reading

Block `Light=<name> { … }`, flat or inside an instance. The lines of the SCN are **put in upper case** by the reader
(`sub_5DD7A0`): names and values are compared in upper case (`Nightlight01` of Lienz becomes `NIGHTLIGHT01`).

| Key | Reading | Default |
|---|---|---|
| `Type` | `DIRECTIONAL` (2), `OMNI` (3), `VOLUME` (4), `SPOT` (5); anything else: the light is not created | — |
| `Pos` | position (omni, spot, volume) | 0 |
| `Dir` | direction (directional, spot) | 0 |
| `Color` | three integers 0-255, stored /255 in the light's "diffuse" colour | 0 |
| `Range=(a, b)` | **b = range**; a read, never used | 100 m |
| `Attenuate` | read as text, **never used** | — |
| `Hotspot` | degrees → radians, angle of a spot's cone | — |
| `Intensity` | one number; stored in the **three** intensities (ambient, diffuse, specular) | 1 |
| `Active` | `TRUE` / `FALSE` | true |
| `CastShadow` | volume only | false |
| `Moveable` | flag 0x80 of the light (§2.3) | false |
| `Plane0` to `Plane5` | volume only | — |

- Name kept on 15 characters.
- A light inside an instance is attached to it: its world position follows the instance's transformation (the
  position read is in the instance's frame). No installed light is inside an instance.
- The scene starts with a directional `DefaultDirLight`; the first directional of the SCN replaces it. The
  scene's light of index 0 is the one the hour of the day drives (colour, direction) and the one of the materials'
  light block. **M** (all the installed SCN declare their directional first).
- Switching on (`sub_5EE3D0`) keeps counts per type in the scene; for an omni, the count of the **active
  omni lights** (+844) that the drawing consults (§3).

### 1.2 Installed content

| Type | GameData | RallyWorld |
|---|---|---|
| directional | 37 SCN (one each), without `Intensity` | one per SCN; `Intensity=1.1`: Targa Florio (3 SCN), Puecharnal |
| omni | Jacksonville 47, Joesville 25, Lienz (6 SCN) 46, Mills 16 to 29, Orchard Lake 27 / 29, Sardian Heights 32 / 48 (of which 16 `TunnelLight`), Toban 25 / 38 | Hc001 69, Stenth Gravel 43, Peyregrosse 24, Rallye de Suède SS4 21, Appennino 14, Loughries 12, then 1 to 4; 75 SCN have a single `NightLight00` of range 1 m "to light the lights of the town on the horizon" (its glow) |
| spot, volume | none | none |

All the installed omni lights are `Active=True`, without `Moveable`, flat (outside any instance); their name starts with
`NIGHTLIGHT` except the 16 `TunnelLight` of Sardian Heights Long. `Intensity` 1 to 1.2.

---

## 2. Who receives the omni lights (`sub_5EA9E0`, `sub_5EA750`, `sub_5EE690`) **H**

### 2.1 The mesh's flag

- A mesh receives the omni lights if it carries the flag **0x4000000** in its GMT flag word (byte 4 of the file, read
  as it is). It is a choice of the exporter, not of the engine: 4,132 track meshes out of 6,016 (GameData), 1,683 out of
  1,817 pieces of cars (GameData), 1,714 out of 1,959 (RallyWorld).
- The mesh's sphere is the file's: radius at byte 8, centre at byte 0xCC (the mesh's frame), put
  in the world by the instance's transformation. (Checked: the radius is exactly the largest distance from a
  vertex to the centre.)

### 2.2 An instance's list

In the culling walk of each view (main view, mirror), for each active and visible instance, mesh
by mesh in the instance's order:

1. the mesh is tested against the view (`sub_5D3750`); hidden (flag 0x200) or out of view: skipped;
2. **if the scene has at least one active omni and the mesh carries 0x4000000**, the **instance**'s list is
   remade from the sphere of **this mesh**:
   - candidates: the active omni lights (in the order of the scene's list, the order of the SCN) with d² ≤ (range + radius)²,
     d the distance from the light to the mesh's centre; a `Moveable` light has its d² increased by 1,000,000;
   - if more than 6: sorted by increasing d² (quicksort, order of ties not guaranteed), the first 6;
   - otherwise: the scene's order, without sorting;
3. then the mesh is filed for the drawing.

The list therefore belongs to the instance, and the drawing reads it **after** the whole walk: all the meshes of an
instance are lit by the list of the instance's **last visible mesh** (with 0x4000000) in this view.
Installed: a single track has instances with several lit meshes, Jacksonville (43: `PitboxNN` + `GarageToolsNN`,
different lists: the pit box takes the tools' list when they are visible).

### 2.3 A misleading name

The list's "range" is the light's sphere (range) against the mesh's; the lighting of a vertex is
then judged at the vertex (§4). An omni in the list may light no vertex.

### 2.4 Cars and moving objects

The cars and the moving objects are instances of the same scene: same rule, with their sphere of the moment. The
headlights add no light (`spec_phares.md` §8).

---

## 3. The lighting registers (`sub_5F8990`, `sub_5F8260`, `sub_5F8490`, `sub_5F6C10`, `sub_5F7920`) **H**

### 3.1 When

At each group of materials drawn, for a pass whose set of vertex constants contains `OmniLight` (0x20),
**only if the scene has at least one active omni**:

- mesh with 0x4000000 → the lights of its instance's list (§3.2);
- mesh with 0x2000000 → the spots' registers (§3.4);
- otherwise → "no light": DX9 i0 = (0, 0, 1, 0); DX8 / DX7 c72 to c79 and c84 to c91 set to zero (only once as long
  as nothing has changed them: an indicator avoids rewriting them).

At the start of each view (`sub_5F7920`), at the DX9 level and **only if the scene has no active omni**, i0 = (0, 0, 1,
0). With active omni lights, i0 is not reset at the start of the view: it keeps the value of the last drawing that wrote it.

### 3.2 What is written for a list of n lights (n ≤ 6)

For light i of the list (colour C in 0..1, intensity I of the light, range R, world position P):

- **c(72 + i)** = (P.x, P.y, P.z, R²);
- **c(B + i)** = (C.r × I², C.g × I², C.b × I², 1 / R), B = **136** for a DX9 shader, **84** for a DX8 / DX7 shader;
- DX9: integer **i0 = (n, 0, 1, 0)** (`SetVertexShaderConstantI`): number of turns of the shaders' loop; the
  registers beyond n are not cleared;
- DX8 / DX7: no integer; the registers 72 + n to 79 and B + n to B + 7 are set to zero (a light of zero range²
  lights nothing).

C × I²: the light's colour is already multiplied by its intensity, then once more (like the sun's diffuse,
`spec_shaders.md` §13.3).

### 3.3 Integer and boolean registers

The engine writes **no** boolean register (neither vertex nor pixel) and no integer pixel register; the only
integer register written is the vertex's **i0** (`SetVertexShaderConstantI`, three callers: §3.1, §3.2). A mod shader
that declares other `i` or `b` registers reads 0 (Direct3D's initial value). **H** (search of the device's
calls at the offsets of the six constant functions: only the vertex and pixel F functions and the vertex I function
are called.)

### 3.4 The spots

A mesh with the flag 0x2000000 would receive c72 to c95: (P, R²), (C × I², 1/R) and (direction, cos(angle / 2)) for 8
spots. **No caller ever fills an instance's list of spots** (only the omni lights have a builder of
list, §2.2); the installed DX9 shaders have their spot code in a comment; the `SPOT` variants of the DX7 /
DX8 shaders are taken by no pass of the GFX. **The spots light nothing in 1.255.** None is installed.

### 3.5 The shaders that read without writing

The shaders whose vertex shader contains the omni loop but whose constant set does not have `OmniLight`
read the registers left by the previous drawing: `L2DiffuseT0lerpT1VertexAlpha` (DX9), the second pass of
`L0SpecularMapT0` (DX7, constants `Default`). What the previous drawing left depends on the exact order of the engine's
calls: **impossible to reproduce** outside the engine (no installed lit mesh takes them, surveyed on the 20
SCN with omni lights of GameData).

---

## 4. What the shaders do with the omni lights (the player's files, `coreshaders.mas`) **H**

Notations of `spec_shaders.md` §3; N the vertex's normal in the world (the file's normal × world, not renormalised),
l the unit vector from the vertex to the light, d the distance.

### 4.1 DX9 (`VS20_*`, `PS20_*`)

- At the vertex: O = Σ over the n lights of the list, if d² < R² and N·l > 0, of root(N·l) × C I² × (1 − d / R);
  O.a = 0. Then **× 0.5** in the vertex shaders of the families with specular (`blinnSpec`, `blinnSpecMap`,
  `blinnCmapSpec`, `blinnCmapSpecMap`, `blinnBumpSpecMap`, `blinnBumpCmapSpecMap`, `twoTonePaint`); not divided in
  `blinnDiffuse`, `blinnBump`, `blinnCmap`, `blinnBumpCmap`.
- O comes out in `COLOR1`: **clamped to [0; 1]** per component (colour register of a `vs_2_0`).
- At the pixel: **D = sat(sat(N·L) × Cdir + Camb + O)** in all the lit families.
- Specular:
  - form 1, `SpecularMap…`, `BumpSpecMap…`: S = sat(sp × Cspec + O) × map S;
  - form 2, `Specular…`, `CmapSpec…`, `CmapSpecMap…`, `BumpCmapSpecMap…`: S = sat(sp + O) × Cspec (× map S or
    T0.a depending on the family);
  - `BumpSpecT0`: computed, not added (unchanged).
- `BumpSpecMap…` only: O.a = 1 as soon as the list has at least one light (even out of range of this vertex); the colour
  becomes (D + S − D × S × O.a) × V instead of (D + S) × V ("add smooth"); with O.a = 1, the diffuse's alpha is 1.
- Families without omni: `L2DiffuseTexModT0`, `L2DiffuseT0lerpT1`, `L2DiffuseTexModT0lerpT1` (`vs20_noShade`), the shadows,
  the projections. `L2DiffuseT0lerpT1VertexAlpha`: §3.5.

### 4.2 DX8 (`VS11_blinn*` + `PS11_*Omni`, second pass)

- At the vertex: same contribution (root, ≤ 6 lights read in c72-c77 and c84-c89), × 0.5 in `blinnSpec`, `blinnSpecMap`,
  `blinnCmapSpec`; O.a = the vertex's alpha (0 in `blinnCmapSpec`).
- At the pixel: D.rgb = sat(D.rgb + O.rgb) after the usual D (equivalent to the DX9 form since O ≥ 0); speculars:
  sat(sp × Cspec + O). Several files with four maps (`…T0T1T2T3`, `…T0xT1T2T3`, etc.) and `BumpSpecMapT0`
  add by mistake the **vertex colour** (v0) instead of the omni.

### 4.3 DX7 (`VS11_gouraud*`, second pass)

Vertex colour = sat(sat(N·L) × Cdir + Camb) × V **+ O**, with O without the root (N·l), read on 7 registers (the 7th
always zero), then clamped (register `COLOR0`); **alpha = the vertex's alpha** (the first pass gives Camb.a × V.a).
Then the fixed stages as in the first pass.

### 4.4 Choice of the pass (`sub_601C50`, `sub_5F72C0`)

A DX7 / DX8 shader has two passes in the installed GFX (the second: variant `…Omni…`). **Only one is drawn**:
the first if the scene has **no active omni**, otherwise **the last** (the omni variant), for **all** the objects of
the scene, whether they have lights or not (without a list: registers at zero, O = 0, but the DX7 alpha changes, §4.3). The
installed DX9 shaders have only one pass: the loop runs there with n = 0.

### 4.5 At the player's level of detail (ShaderLevel 3)

Materials of the installed lit meshes (GameData, 20 SCN with omni lights): `L2BumpSpecMapT0`, `L2DiffuseT0`,
`L2SpecularMapT0`, `L2SpecularMapT0xT1T2`, `L2BumpT0`, `L2CmapAddAlphaReflectT0`, `L2BumpCmapSpecMapAddAlphaReflectT0`,
`L2SpecularT0`, `L2DiffuseT0xT1T2`, `L2CmapT0`, `L2BumpCmapAddAlphaReflectT0`; through `UseVertex…`: `L0DiffuseT0`
(Jacksonville, Sardian Heights), `L1DiffuseT0` (Joesville), `L1CmapAddAlphaReflectT0` (Lienz), `L0NoLightingT0` (one
pass).

---

## 5. Night lamps (`sub_5C3C80`, at each frame) **H**

- State of the scene: `on` (+32, −1 at the start of each session), date of the last stable state (+36, −64 s at the start of
  the session), threshold T = `NightLightThreshold` (+40, default 0.825), brightness b (+16) = ‖directional colour of the hour‖ / 255
  (value of the previous frame: it is recomputed further on in the same function).
- Wanted: on if T > b. Clock: the session's time (the replay's in replay playback), without the time scale.
- As long as the wanted state equals the stable state, the stable date follows the clock. Otherwise, e = clock − stable date, and for
  each light of the scene whose name starts with `NIGHTLIGHT` (in the scene's order; the others are skipped
  without counting):
  - its rank k among them gives a delay δ = table[(k + 1) mod 8], table = (0; 2.3; 1.3; 4.4; 0.8; 2.6; 4.0;
    2.0) seconds;
  - **going off**: on as long as e ≤ δ, off afterwards;
  - **coming on**: one flicker pattern per lamp, cycling through three patterns (B, C, A, B, C, A… for the lamps
    1, 2, 3, 4…); a pattern (t0, t1, t2, t3, t4) = A (0.6; 0.5; 0.4; 0.1; 0), B (0.65; 0.5; 0.35; 0.05; 0), C (0.55;
    0.5; 0.3; 0.15; 0); with u = e − δ: off if u ≤ 0, on over ]0; t3], off over ]t3; t2], on over
    ]t2; t1], off over ]t1; t0], on beyond t0;
  - the light is put in this state (count of the active omni lights kept, §1.1); if an instance `NIGHTLIGHT<rest>GLOW`
    exists (rest = the name after `NIGHTLIGHT`, searched in the whole scene), it is shown with its children when
    the lamp is on, hidden (and its children with it) otherwise.
- When all the lamps have passed their delay, the wanted state becomes the stable state.
- At the start of a session (state −1, date −64 s), e ≥ 64 s: all the lamps take the wanted state from the first frame.
- Installed glows: `NightLightNNGlow` (Joesville, Lienz, Mills, Orchard Lake, Sardian Heights, Toban, and 75 SCN of
  RallyWorld for the lights of the town on the horizon, under `SKYBOXI`).

## 6. `NIGHT_` materials and the day / night switch (`sub_5C6860` at the start of the session, `sub_5C3C80`) **H**

- At the start of each session, the list of the loaded materials whose name **contains** `NIGHT_` (comparison ignoring
  case, anywhere in the name) is made.
- At the switch to night (sun height s ≤ 0) and at the start of a night session: the emissive of each = white (1, 1, 1); at
  the switch to day (s > 0) and at the start of a day session: black. The materials' light block is then remade
  (`spec_shaders.md` §13.3: ambient = min(1; A × Ls + E) → **white**: the material is drawn at the full colour of its
  texture, without visible light from the sun).
- At the same switch: VisGroups 512 / 1024 (`spec_circuits.md` §1.6, ported), "blob only" shadows (`spec_ombres.md`,
  `sub_5D5890`), headlights of the AI (`spec_phares.md`).
- Installed: Jacksonville only (`NIGHT_SYNERGYSIGNS`, `NIGHT_SYNERGYREVERSE`, `NIGHT_CEILINGTILE`,
  `NIGHT_LOGO_JCKSPDWY01`, `NIGHT_SCORETOWER_TOPPER`, `NIGHT_SCORETOWER_BANNER`, `NIGHT_TIRE_SAFETY02`,
  `NIGHT_FUELDEPOTTOPPER`, emissive 0 in the file).

## 7. Intensity of the directional light (`sub_5C8E30`, `sub_5C8FF0`, `sub_5C90E0`) **H**

With I the `Intensity` of the first directional (ia = id = is = I) and the material bits of `spec_shaders.md`
§13.3: ambient = min(1; A′ × Ls × I + E′); diffuse = D′ × Ld × I²; specular = S′ × Ld × I. The hour of the day changes the
light's colour, not its intensity. The brightness (§5, headlights of the AI) is taken on the colour alone.

## 8. Day factor J (`sub_5C22A0`) **H**

J (ramp 4:00-6:00, 1 from 6:00 to 18:00, ramp 18:00-20:00) sets to the grey 255 J the material colour of the instances of the sky and
of the clouds only (up to 16: `SKYBOXI`, a second instance of the sky, the lists `CLOUDSNY…`, `CLOUDRNY…`).
**No other material of the scene.** Ported by work item g2 (sky).

## 9. Mod registers: c11, the pixel's c4 **H**

- **c11** (vertex) is written only by a shadow projection "with direction" (`sub_5F80A0`, third argument):
  the projector's direction (0, 0, −1) turned into the world by its orientation; `.w` never written (0). A shader that
  reads c11 without being a projection (the `…TexMod…`: UV offset) reads 0 before the first shadow projection of the
  run, then the direction of the last one (the engine's order). The same projection also writes c16-c19 (its texture
  matrix) and c20-c23, c24-c27, c28-c31 (`spec_ombres.md`).
- **Pixel c4** (`sub_5F6F30`): a global register written only when a value changes: `.w` = percentage of
  the reflection stage (or of the `Lerp` stage) if the shader has `CubeMapBlend`; `.z` = a field (byte 140 of the stage in
  memory) of the **BumpMap** stage if the shader has `BumpScale`; `.y` = a field (byte 144) of the **ReflectionMap** stage
  if the shader has `RefEnhance` (0x800000); `.x` never written (0). A shader without these sets reads what the last one
  left. Installed: `.z` is read only by `L2BumpSpecMapLerpT0` (no installed material) and the `LERP` variants of the
  RallyWorld shaders (not defined in their GFX); `.y` by no shader.

## 10. Cost

Per lit object: 6 lights at most per vertex; the list per instance and per view (sphere tests against ≤ 70
lights). The lit vertices are many: 302,000 out of 559,000 at Lienz 24H, 299,000 out of 464,000 at Toban Long 24.

## 11. IDA landmarks

| Landmark | Role |
|---|---|
| `sub_5DEA20` | block `Light=` of the SCN |
| `sub_5EEA10`, `sub_5EE360`, `sub_5EE060` | creation, default values, name of a light |
| `sub_5EE3D0` | switch on / off (counts per type of the scene) |
| `sub_5EA750`, `sub_5EE690` | an instance's omni list, at the culling |
| `sub_5F8990`, `sub_5F8260`, `sub_5F8490`, `sub_5F6C10` | omni registers, "none", spots |
| `sub_5F7920` | registers of a view (i0 without omni) |
| `sub_601C50`, `sub_5F72C0` | passes drawn (the last one with omni) |
| `sub_5C3C80` | `NIGHTLIGHT` lamps and glows, day / night switch, `NIGHT_` |
| `sub_5C6860` | start of the session: threshold, `NIGHT_` list, initial state |
| `sub_5D7D50` | colour of a material (4 = emissive) |
| `sub_5C22A0` | day factor J (sky, clouds) |
| `sub_5F80A0`, `sub_5F6F30` | c11 of a shadow projection; the pixel's c4 |
