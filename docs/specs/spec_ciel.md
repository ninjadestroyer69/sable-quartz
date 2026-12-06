# Clean-room specification — Sky, clouds and fog of the scene (rFactor 1.255)

16 November 2026, sub-work item `g2` of the rendering. Survey on the copy `p2_g2\rf.i64` (queries `q.py`, database closed without saving, outputs `g1.txt` to `g32.txt` outside the repository) and on the player's files read only (37 SCN of `GameData`, 96 SCN of `Rallyworld` that have a `SKYBOXI`, 135 GDB, `coreshaders.mas` read locally to know which vertex shaders write the fog, MAS of the RallyWorld skies). Everything is written in my own words; the `sub_XXXXXX`, addresses and offsets are only **landmarks**. Certainty: **H** high (read in the code and cross-checked), **M** medium (read, part of the path not followed or a meaning deduced), **B** low (deduced).

Neighbouring notes, **not copied**: `spec_meteo.md` §2 (clock H, sun, colours according to the hour, pictures of the sky `SKY`), §3 (fog according to the rain, n̄); `spec_circuits.md` §1.2 to §1.7 (reader of the SCN, instances recognised by their name); `spec_shaders.md` §5.8, §5.9, §6.4, §13.2, §13.4 (register c9, fog of the shaders); `spec_phares.md` §6 (headlight pass without fog); `spec_effets.md` §2.3 (bucket of the particles). The shadows (`Sky Update Frames`, `ShadowMinSunAngle`) are in `spec_ombres.md`; the `NIGHTLIGHT…` lamps and the emissive of the `NIGHT_` materials in the work item of the scene's lights.

Notations: H hour of the day in seconds (`spec_meteo` §2.1); s sine of the sun's height; a < b ≤ c < d the `SkyBlend…` thresholds; n̄ smoothed clouds; dt duration of the frame (playback time in replay); "eye" the position of the main camera.

---

## 0. The essentials

