# Objects of a car that change according to the state (blurred wheels, tread, lights, discs of the AIs, showroom)

Behaviour note (clean-room), taken on 18 November 2026 on the copy `p2_2\rf.i64` (exe 1.255) and on
the player's files (`<rFactor>\GameData`, `<rFactor>\Rallyworld\GameData`, read only). The
`sub_xxxxxx` are only landmarks. No listing is copied: the text says in words what the game does.

Certainty: **H** read in the exe and checked on the files; **M** read, meaning deduced; **B** assumed.

Neighbouring specs, not repeated: `spec_circuits.md` §11.0 (texture animation: counter per primitive, image shown
= the entry of the reading order at the counter, the four calls "play", "hold", "stop", "set image k"),
§11.3 (roof light), §11.4 and §13 (drawn suspensions, drawn wheels); `spec_phares.md` (lights); `spec_effets.md`
§7.2 (backfire); `spec_retros_cockpit.md` §3 and §5 (display modes, wipers); `spec_cameras.md`
§5.1 (steering wheel, arms); `spec_modeles_voiture.md` §3.6 and §3.8 (instances looked up by name, display modes).

---

## 1. What to remember

1. **The blurred wheels are not another model: they are texture images.** The game looks for no mesh
   `_SPIN` or `_BLUR` (no string of this kind in the exe; the only ones are the tokens `<SPIN>` / `<NOTSPIN>` of the GEN).
   It sets on all the primitives of the meshes of the instances `LFTIRE`, `RFTIRE`, `LRTIRE`, `RRTIRE` **image 0, 1
   or 2** of their animated material according to the **rotation speed of the wheel**: below 16 rad/s image 0, from 16 to
   64 rad/s image 1, from 64 rad/s on image 2. The models provide these images: sidewalls `TR_WALL_STK00/01/02`
   of the stock car (sharp lettering then blurred), rims `SPK*_HYB00..02` and discs `SPK*_SPIN00..02` of the Howston, Rhez,
   Rayzor, Venom and Panoz, `BMWRIM` and `07TYREWALL` of the FBMW, `F_TR_WALL` of the Formula IS, `RD_WSPIN_` of the rTrainer,
   and 37 materials of RallyWorld. **H**
2. The `STK_xxWHEEL_SPIN.GMT` of the stock car **are cited**: by `NSC06_Spinner.gen`, the GEN of the showroom (the suffix
   `_Spin` means "showroom" there). They have no role in a race. **H**
3. The materials named exactly `TREAD`, `TREADMED`, `TREADLOW` of a wheel show the image of the **compound** (0 dry,
   1 "Intermediate Compound", 2 "Wet Compound", 3 "Monsoon Compound") instead of the image of the blur. **H**
4. An image k is set only if k is below the number of entries of the material's reading order; the image shown
   is **entry k of the reading order**, not file k. This also holds for the lights (§6). **H**
5. The **discs of the AIs glow red**: the AI's physics has its own disc temperature per axle and its glow
   (§7). **H** on the rule, **M** on two parameters.
6. Showroom: the wheels take image 0 and a **fixed camber** (±0.041 rad at the front, ±0.016 rad at the rear);
   `COCKPIT` and `MIRROR` are off there. **H** (the direction of the camber: **M**).

## 2. Blurred wheels (`sub_588A70`)

### 2.1 The rule

- Input: the wheel i (0 front left, 1 front right, 2 rear left, 3 rear right) and its rotation speed ω
  (rad/s, the sign does not count: |ω|). Thresholds read in the exe: 16.0 and 64.0 (`flt_68940C`, `flt_691AAC`). **H**
- Band: |ω| < 16 → 0; 16 ≤ |ω| < 64 → 1; |ω| ≥ 64 → 2. These are **thresholds**, without fade or hysteresis. **H**
- The wheel keeps the band set (a field of its graphics record, +0x148 of the record at +0xDC + 0x164·i of
  the graphics object); **nothing is done if the band does not change**. When it changes:
  1. on each mesh of the wheel's instance (`sub_5D1960`, the meshes of the instance alone, not its children),
     "set image k" on any primitive whose base stage (first stage of the current shader level) has more
     than one image (`sub_5D0950` with a null material): counter = k if k is below the number of entries of its reading
     order, otherwise nothing; **H**
  2. then, for the global materials `TREAD`, `TREADMED`, `TREADLOW` that exist (§3), "set the image" of the compound on
     the primitives of these materials in the same instance (`sub_588A30`). **H**
