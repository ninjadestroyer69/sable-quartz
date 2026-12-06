# Clean-room specification — Mirrors and rendering of the cockpit (rFactor 1)

Source: `rFactor.exe` 1.255, private copy `p2_g7/rf.i64` (queries `q.py`, outputs `g1.txt` … `g38.txt`),
read for the behaviour only. The `sub_XXXXXX`, `dword_` and `flt_` are **landmarks**. Files consulted
read only: `UserData/xfg/xfg.PLR`, `UserData/xfg/*.cch`, the installed cockpit infos and GENs (`GameData`,
`Rallyworld/GameData`), VitaSDK's `libvitaGL.a`. Written on 16 November 2026 (sub-work item g7 of the rendering).
Degree of certainty: **H** (code read without ambiguity), **M** (direct reading but one link deduced), **B** (hypothesis).

Neighbouring notes, not modified here: `spec_perf.md` §1 (mirror: keys, rate, what it draws), `spec_cameras.md`
§1.10, §4, §5 (cameras, watched car), `spec_modeles_voiture.md` §3.8 (display modes, instances),
`spec_reglages.md` C.3 (head), `spec_aero_joueur.md` §10 (wake), `spec_pc_video.md` §6.3 (rate).

Vocabulary. *Graphics object*: the "vehgfx" part of a car (car + 0xAB4; it is the `this` of `sub_58D060`,
`sub_58E350`, `sub_58E2B0`). *Watched car*: `dword_756A64`. *Display mode*: 0 outside, 1 cockpit, 2 TV
cockpit, 3 nothing (nosecam or removed car), see §3. Car frame: +x left, +y up, +z back.

---

## 1. The mirror (view `REARVIEW` rendered into `MIRROR.BMP`)

### 1.1 Creation and clear colour (`sub_43A380`) — H

- The mirror exists if the loaded texture `MIRROR.BMP` carries the flag 0x40 (render target) and if the SCN has a view
  `REARVIEW`; otherwise nothing (the texture is only cleared). The fixed settings are those of `spec_perf.md` §1.2
  (`sub_437F90`).
- **Clear colour.** At the creation, at the deactivation of the mirror (`sub_4342E0` with 0) and when `Toggle Mirror`
  cuts it (`sub_4390B0`), the game clears the whole texture by `sub_5CD7C0(0, 0, l, h, &unk_686B75)`. For a
  render target, this function ends with the clear of Direct3D (`IDirect3DDevice::Clear`, flag "target",
  `sub_5F35D0`) whose colour is the **sixth argument taken as it is**: it is the address `0x00686B75` (a byte in the
  middle of a table) passed where an ARGB colour is expected. The colour is therefore **(R, G, B) = (0x68, 0x6B, 0x75) =
  (104, 107, 117)**, alpha 0: a bluish grey. The mirror of a cockpit shows this grey as long as the mirror has not yet
  been rendered, and after its deactivation (nothing redraws it afterwards).

### 1.2 When it is rendered — H (reference)

`spec_perf.md` §1.3 and §1.4: active in nosecam, cockpit and TV cockpit if `Rearview` ≠ 0, in swingman only with
`Allow Rearview In Swingman` (then even if `Rearview` is 0), never in onboard nor on the track cameras; an active
view is rendered at each frame, before the main view. The mirror is rendered even during the look back (its
rendering function does not test this look).

### 1.3 Base pose and field (`sub_43A4C0` → `sub_58E350`) — H

At each frame, the main view having a child (the mirror), the game asks the graphics object of the **watched
car** for the pose of the mirror:

- position: `MirrorPos` of the cockpit info in the car frame (default at the reading: `Eyepoint` + (0; −0.09; −0.95),
  `sub_5641F0`), transformed by the graphics pose of the car;
- orientation: that of the car, which the convention of the views turns towards the back (the mirror receives the
  negated angles, `sub_5CC2D0`); its "up" is that of the car;
- field: vertical `Rearview Height`; the horizontal one passed (`Rearview Width`) is ignored, the engine deduces it from the
  ratio of the target (`sub_5CBB10` without the flag 4, `spec_perf.md` §1.5).

### 1.4 Geometry of the mirror, at the loading of the car (`sub_57F5B0` → `sub_58E8D0(0,0,0)`) — H