1. **The sky follows the camera once per frame** (`sub_5C32E0`, in the rendering update `sub_497010`): the instance `SKYBOXI` is set at (x₀ + P·eye_x; y₀; z₀ + P·eye_z), P = `Skybox Positioning` of the PLR (1 by default, 0 to 1); its children named `CLOUDS`, `CLOUDSNY` and `CLOUDRNY` also rise with the eye (local y = y₀ + eye_y). The mirror sees the same sky (set once, from the main camera). **H**
2. **The sky is caught in the fog** like the rest: the fog is enabled for each drawing bucket whose byte of the engine's table is 1, and the eight bytes are 1 from the construction of the engine without any code changing them; all the game's vertex shaders (the sky's included) write the radial linear factor of c9. Under rain, the sky therefore takes the colour of the fog. **H**
3. **Buckets of the sky** (0, and 1 for the blended sky): drawn without a depth buffer (neither test nor write), with a projection near 1 m / far **10,000 m**, then the view's projection is restored for the following buckets. A mesh of `SKYBOXI` whose material is not in a sky bucket is drawn in its bucket (depth and planes of the view), but **follows the camera** with its instance. **H**
4. **Day factor J** (`sub_5C22A0`, at each frame): 0 before 4:00, ramp up to 1 at 6:00, 1 until 18:00, ramp down to 0 at 20:00; g = rounding(255·J). When g changes, **all the vertex colours** of the first mesh of `SKYBOXI`, of `CLOUDS` and of each instance of the cloud lists become (g; g; g), with the alpha of vertex 0 of this mesh. Brianza: the distant scenery `BKA`/`BKB` goes black at night; RallyWorld: the horizon `horizon.gmt` too. **H**
5. **Clouds**: alpha per vertex of the first mesh (fine weather: rounding(254·min(1; 2(1 − n̄))), rain: 254·n̄ or, with `Cloud Blend`, a front that crosses the box of `CLOUDSNY`), instances shown or hidden according to this alpha, scrolling of the texture coordinates of the `CLOUDSNY`/`CLOUDRNY` materials at (½u + ½)·`Cloud Scroll` per second. Installed content: `rondecevenole` (RallyWorld) only. **H**
6. **Fog of the scene**: `FogMode`, `FogIn`, `FogOut`, `FogDensity` of the SCN (dry state), colour of the hour from the GDB **at each frame, as integers 0–255**, planes blended towards those of the rain (`spec_meteo` §3.4); nothing is excluded from it except the headlight pass, the 2D and what a mod shader excludes itself (the `LightFlare` glows write 100,000). The particles (sprays included) are in bucket 5 and are therefore in the fog. **H** (particles: **M**)
7. **No sun, moon or stars**: the game has no object nor texture of the sun, the moon, the stars or a lens flare; the sun is only the direction and the colour of the directional light. The only objects of the sky are `SKYBOXI` and its children (`SKY`, `CLOUDS`, `CLOUDSNY`, `CLOUDRNY`, `CLOUDY`, the domes `SUNRISE`, `DAY`, `SUNSET`, `NIGHT`). **H**

---

## 1. The keys

### 1.1 PLR (`[ Graphic Options ]`, registered at 0x4560A5–0x45613C)

| Key | Default | Bounds | Effect | Landmark |
|---|---|---|---|---|
| `Cloud Scroll` | 0 | 0 to 0.01 | maximum speed of the scrolling of the clouds (§4.3) | `flt_754B18` |
| `Cloud Blend` | 0 | 0 or 1 | rain front that crosses the sky (§4.4); the help text says "only with a sky above, not as a cylinder" | `byte_754B3C` |
| `Skybox Positioning` | 1 | 0 to 1 | share of the camera's movement that `SKYBOXI` follows in x and z (§2.2); "< 1 brings the sky closer when driving towards it" | `flt_754B54` |
| `Sky Update Frames` | 150 | ≥ 1 | rate of the fixed shadows only (`spec_ombres.md`) | — |

The bounds are those of the key's registration (default, minimum, maximum); the bound at the reading of the file is that of the options class, not read again (**M**). The player's PLR (`xfg`) has 0; 0; 1.0.

### 1.2 SCN

- Keys outside a block (`sub_5E0AF0`): `FogMode` (`LINEAR`, `EXP`, `EXP2`), `FogIn`, `FogOut`, `FogDensity`, `FogColor` (§5.1), `AmbientColor`.
- Block `View` (`sub_5DE600`): `Clear` (flag 2 of the view) and `Color` (default 72; 72; 72) decide the clearing of the view (§2.5).
- Instances recognised by their name (names put in capitals at reading, compared exactly): §2.1, §3, §4.1, §6.

### 1.3 GDB

`Latitude`, `NorthDirection`, `RaceDate`, the twelve `…RGB`, `SkyBlendRange`, `SkyBlendSunAngles`: `spec_meteo.md` §2.2 and §2.3, with two precisions read again here (`sub_5C6860`):
- **without `Latitude`, the game takes 0** (likewise `NorthDirection` 0, date "March 21") and still computes the sun and the colours of the hour: there is no case "colours of the SCN kept". The 135 installed GDB all have `Latitude`, `DayFogRGB` and `DayAmbientRGB`. **H**
- `SkyBlendRange` is read first, then `SkyBlendSunAngles` replaces it; each is taken only if its four values are read and in order (a < b, c ≥ b, d > c; in degrees for the angles, before the sine), else a message and the previous value stays. **H**

---

## 2. The sky: `SKYBOXI`, following the camera, drawing

### 2.1 Search (`sub_5C2F80`, at the loading of the track, called by `sub_5C65A0`)

- `SKYBOXI`: the first instance of this name in the whole scene. The search (`sub_5D3370`) walks the top instances in order and, for each, **its children first** (recursively), then the instance itself: it is the order in which the blocks **close** in the file. **H**
- Under `SKYBOXI`, by the same search: `CLOUDS`, `CLOUDSNY`, `CLOUDRNY`; their starting local position is kept. **H**
- The game also looks up, at the preparation of the session (`sub_5C6860`), under `SKYBOXI`: `SUNRISE`, `DAY`, `SUNSET`, `NIGHT`, `CLOUDY`; and in the whole scene the instance `SKY` and the material `SKY` (§3.3). **H**
- Installed tracks: 96 SCN have `SKYBOXI` (Brianza and the tracks of `GameData`: `skyboxi.gmt` + child `Sky`; RallyWorld: 88 have the child `CLOUDS` = `horizon.gmt`, often with `NightLight00Glow` and `Sky`; `rondecevenole` also has `CLOUDRNY` = `rsky.gmt` and `CLOUDSNY` = `ssky.gmt`). None has a dome nor `CLOUDY`.

### 2.2 Following the camera (`sub_5C32E0`, at each frame, before the computation of the weather)

- The main camera gives the eye (`sub_5CBE80` returns **minus** the position: that is why the code subtracts). **M** on the sign read, **H** by the effect (the sky follows the camera).
- `SKYBOXI`: position = (x₀ + P·eye_x; y₀; z₀ + P·eye_z), P = `Skybox Positioning`. With P = 1 the sky is centred on the camera in x and z, at its original height. **H**
- `CLOUDS`, `CLOUDSNY`, `CLOUDRNY` (those of §2.1): local position = (x₀; y₀ + eye_y; z₀); they rise and fall with the camera, and their children with them. **H**
- Once per frame, from the main camera: the mirror (drawn afterwards) sees the sky at the same place. **H**
- The orientation of `SKYBOXI` is not touched. **H**

### 2.3 Drawing of the sky buckets (`sub_6017A0`, per view)

For each view, the eight buckets in the order 0 to 7 (`spec_shaders.md` §6.4):
- **bucket 0**: the view is cleared (§2.5), the depth test is cut (`D3DRS_ZENABLE` 0), the projection takes near 1 m and far 10,000 m (`sub_5CC330(1, 10000)` then `sub_5CB830`: view, projection and shader constants of the view), then the bucket is drawn;
- **bucket 1** (blended sky): drawn with the same projection, then the view's projection (its `ClipPlanes`, the factor of `Auto Detail Framerate` included) is restored;
- **buckets 2 and following**: depth restored (`ZENABLE` of the view), planes of the view.
- The sky therefore writes no depth, is not hidden by it, and everything beyond 10,000 m from the eye (or closer than 1 m) is cut from it. **H**
- The bucket comes from the material (bit 0x100: sky; with the blend, bucket 1), not from the instance: a mesh of `SKYBOXI` whose material is ordinary (e.g. `PASTURES` of `skyboxi.gmt` of Pikes Peak, `SKY_KENYA_DAY_…` of Africanraid, `GRDR` of Targa Florio) is drawn in bucket 3, with the depth and the planes of the view, but at the place of its instance, so **following the camera**. **H**
- **Every view of every scene: the showroom's too** (28 November 2026, copy `p2_showroombg`). The main menu's showroom widget (`sub_500C90`) sets the view's rectangle and calls `sub_5E91B0`, as the race's display widget (`sub_4C8510`) does: for each scene `sub_5EAF70`, for each of its views `sub_5EAB50`, which hands the renderer's method +0x20C (`sub_6017A0`, the buckets above) the view; bucket 0 starts with the method +0x208 (`sub_5FF900`, the clear of §2.5). A material with 0x100 in the showroom's scene is therefore drawn as a track's sky: SSTR's showroom (`GameData\Vehicles\Shift_Street\Vview.scn`, `ClipPlanes=(0.05, 850.00)`, its mesh `crema2.gmt` with the material `SKY`, flags 0x68900903, a dome whose vertices lie 309 to 1,336 m from the scene's origin) keeps its horizon beyond the view's 850 m. **H**

### 2.4 Fog on the sky (`sub_601C50`, `sub_5EEB40`, `coreshaders.mas`)

- The drawing of a bucket sets `D3DRS_FOGENABLE` = (the scene has a fog mode) **and** (byte of the bucket in a table of eight bytes of the engine, +0x236C). **H**
- The engine's constructor (`sub_5EEB40`) sets the eight bytes to 1; no other write of these bytes exists in the exe (search for the accesses by offset 0x236C to 0x2373 in all the code, and by base 0x2344 beside it). **H**
- All the game's vertex shaders except the two of the shadow (`vs11_shadowDraw…`) write `FOG = c9.y − c9.x·|eye → vertex|`, including `vs11_noShade` and `vs20_noShade`, those of the material `SKY` (`L…DiffuseT0lerpT1`); c9 is that of the scene (§5.4). **H**
- So the sky is in the scene's **radial linear** fog, like the track: at Brianza (100 → 4,000 m), a dome 1,000 m from the eye takes 23 % of the fog's colour; under rain (`spec_meteo` §3.7: 483 m, 261 m), the sky becomes the colour of the fog. The distance is that of the vertex as placed (the sky follows the camera: the distance is that of the dome). **H**

### 2.5 Clearing of the view (`sub_5FF900`, per view, before bucket 0)

- If the view has `Clear=True` (flag 2): colour **and** depth cleared, colour = `Color` of the view. Otherwise: **depth only** (likewise with a background map `BGMap`: the map is drawn, then the depth cleared). **H**
- 194 installed views out of 196 have `Clear=False`; the mirrors of Pikes Peak and of Africanraid have `Clear=True`, `Color=(235, 253, 247)`. With `Clear=False`, what the sky does not cover keeps what the buffer had; no clearing of the whole frame at the start of the frame was found (**M**): it is not a value of the game.
- **In the menus** (28 November 2026): the showroom's view is drawn by its widget among the page's widgets, after the page's `Surface` picture and the widgets before it; with `Clear=False` (every showroom scene a series uses: the game's, RallyWorld's, rF3's, F1_2000_RVR's and SSTR's `Vview.scn`) what its scene does not cover keeps the menu's picture. The user's picture of the real game (the Panoz series' showroom, 2026-11-26) shows the series' picture around the turntable, as the port draws it. **H**

### 2.6 No sun, moon, stars

Search of the exe's strings: no `MOON`, no object `STAR` (only starting texts), `FLARE` only for the fenders (`FenderFlare`), `SUN…` only the `Sunrise…`/`Sunset…` keys of the GDB and the domes. No object is created for the sun; the sun's reflection exists only through the specular of the materials (directional light). **H**

---

## 3. Day factor J, domes, `CLOUDY`

### 3.1 Factor J (`sub_5C3C80` → `sub_5C22A0`, at each frame, after §2.2)

- J(H) = 0 if H < 4:00; (H − 4 h)/2 h up to 6:00; 1 up to 18:00; (20 h − H)/2 h up to 20:00; 0 afterwards (bounds: 14,400, 21,600, 64,800, 72,000 s). **H**
- g = rounding to nearest of 255·J (`fistp`, to even on a tie); colour = g repeated on the three channels. **H**
- If this colour differs from the last one set (the first time always): for each instance of the list `SKYBOXI`, `CLOUDS`, then the instances `CLOUDSNY…`, then `CLOUDRNY…` (§4.1), 16 at most: its **first mesh** has **all its vertex colours** replaced by (g; g; g), with as alpha that of **its vertex 0** at that instant (`sub_5DB3C0` reads, `sub_5DB1F0` writes all the vertices of all the groups). The children (`Sky`, `NightLight00Glow`…) and the other meshes do not change. **H**
- Effect: the vertex colours multiply the result of the game's shaders; the first mesh of `SKYBOXI` (Brianza: `skyboxi.gmt`, sceneries `BKA`/`BKB`) and of `CLOUDS` (RallyWorld: `horizon.gmt`) go from white (6:00–18:00) to black (before 4:00, after 20:00). As the first setting happens at the first frame, vertex colours or alphas proper to the file on these meshes are lost from the start. **H**
- The tint is not linked to the sun (hour only, neither date nor latitude). **H**

### 3.2 `CLOUDY`

At the start of a session, the instance `CLOUDY` found under `SKYBOXI` is hidden (`sub_5D2FC0(0, 0, 0)`: the instance alone, not its children) and nothing shows it again. **H**

### 3.3 Domes (`sub_5C3C80`, at each frame), only **without** an instance `SKY` or without a material `SKY`

With the instance and the material `SKY`, the game takes the pictures of the sky (`spec_meteo` §2.4) and does not touch the domes. Otherwise, for each dome (instance under `SKYBOXI`, material of the same name in the scene), with the weight w of its state (same weight as for the colours, `spec_meteo` §2.3):

| Dome | Shown when | w |
|---|---|---|
| `SUNSET` | a < s < d and H > 12:00 | (s − a)/(b − a) if s ≤ b; 1 if s ≤ c; 1 − (s − c)/(d − c) |
| `DAY` | s > c | (s − c)/(d − c) up to d, then 1 |
| `SUNRISE` | a < s < d and H < 12:00 | like `SUNSET` |
| `NIGHT` | s < b | 1 − (s − a)/(b − a) above a, else 1 |

- Shown: the instance and its children (`sub_5D2FC0(1, 1, 1)`), ambient alpha of the material = rounding(255·w)/255 (`sub_5D7E60(2, …)`). Hidden: the instance alone (`sub_5D2FC0(0, 0, 0)`), the alpha is not changed. **H**
- `DAY` turns about its vertical axis by 0.005 rad per second of dt (orientation + (0; 0.005·dt; 0) at each frame, `sub_5D2EA0`). **H**; direction of the game's yaw: **M**.
- No installed track has a dome.

---

## 4. Clouds

### 4.1 Lists and materials (`sub_5C2F80`)

- List `CLOUDSNY` (fine weather): the instance `CLOUDSNY` under `SKYBOXI` (§2.1) if it exists, then **all the top instances** (not the children) whose name begins with `CLOUDSNY`. Likewise for `CLOUDRNY` (rain). **H**
- Materials: the first material of the scene named exactly `CLOUDSNY`, and `CLOUDRNY` (`sub_5D98B0`). **H**
- Box of the front: x_min and x_max of the vertices (frame of the mesh) of the meshes of the instance `CLOUDSNY` **under `SKYBOXI`** (`sub_5893A0`); without it the box is empty (x_min > x_max) and the rain clouds are **never** touched (neither alpha nor visibility). **H**; level-of-detail filter of `sub_5893A0`: **M** (all the meshes of a sky go through it).
- Scrolling speeds: four draws from the shared table **u** (that of the effects, `flt_B23C54`, common counter `dword_B23C50`), in the order u_S, v_S, u_R, v_R: speed = (½·draw + ½)·`Cloud Scroll`. The four draws happen at each loading of a track, even without clouds and with `Cloud Scroll` = 0. **H**

### 4.2 Textures `WCCLOUDS` / `WCCLOUDR` (`sub_5C19F0`, `sub_5C1750`, `sub_5C18A0`)

- At the loading of a track different from the previous one (name of 11 letters at most compared), the game opens `LOGOMAP.MAS` **of the track's folder** (same path as the logos of the pits, `sub_483640`). If it opens: among the files of the MAS (256 at most of each kind), those whose name begins with `CLOUDS` and those with `CLOUDR` (exact comparison, case of the MAS); one of each is drawn by `rand() % count` (the game's random generator, only if there is at least one). **H**
- Then, for each letter L from A to D: the material named `WCCLOUDS`L takes the texture `<base>L<ext>`, else `<base><ext>`, else the name drawn (`<base>` = the name without extension and without its last letter if it is A to D; `<ext>` = its extension, `.TGA` without one); likewise `WCCLOUDR`L. An absent material or a texture not found leaves the material as it is (message). **H**
- In a network game, the drawn names are sent to the clients (class 1, type 5): irrelevant in solo.
- Installed: **no** `LOGOMAP.MAS` in any track folder, **no** material `WCCLOUDS?`/`WCCLOUDR?` in any GMT (the RallyWorld skies name their textures directly). Nothing to show on the installed content; no draw is made.

### 4.3 Scrolling (`sub_5C32E0`, at each frame)

For each instance of a list, if the material of its kind exists and its speed is not zero: in **all the meshes of the instance** (not its children), the groups whose material is that of the kind get their **first texture coordinates** increased by (speed_u·dt; speed_v·dt) (`sub_5D31B0`, written into the vertices: the offset accumulates as long as the track is loaded). **H**

### 4.4 Alpha and visibility (`sub_5C32E0`, when n̄ differs from its last value; the first frame always)

- `CLOUDSNY…`: A = ⌊0.5 + 254·min(1; 2(1 − n̄))⌋; all the vertices of the **first mesh** of each instance take the alpha A (colours kept); instance and children **shown** if A > 0, **hidden** otherwise (n̄ > 0.999). **H**
- `CLOUDRNY…` (only if the box of §4.1 is valid): base = n̄ and slope 0; with `Cloud Blend`: base = 2n̄ − 1 and slope 1. For each vertex of the first mesh: α = base + slope·(x − x_min)/(x_max − x_min), x its coordinate in its mesh; alpha = 0 under 0, 254 above 1, else ⌊254·α + 0.5⌋. Instance and children shown if n̄ > 0, hidden otherwise. **H**
- Order in the frame: §4 (with the n̄ of the previous frame) then §3.1 (J). A change of J sets all the vertices back to the alpha of vertex 0; a `Cloud Blend` front is redone only at the next change of n̄. **H**
- Fog, blending: those of the material and of the scene (§2.4). Installed: `rondecevenole` (`ssky.gmt` material `CLOUDSNY`, `rsky.gmt` material `CLOUDRNY`, both blended, sky bucket).

---

## 5. Fog of the scene (complete rule)

### 5.1 Starting values (SCN, `sub_5E0AF0`)

`FogMode`: `LINEAR` → linear mode, `EXP`, `EXP2`; any other value or no key: **no fog** (mode 0). `FogIn`, `FogOut`, `FogDensity`: the planes of the dry state (`spec_meteo` §3.4). `FogColor`: starting colour, replaced from the first frame by that of the hour (§5.2). Installed: 33 SCN `LINEAR`, none `EXP`/`EXP2`. **H**

### 5.2 Colour (`sub_5C3C80`, at each frame)

Colour = sum of the `…FogRGB` colours of the four states × their weights (`spec_meteo` §2.3), black defaults; converted to **integers** by rounding to nearest (`fistp`) before being given to the engine (`sub_5E8FF0`); likewise the ambient and the colour of the sun (`sub_5E8B20`, `sub_5EE4D0`). The second "cloudy" triplet changes nothing (`spec_meteo` §3.1). **H**

### 5.3 Planes according to the rain

`spec_meteo` §3.4 (ported): at each frame, start, end, density given to the engine (`sub_5E9020`, `sub_5E9050`, `sub_5E9080`). The mode and the colour do not change with the rain; `RainyFogColor`, `IntermediateFogColor`, `RainyDarkness` have no effect. **H**

### 5.4 What the engine does with it (`sub_5FF470`, `sub_5F7920`, `sub_601C50`)

- Per scene: colour, start, end, density in the Direct3D states; `FOGVERTEXMODE` according to the mode; c9 = (1/(end − start); end/(end − start); 0; 0) (`spec_shaders` §13.2). The same values for the main view and the mirror. **H**
- Per bucket: `FOGENABLE` = non-zero mode × byte of the bucket (all at 1, §2.4). **H**
- With a vertex shader (all the materials of the track and of the cars), **radial linear** fog whatever `FogMode` (`spec_shaders` §13.4, ported). **H**

### 5.5 What is not in the fog

| What | Why | Landmark |
|---|---|---|
| headlight pass | `FOGENABLE` 0 for it | `sub_600E40`, `spec_phares` §6.3 |
| 2D, HUD, menus | outside the scene | — |
| `L2LightFlare…` glows of the mods | their shader writes `FOG = 100 000` | `spec_shaders` §13.4 |
| the two shaders of the shadow | do not write `FOG` | `vs11_shadowDraw…` |

Nothing else: neither the sky (§2.4), nor the blended objects, nor the particles. **H**

### 5.6 Particles and sprays under the fog (for the work item of the effects)

The blended particle systems are drawn in **bucket 5** (`spec_effets.md` §2.3), whose fog is active: drops, sprays (`Reaction=spray`), smoke, dust, sparks, wet band are caught in the scene's fog like the other objects of the view (colour of the hour, planes according to the rain). Their program `L0NOLIGHTING` is internal to the exe (not in `coreshaders.mas`): if it has a vertex shader, the fog is radial linear; if it goes through the fixed pipeline, it is Direct3D's per-vertex fog in the scene's mode (linear for all the installed scenes). **M** on the program, **H** on the enabling.

---

## 6. The port before this work (`track.c`, `weather.c`)

- Sky centred on the eye of **each** view in x and z (P ignored), at its height; clouds and `CLOUDS` without following in height.
- Sky drawn **without fog** (`shader_fog(0)`), far = the range of the sky (at least the view's far plane), near = that of the view.
- Only the bucket decided the following: a mesh of `SKYBOXI` with an ordinary material stayed fixed in the world; a mesh of a sky bucket outside `SKYBOXI` followed the eye.
- No factor J; alpha of the clouds through a tint of the material (n̄ for the rain, without 254/255), visibility by alpha > 0, front of `Cloud Blend`, scrolling and `WCCLOUD…` not ported; `CLOUDY` looked up in the whole scene.
- Fog colour not rounded; without `Latitude`, colours of the SCN kept; `SkyBlendSunAngles` taken without checking the order.
- Background cleared to the fog colour in all the views (the game: `Color` of the view with `Clear=True`).
- A key `Pos` of an instance placed **after** its `MeshFile` line was not applied to the mesh already read (`rondecevenole`: `skyboxi.gmt` 290 m too high).

---

## 7. Check values

- J: 3:59 → 0; 5:00 → 0.5 (g = 128: 127.5 rounded to even); 6:00–18:00 → 1 (g = 255); 19:00 → 0.5 (128); 20:00 → 0.
- Alpha `CLOUDSNY`: n̄ = 0 → 254; 0.5 → 254; 0.75 → 127; 0.999 → 1; 1 → 0 (hidden). `CLOUDRNY` without a front: n̄ = 0.5 → 127; 1 → 254; 0 → hidden.
- Front (`Cloud Blend` 1), n̄ = 0.5: α = (x − x_min)/(x_max − x_min): 0 at the edge x_min, 254 at the edge x_max.
- Fog of the sky at Brianza, 14:00, dry (100 → 4,000 m): factor f = (4,000 − D)/3,900 for a vertex at D m; rain (`weather=2`, 111 → 483 m): every vertex beyond 483 m is the colour of the fog.
- Scrolling with `Cloud Scroll` 0.01: speeds in [0.005; 0.01] texture units per second.

---

## 8. Uncertainties

1. Sign of the position returned by `sub_5CBE80` (minus the eye): **M** in the code, sure by the effect (the sky follows the camera).
2. Bounds of the PLR keys at the reading of the file (default, min, max of the registration): **M**.
3. Direction of rotation of the dome `DAY`: **M** (no content).
4. Internal program `L0NOLIGHTING` of the particles (§5.6): **M**.
5. Clearing of the whole frame at the start of a frame: not found (**M**); with `Clear=False` the background not covered by the sky has no value of the game.
6. Level-of-detail filter of the box of the clouds (`sub_5893A0`): **M**, without effect on a sky with a single level.
