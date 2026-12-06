# Clean-room specification — Keys of the scene (SCN, GEN), reflections and animated instances (rFactor 1.255)

16 November 2026, sub-work item "g3" of the rendering. Recording on the private copy `p2_g3\rf.i64` (queries `q.py`,
database closed without saving; raw outputs `p2_g3\o1.txt` to `o48.txt`) and on the player's files, read only:
the 139 SCN of `GameData\Locations` and `Rallyworld\GameData\Locations`, the 2,642 GEN of the cars, `Vview.scn` and
`Showroom.MAS`, the headers of 419,673 GMT of 1,646 MAS (counts by local scripts, `gfx_g3\tools`, not delivered).
Everything is written in my own words; the `sub_XXXXXX`, addresses and offsets are only **landmarks**. Certainty: **H** high
(read and cross-checked), **M** medium (read, part of the path not followed or a meaning deduced), **B** low.

Neighbouring notes, not redone here: `spec_circuits.md` §1 (reader, VisGroups, objects, `ROTATE`: **completed** here in §3 and
§4), `spec_shaders.md` §5.10 and §11 point 6 (reflections: **replaced** by §5), `spec_modeles_voiture.md` (GEN of the cars),
`spec_ombres.md` (`ShadowCaster`, `ShadowObject`, `ShadowReceiver`, `MaxShadowRange`: subject of the shadows), `spec_meteo.md`
§2.4 and §3 (sky, clouds: `SKYBOXI`, subject of the sky), `spec_phares.md` (`Projector=`), `spec_effets.md` (`Reaction=` of the TDF).

---

## 0. The essentials

1. **Reader**: a single function reads the SCN and the GEN (`sub_5E0AF0` for the top of the file, `sub_5DFD30` for an
   instance, `sub_5DE600` a view, `sub_5DEA20` a light, `sub_5DF780` a group, `sub_5DF950` a "reflection mapper").
   A GEN of a car is read **in the scene of the track** (`sub_5E0FF0` on the global scene), like a SCN. **H**
2. **Pose of an instance**: loading a `MeshFile` **poses the instance** at the position and the orientation stored in the header
   of the GMT (pivot); a line `Pos=`/`Orient=` that comes after it **replaces** it (no addition). `Orient` is in radians
   (yaw-pitch-roll of Direct3D: x pitch, y yaw, z roll). A child is posed in the frame of its parent. **H**
3. **`Billboard=True`**: the (moving) instance is turned at each view about its vertical axis to face the camera
   of that view (yaw = π − yaw of the view, pitch and roll zero). `Stamp=True`: full facing (pitch and roll of the
   view too). The 3 SCN of Targa Florio (RallyWorld) have **10,203** spectator boards (`grupo…`, sheep, donkeys, marshals)
   in `Billboard=True`. **H**
4. **`ROTATE`**: the law per frame is **incremental**: at each frame, as long as the timer (real time) of the instance
   has not reached the duration of a sweep (angle / speed), the Euler angle of the axis receives speed × duration of the frame; then
   a pause; at the end of the pause the timer starts again: the next sweep goes on **in the same direction**. The reading of the name
   has its own rules (tokens by position, offset 6 or 7 from the **start** of the name, `_` compulsory, signed speed). **H**
5. **Planar reflections**: a `ReflectPlane=(a, b, c, d)` read in the scene (top of a SCN or of a GEN, or instance line)
   gives **the scene** a reflection plane. As long as it exists, each primitive of a mesh `Reflect=True` is drawn
   **twice** in its bucket: first its copy mirrored by the plane (inverse culling), then itself. It is
   the **reflection of the car on the floor of the showroom**: 1,302 "Spinner" GEN have `ReflectPlane=(0, -1, 0, 0)` and their
   meshes `Reflect=True`; the floor `SHWFLOOR` is blended (`SRCALPHA/INVSRCALPHA`). Eleven race GEN of RallyWorld also have
   the plane (on the track, the reflection of the parts `Reflect=True` goes under y = 0). **H** for the rule, **M** for the state
   "flag 0x1 always set" that makes it active (§5.2).
6. **Static reflection maps**: the player's cubes (`CAR_CUBE.DDS`, `TRACK_CUBE`…), stage of type 11; the only form
   present in the 1,646 installed MAS (no stage `ReflectionMap` (4) nor `SphereMap` (10)). **H**
7. **Dynamic maps** (`ReflectionMapper=`, plane, sphere, cube rendered into a texture at an interval `UpdateRate`):
   read and rendered by the engine, **no installed SCN or GEN has any**. **H** for the reading, **M** for the connection.