Notations (car frame): E = `Eyepoint` (the default eye: without seat or head), M = `MirrorPos`,
W = `Rearview Width` and H = `Rearview Height` in radians.

1. d = E − M; L = |d|; if L = 0, no geometry (the mirror stays in the base pose). n = d / L (normal, towards the eye).
2. If n_z = 0, no geometry. Otherwise the **plane of the mirror** is the perpendicular bisector plane of [M; E] (it goes through (E + M)/2,
   normal n). Its **centre** C is the point of the plane with the same x and y as M: C = (M_x; M_y; z) with
   z = (((E + M)·n)/2 − n_x·M_x − n_y·M_y) / n_z.
3. Axes of the mirror: r = normalised((0; 1; 0) × n) = normalised(n_z; 0; −n_x), u = n × r.
4. Half-width: step h = min(W, H) · L / (10π). For t = h, 2h, 3h…, angle α(t) between (C + t·r − E) and
   (C − t·r − E) (normalised vectors, arccos of the dot product). If α no longer grows (α(t) ≤ previous α), fallback:
   edges = C ± (0.1; 0; 0) (in x of the car). As soon as α(t) ≥ W: t* = t_prev + (t − t_prev)·(W − α_prev)/(α − α_prev)
   (linear interpolation, α_prev and t_prev of the step before, 0 at the start); left edge G = C + t*·r, right edge
   D = C − t*·r.
5. Half-height: same search on u with H; fallback C ± (0; 0.1; 0); top edge T = C + t*·u, bottom B = C − t*·u.

With the default `MirrorPos`, M is 0.95 m in front of and 9 cm below the eye, C is about 0.475 m in front of the eye, and the
reflection of the eye in the plane is exactly M (§1.5 then gives the base pose).

### 1.5 `Moving Rearview` and `Mirror Adjustment` (`sub_58E350`) — H

Only if the watched car is in **mode 1 (cockpit)**, the normal of the mirror is not null (§1.4) and
`Moving Rearview` ≠ 0. Otherwise the base pose (§1.3) stays.

