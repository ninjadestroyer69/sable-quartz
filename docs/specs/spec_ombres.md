# Clean-room specification — Shadows (rFactor 1.255)

Reading of 15 November 2026 on the copy `p1_pneu\rf.i64` (database closed without saving, `q.py` in `DBFL_KILL`; raw outputs `p1_pneu\sh01.txt` to `sh31.txt`) and on the player's files, read only (SCN, GEN, GDB, PLR, `coreshaders.mas`: `SHADOW.GFX` and its programs `VS11_SHADOW*`, `PS11_SHADOW*`, `PS20_SHADOWPROJECT`). Everything is written in my own words; the `sub_XXXXXX`, addresses and offsets are only **landmarks**. Certainty: **H** high (read in the code and cross-checked), **M** medium (read, a part of the path not followed or a meaning deduced), **B** low (deduced).

Neighbouring notes, **completed or corrected here**: `spec_shaders.md` §5.7 (shadows: "Ambient" = fixed blob, confirmed; the formula of the strength is in §6.4 here), `spec_perf.md` §3.5 and §3.6 (categories of `Shadows`: established in §2 here; sizes of the cache: corrected in §2.3), `spec_pc_video.md` §5.2 and §9.5 (`Shadow Updates`, `Sky Update Frames`: confirmed in §5), `spec_circuits.md` §1.4 and §2.2 (keys: confirmed and specified in §1), `spec_meteo.md` §2.3 (direction and intensity of the shadows: §7 here), `spec_modeles_voiture.md` §3.4 and §3.8 (`ShadowObject`, cockpit: §8 here), `spec_phares.md` §6 (the same "projector" object carries the beams and the shadows; common geometry, §3.2 here), `spec_cameras.md` §5.2 (`Shadows In TV Cockpit`).

---

## 0. The essentials