- A change of compound (`sub_588B50`) sets the band of the four wheels back to −1: the next rule sets everything again. **H**
- The repair of a wheel (`sub_590180`) calls the rule with ω = 0 (image 0). **H**
- Reading order, counter, image shown: `spec_circuits.md` §11.0. The installed wheel stages are in mode 5 or 6
  (no step by itself): the image stays the one that was set. **H**

### 2.2 Who calls it, with which speed

| Car | Call | ω | Gate | Certainty |
|---|---|---|---|---|
| player, full physics (type 0) | `sub_5A6500`, each graphics frame, wheels present only | the rotation speed of the wheel copied from the multibody (+0x2974 of the wheel, on the methods' side) | none | **H** |
| local AI (type 1), and the player handed to the AI | `sub_5A6500`, each frame | the rotation speed of the wheel of the AI's model (+0x2974) | only within 400 m of the camera on the ground (x, z), or outside the main camera context; beyond, the band does not change | **H** |
| remote (type 2) | `sub_5A6500` | the same, from the speed received | the same | **H** (not applicable in single player) |
| replay played (type 3) | `sub_480F30`, at each sample applied | the recorded rotation speed of the wheel (for an AI, that of its model, +0x2974) | none | **H** |
| safety car | it is an AI (type 1) | as the AI | the same | **H** |
| showroom | `sub_4E8190` sets image 0 on each wheel at the loading, nothing afterwards | — | — | **H** |

- A torn-off wheel is no longer updated (byte "wheel present" of the record): the flying piece keeps
  the image it had. **H**
- All the levels of detail (LOD) are touched: the rule goes through the meshes of the instance, whichever one
  the distance shows. **H**

### 2.3 Installed content

Local tool `objscan\wheelmats.py` (race and showroom GEN, instances `LFTIRE`… and `*AUX*TIRE*`, GMT
decrypted as `gmt.c` does):

- `GameData`: 770 GEN with wheels, 7,369 wheel GMT read, **163 GEN** of which a wheel has an animated base stage;
  complete RallyWorld: 757 GEN, 6,632 GMT, **149 GEN**.
- Series of the game: NSC (`STK_SIDEWALL`, `TR_WALL_STK.DDS`, 3 images, order 0-1-2, mode 5), Formula IS (`FORM_TIRE`,
  `F_TR_WALL`, order 2-1-0), FBMW (`BMWRIM`, `BMWSPOKES` 5 images; `BRID07` 6 images; `TREAD07` 3 images), Hammer
  (rims, `HAM_TM`, `HAM_TMS`, `HAM_LVL1_WS`, `BLACKPOWDERCOAT`), Howston / Rayzor / Rhez / Venom / Panoz (rims
  `*_HYB`, discs `*_SPIN`, sidewalls `T_WALL_OUT*`, discs `BREM_ROTOR`), rTrainer (`RT_WSPIN`, `TRAINER_TIRE`,
  `TRAINER_SLICKS`). The AE86 has no animated wheel material.
- Non-trivial reading orders: 2-1-0 (Formula IS, Hammer, several RallyWorld: image 0 of the counter is the file
  02), 2-1-0-5-4-3 (F3000 of RallyWorld). Hence point 4 of §1.

## 3. Tread and compound (`sub_588B50`, `sub_588A30`, `sub_55DC40`)

- At the loading, the game looks for the global materials `TREAD`, `TREADMED`, `TREADLOW` (`sub_590CB0`). **H**
- At each fitting of a compound on a wheel (`sub_5A0870`, called for the four wheels in the order 0 to 3, or for the
  wheels changed in the pits), the category of the compound's name (`sub_55DC40`, ignoring case: "Intermediate Compound" 5,
  "Wet Compound" 6, "Monsoon Compound" 7, other 1 to 4) gives the **tread image of the car**: 5 → 1, 6 → 2,
  7 → 3, other → 0; one value per car (the last wheel fitted fixes it). **H**
- This image is set on the `TREAD*` primitives of the wheels after the image of the blur (§2.1, point 2); on the `AUX`
  wheels at each frame (§4). **H**