1. **Current eye** (car frame): P = `Eyepoint` + Δp (head, `spec_reglages.md` C.3: only the car of the
   local player) + (`Mirror Adjustment Horizontal`; `Mirror Adjustment Vertical` + `Seat Adjustment Up`;
   `Seat Adjustment Aft`) + the **position vibration** of the cockpit (§6, added here in the car's axes).
2. Hardware head tracking (`flt_AB6C60` − `flt_AB6BEC`… multiplied by `flt_AAE76C`…, movements of a head
   tracking device): subtracted from P unless `Moving Rearview` & 4, if these gaps are null or if `byte_74EF8D` is
   set. **No input of the game fills these values without such a device**: without it, this term is null (M on
   the identification of the device; H on "null without a gap").
3. **Reflection**: w = C − P; k = 2·(w·n); v = w − k·n; R = C − v (the reflection of P in the plane of the mirror).
4. Bit 1: the camera of the mirror is placed at R (car frame, then pose of the car).
5. Bit 2: the camera **looks from R towards C**: f = normalised(v); r′ = normalised((0; 1; 0) × f); u′ = f × r′
   (up of the car); the final orientation is that of the car composed with this frame. **Vertical field**:
   the angle under which R sees T and B (arccos of the dot product of normalised(T − R) and normalised(B − R)). The
   horizontal field computed likewise (G and D) is still replaced by the deduction from the ratio of the target (§1.3).
6. Without bit 1, the position stays M; without bit 2, the orientation and the field stay the base ones.

The keys `Seat Adjustment Aft` (`flt_75459C`, z) and `Seat Adjustment Up` (`flt_7545C0`, y) are also those of the eye of the
cockpit (§7); the commands that change them (Adjust Seat …, Adjust Mirror …) belong to `spec_commandes.md`.

### 1.6 What the mirror shows of the watched car — H

The mirror and the main view each have a pre-rendering function that changes the state of the instances of the **watched
car** (`0x436F90` for the mirror, `sub_436D90` for the main view; the states persist from one view to the other).
Detail in §3.3.

### 1.7 `Self In TV Rearview` and `Self In Cockpit Rearview` — H

Bits read: 1 (rear wing and rear wheels, applied by the display mode, so **also in the main
view**), 2 (body and suspensions per wheel, pre-rendering of the mirror), 4 (cockpit, pre-rendering of the mirror). `Self In
Cockpit Rearview` applies to mode 1, `Self In TV Rearview` to mode 2 (bit 1) and to mode 0 (swingman with the
mirror allowed: bits 2 and 4).
**Bit 8 ("steering wheel") has no effect**: the only readings of these two bytes in the whole exe are
`test …, 2` and `test …, 4` (0x436FD8, 0x437054, 0x437082, 0x4370D4) and `test …, bl` with bl = 1 (`sub_58D060`,
0x58D1B9, 0x58D35F, 0x58D579); no other reference (xrefs of `byte_754764` and `byte_754740`).

### 1.8 Which meshes show the mirror: the registry's texture `MIRROR.BMP` (`sub_43A380`, `sub_5D8930`, `sub_5D1B20`, `sub_5D86F0`, `sub_5D0D80`, `sub_5F35D0`) — H

Added on 23 November 2026.

- **No name of a material, of an instance, nor any key** (cockpit info, `.cam`, GEN) makes a mirror. The mirror is
  **the texture** of the global registry of textures (`spec_materiaux_textures.md` §2) whose registered name is exactly
  `MIRROR.BMP`: `sub_43A380` looks for it with `sub_5D8930("MIRROR.BMP")`. Every primitive of every GMT loaded in the
  scene (the player's car, the opponents, the safety car, the track) one of whose drawn stages takes this texture shows
  the mirror's picture, since it is the same texture object: the meshes of a cockpit, but also the outside mirrors of
  the other cars' bodies, whatever `Load Opponent Cockpits`.
- **Registered name** (`sub_5D1B20`, `sub_5D77C0`, `sub_5D0D80`). The stage gives its name; the registry's key is this
  name cut at its last dot (without case; `00` added for an animated texture). At the creation, the game tries
  `<base>.DDS`, then `<base><the stage's extension in capitals>` (`.BMP` without an extension), and registers the name
  of the file loaded, **in capitals**. `sub_5D8930` puts the request in capitals; as `MIRROR.BMP` has a dot, it compares
  the whole registered name (`strcmp`). So a stage `MIRROR.BMP` or `mirror.bmp` without a `MIRROR.DDS` file gives
  `MIRROR.BMP`: found. A `MIRROR.DDS` file found, or a creating stage `MIRROR.TGA`, gives another name: no mirror, and
  every stage of base `MIRROR` (the same texture) keeps the file's picture.
- **Render target** (flag 0x40 of the texture): set at the creation if the **creating** stage has the flag 0x2 and a type
  other than 4, 10 and 11 (the types 9, 14 and 15 have no file). Only the first creation counts
  (`spec_aiguilles.md` §1.1). A target is never reduced by `Texture Detail` (flag 0x1 added): its size is that of the
  file's picture.
- **When a texture is created** (`sub_5DB570` → `sub_5D86F0`): at the end of the loading of its GMT, **primitive by
  primitive in the file's order** (the table of the primitives, +0x170 and +0x174), for the material of each primitive
  taken from the registry (+0x38), once per material (bit 2 of the material, `spec_materiaux_textures.md` §1), and only
  for the stages of the material's **drawn level** (level 99 = the chosen level, +0x16C). The mirror's texture is
  therefore created by the first stage, in the loading order (the track, then the cars, the player first:
  `spec_materiaux_textures.md` §1.2, M; inside a GMT, the order of its primitives, H), of the drawn level of a
  primitive's material, that names a texture of base `MIRROR`.
- **Creation of the mirror** at the first tick of the cameras (`sub_43C7B0` → `sub_43A380`, tried again at each frame as
  long as it returns −1):
  1. no texture named `MIRROR.BMP`: nothing, tried again; a texture `MIRROR` registered under another name keeps the
     picture of its file;
  2. `MIRROR.BMP` without the flag 0x40, or without a view `REARVIEW` in the SCN: no mirror; the texture is filled
     **once** with the grey (104, 107, 117) of §1.1 (for a texture that is not a target, `sub_5F35D0` locks the
     texture, fills it and unlocks it); the meshes that take it show this grey; no virtual mirror; `Toggle Mirror` does
     nothing (it needs the view, `this + 2`, `sub_4390B0`);
  3. `MIRROR.BMP` a target and a view `REARVIEW`: the mirror exists (§1.1 and following), whatever the cockpit of the
     watched car.
- **Installed content** (survey of 23 November 2026, every MAS of `GameData/Vehicles` and `GameData/Locations`, read
  only, with the port's GMT reader):
  - materials that take `MIRROR.BMP`: `MIRROR` (ISI's cars, Panoz, AE86, 530 folders of RallyWorld), but also
    `MIRRORCAR` (F1 2000: cockpits **and** bodies of the eleven teams, 67 GMTs), `MIRRORS` and `MIRROR` (F1 2000's
    safety car), and in 38 folders of RallyWorld other names (`06_MIRROREXT`, `288_MIRROR`, `95_MIRROR`,
    `BMW_320_MIRROR`, `TEXTURED MATERIAL: MIRROR(R)`…); no track; rF3's cockpit makes it with its material
    `MATéRIAU #2` (3ds Max's French "Matériau #2", the byte 0xE9 in the file), beside `MATéRIAU #6` (the
    windscreen `F3_CPWIND.DDS`) and `MATéRIAU #5` (`BLACK.DDS`): three names, three materials (corrected on 27
    November 2026: the port's reader cut a name at its first byte outside 32..126 and read three `MAT`, which the
    registry of materials merged into the windscreen's, `spec_materiaux_textures.md` §1.1; the real game draws the rF3's
    two mirrors and its virtual mirrors, the user's pictures of 27 November 2026). The rF3's steering wheels
    (`SWHEEL_LOD.GMT`…) and RallyWorld's WSL (the same cockpit) name the same `MATéRIAU #2`;
  - every stage names `MIRROR.BMP` or `mirror.bmp`; no `MIRROR.DDS` file, no stage `MIRROR.TGA`;
  - stages `MIRROR.BMP` **without** the flag 0x2: the shadow `SC_SHAD.GMT` of F1 2000's safety car (read after its
    body), the shadow of the `TREG` (RallyWorld, after its body), `TEXTURED MATERIAL: MIRROR(R)` of `micra_cockpit.gmt`
    and `micrarcross_cockpit.gmt` (which the GENs of the two Micras do not load: they take `ESCUDO_COCKPIT.GMT`), the
    spinner of the Peugeot V12 (the showroom only), and the cockpit `CIVICHC_cockpit.gmt` of RallyWorld's Civic HC, which
    its GEN loads: its material `MIRROR` (one stage, `MIRROR.BMP`, flags 0x20018) is the car's first `MIRROR`.
    Consequence: the Civic HC driven by the player, without another `MIRROR` loaded before it (the track has none; the
    player is loaded first), **has no mirror**: its mirrors grey, no virtual mirror, and `MIRROR.BMP` is a target for no
    other car of the session.

---

## 2. Virtual mirrors (`sub_438100`, `sub_4380A0`, `sub_43A1F0`) — H

### 2.1 When they are drawn

In the frame, **just after the scene and before the whole HUD** (`sub_4BAE20`, first drawing after `sub_4B9B00`), without
depending on the permissions of the HUD (`Allow HUD in cockpit`, `Any Camera HUD`), if all these conditions hold:

- the current view is the vehicle's camera set (not a track camera);
- the camera is the nosecam or the TV cockpit, or the swingman with `Allow Rearview In Swingman`, or the cockpit with
  `Virtual Rearview In Cockpit`; never an onboard;
- `Rearview` ≠ 0; one is not looking back; the mirror has been created (§1.1, §1.8: it depends on the texture
  `MIRROR.BMP`, not on the cockpit of the watched car).

### 2.2 Geometry

Two 2D polygons (`sub_5CB720` with the program `L0SCREENT0`, vertices in pixels of the interface area: width
Z_w = `dword_9D5C24`, height Z_h = `dword_9D5C28`, origin (Z_x; Z_y) = (`dword_9D5C2C`; `dword_9D5C30`), the HUD area,
`spec_pc_video.md` §2); triangle lists, two per mirror:

| Mirror | Rectangle (before tilt) | Tilt | u | v |
|---|---|---|---|---|
| centre (vertices 0 to 5) | top-left corner (Z_x + 0.35·Z_w; Z_y + 0.01·Z_h), size 0.30·Z_w × 0.10·Z_h | none | 0.35 → 0.65 | 0 at the top → 1 at the bottom |
| left (6 to 11) | centre (Z_x + 0.12·Z_w; Z_y + 0.08·Z_h), size 0.20·Z_w × 0.10·Z_h | −0.08 rad | 0 → 0.25 | 0 → 1 |
| right (12 to 17) | centre (Z_x + 0.88·Z_w; Z_y + 0.08·Z_h), size 0.20·Z_w × 0.10·Z_h | +0.08 rad | 0.75 → 1 | 0 → 1 |

- Tilt: rotation of the corners about the centre of the rectangle, in pixels (x to the right, y downwards):
  x′ = x·cos a − y·sin a, y′ = x·sin a + y·cos a. The left mirror has its outer end lower, the right one too (both
  "drop" towards the outside).
- The u goes from left to right of the screen. The texture is already flipped in x (view with the flag 0x10, `sub_5C8CF0` negates the
  x term of the projection): u = 0 shows the **left** side of the car, like a real mirror.
- Textured polygon: white colour (0xFFFFFFFF). **Frame**: a second polygon, without a texture, opaque black
  (0xFF000000), at the same mirrors enlarged by 2 px on each side (x − 2, y − 2, l + 4, h + 4, same centre and same
  tilt), **drawn before** the textured polygon.
- Cut according to `Rearview` (`sub_4380A0`, called at the creation, by Toggle Mirror and by the menu): 1 → the 18 vertices
  (centre and sides), 2 → the 6 of the centre, 3 → the 12 of the sides. Same cut for the frame.
- The vertices are computed at the creation of the mirror with the area of that moment (a variant with a single central quad
  exists in `sub_438100(0)` but is never called).

### 2.3 Command, key and menu — H

Added on 23 November 2026.

- **`Toggle Mirror`** (`sub_4390B0`, edge of the command `byte_AB52FC`): only for the vehicle's cameras of type 0 to 3
  (nosecam, cockpit, TV cockpit, swingman) **and** if the mirror's view exists (`this + 2`, §1.8). In cockpit without
  `Virtual Rearview In Cockpit`, `Rearview` goes from 0 to 1 and from 1 (or more) to 0; otherwise it cycles 0 → 1 → 2 →
  3 → 0 (written to the PLR by `sub_457C50`). At 0: view off and texture filled with the grey (§1.1); otherwise view on
  and vertices of the virtual mirrors cut again (`sub_4380A0`). So the virtual mirrors are seen in cockpit only with
  `Virtual Rearview In Cockpit` = 1; in TV cockpit and in nosecam, the command steps through centre and sides, centre,
  sides, nothing.
- **Key**: the installed controller files give `Control - Toggle Mirror="(0, 4)"` (`UserData/xfg/Controller.ini`,
  `LogitechG25.ini`, `LogitechG27.ini`) or `"(0, 5)"` (`LogitechDFP360DegPaddle.ini`, `LogitechDFP900DegStick.ini`):
  device 0 (the keyboard), DirectInput code 0x04 = the key **3** of the row of digits, 0x05 = the key **4**. The
  keyboard preset of the Basic Controls (`sub_4A1FD0`, `spec_commandes.md` §1.5) gives 0x04.
- **Menu**: the box `APP_SpinBox_GraphOpt_Rearveiw` (sic, "MIRRORS" in `UI.OSC`, pages of the display options and of
  the options in the race) writes `Rearview` (0 to 3).

---

## 3. Display modes of the watched car

### 3.1 Mode wanted by the camera (`sub_439780`) and state of an instance — H

NOSECAM → 3; COCKPIT → 1; TVCOCKPIT → 2; swingman, onboard, track cameras → 0. Only the watched car takes the
mode of the camera; the others are in 0 (`spec_modeles_voiture.md` §3.8.3). A car not active (+24328 null) is in 3.

An instance carries two bits (`sub_5D2FC0(walk, meshes, recursive)`; `spec_modeles_voiture.md` §3.8.2): *off*
(neither it nor its descendants are walked), *walked* (its meshes are not drawn, its children
that are on are drawn), *on*. A non-recursive call touches only the instance.

Instances by name (`sub_590CB0`, under the root `SLOT<ID>`): `LFTIRE`, `RFTIRE`, `LRTIRE`, `RRTIRE`, `LFSPINDLE`…
`RRSPINDLE`, `FWING`, `RWING`, `DEBRIS0` to `DEBRIS11`, `COCKPIT`, `SUSPENSION`, `HELMET`, `ARMS`, `BODY` (otherwise
`DRIVER`), `WHEEL`, `BACKFIRE`, `WIPERLEFT`, `WIPERFIGHT` (sic), `WIPERREAR`, the lights; plus the suspension instances
**per wheel** named by the damage file (`FLSuspIns`, `FRSuspIns`, `RLSuspIns`, `RRSuspIns`,
`sub_58F0A0`) and the two variants `DeactivateInstance` (intact) / `ActivateInstance` (damaged) (`sub_58B010`).

### 3.2 What each mode sets (`sub_58D060`) — H

- **Mode 0**: the whole car on (recursive), then `COCKPIT` off; the wheels off if "wheels
  present" is 0, `HELMET`, `BODY`, `ARMS` off if "driver present" is 0, a `DEBRISn` off if it was
  not drawn at the loading, the inactive variant off.
- **Mode 1 (cockpit)**: the whole car off (recursive), then the root walked (with `Shadows` > 2: on
  for the shadow only, its meshes without a shadow set to a null range), and on: `FWING` (if present);
  with `Self In Cockpit Rearview` & 1: `RWING` and the two rear tyres; if front wheels (+0xCE4 = `Wheels Visible In
  Cockpit` **and** `FrontWheelsInCockpit` of the cockpit info, read at the loading): the two front tyres, the two front
  spindles, `SUSPENSION`, `FLSuspIns`, `FRSuspIns`; `ARMS` (driver present); `WHEEL` (except "Steering Wheel" = 2 for the
  car driven by the player); `COCKPIT`; the active variant.
- **Mode 2 (TV cockpit)**: the whole car off, root walked, then on: with `Self In TV Rearview` & 1
  : `RWING` and the rear tyres; `FWING`; the front tyres and spindles; `SUSPENSION`; the four `xxSuspIns`; `ARMS`;
  `WHEEL`; each `DEBRISn` drawn at the loading; the active variant.
- **Mode 3**: the whole car off, root walked: **nothing is drawn**.

Lights, `BACKFIRE`, wipers, `HELMET`, `BODY` and any ordinary instance stay off in modes 1, 2 and 3.

### 3.3 Pre-renderings of the watched car — H

Main view (`sub_436D90`), applied if the current view is not the vehicle's camera set **or** if one is not
looking back (`dword_74EF54` ≠ `dword_74EF64` or byte +0x48 of the camera set zero):

| Mode | Main view |
|---|---|
| 0 | root on; `COCKPIT` walked (meshes off); the four `xxSuspIns` on |
| 1 | root walked; `COCKPIT` on; the four `xxSuspIns` on |
| 2 | **root on** (the body is drawn in TV cockpit); the four `xxSuspIns` on; with a driver: `HELMET`, `BODY`, `ARMS` on |
| 3 | nothing |

Mirror (`0x436F90`), only when the mirror is rendered:

| Mode | Mirror |
|---|---|
| 0 (swingman, mirror allowed) | `Self In TV Rearview` & 2: root and `xxSuspIns` on, otherwise **root off** (nothing of the car); & 4: `COCKPIT` on, otherwise off |
| 1 | `Self In Cockpit Rearview` & 2: root and `xxSuspIns` on, otherwise walked; & 4: `COCKPIT` on, otherwise walked |
| 2 | root, `COCKPIT`, `xxSuspIns` walked; with a driver, `HELMET`, `ARMS`, `BODY` walked |
| 3 | nothing |

Consequences:

- In TV cockpit, the main view shows the body, the driver, his helmet and his arms, the steering wheel, the front (wheels,
  spindles, suspension, wing) and the visible debris; not the rear (except bit 1), nor the lights, nor `BACKFIRE`. The
  "M" of `spec_modeles_voiture.md` §3.8.3 is resolved: the condition is the look back (H).
- **Look back** in a camera of the vehicle: the pre-rendering of the main view does not apply; the main
  view keeps the state left by the pre-rendering of the mirror of the same frame (if the mirror is rendered), otherwise that of
  the frame before. Example: in cockpit with `Self In Cockpit Rearview` = 0, looking back hides the cockpit interior.
- In the mirror in cockpit, the steering wheel, the arms and the front stay drawn (mode 1): the near plane
  (`Rearview_Front_Clip` 0.5 m) and the LOD × 0.5 remove most of them.

---

## 4. `Wheels Visible In Cockpit` and `In Car Dash` — H

- `Wheels Visible In Cockpit` (`dword_754F44`, 0/1, default 1): read once at the loading of each car
  (`sub_590CB0`, 0x592039); +0xCE4 = this key **and** `FrontWheelsInCockpit` (default 1). Effect: §3.2, mode 1.
- `In Car Dash` (integer, default 2, bounds 0 to 2; xfg: 1): its value is referenced only by a selector of the menu
  (`sub_4DC5A0`: two choices, the second "High") and its name by the registration of the key. **No effect on the game**
  : neither the GEN (`<DASHHIGH>` depends only on the control type, `spec_cameras.md` §5.2.2) nor the cockpit reads it.

---

## 5. Wipers — H

- **Instances**: `WIPERLEFT`, `WIPERFIGHT` (the typo is in the exe: "RIGHT" is never looked for) and
  `WIPERREAR`, looked for under `SLOT<ID>` (`sub_590CB0`).
- **Cockpit info** (`sub_5641F0`): `WiperRates=(a0, b0, a1, b1, a2, b2)` and `WiperAngles=(a0, b0, a1, b1, a2, b2)`
  (one pair per wiper, in the order left, "fight", rear). Default of the angles: 0; of the speeds: 0.
- **Per frame, for every car** (`sub_58D890`, after the 400 m gate: even outside this gate), for each
  wiper found, with a current angle θ (0 at the creation of the object) and a direction s (0 at the start):
  1. speed ω = first value of the pair `WiperRates` if the "state" of the wiper is 1, otherwise the second. This
     state is written only at the construction (0): **it is always the second value**;
  2. if θ ≥ angle B (second value of `WiperAngles`): θ = B and s = 1; otherwise if θ ≤ angle A (first value): θ = A
     and s = 0;
  3. θ ← θ − ω·Δt if s = 1, θ + ω·Δt otherwise (Δt the frame step, `dbl_9D5C78`);
  4. the local orientation of the instance becomes (pitch 0, **heading θ**, roll 0) (`sub_5D2E50`, which replaces
     the orientation, as for the steering wheel): rotation of θ radians about the instance's own y axis, about its
     origin.
- They therefore sweep endlessly between A and B, whatever the weather; no command stops them.
- **Visibility**: they are ordinary instances: drawn in mode 0 only (§3.2).
- **Installed content**: no installed GEN or cockpit info (`GameData`, `Rallyworld/GameData`) names these instances
  or these keys (search of 16 November 2026).

---

## 6. Vibrations of the cockpit (`sub_49FC90`, `sub_58E190`) — H

- **Phases** (once per frame, `sub_49FC90`, object `unk_AAE248`): Δt = the frame step (in replay playback: the playback
  step, signed). F1 = `Cockpit Vibration Freq1` (31), F2 = `Freq2` (37), **without a factor 2π**:
  φ0 += F1·Δt; φ1 += 1.215·F1·Δt; φ2 += 1.41·F1·Δt; φ3 += 1.215·F2·Δt; φ4 += F2·Δt; φ5 += 1.41·F2·Δt.
  A phase that exceeds 64 is brought back by fmod(φ, 2π).
- **Amplitude** (for the graphics object of the watched car): g = m·|q|², m = `CockpitVibrationMag` of the cockpit info
  × 10⁻⁴ (default of the reader: 6·10⁻⁷, that is 0.006 × 10⁻⁴), q = v − 2·w̄, v the world speed of the car, w̄ the mean
  of the two wake samples of the car (A and B, `spec_aero_joueur.md` §10.4, stored by `sub_595F60`). In
  replay playback (`dword_7508EC` = 2), q is the recorded speed (car + 76).
- **Offset**: `Cockpit Vibration Mult1` · g · (sin φ0; sin φ1; sin φ2), in metres.
- **Rotation**: `Cockpit Vibration Mult2` · g · (sin φ3; sin φ4; sin φ5), a rotation vector (axis × angle, `sub_60C4F0`)
  composed with the base orientation.
- **Where**: COCKPIT camera (`sub_58E2B0`): the offset is added to the eye **in world axes** after its transformation,
  the rotation after that of the head; mirror (`sub_58E350`, §1.5): the offset alone, **in car axes**, before the
  reflection. No other camera.
- Order of magnitude (default, Mult 1, alone on the track): at 250 km/h, g ≈ 3·10⁻³ (3 mm, 0.17°).

---

## 7. Eye and `OrientationOffset` of the cockpit — H

- Eye (`sub_58E2B0`): B = O + R·(`Eyepoint` + Δp + (0; `Seat Adjustment Up`; `Seat Adjustment Aft`)), then the
  vibration (§6); orientation Q = R ∘ Rot(ϑ_head) ∘ Rot(vibration).
- `OrientationOffset` (`sub_43D170`): outside the swingman, the matrix of Q is composed with that of the offset (full
  rotation in the frame of the car), then the angles are extracted from it and smoothed (`OrientationRate`). The angles of the
  LocalCams, of the track cameras and of the view go through a single convention (`sub_43CAC0`: pitch = −asin(m₅),
  heading = atan2(m₂, m₈), roll = atan2(m₃, m₄); `sub_5CC2D0`): the one that the AIW confirms for `Orientation=` of the
  track cameras (`spec_cameras.md` §6). A positive heading therefore turns the camera towards **+x of the car (its left)**; a
  positive pitch raises it. The doubt of `spec_cameras.md` on the direction of the angles (its uncertainty 3, "the visual
  direction depends on the angle convention"; §6 holds the check of the convention on the AIW and the visual check of
  `OrientationOffset`) is resolved by this single convention (H). (Corrected on 22 November 2026: this quoted "not compared
  with the PC game" from `spec_cameras.md` §6, words it does not contain.)

---

## 8. Target of the mirror on the Vita (vitaGL) — H

VitaSDK's `libvitaGL.a` (object `misc.o`, `glViewport`) **flips the viewport in y for any target other than
the screen** (the code compiled without `HAVE_UNFLIPPED_FBOS`: y_port = height − y_port, y_scale = +h/2). A target therefore
stores its rows there like desktop OpenGL: the bottom of the picture (y NDC = −1) in row 0, read at v = 0. The port projects its
targets with the y axis flipped (`glview_begin_scene`, `sy` = −1 for a target): the **top** of the picture falls in row 0,
v = 0, like Direct3D. In x, the flip of the mirror (`sx` = −1) puts camera-right (the left of the car) at u = 0,
like the negated x term of the game (§2.2). The orientation and the UVs of the mirror are therefore those of the game on the console, by the code.

---

## 9. Uncertainties

1. **Hardware head tracking** (§1.5 point 2): the source of `flt_AB6C60`… is not identified; without a device, null.
   The port has none (M).
2. **Own axis of the wipers**: the rotation is the heading of the instance; if the GMT of the wiper has its frame
   rotated, the axis follows this frame. The port turns about the y axis of the car, at the origin of the mesh, like its steering wheel
   (M). No installed content allows one to see it.
3. **Branch of mode 0 with the TV cockpit camera** (`sub_58D060`, `sub_4334D0`): `RWING` and the rear tyres off
   without `Self In TV Rearview` & 1. Mode 0 with the TV cockpit camera does not happen in normal play (the TV cockpit gives
   mode 2): a dead branch in practice (M).
4. **Order of creation of the mirror's texture** (§1.8): the loading order of the scene (track, then cars, the player
   first) is **M** (`spec_materiaux_textures.md` §1.2). It counts only if a stage `MIRROR` without the flag 0x2 is
   loaded before a target stage: among the installed content, RallyWorld's Civic HC. Test to ask in the real game: does
   RallyWorld's Civic HC in cockpit show grey mirrors, and no virtual mirror in TV cockpit (the key 3 without effect)?