8. **Groups** (`Group=`, `GroupMethod`): visibility by groups of instances ("the camera is in such a group, this group
   and its links are drawn"); `GroupMethod` without `Group=` has **no effect**; **no** installed scene has a `Group=`. **H**
9. **`IncludeFile=name`** (top of the file) reads another scene at that place, through the same file window. No
   installed scene. **H**
10. **Without a visible effect**: `Planes=(n)` (planes of the frustum tested, the picture is the same), `Change`, `Special1` (stored, no
    reader found), `Deformable` (flag only). The collision keys (`SphereTarget`) and event keys
    (`Actor`, `Response`) do not belong to the drawing. **H**

---

## 1. Inventory of the keys

### 1.1 Top of the file (`sub_5E0AF0`) — H

| Key | What the game does | Installed files | Port before this work |
|---|---|---|---|
| `IncludeFile` | §7 | 0 | ignored |
| `SearchPath`, `MASFile` | file window | all | read |
| `GroupMethod` | `DYNAMIC` (compared on 7 letters) → bit 0x2000 of the scene, `LINKSINGLE` (10 letters) → 0x1000 (the two exclude each other) | 134 SCN (`LinkSingle` 88, `Dynamic` 46), `Vview.scn` | ignored |
| `AmbientColor` | 3 integers /255 | 134 | read |
| `FogMode` | `LINEAR`, `EXP`, `EXP2` exact; other value (`DYNAMIC`, `EXPONENTIAL`: 2 SCN): the mode stays that of the scene, **none** (8) since its construction (`sub_5EA050`) | 71 | identical (0) |
| `FogColor`, `FogIn`, `FogOut`, `FogDensity` | starting values | 71 | read (subject of the fog) |
| `ReflectPlane` | §5.1 (scene) | 0 SCN; 1,336 GEN | ignored |
| `MaxShadowRange` | shadows | 7 | subject of the shadows |
| `View=` | §8 | 135 | `FOV`, `ClipPlanes` |
| `Group=` | §6 | 0 | ignored |
| `Instance=` | §1.2 | all | read |
| `Light=` | lights (`sub_5DEA20`) | 132 | subject of the lights |
| `ReflectionMapper=` | §5.4 | 0 | ignored |

An error in a block (file not found, unknown reflection instance…) stops the reading of the scene.

### 1.2 Block `Instance` (`sub_5DFD30`) — H

A line with `MeshFile=` sets **this mesh**; any other line sets **the instance**. The persistent values of
`Pos` (x, y, z) and `Orient` (x, y, z) start from 0 at the start of the block.

| Key (instance line) | Effect | Installed | Port before |
|---|---|---|---|
| `VisGroups` | `spec_circuits` §1.6 | 79,968 | read |
| `Instance=`, `Light=`, `Projector=` | child, light, projector | | read (light, projector: other subjects) |
| `Pos` | pose = (current Pos, Orient): §2 | 94 lines (6 not zero, all on a sky) | added to the vertices |
| `Orient` | likewise | 88 lines, all zero | ignored |
| `Moveable` | moving flag 0x100000 | 37,534 | read |
| `Stamp` | `TRUE`: 0x1100000 (moving + full facing, §3); other: removes 0x1000000 | 0 | ignored |
| `Billboard` | `TRUE`: 0x20100000 (moving + vertical facing, §3); other: removes 0x20000000 | 10,203 (Targa Florio) | ignored |
| `Render` | `FALSE`: 0x40000 (instance not drawn) | 122,937 | read |
| `ReflectPlane` | plane **of the instance** (0x2000000, normalised) **and** plane of the scene (§5.1) | 0 | ignored |
| `Planes` | number of planes of the frustum tested for its meshes (6 without): §9.1 | 14 (`Planes=(4)`) | ignored |
| `Special1`, `Special2` | integer stored (+0x2A0, +0x2A4), flags 0x8000000 / 0x10000000 | 0 / 224 | `Special2` read (crowd sounds) |
| `Actor`, `Response` | events (triggers) | 2,638 / 7,345 | `Response` read |
| `Change` | **no reader** | 435 | ignored |

| Key (`MeshFile` line) | Effect | Installed | Port before |
|---|---|---|---|
| `MeshFile` | loads the GMT, **poses the instance** from the header of the GMT (§2) | | read |
| `LODIn`, `LODOut` | §9.2 | 45,826 lines of SCN (4 files); 52,549 of GEN | read |
| `ZBias` | integer → depth offset of each primitive (float, flag 0x2000 if it is not zero) | 0 | ignored |
| `Visible`, `Render` | `FALSE`: mesh hidden (0x1000000) | | read |
| `Deformable` | flag 0x20000000, without any other drawing effect found | 0 | ignored |
| `HATTarget`, `CollTarget` | ground, collision | | read |
| `SphereTarget` | collision by sphere (physics) | 0 | ignored |
| `ZBuffer` | `FALSE`: flag 0x10 of the mesh | 0 | ignored |
| `ShadowCaster`, `ShadowObject`, `ShadowReceiver` | shadows | | subject of the shadows |
| `Reflect` | §5.1: `TRUE` → mesh 0x8000000, instance 0x200000, each primitive 0x400000; other value → removed | 0 SCN; 15,794 lines of GEN (`TRUE` 15,714) | ignored |

At the end of the block: LOD chain (`spec_circuits` §1.5), number of planes (`Planes`) copied into each mesh,
head instance with children marked as a group (0x80000).

### 1.3 View (`sub_5DE600`) — H

Keys: `View` (child), `Pos`, `FOV`, `Color` (default 72, 72, 72), `ClipPlanes`, `Orient`, `Dir`, `Size`, `Center`,
`Clear`, `BGMap`, `SeparateSurface` (read without effect). §8.

### 1.4 What is not a key of a SCN

`Reaction=` is a key of a block `[FEEDBACK]` of the **TDF** (effects of the materials, `spec_circuits` §3.6, `spec_effets.md`):
no scene has it, the scene reader does not know it.

---

## 2. Pose of an instance (`sub_5D4A10`, `sub_5D2F00`, `sub_5C7EC0`, `sub_5C7E30`, `sub_5D3620`) — H

- **Header of the GMT**: position at +0x13C (3 floats), orientation at +0x148 (3 floats, radians); the matrix at +0xF8
  is their product. After the loading of a `MeshFile`, the instance takes this position and this orientation (the last
  `MeshFile` of the block wins). The vertices of the GMT are in the frame of this pivot.
- **`Pos=` / `Orient=`** (after the `MeshFile`): the instance takes (current values of `Pos`, current values of
  `Orient`); a `Pos` line alone keeps the current `Orient` (0 without an `Orient` line): the pivot and the orientation of the GMT are
  **replaced**. Before the `MeshFile`, they would be overwritten by it.
- **Matrix**: angles reduced modulo 2π; rotation = yaw-pitch-roll matrix of Direct3D (row vector:
  v' = v · Rz(z) · Rx(x) · Ry(y)), translation = the position.
- **Hierarchy**: world of a child = its local matrix × world of the parent; a head instance: world = local.
- **Installed tracks**: the only non-zero poses of `Pos` are on skies (`skyboxi` of PikesPeak (−550, 0, −600),
  `skyboxi` (0, −50, 0) and `Sky` (0, −20, 0) of PUECHARNAL); all the `Orient` are zero. The only parent whose GMT has a
  non-zero pivot is `skyboxi` (Brianza (−123.68; 15.96; 7.64), Barcelona (0; −7.58; 0)…): its child sky is posed
  in its frame, then the whole follows the camera (`sub_5C32E0`: base position = that of `SKYBOXI` at the loading, minus
  the camera × `flt_754B54`). This following is the subject of the sky (`spec_meteo.md`).

---

## 3. `Billboard` and `Stamp` (`sub_5D3750`, `sub_5D3620`) — H

- For **each view** that tests the instance (main view, mirror, views of a mapper), before its visibility test, a
  `Billboard` or `Stamp` instance receives the orientation taken from the three angles of the view (pitch xv, yaw yv, roll zv,
  stored by the view at the moment it is posed):
  - `Stamp`: (xv, π − yv, −zv);
  - `Billboard`: (0, π − yv, 0): rotation about the vertical axis only.
  Its position does not change; its own orientation (GMT, `Orient`) is **replaced**. The children follow (world × parent).
- A view posed by the camera has as world rotation Rz(−zv)·Rx(−xv)·Ry(−yv) (same form): its aiming axis (local z) is
  (−sin yv cos xv, sin xv, cos yv cos xv). Hence, for a `Billboard`: the local z axis of the instance goes towards
  (sin yv, 0, −cos yv), the opposite of the horizontal aim (towards the camera); the local x axis goes towards (−cos yv, 0, −sin yv).
- Both flags imply "moving": the instance is never in the fixed collision.
- LOD and frustum: the centre of the sphere of the mesh is transformed by the world matrix of the turned instance
  (`sub_433510`) before the test (§9.2).

---

## 4. `ROTATE` (`sub_4971E0` at the loading, `sub_497010` at each frame) — H

**Reading** (a **moving** instance whose name, put in capitals, **contains** `ROTATE` anywhere):
- axis: `ROTATEX` contained → x; otherwise `ROTATEY` → y; otherwise `ROTATEZ` → z; otherwise y. Reading offset 7 with an axis
  letter, 6 without, counted **from the start of the name** (not from `ROTATE`).
- From the offset up to the first `_` (searched from the offset): without `_`, **nothing is read** (defaults). This text is
  cut into tokens on `_`, `P` and `D` (any of them, in no order): 1st token → speed = atof × 2π/60 (sign kept);
  2nd → duration of a sweep = atof × π/180 / speed; 3rd → pause = atof (s).
- Defaults: speed 0.2 rad/s, duration 10¹² s (endless), pause 0. A timer in real time (`QueryPerformanceCounter`)
  per instance, started at the loading.
- Installed examples: `RotateY10_ScrTwr` (10 rpm); `RotateZ4D120P2_TimeMarkIn` (z, 4 rpm, 120° in 5.0003 s, pause
  2 s); `RotateY-3_23` (−3 rpm: reverse direction); `RotateY.1_Blimp01` (0.1 rpm); `RotateY0.65_Bird01`;
  `SignRotateX3893` (ROTATE is not at the head: axis x, the text read begins at "TEX3893", without `_` → 0.2 rad/s;
  it is also a free sign, `SIGN`, see below).

**At each frame** (before the drawing, even when the frame is not drawn), for each instance:
- t = time of the timer;
- if t < duration: the Euler angle of the axis (pitch for x, yaw for y, roll for z) receives speed × Δt, Δt =
  `dbl_9D5C78` (duration of the frame; `spec_annexes_physique` §7.1); the matrix is redone (§2);
- otherwise, if t ≥ duration + pause: the timer starts again from 0;
- otherwise (pause): nothing.
The angle accumulates: the next sweep starts from the angle reached, in the same direction. The overshoot of up to one frame is
kept (the last frame of a sweep adds a whole Δt).

**With a free object** (`SIGNROTATEX…`: prefix `SIGN`, moving): both apply. The physics of the objects poses
the instance (`sub_5D2F00`: position and angles) when it integrates the object (awake); in between and during the sleep,
the rotation adds its increments to the posed angles. Asleep, the sign therefore turns on the spot; awake, it follows its physics
(the added angle is lost at each pose). **M** (the poses of the sleeping objects are not rewritten: `spec_circuits` §4.4).

---

## 5. Reflections

### 5.1 Reflection plane (`sub_5E9100`, `sub_5D3040`, `sub_5D2CC0`) — H

- `ReflectPlane=(a, b, c, d)` at the top of a file (SCN or GEN read in the scene) **or** on an instance line: the scene
  takes the plane (normal normalised, d kept) and the flag 0x400; `(0, 0, 0, 0)` removes the flag. On an instance
  line, the instance also keeps this plane as its own (0x2000000). The last one read wins; a GEN of a car therefore sets it
  in the scene of the track.
- Each instance that has a mesh `Reflect=True` (0x200000), when the scene has its plane (or a planar mapper, 0x2), computes
  at each update its **reflected matrix** = world × reflection by the plane of the instance if it exists, otherwise that of the
  scene (Direct3D's reflection: P' = P − 2 (n·P + d) n).
- The `Reflect` flags of the primitives also come from the GMT: bit 0x8000000 of the header (word at +4) → all its
  primitives 0x400000. **None** of the 419,673 installed GMT has this bit (only 0x20 and 0x4000000 are set).

### 5.2 Drawing (`sub_5EAB50`, `sub_6017A0`, `sub_601C50`, `sub_5F8990`, `sub_605320`) — H, M for the starting state

- The main view asks the engine for its 8 buckets with the mode = flags of the scene & 0x401. The scene is born with 0x801
  (`sub_5EA050`): without a plane, mode 1 = **normal drawing alone**; with a plane, 0x401 = **reflected copy + normal drawing**.
  (Mode 2 or 0x400 alone = reflected copies alone: the pass of a planar mapper.)
- In a bucket, for each primitive, in the order of the bucket: if the mode has the copies and the primitive has 0x400000, its
  **reflected copy** is drawn with the reflected matrix of the instance and the **inverse** culling (direction 3 instead of the 2
  of the view), then the culling goes back to that of the view; then the primitive itself. A double-sided material that has just
  drawn a reflected copy keeps the culling of the view for its following normal draws (the "double-sided" state put
  in the cache is not issued again): **M**.
- Visibility: a mesh `Reflect=True` outside the frustum is still tested with its reflected sphere (`sub_5D3750`); its
  copy is drawn if it is seen.
- **Showroom** (`Vview.scn`, `Showroom.MAS`): the car is loaded through its GEN `Spinner` (plane y = 0, normal downwards)
  ; its meshes `Reflect=True` and the scenery `locked`/`not_purchased` (`Reflect=True` in `Vview.scn`) are seen
  **mirrored under the floor**; the floor `SHWFLOOR` (material `ROADSDA`, flag 0x20, blend 5/6, bucket of the blended ones) is
  drawn after, on top: the reflection is seen through it.
- **Track**: eleven race GEN of RallyWorld (`240`, `635M`, `75Turbo`, `944`, `SupraMK3`, `supramk4`, `F2_09`, `VWPolo2`,
  `ImprezaS12`, `BOGEYE_upgrades`…) set the plane in the scene of the track: the parts `Reflect=True` of all the
  cars (only `VWPolo2` has some, 18, among these eleven) then have their mirrored copy under y = 0.

### 5.3 Static cube maps — H

`spec_shaders.md` §5.10 holds: the player's DDS cube textures (stage type 11, `CubeMap`), read by the reflected vector
in world space. Inventory of the 1,646 installed MAS: stages of type 11 in 28,712 (level 0) to 31,215 (level 2)
materials; type 14 (`Normalizer`, generated); **no** type 4 (`ReflectionMap`) nor 10 (`SphereMap`).
A cube stage whose file is not a cube map (a 2D DDS, a picture) still makes a cube texture: `spec_materiaux_textures.md`
§9.2 (28 November 2026: a 2D DDS fills it with the constant (1, 0, 1, 0), magenta or transparent black by its format).

### 5.4 `ReflectionMapper` (`sub_5DF950`, `sub_5EDCB0`, `sub_5ED800`, `sub_5ED490`) — H for the reading, M for the use

- Block: `Type` = `PLANAR` (16), `SPHERICAL` (32), `CUBIC` (64, default); `TextureSize` (32 by default; 128 in the
  constructor if it is not read); `UpdateRate` (s, default 1); `StaticSwitch` (default 1); `TrackingIns` = followed instance
  (its reading **ends** the first part of the block); then lines `Reflector=instance` (instances drawn into the
  map; not found: error). The mapper carries the name of the block.
- Internal views: plane (`REFVIEW`, planes 1 to 1,000 m, background 0, rendering of the reflected copies alone from the main
  view); sphere (`REFVIEW`, 170° × 170°, 1 to 1,000 m, grey background 0x808080); cube (`REFVIEW00` to `05`, 90°, 0.3 to
  2,000 m, grey background, six orientations). A planar mapper gives the scene 0x2 and removes 0x400 from it.
- At each frame (`sub_5EAF70`): if `UpdateRate` has elapsed (real-time timer), the map is redone from the centre
  (position of the followed instance; for the plane, the main view) if the camera is within the radius `StaticSwitch` (1 m by default; corrected on 16 November by the rendering work item, read again in the exe);
  only the `Reflector` instances in the sphere are drawn into it.
- No installed SCN or GEN has any; the link between the map and a stage of a material (type 4 `ReflectionMap` expected) has
  not been followed: **M**.

---

## 6. `Group=` and `GroupMethod` (`sub_5DF780`, `sub_5CDFF0`, `sub_5EAB50`, `sub_5CEDC0`) — H

- Block `Group=name { Type=STORAGE|INSTANCE … Instance=… Light=… Link=… Adjacent=… }`: lists of names (without duplicates),
  type 64 (`STORAGE`) or 128 (`INSTANCE`); name kept on 31 letters in capitals; added to the groups of the scene.
- Drawing of a view: first the ordinary list of the instances; then, if the scene has a method:
  - `LinkSingle` (0x1000): the "current" group of the camera (kept from one frame to the next as long as the camera is in its
    sphere; otherwise the nearest group whose sphere and six planes contain the camera, among the **adjacent ones**
    of the current one (`Adjacent=`, and not the links; corrected on 16 November by the rendering work item), then among all the groups not `STORAGE`); its instances, then those of its linked groups;
  - `Dynamic` (0x2000): all the groups not `STORAGE`, each tested against the view (sphere, planes).
- Without any `Group=`, the two methods draw nothing more: **`GroupMethod` alone has no effect** (134 SCN and the
  showroom). No installed scene has a group. The construction of the spheres and of the planes of a group and the removal of its
  instances from the ordinary list have not been followed: **M**.

---

## 7. `IncludeFile` (`sub_5E0AF0` → `sub_5E0FF0`) — H

At the top of a file: the named file is looked for through the file window of the scene (`sub_5DE270`: path, search
folders, then open archives), read entirely as a scene (same rules, same window, same scene), then the
reading of the calling file resumes. Not found or in error: the reading of the scene stops in error. No scene
installed. An inclusion of itself loops endlessly in the game.

---

## 8. Views (`sub_5DE600`, `sub_5FF900`) — H

- `Clear=True`: at each frame, the view clears colour **and** depth with its `Color`; `Clear=False` (251 views out of 270)
  : depth alone, the colour keeps what was there (content undefined from one frame to the next). Default: false.
- 19 installed views have `Clear=True`: for example Barcelona, main view (121, 203, 233), mirror (255, 255, 255).
  This background is seen only where nothing is drawn (the sky covers almost everything).
- `Size`, `Center` (≤ 1: fraction of the screen): the game's camera then sets the view back to full screen; `Orient`, `Pos`,
  `Dir`: set again by the camera; `BGMap`, `SeparateSurface`: read without effect.

---

## 9. Others

### 9.1 `Planes=(n)` (`sub_5DAE60`, `sub_5DAFD0`, `sub_5CBB10`) — H

The six local planes of a view are, in order: two sides, top, bottom, near, far. A mesh tests its
first n (6 by default); with n ≤ 4, neither the near plane, nor the far plane, nor the distance test "centre − radius
> far". What these tests reject is entirely outside the displayed depth (the GPU cuts it): **the picture is
the same**, only the cost changes.

### 9.2 LOD (`sub_5DAE60`) — H

A mesh is seen if LODIn·k < d ≤ LODOut·k, d = distance from the eye to the centre of its sphere (world), k = multiplier
of the view (+0xAC, set by the camera). Before this test: rejection if the sphere is outside the sphere of the view or (n > 4) beyond
the far plane. LOD chain: `spec_circuits` §1.5.

### 9.3 `ZBias`, `ZBuffer`, `Deformable`, `SphereTarget`, `Special1`, `Change`

- `ZBias`: depth offset (the engine passes it to each primitive); no installed scene or GEN. **H** for the
  reading, **B** for the exact render state (not followed).
- `ZBuffer=False`: flag 0x10 of the mesh; its use at the drawing has not been found in the application of the states of the
  materials (`sub_5FEC20`): **B**. No installed scene or GEN.
- `Deformable`, `SphereTarget`, `Special1`: flags and values stored; no drawing effect. `Change`: no reader.

---

## 10. What the port must do

1. Reader: tables without a cap smaller than the game (the port stopped at 3,072 `MeshFile` lines: 52 of the 139 installed SCN
   have more, up to 35,661 for `Hermanv3`); `IncludeFile`; `Pos`/`Orient` pose of §2; `Billboard`,
   `Stamp`; `Reflect`, `ReflectPlane`; `Planes`, `ZBias`, `ZBuffer`, `Group`, `GroupMethod`, `ReflectionMapper` read.
2. `Billboard`/`Stamp`: orientation per view (§3), LOD of the mesh.
3. `ROTATE`: reading and law of §4.
4. Planar reflections (§5.1, §5.2): reflected copies of the `Reflect` parts of the cars (showroom and track) and of the meshes of
   the scene, inverse culling, before the part in its bucket.
5. Views: clear to the `Color` of the view with `Clear=True`.

## 11. Check values

- Targa Florio (`Regular_Grid`): 3,400 instances `Billboard=True` (Historical, Regular, rally: 3,401, 3,401, 3,401 lines),
  24,928 `MeshFile` lines, `LODOut` 400 to 600 m.
- Barcelona_GP: 18 `ROTATEZ4D120P2_TIMEMARK…`: 120° in 5.0 s then 2 s of stop, always in the same direction (a cycle of
  7.0 s, three cycles per full turn).
- Showroom: the car is seen upside down under the floor, through it; the curtain `locked` and the board `not_purchased`
  too.

## 12. Uncertainties

1. Writer of `dbl_9D5C78` not read again: "duration of the frame" according to `spec_annexes_physique` §7.1 (game time of the frame).
2. Exact rendering of `ZBias` and `ZBuffer=False` (§9.3); no installed scene.
3. Link of a mapper with a material (§5.4); no installed scene.
4. Construction of the groups (§6); no installed scene.
5. Cache of the "double-sided" state after a reflected copy (§5.2): read, not measured.

## 13. IDA landmarks

| Landmark | Role |
|---|---|
| `sub_5E0AF0` | top of a scene file |
| `sub_5E0FF0` | load a scene (whole file, or `IncludeFile`) |
| `sub_5DFD30` | block `Instance` |
| `sub_5DE600` | block `View` |
| `sub_5DF780` | block `Group` |
| `sub_5DF950` | block `ReflectionMapper` |
| `sub_5D4A10` | load a `MeshFile` and pose the instance |
| `sub_5D2F00`, `sub_5D2E50`, `sub_5D2EA0` | set pos + angles, set angles, add to the angles |
| `sub_5C7EC0`, `sub_5C7E30` | matrix from the angles (row vector), position |
| `sub_5D3620`, `sub_5D3750` | update of an instance (Billboard/Stamp), visibility per view |
| `sub_5DAE60`, `sub_5DAFD0` | visibility of a mesh (LOD, planes) |
| `sub_5CBB10`, `sub_5CC330` | local planes of the view |
| `sub_4971E0`, `sub_497010` | `ROTATE`: reading, law per frame |
| `sub_5E9100`, `sub_5D3040`, `sub_5D2CC0` | reflection planes, reflected matrix |
| `sub_6017A0`, `sub_601C50` | drawing of the buckets, reflected copies |
| `sub_5ED800`, `sub_5ED490` | mapper: views, update |
| `sub_5EAB50`, `sub_5CEDC0` | drawing of a view, current group |
| `sub_5FF900` | clear of a view (`Clear`, `Color`) |
| `sub_5EA050` | constructor of the scene (flags 0x801, fog 8) |

## 14. `ReflectionMapper` read again in full (16 November 2026, evening, copy `p2_5`)

Completes and corrects §5.4. Landmarks: `sub_5DF950` (block), `sub_5EDCB0` (creation), `sub_5ED800` (views), `sub_5ED0D0` (map), `sub_5ECD60` (followed instance), `sub_5ED430` / `sub_5EDC70` (reflectors), `sub_5ED490` (rendering), `sub_5EAF70` (before each view), `sub_5ECD90` and `sub_58D060` (WORLDREF), `sub_5ECFF0` (constructor).

### 14.1 Reading of the block — H

- First loop, line by line up to the end of the block or up to the line `TrackingIns` (which ends it): `Type` (`PLANAR` 16, `SPHERICAL` 32, `CUBIC` 64; default 64), `TextureSize` (integer, default 32), `UpdateRate` (default 1), `StaticSwitch` (default 1), `TrackingIns` (name). A `Reflector` line read in this first part is ignored.
- The mapper is created with these values; the instance of `TrackingIns` is looked for by its name among the instances already read (`sub_5D3370`); not found, the mapper follows nothing.
- Second loop up to the end of the block: each `Reflector=name` looks for the instance among those already read; not found: "Invalid reflector instance pointer" (journal), the line is lost. An instance is kept only if one of its own meshes (not those of its children) carries the mask of the mapper, 0x8000000 (`Reflect=True`). Without `TrackingIns`, the first loop stopped at the brace: the second reads the following lines of the file up to the next closing brace.
- Consequence: the reflectors must precede the block in the file, and the map exists from the block on (§14.2): a material read after it finds it by its name.

### 14.2 The map — H

- Created at the reading of the block (size > 0): texture "`RMAP%03dTEX`" (the rank of the mapper in the scene, 0 for the first), side `TextureSize` × `TextureSize` (a power of 2, otherwise "Texture … is not power of 2 size" and "Error creating reflection mapper": the block returns an error at the reading of the scene, M on what follows; the port logs it and skips the mapper), one level, in the format of the display target, 2D (type 76) for `PLANAR` and `SPHERICAL`, cube (type 92) for `CUBIC`, render target (0x8002); entered in the texture register of the scene (`sub_5F9270`): any material that names this texture (track, car, showroom) takes it, and its stage reads it as the program of its material reads a stage of that kind (a cube stage by the reflected vector). No code adds a generation of coordinates of the mappers' own.
- The views: `PLANAR` one view `REFVIEW` (planes 1 and 1,000 m, black background); `SPHERICAL` one view `REFVIEW` of 2.967236 rad (170°) on both axes, planes 1 and 1,000 m, grey background 0x808080, orientation that of the creation (along +z); `CUBIC` six views `REFVIEW00` to `05` of 1.5708897 rad (90.005°), planes 0.3 and 2,000 m, grey background, whose angles give the six faces of Direct3D (+x, −x, +y, −y, +z, −z), view i writing face i.
- The range of the mapper (+0x44): the largest far × √(tan²(fx/2) + tan²(fy/2)) of its views (about 2,829 m for `CUBIC`, 16,166 m for `SPHERICAL`); that of a `PLANAR` is taken at each rendering from the main view (+0xA0 of the view).
- A `PLANAR` mapper removes 0x400 from the flags of the scene and sets 0x2: the main view no longer draws the reflected copies; they go into the map.

### 14.3 The rendering, before each view — H

`sub_5EAF70` calls, for each view of the scene and each mapper, `sub_5ED490` then draws the view. For a mapper:
1. Has its real-time timer (started by the constructor) reached `UpdateRate`? Otherwise nothing; if so, it starts again.
2. It is redone only if it follows a moving instance (0x100, set by `sub_5ECD60` when the followed instance has the flag 0x100000), if it is `PLANAR` (0x200), or if it has never been drawn (0x2).
3. `PLANAR`: centre and range = the sphere of the view. Otherwise: centre = the place of the followed instance (without an instance: the origin, value of the constructor); if the camera (position of the view) is farther than `StaticSwitch` from the centre, flag 0x8 and nothing.
4. The buckets of the scene are emptied, then each mesh carrying the mask 0x8000000 of a reflector, whose sphere touches that of the mapper, is put into them directly (`sub_5EA6B0`): neither LOD, nor VisGroups, nor test of the view.
5. `PLANAR`: the view takes again the projection and the pose of the main view and draws the buckets in mode 2 (the reflected copies alone, inverse culling). `SPHERICAL`: the view posed at the centre draws in mode 0. `CUBIC`: the six views posed at the centre draw in mode 0, the last one finishing the target.
6. The display target is rendered (method +640), the flag 0x2 set.

### 14.4 WORLDREF — H

`sub_58D060` (change of the display mode of a car) looks, in modes 0 (outside) and 2 (TV cockpit), for the mapper named `WORLDREF` (`sub_5ECD90`; missing: "Reflection mapper WORLDREF not found" in the journal, without any other effect) and gives it the root instance of the car. A mapper that follows a moving instance is redone at each `UpdateRate`. The changes of mode: at the putting on track of each car (in order), at the change of watched car (the old one goes back to 0 first), at the change of camera of the watched car, and at the reset (mode applied again): WORLDREF follows the last car switched to 0 or to 2. It is therefore not always the player's car: in cockpit view (mode 1), it is the last car put on track.

### 14.5 What the port does (rfvita, 16 November 2026, evening)

`track.c` (`rmap_new`, `rmap_line`, `rmap_resolve`, `rmap_paths`, `rmap_render`, `track_mappers_frame`), `race.c` (`worldref_frame`, call before the main view), `gfx.h` `gfx_cube_from_targets` (vitaGL: the six faces read back after the drawing and resampled in longitude / latitude on the processor; Vulkan: copies of the faces into the layers of the cube), `spin.c` (the plane of the copies removed from the main view with a `PLANAR` mapper). Named differences: the maps are kept from one track to the next by rank (a car may still hold one); the centre of a fixed followed instance is its `Pos` (or the middle of its meshes); the sphere test is done per batch of the port (meshes grouped); a `PLANAR` without any plane draws nothing (the game would draw the non-reflected copies, inverse culling).

### 14.6 Differences of §14.5 resolved (same evening)

- Each reflector mesh has its batches in the map and its sphere (that of the file, moved with the pose) is tested alone, Dyn included (matrix of the moment), without LOD or field: the rule of `sub_5ED490` mesh by mesh.
- The centre of a mapper that follows an instance is the place of the instance: the origin of its first mesh as its loading posed it (`sub_5D4A10`: pivot of the GMT or given pose); a free object carries it with it. On Brianza, `GStandMainA` is at (0; 0; 0), the pivot of its GMT.
- `PLANAR` without a plane: the main camera, back faces shown (`glview_scene_flip`), black background.
- `TextureSize` that is not a power of 2 (above 0): `sub_5DF950` returns an error, `sub_5E0AF0` stops the reading, `sub_5E0FF0` then `sub_5EA4F0` ("Error initializing scene file %s") and `sub_4900B0` ("CUBE error loading scene file %s: %s") pass it up, and `sub_463B40` stops the loading of the session (H). The port makes the loading of the track fail with this message. A size 0 makes no map, without an error.

### 14.7 Port, continued (18 November 2026)

- Timer: started with the mapper at the reading of the scene (`sub_5ECFF0`), so that the first frame finds it due.
- `WORLDREF` waits for its first car: the game gives it one by posing the cars (`sub_58D060`) before its first frame; the port sets its field a few frames after the first.
- `~Reflection Map Seconds` (`port.h`, 0 on both machines): a key for a console that would not keep up. Vita3K: 8 to 10 ms per `CUBIC` map of 128 (wait for the GPU, read-back, longitude / latitude resampling), 60 frames/s held at 0.2 s. The console remains to be measured.
- Lost device (PC): faces and cube redone cleared, like the game's targets at its restoration; the map comes back at the next drawing of the mapper according to its rule (a fixed mapper already drawn stays empty, M: the flag 2 of the game after a `Reset` has not been read again).