- Installed: `TREAD` in the F2 (`TIRE_.DDS`, 3 images) and in the Mustang GT500 and the Shiden of RallyWorld
  (`TREAD.DDS`, 4 images). None of their TBC has a compound named as above (only the TBC of the Samur has one):
  **image 0 everywhere**, which the port already showed.

### 3.1 Read again for the rain treads (28 November 2026, copy `p2_raintread`)

What a material needs to show the compound, and how it lives beside the blur. **H** unless stated.

- **The lookup** (`sub_590CB0`, at 0x592124 to 0x59216E): at each car's construction the three names are looked up in
  the scene's registry of materials by name (`sub_5D98B0` on the global registry) and kept in three global words
  (`dword_B1DB70`, `B1DB74`, `B1DB78`), one set for the whole game; the car's tread image (+0x1054 of its graphics
  object) starts at 0. The registry being global by name (`spec_modeles_voiture` §4.8), every car whose GMT names
  `TREAD` draws its `TREAD` faces with the first definition loaded: that car's textures.
- **One image per car** (`sub_5A0870` → `sub_588B50`): each wheel fitted writes the car's last compound (+12540 of the
  vehicle) and calls `sub_588B50` with the category of that compound's name; the image (+0x1054) is therefore the last
  wheel fitted's, for the four wheels, and the four bands of the blur go back to −1 (the next frame sets everything
  again). With a front and a rear compound that differ, the game shows the rear's (the right rear is fitted last).
- **Beside the blur** (`sub_588A70`): when a wheel's band changes, the band's image is set on every primitive of the
  instance's meshes whose base stage has more than one image (`sub_5D1960` with no material: `TREAD` included), then
  `sub_588A30` sets the car's tread image on the primitives of the three global materials of that instance
  (`sub_5D1960` with the material: only the primitives whose material is that one, `sub_5D0950`). A `TREAD` material
  therefore never blurs: whatever the speed, it ends on the compound's image. The sidewall keeps its blur only if its
  faces are in another material.
- **"Set image k"** (`sub_5D0950`): the counter becomes k when the base stage of the primitive's material has more than
  one image (word +4 of the stage) and k is below its number of entries (`sub_5D06D0`: the reading order's length, +80
  of the stage). The image drawn (`sub_5D1350`) is the texture of index `order[|counter|]` of the stage
  (`texture array + 216 × entry`), with no check of the entry against the number of files, and **each stage of the
  material reads its own order with the primitive's one counter**: a stage whose order is shorter than the counter
  reads past it.