1. **Technique: one shadow map per object, projected.** Each mesh declared `ShadowCaster` or `ShadowObject` receives a **projector** (the same engine object as the headlights). Its "camera" is placed at **5,000 m** from the centre of the mesh, on the sun's side, and looks in the direction of the light; the aperture covers only the mesh (half-width 1.3·R at the centre, R = radius of the mesh). The mesh is drawn in it **as a silhouette** (alpha 1, black colour) into a **small texture** (the size written after the mode, 32 to 2,048). This map is then **projected** onto the receiving meshes (`ShadowReceiver=True`), which are **drawn again** with a shadow program: black, alpha = coverage × strength, blend `SRCALPHA / INVSRCALPHA`. Neither shadow volume nor depth map (the "FP" depth variants exist in the files but are chosen only for a shader level that the game does not use with these flags, §10.3). **H**
2. **Who casts**: the category follows the **instance**: a non-moving instance gives a **fixed** ("static") shadow, a `Moveable=True` instance (cars, cones, free objects) a **moving** shadow. The word `Static`/`Dynamic`/`True` of the file does not change the category: `Dynamic` only says that the shadow **also falls on the moving objects**: a fixed shadow on the cars with `Shadows` = 4, and in the showroom the car's shadow on the floor and on the car itself (§2.4); without it, neither. **H**
3. **`Shadows` (PLR, 0..4)**: 0 nothing; 1 fixed shadows; 2 moving shadows; 3 both; 4 both, and the cars **receive** the `Dynamic` fixed shadows. On a track, the shadows of the cars **never** fall on a car (neither its own, nor another), at any level. The **showroom** has its own scene, loaded with all the shadows and the blur, whatever the PLR (§2.4). **H**
4. **Strength**: alpha = coverage × I × luminance(sun colour − ambient colour), I = intensity of the hour (1, or |sin h|/sin h_min below the minimal angle `ShadowMinSunAngle`). In full daylight at Brianza: 0.65 (the shadows remove 65 % of the receiver's light). **H**
5. **Cars**: the body casts through a dedicated shadow mesh (`ShadowObject`, never drawn: `hammer_vshad.gmt`, `Form_shad.gmt`), into which the projectors of its parts (wheels, wings, debris) are **merged**: a single map per car. A **fixed blob** (5th value, `ham_undershadow.tga`) is added under the car, projected along **the car's vertical axis** (not the sun); **at night**, only the blob remains. **H**
6. **Update**: a moving map is redone **at each frame** where it is visible; a fixed map is made once (all of them at the first frame of the scene), then redone only when the sun has "moved", that is **one frame out of `Sky Update Frames`** (150), at most **`Shadow Updates`** (8) fixed maps per frame. **H**
7. **Where**: the shadow pass comes **in bucket 7**, after all the opaque and transparent buckets 0 to 6 and before the last transparent ones (bucket 7) and the beams. **Never in the mirror.** Range: `MaxShadowRange` of the SCN (350 m by default) and the `LODOut` of the shadow mesh, each × the view's LOD multiplier. **H**
8. **`Shadow Blur`**: adds a blur of 5 reads in a cross (± 1 texel), only for the maps of at most a threshold size (1,024, or 128 / 256 / 512 with `Shadow Cache` according to `Texture Detail`). **`Shadow Cache`** (active by default): the **moving** maps come from a pool of 4 sizes by bands of distance to the camera; the fixed maps keep their size. **H**
9. **Cockpit**: in the cockpit view, the body of one's own car (hidden) still casts its shadow if `Shadows` ≥ 3; with 1 or 2, none. Outside and in TV cockpit, from `Shadows` ≥ 2. The cockpit receives the shadow of its own car at no level (rule 3), but it receives the `Dynamic` fixed shadows at `Shadows` = 4 (posts, signs). **H**

---

## 1. The keys of the files

### 1.1 `MeshFile` line of an instance (track SCN, car GEN; `sub_5DFD30`) **H**

| Key | Reading | Effect |
|---|---|---|
| `ShadowCaster=(mode, kind, l, h[, tex])` | mode `TRUE`, `STATIC` or `DYNAMIC` (otherwise the key is ignored); kind `SOLID` or `TEXTURE`; l, h integers; tex a texture name | the mesh, **drawn normally**, casts a shadow |
| `ShadowObject=(mode, kind, l, h[, tex])` | the same | the mesh is a **shadow object**: it casts and is **never drawn** (flag 0x200) |
| `ShadowReceiver=TRUE` | the second word (`TRUE, Texture`) is read into another variable than the one tested: the "texture" variant is never taken (an error of the game) | the mesh receives the shadows |

- The keys are looked up ignoring case; the words are compared in capitals (the reader puts the values in capitals).
- **A mesh not drawn still casts** (read again on 27 November 2026 in `sub_5DFD30`, `sub_5D5400`, `sub_6021B0`; the
  user's picture of the real game's showroom, RallyWorld's Touareg RAID with its shadow): `Render=` / `Visible=` other
  than `TRUE` on the line set the mesh's flag 0x1000000 (not drawn in the views), and the reader then makes the
  projector of a `ShadowCaster` or a `ShadowObject` on the same line without looking at that flag; the map is drawn from
  the projector's mesh (`sub_6021B0`) without testing it, nor the instance's `Render=` flag (0x40000): only an inactive
  instance (0x20000, the display modes) or a mesh out of its LOD stops it (§3.3). A `Render=False ShadowCaster` is
  therefore a shadow object in all but its flag 0x200. Installed GENs (27 November 2026): 618 spinner GENs (617
  `ShadowCaster`, 1 `ShadowObject`: RallyWorld's and the NSC's showroom bodies, the Touareg's `TOUAREG_SHADOW.gmt`) and
  640 race GENs (620 `ShadowObject`, RallyWorld's and the rF3's `F3_bodyshad.gmt`; 30 `ShadowCaster`, RallyWorld's 135i,
  BMW X6, Eclipse, G37, 240, 635M, 75 Turbo, 944, Supras…) write their car's shadow so.
- `l` and `h`: size of the map in texels; 0 → 64. The map is reduced (half by half) only if it exceeds the maximal texture size of the graphics card; `Texture Detail` does not change it (the reduction by the detail is done by mip levels, and the map has only one). **H**
- Kind `TEXTURE`: the silhouette takes the **alpha of the base texture** of the mesh (fences, trees); `SOLID`: alpha 1 everywhere. **H**
- `tex`: the **fixed blob** ("ambient shadow"), loaded as a texture; it is taken only if the projector was created (category rule, §1.2). **H**

### 1.2 The category (creation rule) **H**

The scene carries four bits coming from `Shadows` at the loading of the track (§2.1): 0x10000 "fixed shadows", 0x20000 "moving shadows", 0x40000 and 0x80000 "moving receivers". For a `ShadowCaster` or a `ShadowObject`:

- if (fixed shadows allowed **and** instance **not** `Moveable`) **or** (moving shadows allowed **and** instance `Moveable`): the projector is created (and, for a `ShadowObject`, the mesh becomes a shadow object);
- otherwise, for a `ShadowObject`: `CollTarget=True` → hidden, kept for the collision; otherwise **removed** from the instance; if the instance has no mesh left, it disappears without a message. A `ShadowCaster` without a projector stays an ordinary mesh.
- The word of the mode: `DYNAMIC` sets a flag (0x10000000, the only source of that flag: `sub_5DFD30` builds the word given to `sub_5D48D0` from `TEXTURE` → 0x1000000 and `DYNAMIC` → 0x10000000 alone) that has only one effect: a shadow reaches the scene's **moving receivers** only with it (§6.2, read again on 28 November 2026 in `sub_601420`): a **fixed** shadow when the scene has 0x40000 (`Shadows` = 4), a **moving** one when it has 0x80000 (the showroom alone, §2.4). `TRUE` and `STATIC` are equivalent. A moving `Static` instance (cone `ShadowCaster=(Static, Solid, 32, 32)` with `Moveable=True`) therefore gives a **moving** shadow.
- `Moveable=True` must come before the `MeshFile` line (it is the case in all the installed files).

### 1.3 Receivers **H**

- `ShadowReceiver=TRUE` is read only if the scene has at least one of the bits 0xF0000 (`Shadows` ≥ 1).
- Non-moving instance: the mesh enters the list of the **fixed receivers** (the track).
- Moving instance: it enters the list of the **moving receivers** only if the scene has 0x40000 or 0x80000, that is `Shadows` = 4.
- The list holds **instances**; a receiving mesh carries the flag 0x400 "receives the shadow".
- **Only top instances are listed** (read again on 26 November 2026, `sub_5D6610` for the fixed receivers, `sub_5D66C0` for
  the moving ones, called by the instance's reader `sub_5DFD30` at each `ShadowReceiver=TRUE` line): the field +0x0C of
  an instance is its **parent** (written at its creation, 0 for a top instance: a SCN's own instances, a GEN's
  `SLOT<ID>`). For a receiving mesh of a **top** instance, the instance enters the scene's list (+0x28C fixed, flag 0x100
  on the instance; +0x29C moving, flag 0x200) and the mesh its own list of receiving meshes (+0x280). For a receiving
  mesh of a **child** instance, the mesh only joins its **parent's** list (+0x280); the child instance is listed nowhere.
  The pass reaches the meshes through the scene's lists only (`sub_5E7A60` / `sub_5E7BD0` → `sub_5E7370`, which walks
  the listed instance's +0x280): a child's receiving mesh receives only when its parent is a top instance that is
  listed, that is a top instance with a receiving mesh **of its own**; a mesh two levels down or more is in a list that
  no shadow reads. So a car whose body (its `SLOT<ID>`'s own meshes) is not `ShadowReceiver=True` receives on none of its
  parts, whatever their lines say. **H**
- In the installed files: no SCN has a receiving mesh below a top instance; of the car GENs, 129 of the 133 spinner
  GENs that mark parts `ShadowReceiver=True` (466 lines: the Esperantes' bumpers, skirts, bonnets and mirrors, the
  GT2s' ends and wings, the F1 2000's steering wheels, suspensions and drivers, the Hammer's roll cage and lamps, many
  RallyWorld bonnets, boots, bumpers and wheels, the rF3's sides) have a body that does not receive, so none of those
  parts receives (the real game's showroom, the user's captures of 26 November 2026: the Panoz Esperante's bumpers and
  the RallyWorld Touareg's bonnet the body's own colour); the four whose body receives (RallyWorld's F3000, CLIOV6HC,
  Samur, Scirocco) receive on the body and on its children's receiving meshes. Of the race GENs, 28 have receiving
  meshes so left out (238 under a body that does not receive, 48 two levels down: a caliper inside a tyre's instance).

### 1.4 Instances of children: merging into the parent's map (`sub_5D46B0`, `sub_5D6170`) **H**

- Only the projectors of the **top** instances (without a parent) are stored in the lists of the scene (fixed or moving).
- When a child instance is attached to its parent (end of the reading of the instance), for each mesh **of the parent** that has a projector and each mesh **of the child** that has one: the child's shadow is **removed from the lists** and **merged** into that of the parent (flag 0x40000): its mesh is drawn **into the parent's map**, with its own matrix, and it no longer has a projection of its own.
- Effect on a car: wheels, wings, debris (`ShadowCaster=(True, Solid, 64, 64)` of the BMW GEN) have no map of their own; they add themselves to the silhouette of `Form_shad.gmt`. If the parent has no shadow mesh, the child stays without a projection (orphan, never drawn).
- A merged mesh is drawn into the map only if its instance is **active** (not hidden by the display mode nor torn off) and if the mesh itself is not ruled out by its **LOD** in the main view (flag 0x80000 of the mesh, tested by `sub_5D5400`): it is the level of detail displayed that casts, not all the levels at once. **H** for the test, **M** for the meaning of the flag (LOD).
- **Torn-off debris** (`sub_58FFB0` → `sub_5D47C0`): the debris's instance becomes a top one and moving; with `Shadows` ≥ 3, its shadows receive a projector of their own (`sub_5D6450`); with less, they have none. **M** (the path of the pass for these projectors was not followed up to the drawing.)

### 1.5 SCN and GDB **H**

- SCN, top block: `MaxShadowRange=(d)` (`sub_5E0AF0`): range of the shadows, **default 350 m** (scene constructor `sub_5EA050`). Barcelona_GP writes 350.
- GDB: `ShadowMinSunAngle` (degrees, stored as a sine; default sin = 0.325), read by `sub_5C6860` (§7).

---

## 2. Settings

### 2.1 PLR (`sub_456720`; readers found by `xref`) **H**

| Key | Default, bounds | Read | Effect |
|---|---|---|---|
| `Shadows` | 1, 0..4 | at the loading of the track (`sub_4900B0`) **and** at each frame (`sub_436D90`, `sub_5C3C80`) | bits of the scene: 0 → none; 1 → 0x10000; 2 → 0x20000; 3 → 0x30000; 4 → 0x70000 (plus 0x8000 at the loading, unrelated to the shadows); cockpit rules (§8) |
| `Shadow Blur` | 0, 0/1 | at the loading | scene flag 0x400000: the "L2" projection programs (blur) are taken (§6.3) |
| `Shadow Cache` | 1, 0/1 | at the loading | cache of the moving maps (§2.3) |
| `Shadow Updates` | 8, 0..2³¹−1 | at each frame (`sub_436D90`) | fixed maps redone at most per frame; **all of them** at the first frame of the scene (§5) |
| `Sky Update Frames` | 150 | at each frame (`sub_5C3C80`) | the signal "the sun has moved" goes through only one frame out of N (§5) |
| `Shadows In TV Cockpit` | 1, 0/1 | at each frame (`sub_58D890`) | in TV cockpit, the **four** wheels are animated (suspension, `sub_58BF10`) instead of the two front ones, so that their shadows follow; the game changes nothing else in the shadows with this key |

- The bit 0x80000 is **never** set by the PLR for the scene of a track, hence: on a track, the **moving** shadows are never projected onto moving receivers (§6.2). It is set for the showroom (§2.4). **H**
- The bits are also **cleared** for the whole scene at each frame where the ambient colour is **equal** to the sun colour (the three integer components 0..255): then no shadow (`sub_5C3C80`, §7). **H**

### 2.2 DISPLAY preset (`spec_pc_video.md` §5.2, confirmed)

`Shadows` 1 / 2 / 3 / 4 for Basic / Normal / High / "Ultra"; `Shadow Blur` set to 1 only by "Ultra". `Shadow Cache`, `Shadow Updates`, `Sky Update Frames`, `Shadows In TV Cockpit` are not touched. **H**

### 2.3 `Shadow Cache` and `Texture Detail` (`sub_4900B0`, `sub_5D6C70`, `sub_5D63B0`) **H**

- With `Shadow Cache` = 1, the scene receives a cache **for the moving maps only** (bit 0x2000000; the fixed ones keep their own map, bit 0x1000000 never set). Four levels (size, number of maps, maximal distance) fixed by `Texture Detail`:

| `Texture Detail` | level 0 (≤ 10 m) | level 1 (≤ 30 m) | level 2 (≤ 50 m) | level 3 (≤ 5,000 m) | blur threshold |
|---|---|---|---|---|---|
| 0 | 256 × 2 | 128 × 4 | 64 × 32 | 32 × 128 | 128 |
| 1 | 256 × 4 | 128 × 8 | 64 × 32 | 32 × 128 | 128 |
| 2 | 512 × 1 | 256 × 2 | 128 × 32 | 64 × 128 | 256 |
| 3 | 512 × 2 | 256 × 4 | 128 × 32 | 64 × 128 | 512 |

(The note `spec_perf.md` §3.5 gave the sizes without the numbers or the threshold; corrected here.)

- Each frame, before the moving maps, all the maps of the cache are made free (`sub_5D6770`). For a visible moving shadow, d the distance from the camera to the centre of the object: the levels **0 to 3** are walked and the first is taken whose (a) size does not exceed the size requested by the file, (b) maximal distance × LOD multiplier of the view exceeds d, (c) a map is free. None: no shadow this frame. The lower bound of each band is not used.
- Example, Hammer (256) with `Texture Detail` 3: 256 up to 30 m for the first 4 cars handled, then 128 up to 50 m (32 maps), then 64.
- When the size obtained changes, the projection program is chosen again (blur or not, §6.3). **H**
- Without `Shadow Cache`: each shadow has its map at its size, and the blur threshold is **1,024** (default of the scene).

### 2.4 The showroom (`sub_505820`) **H**

The showroom's scene (`vview.scn`) is loaded with the fixed flags **0x4F0000**: fixed and moving shadows, moving receivers for both (0x40000 and 0x80000), and the blur (0x400000), **whatever the PLR**; it has no cache (blur threshold 1,024) nor time of day (I = 1, direction = that of the SCN's light). Consequences:
- the showroom's car ("spinner" GEN: `ShadowCaster=(Dynamic, Solid, 256, 256[, blob])` on the body, 64 × 64 on the parts, merged) casts its shadow on the floor `shwfloor.gmt` (`Moveable=True`, `ShadowReceiver=True`: a **moving** receiver, taken whole);
- the parts of the car written `ShadowReceiver=True` in the showroom GEN receive this map only through the car's top
  instance (§1.3): when its body's own meshes are receivers, the body and the receiving meshes of its children (no
  exclusion of the carrier, §6.2); in 129 of the 133 installed spinner GENs that mark parts so (the Hammer's roll cage
  and lamps, the Esperantes' bumpers, skirts and mirrors among them) the body does not receive, and none of those parts
  takes the car's shadow (corrected on 26 November 2026: this line read before "the roll cage of the Hammer also
  receives this map", which the lists of §1.3 do not allow, and which the real game's showroom does not show);
- both need the car's shadow written **`DYNAMIC`** (§1.2, §6.2; read on 28 November 2026 in `sub_601420`): the floor and
  the car's top instance are `Moveable=True` (every installed showroom scene, every installed spinner GEN), so a car whose
  `ShadowCaster` / `ShadowObject` is written `TRUE` or `STATIC` casts **no shadow at all** in the showroom, neither on the
  floor nor on itself (nor its blob, drawn by the same projection). In SSTR (28 November 2026, the spinner GENs that its
  VEHs name, read in the archive): 480 written `DYNAMIC` (14 with a receiving body, which takes the car's own map and
  blob: BMW M5 E34 Touring, Corvette C6, Lancia Stratos…), 48 written `TRUE` / `STATIC` (39 with a receiving body: the
  Nissan Qashqai `Static`, the Mercedes C63 AMG Black Series `True`, the Audi S6, the Ferrari F40…), 499 with no caster
  on the body (no shadow); every spinner GEN of the stock cars, RallyWorld and rF3 is written `DYNAMIC` or has none;
- strength: ambient (60, 60, 70), light 255 → 0.76; direction (0.586; −0.586; 0.586) of the SCN, fixed in the room while the car turns.

---

## 3. The map of a shadow

### 3.1 The "shadow" object (`sub_5D5DA0`, `sub_5D6EA0`) **H**

Defaults: map 128 × 128 (replaced by the size read), intensity of the blob **1.0** (field +40, never changed elsewhere), active (bit 0x20000). At the creation: drawing programs of the map (`L0/L1ShadowDraw`, `…Tex` for the kind `TEXTURE`, `…Bump` for a mesh with tangents), then a projector (`sub_5E8920`):

- position = centre of the mesh (world), direction = that of the sun's light (0, −1, 0 without a sun);
- radius = radius of the mesh's bounding sphere; setback (`Offset`) **5,000 m**;
- map: the size read, or a map of the cache (§2.3);
- list of the receivers remade at most every **0.04 s** (the headlights: 0.1033 s);
- `LODOut` of the projector = **`LODOut` of the mesh**.

### 3.2 The sun's camera (`sub_5D5350`, `sub_5E6A70`, `sub_5E78A0`, `sub_5E6BD0`) **H**

Same geometry as the headlights (`spec_phares.md` §6.2) with an aperture factor of 1:

- orientation set by two angles (`sub_5E6A70` → `sub_5CBA50`): pitch asin(d_y), yaw atan2(−d_x, d_z), **zero roll**; the forward axis is d = direction of the shadows (§7), the up axis is in the vertical plane of d (for a vertical light: +z);
- apex A = centre of the mesh − 5,000·d;
- horizontal and vertical aperture 2·atan(1.3·R / 5,000): the map covers a square of half-side **1.3·R** around the centre, perpendicular to the light;
- near and far planes at 5,000 − 2.5·R and 5,000 + 150·R from the apex;
- the position and the direction are taken again at each update of the map (§5).

### 3.3 Drawing the map (`sub_5D5400` → `sub_6021B0`) **H**

- Target: the map (a render texture, a single level), cleared (colour of the projector's view: **M**, read as (0, 0, 0, 0)), then the mesh drawn with the sun's view × projection matrix.
- States: **no depth test or write**, **no culling** (both faces), no alpha test.
  - `SOLID`: no blend; output (0, 0, 0, 1).
  - `TEXTURE`: blend `ONE, ONE` (the alphas add up, bounded to 1); output (0, 0, 0, alpha of the base texture at its coordinates).
- Then, in the same map, the meshes of the **merged** shadows (§1.4), each with its matrix, with the same states.
- A shadow whose instance is inactive (hidden by the display mode, §8, or outside the `VisGroups` of the view) is not drawn. The flag "do not draw" (0x40000, body in the cockpit) **does not prevent** the shadow.

---

## 4. The cache and the memory

- Without a cache, the map of a shadow is created **at the loading** (texture `PROJ%03dTEX`). With a cache, the moving maps are those of the pool (`PROJ%03d_%03dTEX`). **H**
- At night (§7.3), the shadows that have a blob release their map (nothing is drawn into it) and create it again at sunrise (`sub_5D5890`). **H**

---

## 5. When a map is redone (`sub_5EAB50`, `sub_5D5400`, `sub_436D90`) **H**

Before the drawing of the main view, if the scene has shadow bits:

1. Counter of the fixed maps of the frame reset to 0; budget = `Shadow Updates`, or **0xFFFF** as long as the frame counter of the scene is 0 (first frame after the loading).
2. **Fixed maps** (if bit 0x10000), in the order of loading: a map is "to redo" when it was never made, or when the sun's light carries the signal "direction changed" (bit 0x200), which is present only **one frame out of `Sky Update Frames`** (§7); a map to redo is drawn only if the counter is below the budget and if its volume is visible (§6.1); otherwise it stays to redo for the following frames. Each map drawn counts 1.
3. **Moving maps** (if bit 0x20000): cache freed (§2.3); each is redone **at each frame** if it is active and visible (§6.1), with the direction of the shadows of the frame.
4. A fixed shadow whose instance is inactive is skipped; a "blob only" shadow (night) only updates its camera.

Consequence: at 60 frames/s, the fixed shadows follow the sun every 2.5 s (150 frames), redone 8 per frame; a track of 71 fixed shadows (Brianza_JR: 36 `ShadowCaster` and 35 `ShadowObject` on fixed instances, §9) takes 9 frames to redo them all (Corrected on 22 November 2026: this said 82 fixed shadows and 11 frames, the count that §9 found wrong). At 144 Hz the pace almost doubles (`spec_pc_video.md` §9.5).

---

## 6. The projection

### 6.1 Visibility of a shadow (`sub_5E7030`) **H**

A shadow is projected (and its map redone) only if:
- d² ≤ (`LODOut` of the mesh × m)², d the distance from the view's camera to the **centre** of the projector (the centre of the mesh), m the LOD multiplier of the view (`Auto Detail Framerate` included);
- d² ≤ (`MaxShadowRange` × m)²;
- its volume (the 8 corners of the pyramid of §3.2) is not entirely outside one of the planes of the view.

### 6.2 The receivers (`sub_5D5640`, `sub_5E7A60`, `sub_5E7BD0`) **H**

- **Fixed** shadow: fixed receivers; plus, if its mode is `DYNAMIC` **and** the scene has 0x40000 (`Shadows` = 4), the moving receivers (cars, moving receiving objects).
- **Moving** shadow: fixed receivers; the moving receivers only with 0x80000 (never set on a track, §2.1; set in the showroom, §2.4) **and** if the shadow is written `DYNAMIC`.
- In both cases the pass (`sub_601420`) hands a shadow the scene's moving list only when the shadow has the flag 0x10000000 (the word `DYNAMIC`, §1.2) and the scene the bit of its category; `sub_5D5640` tests the flag again before walking that list. A shadow written `TRUE` or `STATIC` never reaches a moving receiver, in any scene. **H**
- **No exclusion of the carrier**: the "owner" field of a projector (+0x12C) is written only by the reader of the `Projector=` blocks (headlights); a shadow projector has none (`disp 12C`, `sh34.txt`; read again on 26 November 2026: the projector's constructor `sub_5E8390` sets it to 0, and the lists' builders `sub_5E7A60` / `sub_5E7BD0` skip only an instance equal to it). An object that is both `ShadowCaster` and `ShadowReceiver` can therefore receive its own map, **when its receiving meshes are listed** (§1.3: its top instance has a receiving mesh of its own); for a fixed receiver it is the two per-triangle tests below that keep it from it almost always. **H**
- The instances walked are those of the scene's lists (§1.3: top instances only), each with the meshes of its own list
  (+0x280: its own receiving meshes and those of its children); a moving receiver also needs its flag 0x10000 (set by the
  instance's constructor `sub_5D42E0`, **M** on its meaning) and not to be hidden (flag 0x20000, `sub_5E6C90` /
  `sub_5E6CC0`, the display modes). **H**
- An instance enters if it is drawn (not "not rendered") and if its sphere is not entirely outside one of the 6 planes of the shadow's volume; then its receiving meshes (flag 0x400) that pass the same test. The materials with flag **0x40000** (bucket 4) never receive. **H**
- **Fixed receivers: triangle by triangle** (`sub_5E7370`, second list of the drawing). A triangle enters only if:
  1. its sphere is not outside one of the planes of the volume that the mesh overlaps (including the near and far planes: from 2.5·R before the centre of the shadow to 150·R after it, along the light);
  2. its face normal N satisfies **N·(−d) ≥ −0.087156** (d the direction of the projector's light): it faces the light, to within 5°; a triangle against the light receives no shadow;
  3. **P·N ≤ C·N**, P a point of the triangle, C the centre of the shadow: the centre of the carrier is on the side of its front face. A triangle "above" the carrier (or a face of the carrier turned towards the sun) does not receive.
- **Moving receivers: by whole material groups** (first list), without the tests 2 and 3: the shadow of a post goes right through a car (bodywork, cabin, side in the shade included).
- Lists remade at most every 0.04 s (fixed ones: only when the map was redone).

### 6.3 The programs (`sub_5E8C70`, `sub_5E7CC0`, `sub_5D5170`, `sub_5D5070`) **H**

Levels of `SHADOW.GFX`: `L0ShadowProject` (DX7, fixed stages), `L1ShadowProject` (`ps11`: one read), `L2ShadowProject` (`ps20`: 5 reads in a cross), and their variants `…Bump` (meshes with tangents, same computation) and `…Ambient` (with the blob, §6.5).

- At the loading of the scene: without `Shadow Blur`, the "L2" places receive the L1 programs.
- For each shadow, at the game's DX9 level: L2 if the size of its map ≤ threshold (1,024 without a cache, otherwise 128/256/512, §2.3), otherwise L1. DX8: L1; DX7: L0.
- The step of the blur (pixel register 6) = (1/width of the map, 0, 0, 0) when the pixel shader version of the graphics card exceeds 2.0 (any recent card); the 5 reads are at the centre, at ±1/width in u and ±1/width in v, and the average is taken. With a card limited to exactly `ps_2_0`, the register is not written (the 5 reads fall on the same point: no visible blur). **H** for the code, **M** for the meaning of the version.

### 6.4 The computation (`VS11_ShadowProject`, `PS11/PS20_ShadowProject`, `sub_5F80A0`, `sub_5C8380`) **H**

Per vertex of the receiver:
- normal screen position;
- the scene's **fog** on the radial distance ("fog that shadow");
- coordinates of the map: world point seen by the sun's camera (x, y, z), divided **per vertex** by z, then u = 0.5 + 0.5·x/(z·t) + 0.5/width, v = 0.5 − 0.5·y/(z·t) + 0.5/height, t = tan(half-aperture) (same half-texel bias as the headlights, specific to Direct3D); **clamped** read (Clamp).

Per pixel: coverage c = alpha read in the map (average of the 5 reads with the blur); **alpha = c × (1 − w)**; black colour (then the fog pulls it towards the fog's colour). Blend `SRCALPHA / INVSRCALPHA`: the receiver keeps (1 − alpha) of its colour.

The constant w (pixel register 5, `.w`), computed **once per frame**:
- A = ambient colour of the scene, D = colour of the sun (0..1, from the integer values 0..255), I = intensity of the shadows of the frame (§7);
- w = 0.30·(1 − (D_r − A_r)·I) + 0.59·(1 − (D_g − A_g)·I) + 0.11·(1 − (D_b − A_b)·I);
- so **strength = 1 − w = I × (0.30·(D_r − A_r) + 0.59·(D_g − A_g) + 0.11·(D_b − A_b))**;
- without a sun light: A = 0.5, D = 1, I = 1 (strength 0.5).
A negative strength (ambient brighter than the sun) gives a negative alpha, brought back to 0 by the target: no shadow.

Examples (Brianza_JR, `RaceStart` 14:00, 10 September): full daylight, ambient (80, 89, 126), sun 255 → strength 0.646. Night, ambient 25.5, sun 51 (defaults) → strength 0.10.

### 6.5 The fixed blob ("Ambient" variant; `sub_600960`, `sub_5D5890`) **H** unless stated

- A shadow that has a blob texture (5th value) takes the `…Ambient` programs, with the blob on the second stage.
- Its projection: the same aperture as the map (square of half-side 1.3·R), but the camera is placed at 5,000 m **along the vertical axis of the instance** (its frame turns with the car), above the centre. The top of the texture (v) follows the car's longitudinal axis, u the transverse axis (**M** on the signs; the Hammer's blob is symmetric front / rear and left / right).
- Computation (PS20): a = blob texture × k (k = intensity of the blob, 1.0); result = sat(map × (1 − w) × (1 − a) + a), on the four channels. The colour rendered is therefore that of the blob (black in the installed files: `ham_undershadow.tga` 256 × 256, RGB (2, 3, 3), alpha up to 200, blob elongated by 173 texels on the v axis and 54 on u); the alpha = sat(c·(1 − w)·(1 − a) + a).
- **Night** (sun below the horizon, s ≤ 0): all the shadows that have a blob switch to "blob only" (bit 31): the constant becomes (1, 1, k, 1), so 1 − w = 0: only the blob is drawn, at full strength; their map is no longer drawn. Back at sunrise. **H**

### 6.6 States of the pass (`sub_601420`, `sub_600960`, `sub_5FEC20`) **H**

- Place: called by the drawing by buckets at the start of **bucket 7** (`(view & 0x40) → vtable+0x34`), after the buckets 0 to 6; the main view has the flag 0x40, **not the mirror** (`spec_perf.md` §1.7). The transparent ones of the buckets 4 to 6 (fences, trees, windows, effects) are therefore already drawn: a shadow on the road prints **over** a blended fence that is in front of it (it does not write the depth). It is the game's behaviour.
- Depth: test "≤", **no write** (state of the blended buckets), near and far planes of the view moved back by +0.0004 and +0.01 during the pass.
- Blend `SRCALPHA / INVSRCALPHA`, Gouraud shading, no alpha test, culling **by default of the view** (back faces removed), without the settings of the receiving material: a tested receiver (fence) receives the shadow on its whole triangle, and a two-sided receiver only on its front face. **M** on the culling (the culling register is not rewritten by the pass; its current value is the default one).
- For each shadow: textures (map, blob), constants (§6.4, 6.5), then each material group of each receiver, then the triangle lists.
- Order: fixed shadows (order of loading), then moving ones. Two shadows that overlap darken each other (two `SRCALPHA` passes); a car and its merged parts make only one map.

---

## 7. The sun, the hour and the night (`sub_5C3C80`, at each frame) **H**

With s the height of the sun (sine) and P its direction (`spec_meteo.md` §2.3):

1. Direction of the light: (P_x; −|s|; P_z) (always from above).
2. **Intensity of the shadows** I (scene +0x138): if |s| < `ShadowMinSunAngle` (sine, default 0.325): I = |s| / min, and the direction of the shadows is **raised** to the height min (vertical component −min, horizontal components rescaled for a norm of 1); otherwise I = 1.
3. If s < 0 (night): direction of the shadows **vertical** (0, −1, 0), whatever the hour; I follows rule 2 with |s|.
4. The direction of the shadows is given to all the shadows (`sub_5D57C0`); it serves for the maps redone (moving ones at each frame, fixed ones at the signal).
5. Signal: the "direction changed" bit of the light is set at each setting of the direction and **cleared** except one frame out of `Sky Update Frames` (a counter; with a zero race time scale, never again after the first time).
6. Switch day → night (s ≤ 0): shadows with a blob in "blob only" (§6.5); night → day: back.
7. If the ambient (integer) equals the sun (integer) on the three channels: shadow bits cleared for the frame.

Without `Latitude` in the GDB (no time of day), the direction is that of the SCN's light and I = 1.

What it gives at Brianza (`ShadowMinSunAngle` 15°, sin 0.259): by day, full shadows, direction of the sun; below 15° of height, they lengthen only down to the height of 15° and fade linearly towards 0 at the horizon; at night, vertical fixed shadows at strength 0.10 (night ambient and sun), cars with their blob only.

---

## 8. Car: views and cockpit (`sub_58D060`, `sub_436D90`) **H**

- Mode 0 (outside): body visible; shadows of the car **active if `Shadows` > 1**.
- Mode 1 (cockpit): body hidden; if `Shadows` ≤ 2: top instance active but not drawn, **shadows cut**; if `Shadows` ≥ 3: shadows **active** (the body stays invisible, `spec_modeles_voiture.md` §3.8).
- Mode 2 (TV cockpit): shadows active if `Shadows` > 1.
- Mode 3 (car absent): shadows cut.
- The opponents are in mode 0: their shadows are active from `Shadows` ≥ 2.
- The cockpit, the wheels and the driver of one's car are receivers in the GEN, but only of the `DYNAMIC` fixed shadows at `Shadows` = 4 (§6.2): a post or a sign of the track darkens the cabin; the car itself never. Only the receiving meshes §1.3's lists reach: those of the body (`SLOT<ID>`) and of its children, when the body receives; a caliper inside a tyre's instance (two levels down) never.

---

## 9. Installed content

- **Brianza_JR** (`Brianza_JR.SCN`, counted again on 16 November 2026; the first version of this paragraph gave 82 / 50 / 394 and "no moving instance", it was wrong): **103 projectors**.
  - 36 `ShadowCaster` on fixed instances: 16 `Dynamic` (128 × 8, 256 × 7, 512 × 1: old walls, signs, post of the lights) and 20 `Static` (128 × 18, 256 × 2);
  - 35 fixed `ShadowObject`, all `Dynamic` (128 × 2, 256 × 21, 512 × 12: `GarageA_Caster.gmt`, `GStandMainA_Caster.gmt`…), never `CollTarget`: without fixed shadows they are removed;
  - **32 `ShadowCaster` on `Moveable=True` instances**: the cones `Cone_NN` and the corner signs `sign_tmrkrNN`, written `ShadowCaster=(Static, Solid, 32, 32)` with `VisGroups=(32)`, `Moveable=True` on the line before `MeshFile`. By the rule of §1.2 (read again on 16 November in `sub_5DFD30`: the projector is created if the scene has 0x10000 and the instance does not have the flag 0x100000 "Moveable", or if it has 0x20000 and the instance has it), these are **moving shadows**: they exist only with `Shadows` ≥ 2, their map is redone at each frame where they are seen, and with `Shadow Cache` they take a map of the cache (the smallest level that holds 32: 32 with `Texture Detail` 0 or 1, none with 2 or 3 since the smallest level there is 64 > 32: **they then have no shadow**, rule (a) of §2.3). **H**
  - 259 lines `ShadowReceiver=True`; GDB `ShadowMinSunAngle=15`.
- **Cars** (14 GEN of `GameData\Vehicles` read, all mods included in the counts): 640 `ShadowObject=(True, Solid, 512, 512, tex)` and 635 `ShadowCaster=(Dynamic, Solid, 512, 512, tex)` (shadow mesh of the body with a blob), 3,347 `ShadowCaster=(True, Solid, 128, 128)` and 2,809 `ShadowCaster=(Dynamic, Solid, 64, 64)` (merged parts). Hammer: `hammer_vshad.gmt ShadowObject=(True, Solid, 256, 256, ham_undershadow.tga)` in `SLOT`, `LODOut` 200; bodywork, cockpit, wheels, headlights `ShadowReceiver=True`.
- Showroom (`Vview.scn`): floor `shwfloor.gmt ShadowReceiver=True`.
- `ShadowMinSunAngle`: 10° (Barcelona), 15° (Brianza, Essington…), 45° (Jacksonville500).

---

## 10. For the port

### 10.1 Plan

1. Reading (`track.c`, `spin.c`): the three keys, the category by `Moveable`, the mode `DYNAMIC`, the kind, the size, the blob; removal of a `ShadowObject` without a shadow (already done); receivers (fixed ones: a flag that separates the receiving track batches); merging of the parts of a car into the map of its body.
2. A common module `shadows.c`: the shadows of the scene (fixed, moving, cars), the maps (render targets of `gfx.h`), the sun's camera (§3.2), the cache (§2.3), the budget and the signal (§5, `display.c` already counts them), the strength and the direction (§6.4, §7), the pass at the start of bucket 7 of the main view.
3. `gfx.h`: a program of the "shadow" family (`GfxProgFeat.shadow`: 1 map, 2 map + blob; `blur`) and its parameter block; the map is drawn with the base program (black colour, alpha 1 or the texture's alpha), without depth.
4. The two implementations (vitaGL: CG; Vulkan: GLSL).
5. Lines `prof shadows:`: shadows projected, maps redone (fixed, moving), receivers, triangles, time.

### 10.2 What the console does not do like the game

To be measured; any difference is a line of `port.h` (named, documented in `docs/PORTING.md`, "Shadows (the game's rule)").

### 10.3 Known differences of the game reproduced

- The "texture" variant of `ShadowReceiver` is never taken (§1.1).
- The moving shadows never fall on the cars (§2.1).
- The shadow of the road prints over the transparent objects already drawn in front (§6.6).
- The "FP" programs (depth maps, `L1ShadowDrawFP`, `L1ShadowProjectFP`) are chosen only for the map level 514 with flag 1 of a shadow, which nothing sets in the paths followed (**M**).

---

## 11. Uncertainties

1. Clear colour of the map: (0, 0, 0, 0) deduced (field +164 of the projector's view not followed). **M**
2. Culling during the pass (register not rewritten, default value assumed: back faces removed). **M**
3. Fog during the pass: active (the vertex program computes it; no state cuts it in `sub_601420`). **M**
4. Signs of the axes of the blob (u, v) in the car's frame. **M**
5. Torn-off debris: projection of their own shadows with `Shadows` ≥ 3 (§1.4). **M**
6. Exact meaning of the flag 0x80000 of a mesh (read as "outside its LOD in the view") and of the call `vtable+432` ("mesh drawn in the view") of the receivers. **M**
7. Meaning of the pixel shader version (register 6 set beyond 0x200). **M**

---

## 12. State of the port

Ported on 16 November 2026 (rfvita, branch `agent-shadows`; rfpc by patch), detail in `docs/PORTING.md`, "Shadows (the game's rule)".

- Ported like the game: §1 (keys, category by `Moveable`, `DYNAMIC`, merging of the parts, fixed and moving receivers), §2 (`Shadows` read again at each frame for the categories made at the loading, `Shadow Blur` chosen from the size of the map obtained, `Shadow Cache` and its level skipped when it exceeds the size of the file, showroom), §3 (sun's camera, drawing of the maps), §5 (budget `Shadow Updates`, signal one frame out of `Sky Update Frames`), §6 (visibility, receivers, programs with and without blur and blob, strength, fog, pass at the start of bucket 7, never in the mirror), §7 (sun, minimal angle, night), §8 (cockpit rules); §1.4 torn-off parts (read again on 16 November: `sub_5D47C0` → `sub_5D6450`, projector given to the shadow of the part) for the player's car, the only one to lose parts in the port.
- Done otherwise (lines of `port.h`, Vita / PC): `~Shadow Map Max Size` (128 / 0), `~Max Shadows` (12 / 0), `~No Shadows On Cars` (1 / 0), `~Shadow Maps Each Frame` (1 / 0: on the console, the maps of the projected shadows are redone at each frame in a row of a page, because the fixed pipeline of vitaGL flips the rows of a target and not its scissor, observed in Vita3K).
- Tests of the fixed receivers: done per pixel on the plane of the triangle (identical to the tests 2 and 3); test 1 against the near and far planes per pixel (differs only outside the silhouette).
- The receivers' lists of §1.3 (26 November 2026, `spin.c` `receivers_by_top`): a car's receiving mesh is kept only when the lists reach it (its instance the top one, or a child of a top instance with a receiving mesh of its own); the installed SCNs have no receiving mesh below a top instance, so the track's reader keeps every one.
- The word `DYNAMIC` in the showroom (28 November 2026, `spin.c` `room_shadow_pass`): the scene's moving receivers (the floor, the car's own receiving parts) take the car's shadow only when it is written `DYNAMIC`; before, every car's shadow fell on the floor, and the SSTR cars written `TRUE` / `STATIC` with a receiving body (the Qashqai, the C63 AMG Black Series) were darkened by their own map and blob. A fixed receiver of a showroom scene (none installed) is drawn whole, without the per-triangle tests of §6.2.
- Measurements: PC negligible (pass 0.1 to 0.2 ms); Vita3K with the Vita's choices, 12 shadows, 54,000 to 67,000 track triangles drawn again, 1 MiB of maps; the console's GPU to be measured (`prof shadows:`).