- **A texture with several images in a GMT** (`sub_5D92A0`, the stage's words in file order): name (64), flags, the
  mip word, the **number of files**; when it is above 1, the number of entries n, the n entries of the **reading
  order** (file numbers), the stage's kind (§11.0 of `spec_circuits`: 5 and 6 never step by themselves) and its rate
  (stored as 1 / rate; 0 never steps); with one file and the flag 0x40000, the kind and the rate alone. The files
  (`sub_5D1B20`, `%s%.2d%s` at 0x5D2172 and 0x5D2192) are `<name>NN.DDS`, else `<name>NN<the stage's extension>`, for
  NN = 00 to the number of files less one; all must exist ("Error loading texture"). The texture's key in the
  registry of textures is the name without its extension followed by `00`, shared by name with any other car's.
- **Where the files are found** (`sub_5DE270`): the name as asked (from the game's folder), then each folder of the
  window (`SearchPath`), then each MAS of the window: a loose file in one of the window's folders comes before any MAS
  member of the same name (`spec_shared` §2.3), and since the stock cars' only folder is `<VEHDIR>` (`GameData\Vehicles`),
  a loose `LFTIRE.gmt` there would be found by every car that asks for that name.
- **A GMT's plain bytes** (`sub_5D4A10`): whether the file is read as it is or not comes from its version string, not
  from the MAS: a plain GMT is read from a loose file or any MAS.
- **Lists or strips** (`sub_5DB570`): the mesh's flag 0x20 (+4 of the file) decides it for every primitive (the
  primitive's bit 0x20000000 is set from it; D3D lists of index count / 3 triangles, else strips of index count − 2).
- **Each primitive's vertices are made in place** (`sub_5DB570` → `sub_5C7C60`): its positions, bump vectors and UV
  are interleaved into the place of its positions, then its buffers' pointers are cleared: two primitives must not
  share a vertex buffer.

Consequences for a material that shows the compound (what the port's installer gives the stock cars, `docs/PORTING_PC.md`,
"Rain treads in the copy"): the tread's faces in a material of their own named `TREAD`, `TREADMED` or `TREADLOW`, each
of its stages with images given an order of at least four entries (the counter goes up to 3), its base texture's
files under a name of its own; such a material does not blur; and a second car with the same name draws the first
car's (the three names are interchangeable for the image: three cars can keep their own).

### 3.2 The bump map of a car material, its images and the shader levels (28 November 2026, copy `p2_raintread2`)

Read for the rain treads' relief. **H** unless stated.

- **Every stage of the level follows the primitive's counter** (`sub_602C40`, the stages from the level's first to its
  last, each through `sub_5D1350`): a stage with one file shows that file whatever the counter (special cases: the
  render targets and dynamic textures of flags 0x44000); a stage with several files shows the texture
  `order[|counter|]` of its own reading order (no bound), or its file 00 when the primitive is flagged 0x100000 (the
  stopped animation); then its sampler's level bias (the engine's + the stage's, +132) and addressing (+152 to +160).
  The bump map stage (type 5, `BumpMap`) is one of them: with two files read in the order 0, 1, 1, 1, it shows file 00
  at image 0 (the dry compound) and file 01 at images 1 to 3, as the base stage does. A material can so give a flat or
  stock normal map to the dry compound and the grooves' relief to the rain ones, at every level whose shader reads a
  bump map.
- **"Set image k" checks only the base stage** (`sub_5D0950`, §3.1): the counter moves when the level's first stage has
  more than one file; the other stages then read it whatever their own count (a one-file stage ignores it).
- **The level a material is drawn at** (`sub_607DA0`, the device's code `+0x74` from `sub_5EFE50`): the code comes from
  the card's vertex shader version (below 1.1: 1; below 2.0: 2; else 8) and pixel shader version (below 1.1: 256;
  below 2.0: 512; else 1024; a pixel 2.0 card without vertex shaders: 4, vertex processing in software), each capped by
  `ShaderLevel` (1: 1 and 256; 2: 2 and 512; 3: 8 and 1024); the pairs give 257 (DX7), 514 (DX8), 1028 or 1032 (DX9),
  another pair stops the start ("Programmable shader support at some whack level I can't handle."). With 1028 or 1032
  the material takes its level 2 name, looked up among the shaders created (`spec_shaders_restes` §2, point 6: a
  block of a level the card or `ShaderLevel` refuses is never created); `L2UseVertexPixel`, or a name not found: its
  level 1 name (unless the code is 257, or the name is `L1UseVertexOnly`); none: its level 0 name; none:
  `L0BumpT0` (material flag 0x8) or `L0DiffuseT0`. The level kept (+364 of the material's state: 3, 2 or 1) gives the
  stages (first, count): each level has its own list (`spec_shaders` §1.2).
- **What the levels draw for the stock wheels**: the treads of the Formula IS (`FORM_TIRE`), rF3 (`RF3_TREADB`),
  rTrainer (`TRAINER_SLICKS`), Hammer (`HAM_TMR`), ZR and Rhez 2005 (`RHZ_SLKTR`) are `L2BumpSpecMapT0` (base UV 0,
  specular map UV 1, bump map UV 2, two `MATH`) and `L1BumpSpecMapT0` (base, specular, bump, the generated power table)
  over `L0DiffuseT0`, `L0SpecularT0` or `L0SpecularMapT0` (the base stage alone): a DX9 or DX8 card reads the bump map,
  a DX7 card (or `ShaderLevel=1`) only the base. Their three UV pairs are equal on the tread. The Howston, Rhez 2006,
  Rayzor and Venom (`HW_SIDEWALL`: `L2DiffuseT0`, `L1DiffuseT0`, `L0DiffuseT0`) and the Panoz (`L2SpecularMapT0`,
  `L1DiffuseT0`, `L0DiffuseT0`) have no bump map, and their tread's primitives no tangents: a relief there would take
  another shader (`L2BumpT0` or `L2BumpSpecMapT0`), tangent and binormal vectors on the primitive (tag 0x4, +0x14:
  `sub_5DB570` interleaves them into the vertex buffer the `PShadeBumpDecl` declaration reads), and another lighting
  at rest (the tangent frame's light, interpolated then normalised, `spec_shaders_restes` §4.4, against the vertex
  normal's): not the dry picture any more.
- **A normal map's axes** (`spec_shaders_restes` §4.4): the texel c gives n = 2 c - 1 (never normalised), x along the
  vertex's tangent, y along its binormal, z along its normal. On the stock wheels above, the tangent runs with the
  texture's u and the binormal with its v (measured on every tread vertex: their cosines with the UV derivatives of
  position 0.94 to 1.00).

### 3.3 Left and right wheels: one texture, two senses (measured on the files, 28 November 2026)

A car's four wheels read one tread texture (and the blur's), and their meshes need not run the same way over it. For
each wheel GMT of the stock cars' rain tyre levels, the tread's mapping J = d(s, w) / d(u, v) (s round the tyre with the
forward rotation, w across it towards +x, car space; u, v in texels), area-weighted over its tread faces, against the
mapping of the wheel whose texels it shares (the first of the list that covers them):

| Car | Texels | Other wheels against the first |
|---|---|---|
| rF3, Howston, ZR, Rhez 2005, Rhez 2006, Rayzor, Venom, Panoz GT1, GT2, GTS | the four wheels share one band | the left rear: the same; the right wheels: turned half a turn (round and across reversed: the left wheel's mesh turned about the vertical) |
| Hammer | shared | the left rear the same, the right wheels mirrored across (the same sense round) |
| rTrainer | a band for the left wheels, another for the right | the same sense on both |
| Formula IS | a band for the left wheels, another for the right | at the highest level of detail the same; the left wheels' lower level turned half a turn against the higher, the right ones' mirrored across |

So a pattern drawn on the texels in one wheel's sense shows turned on the others: a chevron of the left front points
backwards on the right wheels of ten cars (the stock dry textures of the Howston, Rhez 2006, Rayzor and Venom, which
already draw such chevrons, show them so in the real game), and on the Formula IS's left lower level. A pattern shows
the same on every wheel only if the wheels' relations leave it unchanged (up to a shift round the tyre, which a turning
wheel never shows): a chevron when the wheels are the same or mirrored across, a pattern symmetric under a half turn (an
S, a slanted groove) when one is turned, a pattern symmetric round the tyre when one is mirrored round or both kinds
meet.

## 4. Spare wheels `AUX…TIRE` (`sub_58D890`)

- Up to 8 instances whose name contains `AUX` and `TIRE` turn with a wheel (`spec_modeles_voiture.md` §3.6). At
  each frame, in the same gate as the placing of the wheels (400 m or outside the main context), each receives the blur
  image **of its wheel** (the band kept by the wheel), then the tread image `TREAD*`. **H**
- No installed GEN has an `AUX…TIRE` instance: without visible effect.

## 5. Showroom (`sub_4E8190`, `sub_4CD6F0`)

- For each wheel `LFTIRE`, `RFTIRE`, `LRTIRE`, `RRTIRE` (or `LFTIRE_0`, `LFTIRE_1`…: `<UPNUMBER>` is written `_%d`):
  image 0 (§2), then a **fixed orientation** around the car's longitudinal axis (z): +0.041 rad for the front
  left, −0.041 rad the front right, +0.016 rad the rear left, −0.016 rad the rear right (`sub_5D2E50(0, 0, a)`). **H**
  With the game's rotation convention (that of D3DX, y towards −x for a positive angle), the top of the wheels leans towards
  the inside: a **negative camber** of 2.35° at the front and 0.92° at the rear. **M** (direction).
- The spindle of the same name (`LFSPINDLE`, `LFSPINDLE_n`) is placed at the centre of the wheel. The car is centred again on the
  average x and z of the wheel centres. **H** (the port already does it for the centre.)
- The instances named exactly `COCKPIT` and `MIRROR` are switched off in the showroom. **H** Installed: no GEN has
  an instance named exactly `MIRROR` (only `MIRRORS`, `MIRROR_DS`, `MirrorDS`…).

## 6. Images of the lights by the reading order

- The lights (`HLGLO_DS`/`PS`, `BLGLO_DS`/`PS`, `REVERSELIGHT`, `RAINLIGHT`, `HLIGHT…`, `BLIGHT…`) go through the same
  "set image k" as the wheels (`sub_5D0950`, `sub_5D1960` in `sub_58D890`): the counter becomes k if k is below
  the number of entries, and **the image shown is entry k of the reading order**. **H**
- At the creation and at the repair, `RAINLIGHT` takes image 0 (counter 0); the "applied" bytes of the brakes,
  of the reverse, of the headlights and of the warning are −1 to force the first setting (`sub_590450`, `sub_590210`). **H**
- Installed: all the lights have a trivial order except `RAINLIGHT` of the **F2** and of the **VW Polo** of RallyWorld (order
  1-0). Files of the F2: `rain00.dds` red (on), `rain01.dds` dark. The game therefore shows `rain01` (dark) with the light
  off and `rain00` (red) with the light on. The port showed file k: red off, dark on.
- An image k beyond the number of entries changes nothing: the light keeps the image it had. **H**

## 7. Hot discs of the AIs (`sub_59B790`, `sub_5A1630`, `sub_59B9E0`, `sub_58D890`)

- The world loop (`sub_4625A0`) calls `sub_59B790` for each vehicle of type 1 (AI), at the AI's step. **H**
- One temperature per **axle** (front, rear), copied onto the two wheels of the axle, in kelvins:
  T ← T + dt × [½ · H · (P_l + P_r) + (C₀ + C₁·|v|) · (T_amb − T)], with, for each wheel of the axle,
  P = max(0; brake torque of the wheel − friction of the axle − rolling resistance of the wheel) × |ω|, and
  T_amb = ½ (air + track) + 273.16 (`flt_B24564` air, `flt_B24568` track). |v|: the car's speed. **H**
  The brake torque of an AI wheel is (brake torque of the axle × brake) + friction (`sub_597890`): P is
  therefore the braking torque alone minus the rolling resistance. **H**
- Parameters of the axle (`sub_5A1630`): H = 0.53 × (`BrakeHeating` left + right), C₀ = 0.53 × (`BrakeCooling[0]`
  left + right), C₁ = 0.53 × ((`BrakeCooling[1]` + `BrakeDuctCooling` × duct) left + right) (`dbl_6FA270` =
  0.53, fields of the HDV per wheel: `BrakeHeating` +0xF8, `BrakeCooling` +0x100/+0x108, `BrakeDuctCooling` +0x110, wheel
  section of 0x138 bytes). **H** for the keys and the factor, **M** for the duct (the value of the AI's setup).
- Rolling resistance of a wheel: coefficient of the compound / stiffness of the tyre × load (+0x2A84 × +0x2988 of the
  wheel). **M** (meaning of the two fields).
- Glow of each wheel: bound[0; 1]((T − T₀) · k), then written into the graphics object (+0x334 + 0x164·i); at each
  frame, within the 400 m gate, a glow that changes becomes the alpha (×254 + 0.5) of the vertex colours of the meshes
  `DISCGLOW` of the wheel (`sub_588A00`). **H** T₀ and k: the range `BrakeGlow` of the wheel (750 to 1,000 °C by default),
  as for the player. **M** (field not followed up to its write).
- The glow of each wheel goes into the compact state of the car's effects (bytes 4 and 5: × 15 on 4 bits, wheel 0
  in the high bits, `spec_effets_restants` §2.1); in replay each car shows the recorded glow (`sub_59B9E0`, cases 2
  and 3, ÷ 15). **H**
- The port drew no disc glow on an AI, wrote 0 into these bytes and showed in replay the temperature
  frozen at the start of the replay.
- Read again on 27 November 2026 (`spec_multicorps` §27): T_amb is (track + air) × 0.5 + the float 273.16, the
  temperature starts at the air + the float 273.16 (not at T_amb), and the cooling is C₁·|v| + C₀ with C₀ and C₁ each
  prepared apart. The port holds it so in kelvins since then (it held deg C from the mean of the air and the track).

## 8. Arms (`ARMS`, animation `CATSTEER`)

- `sub_590CB0` keeps the first two meshes of the instance `ARMS` and looks in them for the animation `CATSTEER` (list
  of animations of the mesh, `sub_5ECC90`); at each frame, on the watched car, the animation is set at the time
  steering + 0.975 (`sub_5ECC70`, `sub_5ECAC0`). **H**
- **No installed content**: no GEN (GameData and RallyWorld) has an instance `ARMS`, no GMT of arms, driver
  or steering wheel contains `CATSTEER`, no archive has an animation file, and the messages "Error loading
  animation file" have no caller. The format of the list of animations can be checked on nothing: the rule stays
  written here, not ported.

## 9. The other state rules, read again

| Rule | Game (landmark) | Port | Difference |
|---|---|---|---|
| Rotation of the wheels, steering, camber | `sub_588E20`, `sub_588D50`, `sub_588C70` (`spec_circuits` §13.2) | `wheel_transform` | none |
| Drawn suspensions | `sub_58BF10` (§11.4) | `susp_*` | none |
| Steering wheel (rotation, `Steering Wheel` 1 and 2, 400 m gate) | `sub_58D890` | `spin_draw_car` | none |
| Headlights, brake lights, reverse, rain (blinks 0.335 s per period, threshold per car 0.01 + 0.14 × random), warning | `sub_58D890`, `sub_590210` | `light_frame`, `wfx_rain_light` | reading order (§6) |
| Projector `HEADLIGHT` | `sub_58D890` (`sub_5E6C90` / `sub_5E6CC0`) | `lights.c` | none |
| Backfire | `sub_58D890` (`spec_effets` §7.2) | `vfx_backfire_frame` | none |
| Wipers: the frame's loop (`mov edi, 2` at 0x58E0FB) moves only **two** of them, `WIPERLEFT` and `WIPERFIGHT`; `WIPERREAR` is found and read at the loading but keeps its orientation (corrects `spec_retros_cockpit` §5, "for each wiper found") | `sub_58D890`, `sub_590CB0` | `spin_wipers_step` | the port also moved the rear one (without installed content) |
| Driver, helmet, body, cockpit, display modes | `sub_58D060` | g7 (`spec_retros_cockpit`) | none |
| Detached debris | `sub_5908E0`, objects | `objects.c` | none |
| Glow of the player's discs | `sub_588A00` | `disc_glow` | none |
| Glow of the AIs' discs | §7 | — | **was missing** |
| Windows | no rule of their own: the windows are meshes of `COCKPIT` (inside) or of the body (outside), followed by the display modes | modes g7 | none |
| Mirrors | `spec_retros_cockpit`; `MIRROR` off in the showroom (§5) | g7; showroom | without content |

## 10. Objects of the archives that nothing cites

Local tool `objscan\objscan.py`: all the text files (GEN, SCN, VEH, INI, HDV, CAM, GDB, TDF, SFX,
TBC, PM, RFM…) of the roots and those stored in the archives, each `*.gmt` name cited (tokens `<…>` changed into patterns:
`<ID>` 3 digits, `<1>`…`<12345>` as many characters, `<UPNUMBER>` digits), plus the meshes that the exe names
itself (`GGIRLSIGN`, `GRIDGIRLA/B/C`, `TRACKWORKERLEFT/RIGHT`, `STARTBOX`). Results:

- `GameData`: 29,309 GMT, **1,511 not cited**; RallyWorld: 390,396 GMT, **1,431 not cited**.
- Patterns: `_SPIN` 13 and 9 (showrooms and leftovers: `F3_CARBODY_SPIN`, `LF_SPIN`, `SEAT_SPIN` of rF3, `SISAK_SPIN`,
  `C4RF_VOLANTSPIN`, `288_COCKPITHP_*_SPIN`…), `SPINNER` 1, `BLUR` **0**, `DMG` 7 and 8 (`EVOX_*_D` of the Lancer X,
  `SIGN_EPI_D` of Pikes Peak), `WIPER` 4 and 5, `LOD` 238 and 165, `SHADOW` 114 and 25 (of which 91 `SHADOWREGION` of
  `BrianzaShadows.mas`, an archive that no scene cites), the rest work versions (`WIP_*`, `*_OLD`) and
  variants never fitted (rims `RHEZ06_*_TR_*`, helmets `*_HELMET_MAX`…).
- **No pattern answers a rule of the engine**: the exe builds no GMT name (no format followed by `.gmt`;
  the only names built are instances, `%s_%d` in the showroom, `DEBRIS%d`, `PBOX%02d`…, and texture files
  `%s%.2d%s` for the animated images). These objects are not loaded by the game; the port has nothing to do with them.

## 11. Changes to port

1. Blurred wheels (§2), including `AUX` (§4) and `TREAD` (§3); showroom: image 0 (already), camber, `MIRROR` off (§5).
2. Lights: the image shown is the entry of the reading order; an image outside the order keeps the previous one (§6).
3. Discs of the AIs: axle temperature, glow, drawing; the glow in the compact state and in replay (§7).
4. Wipers: only the two at the front (§9).
