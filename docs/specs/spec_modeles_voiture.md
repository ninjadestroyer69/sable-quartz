# Loading of the car models (GEN, MAS, GMT, textures, liveries)

Behaviour note (clean-room), noted on 12 November 2026 (night) on the copy `p1_frmot\rf.i64` and on
the player's files (`<rFactor>\GameData`, read only). The addresses `sub_xxxxxx` are only
landmarks. No listing is copied: the text describes what the game does, in words.

Certainty: **H** high (read in the exe and checked on the files), **M** medium (read, meaning deduced), **?** to be checked.

The way each material is **drawn** (combination of the stages, drawing orders, lighting, reflections) is
entrusted to the "shaders" agent. This spec describes what is **read and prepared**, and refers to the drawing in §10.

Neighbouring specs already written, not to be repeated:
- `spec_shared.md`: search window of a GEN (SearchPath, MASFile), registry of the textures by name.
- `spec_cameras.md` §5.2: level of the GEN (`<LOW>`…`<MAX>`, `<DASHLOW>`/`<DASHHIGH>`), reduction of the textures.
- `spec_perf.md` §3.2: LOD test of a mesh, `VisGroups` of the mirror.
- `spec_aiguilles.md` §1.1: "render target" stages (flag 0x2) of the dials.

---

## 1. What to remember

Corrected on 22 November 2026: points 1 to 3, §7 and the "Port" paragraphs (§2.2, §3.4, §3.5, §5.1 to §5.3, §6.6) describe the port of 12 November 2026. The loading of the car models was ported on 13 November 2026 (manual "Loading the car models (13 November 2026, `spec_modeles_voiture.md` §3–§7, §9 steps 1 to 4 and 6, §9.5 read only)", and item 6 of the manual's §14 on the NSC mosaic): on the Vita every DXT3 texture is decoded on the processor and sent in RGBA with its mips (`gfx_vitagl.c`), `.DDS` is tried first, uncompressed DDS are read, the colour key is the stage's, the liveries and the GEN's keys of §6 and §3 are read. They are kept as the history of the diagnosis.

1. **The mosaic of the stock cars does not come from the reading of the model.** The meshes, the material `WCCARBODY`, the
   UVs and the livery file that the port reads are those of the game. The UVs of the NSC stay in a single tile from
   0 to 1 and fall exactly on the drawings of the livery (checked by tracing the triangles on `NSC06_01.dds`).
   There is neither a different second UV set, nor a texture matrix, nor a separate livery stage. The rule "UV ≥ 2" of the
   port does not touch the liveries. The defect is in **the livery picture as the console samples it**.
   All the NSC liveries are **DXT3** DDS; they are the only DXT3 liveries seen on the console. The
   DXT5 liveries (AE86, BMW) go through the same path and show correctly. Detail and decisive test in §7.
2. The port reads only a small part of the model: the first stage of shader level 0 of each material, one UV
   set, and part of the keys of the GEN. The game reads everything: three shader levels, up to 16 stages per material,
   four UV sets, the bump vectors, the mesh and instance keys. The list of the changes is in §9.
3. Several file rules differ in the port: order of the texture extensions (the game tries `.DDS`
   first), uncompressed DDS refused, transparent colour key applied everywhere in magenta, mips only
   on the "repeated" textures, incomplete livery candidates (TrackLivery, skins, the driver's helmet, `ExtraN`).

---

## 2. Loading order of a car

### 2.1 The game (`sub_47FF90` → `sub_58C300` then `sub_590CB0`)

1. **Rewriting of the GEN** as a temporary scene file `VehGenN.scn` (`sub_58C300`, §3.1).
2. **Merging of the cockpitinfo** with the upgrades (`sub_5662B0`).
3. **Reduction of the textures** set for the duration of the loading: n = 3 − player or opponent level
   (`sub_5C9570`, `spec_cameras.md` §5.2.4).
4. **Reading of the scene** (`sub_5E0FF0` → `sub_5E0AF0`), line by line:
   - `SearchPath`, `MASFile` open the search window (`spec_shared.md` §2);
   - each `Instance` is read (`sub_5DFD30`); each `MeshFile` loads a GMT (`sub_5D4E20` → `sub_5D4A10`):
     first its material library (`sub_5D9830` → `sub_5D92A0`), then its primitives (`sub_5DB570`);
   - at the construction of a primitive, if its material does not have its textures yet, they are created for the
     **current shader level only** (`sub_5D86F0` → `sub_5D1B20` on each stage of the level);
   - the vertex buffers are filled at once (§4.3).
5. **Generic materials made the car's own** (`sub_589120`): each material `wccarbody`, `wcwindow`…
   present is renamed `NAME_nnn` (nnn = slot number of the car, on 3 digits). The next car
   therefore recreates its own generic materials.
6. **Liveries** (`sub_58B0A0` → `sub_5898C0` → `sub_5BDDC0`): for each of the 23 generic slots, the
   file is looked for and set in the renamed material (§6).
7. **Named instances** looked for in the tree of the car (§3.6), wheels and disc glows, lights,
   cockpit instruments (`sub_590A50`, if "Load Opponent Cockpits" or the player's car), damage file
   (`sub_58F0A0`, `sub_58B9E0`), animation `CATSTEER`, tyres `AUX…TIRE`, extent of the collision mesh.
8. End: the reduction goes back to 3 − `Texture Detail`.

### 2.2 The port (`load_vehicle`, `spin.c`)

Reading of the VEH, of the upgrade file, rewriting of the GEN in memory (`parse_gen`), opening of the window,
then for each mesh: `gmt_parse` → `adopt_mesh`. The livery is sent **during** the adoption of the mesh
(`upload_generic`), the other textures **after** all the meshes (`bind_pending`, which chooses the mips according to the
rule "UV ≥ 2"). Then HDV, damage, discs, VBO.

Differences of order without a visible effect: the livery before the other textures; no generic material per car (the
port keeps the livery per piece, which comes to the same). Real difference: the game creates **only** the textures of the chosen
shader level, the port reads only level 0 (§4.6).

---

## 3. GEN file

### 3.1 Rewriting (`sub_58C300`)

Already described in `spec_cameras.md` §5.2.3. Additions:

- `<ID>` = slot number on 3 digits; `<VEHDIR>`, `<TEAMDIR>` = folders. **H**
- `<STARTUPGRADES>` … `<STOPUPGRADES>`:
  - in the race, each marker becomes `//` (the rest of its line is a comment), and the block is read once, like the
    other lines; `<UPNUMBER>` writes nothing (`Instance=WHEEL<UPNUMBER>` is `WHEEL`); an upgrade token, inside the block
    or outside it (SSTR's 370Z's `COCKPIT` holds `MeshFile=<WHEEL>`), writes the value `GEN=<TOKEN>=value` of the
    **installed level** of each type that defines it, every definition in turn (a token defined twice writes both
    values, one after the other: SSTR's BMW M1 Turbo, `<B_MED>` "10.00" then "8.00" in its Rim type's level 0, so
    10.008); **H**
  - in the showroom (spin mode), the block is **repeated once per level number** (0, 1, 2…) as long as a level
    exists; `<UPNUMBER>` is this number; each token takes the value of this level, or failing that that of the nearest
    lower level. The showroom therefore contains all the variants (`SpinBody0`, `SpinBody1`…). **H**
- The upgrade file's values (`sub_586E20`, its lines through `sub_60AE60`: a `//` in quotes stays): the text after the
  first quote that follows the token's `=`, up to the next one (`strtok` on `"`), else the rest of the line:
  `GEN=<RCAGEEXISTS>="//"` is `//`, `GEN=<X>=""` and `GEN=<X>=` are empty (nothing is written). **H**
- Unknown token: message "Vehicle gen token unknown", then, if it is made only of digits 1..n valid for the
  `GenString` of the VEH, these characters (`<12345>` = `BMW09` for the BMW); otherwise `unknown_token_<name>`. **H**
- Showroom mode chosen if the GEN `Spinner` is a separate file, or if the race GEN contains `<SPIN>` or
  `<NOTSPIN>`; otherwise the showroom reads the race GEN at the MAX level. **H**

The installed level is that of the vehicle's list (+0x5F30, `sub_47FD30`, `spec_physique_inventaire` §3.3): the
player's installed levels, an AI car's `AIUpgradeClass`, a replayed car's entry's code, then the track's configuration;
each car's GEN is written with its own list.

Port: conforming, except the repetition of the upgrade block in the showroom (the port loads only the chosen level: the
result shown is the same as long as the showroom shows only one variant; **?** which instance `SpinBody<n>` the
game hides). Since 2 December 2026 the markers cut their line in a race model and a token defined twice takes both
values (until then: nothing, and the first value); a car's GEN's closing lines are those of the game's copy
(`spec_petits_systemes.md` §7.2). Since 30 November 2026 the player's race model and each opponent's model take that
list (`phys_veh_levels`; `spin.c` `spin_race_model`, `load_body`); two opponents of one GEN share a model when their levels
define the same tokens (`up_tokens_key`). Until then the opponents' models had every type at level 0.

### 3.2 Head lines of a scene file (`sub_5E0AF0`)

`IncludeFile` (reads another scene file), `SearchPath`, `MASFile`, `GroupMethod` (`Dynamic`, `LinkSingle`),
`AmbientColor`, `FogMode` (`Linear`, `Exp`, `Exp2`), `FogColor`, `FogIn`, `FogOut`, `FogDensity`, `ReflectPlane`,
`MaxShadowRange`, then the blocks `View`, `Group`, `Instance`, `Light`, `ReflectionMapper`. **H**

In the installed GEN one finds only `SearchPath`, `MASFile`, `ReflectPlane` (showroom GEN) and `Instance`.
The port reads `SearchPath` and `MASFile`. `ReflectPlane` (reflection of the car on the showroom's floor) is for
the shaders agent.

### 3.3 Block `Instance=NAME { … }` (`sub_5DFD30`)

Instance keys (outside the `MeshFile` line): **H**

| Key | Effect in the game | Port |
|---|---|---|
| `VisGroups=(n)` | if a bit of n is missing from the loading mask, the instance **and its children** are skipped | ignored in the GEN |
| `Pos=(x,y,z)`, `Orient=(x,y,z)` | position and orientation of the instance (§3.9) | read on a line without `MeshFile` (§3.9; 28 November 2026) |
| `Moveable=True` | mobile instance (car, parts) | the shadows' category and lists of receivers (`spec_ombres.md` §1.2, §1.3; the showroom, 28 November 2026); otherwise everything is mobile |
| `Stamp`, `Billboard` | stamp instance / always facing the camera | ignored |
| `Render=False` | the instance is not drawn, it stays in the tree | not drawn; its meshes kept for the feelers and, loaded, for the registry of materials (`spec_materiaux_textures.md` §1.1, 28 November 2026) |
| `Planes=(n)` | number of clipping planes tested (default 6) | ignored |
| `Special1`, `Special2` | group bits (0x8000000, 0x10000000) | ignored |
| `Actor=NAME`, `Response=…` | actor (VEHICLE for the body) and response | ignored |
| `Instance`, `Light`, `Projector` | nested blocks | `Instance` and `Projector=Headlight` read |

An instance without a mesh gives "Instance %s has no meshes" and is not kept. The game finds the instances
**by name in the whole tree** of the car (`sub_5D3370`), whatever the depth.

The rTrainer have instances `VisGroups=(32)`: the bit 32 is removed from the mirror's mask (`Rearview Cull`,
`spec_perf.md`). The port does not keep this bit for the cars: these pieces go into the mirror.

### 3.4 Line `MeshFile=file.gmt …`

The GMT is loaded (§4), then the keys of **the same line** are read: **H**

| Key | Effect in the game | Port |
|---|---|---|
| `LODIn=(d)`, `LODOut=(d)` | LOD distances; without a key, values of the GMT (§3.5) | read; default 0 and 10⁶ |
| `ZBias=(n)` | depth offset | ignored |
| `Visible=` / `Render=` | `True` drawn, otherwise mesh not drawn (it stays for the collision, and a `ShadowCaster` or `ShadowObject` of the line still casts: `spec_ombres.md` §1.1) | `Render=False`: mesh not drawn; loaded all the same, its materials taking their place in the registry by name in the GEN's order (`spec_materiaux_textures.md` §1.1, 28 November 2026), a caster's kept for its shadow alone (27 November 2026) |
| `Deformable=True` | mesh deformable by the damage | ignored (the port follows `DeformableInstance` of the damage file) |
| `HATTarget`, `CollTarget`, `SphereTarget` | target of the ground, of the collision, of the spheres | ignored (collision done by the HDV) |
| `ZBuffer=False` | drawing without a depth test | ignored |
| `ShadowCaster=(mode, Solid/Texture, l, h[, tex])` | casts a shadow; mode `True`, `Static` or `Dynamic` | ignored (no shadows) |
| `ShadowObject=(mode, …)` | shadow mesh: kept as a shadow if the shadows of this category are on; otherwise kept undrawn if it is `CollTarget`, otherwise **thrown away** | skipped only if the written mode is `True` |
| `ShadowReceiver=True[, Texture]` | receives the shadows | ignored |
| `Reflect=True` | is reflected in the plane `ReflectPlane` (showroom); `NoLOD` or other = no | ignored |

A same `MeshFile` cited twice is **loaded twice** (no GMT cache); its **materials**, on the other hand, are
shared by name (§4.8). The port also loads twice (one copy per instance).

Difference of the port to be fixed: `ShadowObject=(Dynamic, …)` and `(Static, …)` are drawn. Installed cases: the body
`<12345>_BODY_HI` of `BMW_Spinner.gen` and `fis_body_hi` of `Form06_Spinner.gen`, plus mods. **?** In the
showroom, the game treats them as shadow meshes; it must be checked on the PC whether the body stays visible (the
shadow flag 0x200 set on the mesh was not followed down to the drawing).

The port also removes any mesh whose name contains `backfire` (`effect_name`), in the race as in the showroom. The
game loads the instance `BACKFIRE` (`AE86_Backfire.gmt`) and animates it (`Backfire Anim Speed`). It is a lack of the port.

### 3.5 LOD

- Without `LODIn`/`LODOut` on the line, the mesh keeps the values **of its GMT**: `LODIn` at byte 0xE4 of the
  file, `LODOut` at 0xE8. In the 122 GMT noted of `NSC06.MAS`: 0 and **10,000** m. **H**
- After the reading of an instance, its meshes are walked in the order of the file. When the `LODOut` of a
  mesh equals (within 10⁻⁴) the `LODIn` of the next one, the `LODOut` of the first is multiplied by **1.0001** and the
  two share the same LOD reference: the transition leaves no hole. **H**
- The distance test (multiplier, sphere of the mesh) is in `spec_perf.md` §3.2.

Port: default 10⁶ instead of the GMT's value; `LODOut ≤ LODIn` becomes `LODIn + 1` (the game keeps the value, the
mesh is then never visible); no factor 1.0001.

### 3.6 Instances that the car looks for by name (`sub_590CB0`)

**H**: `SLOT%03d` (root; failing that a provisional box), `LFTIRE` `LFSPINDLE` `RFTIRE` `RFSPINDLE` `LRTIRE`
`LRSPINDLE` `RRTIRE` `RRSPINDLE`, `FWING`, `RWING`, `DEBRIS0` to `DEBRIS11`, `COCKPIT`, `SUSPENSION`, `HELMET`,
`ARMS`, `BODY` (failing that `DRIVER`), `WHEEL`, `BACKFIRE`, `WIPERLEFT`, `WIPERFIGHT` (sic), `WIPERREAR`, `HLIGHTDS` and
its mesh `HLGLO_DS`, `HLIGHTPS`/`HLGLO_PS`, `BLIGHTDS`/`BLGLO_DS`, `BLIGHTPS`/`BLGLO_PS`, `RAINLIGHT`,
`REVERSELIGHT`, `WARNINGLIGHT`, the projector `HEADLIGHT`, and up to 8 instances whose name contains `AUX` and
`TIRE` (corner drawn from the name: `RFTIRE`, `LRTIRE`, `RRTIRE`, otherwise front left).

- Disc glow: in the meshes of the wheels and of the spindles, the first mesh (then the second) that carries a
  material named exactly `DISCGLOW`.
- Tread: global materials `TREAD`, `TREADMED`, `TREADLOW`.
- Lights: at the creation, picture 0 of their animated textures is set (off).

Port: it looks for the same roles by name in the GEN (tyres, spindles, lights, `COCKPIT`, `WHEEL`, `ARMS`,
`DEBRIS`…). Missing: `AUX…TIRE`, wipers, `SUSPENSION`, `BACKFIRE` (§3.4). (Corrected on 3 December 2026: the wipers are
there, `spin_wipers_step`.)

Wipers (read again on 3 December 2026, `spec_meteo` §4.2, `spec_retros_cockpit` §5): the three names are the exe's
only wiper names besides the cockpit info's `WiperRates` / `WiperAngles` (`sub_5641F0`); `sub_58D890` turns
`WIPERLEFT` and `WIPERFIGHT` each frame (two passes, the count set at 0x58E0FB; `WIPERREAR` stays as loaded) at the
second `WiperRates` value between the two `WiperAngles`, through `sub_5D2E50` (heading about the instance's origin).
No control and no weather input drive them. No installed car and no car of the user's mod archives uses these names:
their wiper meshes have other names (`WIPERLF`, `FWPR`, `DEBRIS10`, …) and stay still in the game.

The search (`sub_5D3370`, read on 28 November 2026, copy `p2_sstrpink`): from the root, each child's children before the
child itself, the name compared with `strcmp` (the names are in capitals): **the first instance of that exact name**,
under the root. `LFTIRESPIN`, `LRSPINDLESPIN`, `LRTIRE_B` are no tyre and no spindle: they stay on the body. Port, since
28 November 2026 (`spin.c` `game_corner`): the same in a race model (until then any name beginning with `LF`..`RR` and
`TIRE` or `SPINDLE`, and any mesh whose `MeshFile` was a `<LFTIRE..>` token, turned with a wheel: SSTR's
`Nissan_R34_FF4_upgrades*.gen`' `LFSPINDLESPIN`.., `mercedes89.gen`'s `LRTIRE_B` and `RRTIRE_B`).

### 3.7 Driver, helmet, numbers

- Driver and helmet are plain instances of the GEN (`STK_driver`, `STK_Helmet` for the NSC); the game recognises in them
  `HELMET` and `BODY`/`DRIVER` by name. Their materials `WCDRIVER`, `WCHELMET`, `WCARMS` receive the livery
  maps (§6). **H**
- **There is no number on the car** in rFactor 1: the number is painted in the livery. `Number=` of the VEH serves
  the HUD, the results and the sign of the "grid girl": material `WCNUMBER` of `GGIRLSIGN.GMT`, file
  `<Number>.BMP` otherwise `WCNUMBER.BMP`, and flag `WCFLAG` (`sub_485650`). **H**

### 3.8 Cockpit and inner instances of the other cars

Noted on 13 November 2026 (evening) on the copy `p1_pneu\rf.i64`, and on the player's files, read
only. Landmarks: `sub_590CB0` (instances by name), `sub_58D060` (display mode), `sub_439780` (mode wanted by the
camera), `sub_47FB90` (putting on the track), `sub_590210` (reset), `sub_58D890` (update per frame),
`sub_436D90` (pre-rendering of the main view), code of the pre-rendering of the mirror at `0x436F90` (without a function declared in
the database), `sub_5D2FC0` / `sub_5D2840` (instance bits), `sub_58B640` / `sub_59FA10` (LOD multiplier of the
car), `sub_5DAE60` (LOD test), `sub_58C300` (rewriting of the GEN).

Neighbours: `spec_cameras.md` §5 (watched car, steering wheel, arms, "Load Opponent Cockpits"), `spec_perf.md` §1.7
(mirror) and §3.2 (LOD).

#### 3.8.1 What to remember

1. **The cockpit of a car that is not watched is never drawn**, in no view (main or mirror) nor
   any camera. It is nevertheless **loaded for all the cars**: it is an ordinary instance of the GEN, and neither
   "Load Opponent Cockpits" nor `Opponent Detail` sets it aside. The game turns it off at the moment of choosing the display of
   the car, not at the loading. **H**
2. Only the watched car, in the cockpit view, shows its instance `COCKPIT`. **H**
3. The LOD multiplier does not depend on `Opponent Detail`. **H**
4. **The port already does not draw the opponents' cockpits** (§3.8.6). The 1.09 million triangles measured with the GT ONE
   (`PORTING.md`) come from elsewhere. Expected values in §3.8.7.

#### 3.8.2 State of an instance

Each instance carries two bits, set by `sub_5D2FC0` (on the instance alone or on its whole subtree) and read by
`sub_5D2840`:

| Bit | Effect | Certainty |
|---|---|---|
| 0x40000 | the **meshes of the instance** are not drawn | **H** (the option "Steering Wheel" = 2 hides the steering wheel with this bit) |
| 0x20000 | the instance **and its descendants** are not walked; this bit is never set alone, always with 0x40000 | **M** (deduced from the modes 1 and 3 below) |

Three useful states follow from it:

- **on**: both bits at 0;
- **walked only**: 0x40000 alone; the instance draws nothing, its children that are on are drawn;
- **off**: both bits.

The shadow casting of the meshes is set apart (`sub_5D30D0`).

#### 3.8.3 Display mode of a car

**Which car receives which mode** **H**:

- `sub_439780` translates the camera into a mode. In the driving cameras, NOSECAM gives 3, COCKPIT gives 1 and TVCOCKPIT
  gives 2. All the other cameras (swingman, onboard, track cameras) give 0.
- At the putting on the track (`sub_47FB90`), the watched car takes the camera's mode, any other car the mode 0, and
  a retired car the mode 3. At the change of watched car (`sub_43B4C0`), the old one goes back to 0.
- The reset (`sub_590210`) reapplies the current mode by force. It also sets back to 1 the flags "driver
  present" (+0xCE6) and "wheels present" (+0xCE5).
- **A car that is not watched is therefore always in mode 0, or in mode 3 if it is retired.**

**What each mode does** (`sub_58D060`, called at each change of mode) **H**:

| Mode | Root `SLOT` (body) | `COCKPIT` | `WHEEL` | `ARMS`, `HELMET`, `BODY`/`DRIVER` | Other instances |
|---|---|---|---|---|---|
| 0 outside | the whole subtree on | **off** just after | on | on if the driver is present, otherwise off | on. The 4 wheels are off if +0xCE5 = 0, and a detached debris according to its flags |
| 1 cockpit | subtree off, root walked only: the body is not drawn | **on** | on, except "Steering Wheel" = 2 in the case J (`spec_cameras.md` §5.1.5) | `ARMS` on if the driver is present; helmet and body off | `FWING` according to its flag. Front wheels, spindles and `SUSPENSION` if +0xCE4. Rear wing and wheels only with "Self In Cockpit Rearview" & 1. All the rest is off |
| 2 TV cockpit | subtree off, root walked only (see the pre-rendering below) | off | on | `ARMS` if the driver is present | `FWING`, front wheels and spindles, `SUSPENSION`, debris according to their flags. Rear with "Self In TV Rearview" & 1 |
| 3 nosecam or retired car | subtree off, root walked only | off | off | off | off: **nothing of the car is drawn** |

Additions:

- In mode 1 with `Shadows` > 2, the root is on so that the body casts its shadow. The LODs of its meshes
  without the shadow flag 0x200 are then set to 0 / 0 (`sub_58B640`, byte +0xCE7): it stays invisible. **H**
- +0xCE4 = "Wheels Visible In Cockpit" of the PLR (`dword_754F44`) **and** `FrontWheelsInCockpit` of the cockpitinfo, read
  at the loading (`sub_590CB0`). **H** for the PLR key, **M** for the cockpitinfo key.

**Per frame** (`sub_58D890`) **H**:

- `COCKPIT` is never touched: only the mode decides.
- `WHEEL` changes only for "Steering Wheel" = 2.
- `ARMS` is on for the watched car and off for all the others (`spec_cameras.md` §5.1.6).

**Pre-renderings, watched car only** (mirror at `0x436F90`, then `sub_436D90` which resets the main view):

| Mode | Mirror | Main view |
|---|---|---|
| 1 cockpit | body on if "Self In Cockpit Rearview" & 2, otherwise walked only. `COCKPIT` on if & 4, otherwise meshes off | root walked only, `COCKPIT` on |
| 0 outside (swingman with the mirror allowed) | car on if "Self In TV Rearview" & 2, otherwise root off. `COCKPIT` on if & 4, otherwise off | root on, `COCKPIT` meshes off |
| 2 TV cockpit | root, `COCKPIT`, `HELMET`, `BODY`, `ARMS`: meshes off | root on; `HELMET`, `BODY` and `ARMS` on if the driver is present; `COCKPIT` not touched, so off |
| 3 nosecam | nothing | nothing |

The pre-rendering of the main view applies only in one case: camera context ≠ main, or field +72 of the
main context zero. It **turns the body back on in TV cockpit**, which contradicts "TV cockpit: body hidden" of
`spec_perf.md` §3.5. **M**: condition not identified, to be checked by eye on the PC.

#### 3.8.4 Answers

1. **Instances of a car other than the watched one.** **H**
   - **Loading.** `COCKPIT`, `WHEEL`, `ARMS`, `HELMET` and `BODY`/`DRIVER` are loaded for all the cars,
     like any instance of the GEN.
     - "Load Opponent Cockpits" (`byte_7549F8`) has only one reader, at `0x591B5A`. It controls only the connection
       of the instruments (`sub_590A50`).
     - `Opponent Detail` (`dword_7549B0`) is read only by `sub_58C300`, which chooses the lines `<LOW>` to `<MAX>` and
       `<DASHLOW>`, and by `sub_590CB0`, which sets the reduction of the textures (n = 3 − level). The PLR's interface
       reads it too.
   - **Drawing.**
     - `COCKPIT`: never, whatever the camera.
     - `WHEEL`: is not turned off by mode 0. It is drawn on all the cars, according to its LOD.
     - `ARMS`: only on the watched car.
     - `HELMET` and `BODY`/`DRIVER`: drawn in mode 0 as long as the flag "driver present" is 1. It is set to 1
       at the loading; the replay and the network can change it.
   - **Case of the watched car.** An AI watched in the cockpit view shows its `COCKPIT` (mode 1), even with "Load
     Opponent Cockpits" = 0. Its instruments are then inert (`spec_cameras.md` §5.3).
2. **GEN without `<DASHHIGH>`/`<DASHLOW>`.** The line is copied as it is into the scene of **each** car.
   - The mesh is therefore loaded for the player and for each opponent, at all the detail levels, unless the
     line carries a level token.
   - Its textures follow the car's reduction. For an opponent with `Opponent Detail` = 2 (xfg), they are
     at half size.
   - Check of the files: **no installed GEN uses `<DASHLOW>` nor `<DASHHIGH>`** outside a comment (search
     over the whole `GameData`). The two tokens appear only in the comment header of the ISI GEN, and in
     that of `GTONE.gen`. `NSC06_Upgrades.gen` does not use them: its `COCKPIT` has no token. The case without a token
     is therefore the general case. **H**
3. **LOD test of an opponent.** **H**
   - **Formula.** A mesh is visible if LODIn·g·m < d ≤ LODOut·g·m, then it passes the frustum (`sub_5DAE60`).
     - d: distance from the camera to the centre of the mesh's sphere.
     - m: multiplier of the view. For the main view, `LODMultiplier` of the camera × f; for the mirror, 0.5.
     - g: multiplier of the car (+0xCF0). It is 1.0, or "Garage Detail" for an unwatched car less
       than 2 m from its garage slot (`sub_59FA10`). It is applied by rewriting the LODIn and LODOut of the
       meshes (`sub_58B640`).
   - **No `Opponent Detail` factor.**
   - **Values for `LODOut` = 20 with the xfg settings** (camera COCKPIT of `GTONE_cams.cam`: `LODMultiplier` 1.0;
     `Auto Detail Framerate` 0, so f = 1; `Garage Detail` 0.6):

     | View | Range |
     |---|---|
     | Main view | 20 m |
     | Mirror | 10 m |
     | Car parked at its garage (main view / mirror) | 12 m / 6 m |
     | Swingman (`LODMultiplier` 2.0) | 40 m |

   - For the `COCKPIT` of an opponent, this test is never reached, since the instance is off. For the `WHEEL`
     of the GT ONE (0.9): 0.9 m in the main view, 0.45 m in the mirror.
4. **The player's car.** Its `COCKPIT` is drawn only in the **cockpit view**, when it is the watched car. **H**
   - It is not in TV cockpit, nor in nosecam (where nothing of the car is drawn), nor in swingman, onboard or
     track camera, nor when another car is watched.
   - Mirror:
     - in the cockpit, only with "Self In Cockpit Rearview" & 4 (0 in xfg: no);
     - in swingman with the mirror allowed, only with "Self In TV Rearview" & 4;
     - in TV cockpit, never.

#### 3.8.5 Files

- `GTONE.gen`: `COCKPIT` is nested in `SLOT<ID>`. It is found by name in the whole tree, and mode 0
  turns it off after having turned on the subtree: the nesting changes nothing.
- The driver of the GT ONE is the instance `EXTDRIVERBODY`. It is neither `BODY` nor `DRIVER`: it is an
  ordinary instance, on in mode 0 and off in modes 1, 2 and 3.
- RallyWorld 4.0: 635 race GEN out of 646 have an instance `COCKPIT`. 23 place a cabin mesh elsewhere:
  - in `SLOT` (`interior.gmt` of the Favorit, `m3_cockpit_*` of the M3 E46…): it is a body piece, drawn from
    outside according to its LOD and off in the cockpit view;
  - in `WHEEL`: the steering wheel stays visible from outside.
- NSC: `WHEEL` contains a cockpit steering wheel (0 to 1 m) and an outside steering wheel (1 to 50 m). The model therefore plans
  a steering wheel seen from outside, which confirms that mode 0 leaves `WHEEL` on.

#### 3.8.6 Port (`spin.c`, reading of 13 November)

**Conforming**:

- **Loading.** All the instances are loaded for each model. `dash_high` is 1 for the player only
  (around line 3680); the `DASH` tokens are read around line 1548.
- **Drawing of the opponents.**
  - `classify_instances` (around line 3363): `COCKPIT` is reserved for the cockpit view; `WHEEL` and `ARMS` for both
    views.
  - `spin_draw_car` (around line 4672) draws an opponent in the outside view. Only exception: the AI watched at the
    monitor in the cockpit (`g_focus_cockpit`).
  - `part_hidden` (around line 4126) applies this choice.
  - Result: **no opponent cockpit is drawn, neither in the main view nor in the mirror**, as in the game.
- **Opponent steering wheel.** Drawn according to its LOD.
- **Arms.** Drawn only on the watched car.

**Differences noted**, to be fixed in this order:

1. **Nosecam**: the port draws the whole car of the player in the outside view, whereas the game draws nothing of it
   (mode 3). **H**
2. **TV cockpit**: the port draws the whole car, except `COCKPIT` (this last point is conforming). The game turns off
   the ordinary instances (`EXTDRIVERBODY`, lights, `BACKFIRE`…), as well as the rear wing and wheels except
   with "Self In TV Rearview" & 1. **H**; the body, the helmet and the body turned back on by the pre-rendering are **M**.
3. **The player's cockpit**: the port skips the LOD test (`lod_on` = 0; it keeps only the meshes with LODIn = 0),
   whereas the game does the normal test from the eye. The result is the same on the GT ONE and the NSC.
4. **"Wheels Visible In Cockpit"** of the PLR is not read: the port follows only `FrontWheelsInCockpit`. Without effect
   with xfg (1).
5. Flags "driver present" and "wheels present": not ported. They are without effect outside replay, network and wheel
   damage (**M**).

**For the opponents' cockpits, nothing is to be changed.** To bring the number of triangles closer to that of the game:

- the differences 1 and 2 above;
- in the mirror: `Rearview Cull`, field of view, frequency (`spec_perf.md` §1.9);
- `Max Visible Vehicles` (`spec_perf.md` §3.1).

To locate the million triangles, the triangles must be counted per model and per instance (line
`prof gpu:`).

#### 3.8.7 Check values (triangles counted in the GMT, before the frustum test)

GT ONE (`RALLYWORLD4.0\ROC2\GTONE`, no level token, so the same model whatever the detail). Distance from
the eye (`Eyepoint` −0.155 ; 0.75 ; −0.2) to the steering wheel (position of `GTONE_volante.gmt` in its header: −0.219 ; 0.480 ;
−0.714): about 0.58 m, so less than 0.9 m.

| Instance | Meshes | Triangles | LOD (m) | Player, cockpit view | Opponent |
|---|---|---|---|---|---|
| `COCKPIT` | `GTONE_cpt` 75,538 + `GTONE_LCD` 302 | 75,840 | 0–20 | drawn | **never** |
| `WHEEL` | `GTONE_volante` | 6,491 | 0–0.9 | drawn | only at less than 0.9 m from the camera |
| `SLOT` | `GTONE` (body) | 15,291 | 0–800 | off | drawn |
| `SLOT` | `GTONE_shadow` (`Render=False`, shadow) | 757 | 0–500 | not drawn | not drawn |
| `EXTDRIVERBODY` | `DRIVER` | 3,468 | 0–800 | off | drawn |
| `HELMET` | `helmet` | 1,449 | 0–800 | off | drawn |
| `RWING`, `DEBRIS1` | `GTONE_rwing`, `GTONE_rbumper` | 860 + 2,952 | 0–500 | off | drawn |
| 4 wheels | `GTONE_WHEEL_xx` 2,797 + `discglow` 2 | 2,799 each | 0–350 / 0–800 | the 2 front ones (`FrontWheelsInCockpit` = 1, PLR = 1) | the 4 |
| 4 spindles | `caliper_xx` | 34 each | 0–100 | the 2 front ones | the 4 |
| Lights | `BLGLO` 2 × 400, `hlglo` 2 × 518 | 1,836 | 0–500 / 0–200 | off | drawn |
| `BACKFIRE` | `GTONE_backfire` | 24 | 0–200 | off | drawn (animated picture) |

- **The player's car in the cockpit view**: 75,840 + 6,491 + 2 × 2,799 + 2 × 34 = **87,997 triangles**.
- **One GT ONE opponent**: **37,212 triangles**, at less than 100 m and in the field of view. Its cockpit is never counted.
- **Main view at the start, in the cockpit view**: 87,997 + 37,212 × (number of GT ONE opponents in the field of view). For
  example:
  - 9 opponents ahead: about 423,000;
  - 19 opponents ahead (player last of 20): about 795,000.
- **Mirror**: 37,212 per GT ONE behind, in the field of view of the mirror. The ranges there are halved (spindles
  ≤ 50 m, headlights ≤ 100 m, wheels ≤ 175 m, body ≤ 400 m). Nothing of the player's car appears in it.
- **If the opponents' cockpits were drawn** (which neither the game nor the port does), each GT ONE at less than 20 m
  would add 75,840 triangles, and 6,491 more at less than 0.9 m. The cockpit of the GT ONE weighs **twice** its
  complete exterior.

NSC (`NationalStockCar\Season_2006`):

- `COCKPIT` = `STK_Cockpit_01` 7,115 + `STK_CP_DrvSeat_01` 308 + `STK_Gauge_Lens` 30 + `STK_CP_Windows_01` 286 +
  `STK_Cockpit_Mirror_01` 26 = **7,765 triangles**, `LODOut` 5 m, without a `DASH` token.
- `WHEEL`: `STK_CP_SteerWhl_01` 421 (0 to 1 m) and `STK_SteerWhl_01` 333 (1 to 50 m).
- An NSC opponent never shows its cockpit, but shows its outside steering wheel (333) between 1 and 50 m.
- The player's NSC in the cockpit view draws 7,765 + 421 triangles, plus the front wheels.
- The cockpit of the GT ONE counts about 10 times more triangles than that of the NSC.

#### 3.8.8 Uncertainties

1. Exact role of the bit 0x20000 ("subtree not walked"): deduced from the modes 1 and 3, with a fairly strong confidence
   (**M**).
2. Body in TV cockpit: `sub_58D060` turns it off, and the pre-rendering of the main view turns it back on under a condition
   of camera context not identified (**M**). To be checked by eye on the PC.
3. Meaning of the flags +0xCE5 (wheels, reset to 0 by `sub_560670`) and +0xCE6 (driver, written by `sub_480F30` and
   `sub_5A6500`): **M**.
4. Triangles counted before the frustum, per whole mesh. The front wheels of the cockpit can be cut by the
   field of view. The figures are therefore maxima.

### 3.9 The pose of an instance and where its meshes are drawn (read on 28 November 2026, copy `p2_sstrpink`) **H**

- **A GMT's vertices are in its own frame**; its header holds a pose: the place at 0x13C (3 floats) and three angles at
  0x148 (radians); the matrix at 0xF8 is their product (`spec_scene_reflets.md` §2). In the installed files and SSTR's
  the place at 0x13C is the matrix's translation (measured on `DOD_SRT10_*.GMT`, `ESP_STOCK_*CAL.GMT` decrypted).
- **Loading a `MeshFile` poses its instance** with that header (`sub_5D4A10` -> `sub_5D2F00`: place and angles, the
  angles reduced modulo 2 pi, the yaw-pitch-roll turn of `sub_5C7EC0`), before the line's other keys are read
  (`sub_5DFD30` loads the GMT first, `sub_5D4E20`, whatever the line says: a `ShadowObject` thrown away has posed it).
  Every `MeshFile` line of the block does it in turn: **the last one wins**. A line without `MeshFile` poses it with its
  `Pos=` / `Orient=` (`sub_5DFD30`'s branch of the lines without `MeshFile`: `Pos` with the block's last `Orient`
  values, 0 without; `Orient` with its last `Pos`); a `Pos=` written on a `MeshFile` line is not read.
- **Every mesh of an instance is drawn in that one pose** (the mesh keeps its instance, +0x15C; its sphere is moved by
  the instance's world matrix for the LOD and view tests), under its parent's: a child's world is its pose times its
  parent's. A mesh whose own pivot is not its block's last one is drawn where the block's pose puts its own vertices.
- **The car's root** (`SLOT%03d`, `sub_590CB0`'s this+4) has its pose replaced at each frame by the car's place and
  angles (`sub_58D890` -> `sub_5D2F00`; the showroom's `sub_4CD250` the same): its own meshes are drawn in the car's frame
  as their files hold them.
- **The tyres and the spindles** (§3.6): at the load `sub_58B2B0` moves the tyre's origin by c (the centre of the box of
  the vertices, in their own frame, of the tyre instance's meshes of the best mark, `sub_5893A0`, x moved by the cockpit
  info's `WheelOffsets`) and every vertex of its meshes by −c, and **the corner's spindle by the same c**; at each frame
  both are placed at the wheel (`sub_588E20` for the full physics: the wheel body's place, the tyre turned as the wheel,
  the spindle as its carrier; `sub_588D50`: the steering only), their pose replaced. A spindle's meshes are therefore
  drawn in its tyre's frame, wherever their own pivot is: the Panoz Esperante's `RFSPINDLE` holds the left rear caliper
  (`EspCoupe_Upgrades.gen`, `EspCabriolet_*`, `EspCoupe_GTLM*`, `EspCoupe_JRD*`: `MeshFile=<LRSPINDLE>`, its pivot at the
  left rear wheel) and the game draws it at the front right wheel, turning with it; nothing turns at the rear.
- The instance's origin after that centring is the physics' wheel centre `W_i` (`spec_placement.md` §3.1).

Port (28 November 2026, `spin.c` `gen_poses`, `lay_mv`, `gmt.c` `gmt_head_pose`, `gmt_layout`): `parse_gen` keeps each
instance block, its parent and what posed it last (its last `MeshFile`, or its `Pos=` / `Orient=`); once the window is
open the pose of each block is read from its last GMT's first bytes (decrypted on a copy when the file is encrypted),
and each part keeps the move from where its own matrix put it to where the game draws it, applied to its model-view
when it is drawn (the race, the showroom, the shadows, the reflections): its block's pose; the root's meshes in the
car's frame without their pivot; in a race model, a corner's tyre and spindle in the tyre block's place, unturned, the
wheel placed at and turned about the tyre instance's origin after its centring (`wheel_centre`, `wheel_transform`;
`spec_placement.md` §3.1, since 29 November 2026; before, about the tyre's centre where it is drawn, at the physics'
measure). Everything else the load reads from the meshes keeps each mesh's own layout (the feelers, the hull, the
pieces, the placement's front, the lamps). Until then each mesh was drawn where its own matrix put it: SSTR's
Dodge Viper GTS ACR's rear wheels (`DOD_SRT10_WHEEL_LR_LODA.GMT`, pivot (0, 0, 1) in a block whose last mesh, the
caliper, is at 0) 1 m behind the car, the red calipers turning about them; the Panoz's left rear caliper turning at
the rear with the front right wheel. The physics' wheel centre is the tyre instance's origin after the centring since
29 November 2026 (`spec_placement.md` §3.1; until then the largest tyre mesh where its own pivot put it, and the
Viper's rear wheels, drawn at the physics' hub, stayed 1 m back in a session). Not followed: the port merges two blocks of one name into one instance (55 of 2,400 GENs of
SSTR and the stock game write such names; the pose is per block); the tracks' scenes keep each mesh at its own pivot
(a scene's instance with several meshes of different pivots: not surveyed); a parent's pose, which `sub_5D3620`
composes into a child's world (`sub_5C7B00`): the port draws each block in its own pose. SSTR's Ferrari 360 Modena
1999's race GEN (`360_Modena_Graphics.gen`, `Instance=WHEEL { … }<tab>`) closes its steering wheel's block there: a
car's GEN is read from the game's copy, whose lines have no trailing tab (`spec_petits_systemes.md` §7.2, read on
2 December 2026), so its bumpers, bonnet, skirts, windows, lights and wheels are the root's, each in its own pose, as
the user saw in the real game from outside in a session (28 November 2026: they stay in place when it steers). Until
2 December 2026 the port kept them under `WHEEL`, whose pose is the steering wheel's pivot (0.35, 0.57, −0.33), and
drew them in place only because it does not compose.

---

## 4. GMT file and material library

### 4.1 Header (offsets of the file; the game first reads the size, then the rest from byte 4)

| Byte | Content | Port |
|---|---|---|
| 0x000 | size of what follows | position of the material library (offset + 4): same value |
| 0x004 | flags of the mesh; bit **0x20** = primitives as triangle lists, otherwise strips | not read (the port reads the bit 0x20000000 of each primitive) |
| 0x0E4 / 0x0E8 | default `LODIn` / `LODOut` (0 and 10,000) | not read |
| 0x0F8 | 4×4 matrix of the object | read |
| 0x13C–0x150 | 6 floats (position, orientation), passed to the instance by the loader (§3.9) | read (`gmt_head_pose`, 28 November 2026): the instance's pose |
| 0x174 / 0x178 | number of primitives / table (relative to byte 4) | read |
| 0x17C / 0x180 | number / table of records of 32 bytes (groups) | not read **?** |
| 0x194 | name of the mesh, 64 bytes: replaced by its `MeshFile`'s name (below) | read (`gmt_mesh_name`) |
| 0x1D4 | coded version `GMOTOR_GMT_2.02` or `2.20` (refused otherwise) | read |

Of the 151,194 primitives of the installed car GMT, the bit 0x20 of the mesh and the bit 0x20000000 of the
primitives always agree: the port's rule gives the same result. **H**

**The mesh's name** (0x194; read on 27 November 2026, exe 1.255). **H**

- The loader (`sub_5D4A10`) reads the file after its first word into the mesh as it is: the name is the field's bytes up
  to the first NUL, whatever they are (nothing stops at a byte outside 32..126; a field without a NUL would run on into
  the version string). Setting the mesh up (`sub_5DB570`) puts it in capitals in place with the C library's `_strupr`
  (the C locale, `spec_shared.md` §2.3: the letters a to z only).
- The loader then takes the name it was asked to load: a scene's `MeshFile=` value, which the scene reader has put in
  capitals (`sub_5DDB10`'s `_strupr`, the upgrades' token values included), or the pit crew's and a pit object's meshes
  (`sub_55CCF0`, `sub_5EBCB0`). It copies it (511 bytes at most, `sub_5C9190`) and cuts it at its last '.'
  (`sub_5D78E0`: the extension goes; a folder written before the name stays, the routine's search for a backslash
  changes nothing). The two names are compared by `_stricmp` (the ASCII letters without case, every other byte as it
  is); when they differ, the mesh's name becomes the file's, its first 63 bytes (`sub_5D26E0`).
- A mesh loaded by a `MeshFile=` line is therefore named after its file, in capitals, whatever its header holds: when
  the header holds the same name, its capitals are the same bytes; when it holds another one (an exporter's object
  name, the other side's glow copied, `blglo_ds` in a `BLGLO_PS.GMT`), the file's replaces it.
- Its uses: the head and brake lamps (`sub_5D2A10`, called by the car's construction `sub_590CB0` alone: the first mesh
  of the instance whose name is `HLGLO_DS`... exactly, `strcmp`; `spec_phares.md` §1.1) and the message "Could not
  find shader %s for mesh %s" (`sub_5DB570`). Nothing else reads it (the exe's other accesses at that offset belong to
  other structures).
- Installed files (survey of 27 November 2026): of 30,051 GMTs, 820 hold their file's name in capitals, 27,650 the same
  name in other capitals, 1,536 another name (the file's replaces it); RallyWorld's two `fabiacockpìt.gmt` hold
  `fabiacockpìt` (0xEC). Thirty of `rF3.mas`'s GMTs (`blglo_ds.gmt`, `carbody.gmt`...) are not decrypted by the port
  (they fail the version check after decryption, §4.9) and no scene of the rF3 names them: their field, read without
  decryption, held bytes unrelated to a name.

### 4.2 Primitive (record of 0x84 bytes, `sub_5DB570`)

| Byte | Content |
|---|---|
| +0x00 | stream flags: bit 0x1 positions, 0x2 stream of 8 bytes, 0x4 bump vectors, 0x10 UV, 0x20 stream of 32 bytes |
| +0x04 | positions: 32 bytes per vertex = x, y, z, normal, diffuse colour (ARGB), specular colour (ARGB) |
| +0x08 | stream of 8 bytes (bit 0x2); absent from the installed files |
| +0x0C | **UV: 32 bytes per vertex = 4 sets (u, v)** |
| +0x10 | stream of 32 bytes (bit 0x20); present on the NSC (two copies of the UV then zeros); **not sent** to the GPU |
| +0x14 | bump vectors (bit 0x4): 24 bytes per vertex = tangent and binormal |
| +0x18 | number of vertices |
| +0x20 / +0x24 | number of indices / 16-bit indices |
| +0x38 | number of the material (replaced by the global material) |

The game's vertex buffer interleaves, per vertex: positions (32), then bump vectors (24) if they exist, then
the **4 UV sets** (32): 64 or 88 bytes. Primitive type: list (number of triangles = indices / 3) or strip
(indices − 2). **H**

Primitive flags noted: `20004011` (141,032), `20004035` (6,308), `20004015` (2,948), `00004011`,
`00004035`, `00004015`. The vertex colours are read; most are white (0xFFFFFFFF) and specular 0.

UV sets: in 93 % of the primitives the 4 sets are identical (the exporter copies set 0). Different sets
exist (`MULTICAR.GMT`, Panoz headlights, window of the BMW `WCWINDOW`: set 2 different). It is the shader of the stage that
chooses the set (`T0`, `T1` in the name: `L0DIFFUSET0T1`…): to be ported with the shaders agent.

Port: a single UV set, chosen by the word +12 of the base stage (§4.4, field "w112"). This word is always 0
for a base stage, so the port always reads set 0, which is right for the base texture. The vertex
colours, the specular and the bump vectors are not kept.

### 4.3 Material library (`sub_5D92A0`)

A number of materials, then for each one: **H** (order of the colours: **M**)

1. name (64 bytes), flags (4);
2. four RGBA colours as floats: ambient, diffuse, specular, emissive (order of the file);
3. source blend, destination blend (D3DBLEND values), specular power;
4. three shader levels, each: first stage, number of stages, name of the shader (64), 8 entries of 24 bytes;
5. 32 bytes;
6. number of stages (16 at most, message "Too many textures stages"), then the stages.

The port reads all this in the same order (`read_materials`), but keeps only the name, the flags, the blends,
and the first stage of level 0.

### 4.4 Texture stage

Order of the file, with the role noted: **H** unless stated

| Field | Role |
|---|---|
| name (64) | texture file, or `MATH` (no texture) |
| flags (4) | see below |
| word "w68" | number of mip levels wanted if the flag 0x4 or 0x8 is set (−1 = all) |
| number of pictures | > 1: animated texture |
| animation | if pictures > 1: number of entries, reading order (words), type, rate (stored inverted); otherwise, if flag 0x40000: type and rate only |
| type | 1 diffuse, 2 specular map, 5 bump map, 9 specular power table (generated: `SPECPOWER<p>`, 1024×1), 11 cube environment map, 14 cube normaliser (generated), 15 `MATH` without texture, 3/4/10 others; 0 seen only in mods |
| operation | combination of the stage (1 to 6, or grouped values 0x404, 0x04040404); converted into two operations of the engine (`sub_5D0700`) → shaders agent |
| factor | float (often 1; 0.35 for the reflection of the NSC); also converted into a constant colour |
| "w112" | number of the stage in its level (0, 1, 2…) **M** |
| "w116" | always 0 |
| "w120" | key word: the files store a colour there (magenta, white, blue… according to the file), but the game keeps only its alpha byte, 0 in every installed file: **the key is always magenta** (`spec_materiaux_textures` §9) |
| "w124" | 1 most often; 0x3F, 0x7F, 0xBF in a few files **?** |
| "w132" | float: probable **mip bias** (−1, −2, −6, +1…) **M** |
| "w140" | float, replaced by 1 if it is 0; often uninitialised bytes in the files **?** |
| 60 bytes | ignored (uninitialised in the files) |

Stage flags:

| Bit | Effect |
|---|---|
| 0x1 | texture exempted from the detail reduction (§5.4) |
| 0x2 | render target (dials, `spec_aiguilles.md`) |
| 0x4 / 0x8 | mips wanted (with the option `MIP Mapping`), number of levels = "w68" |
| 0x10 / 0x20 | mip filter (1 if 0x10, otherwise 2 if 0x20) when the mips are on |
| 0x80 | colour keys of a picture (magenta and opaque black, `spec_materiaux_textures` §9) and alpha test |
| 0x100 | material made unique at each loading: a suffix of 4 characters is added to the name of the material and to the name of the texture |
| 0x200 | marks the material (0x4000) |
| 0x4000, 0x8000 | noted on the specular, cube and `MATH` maps; 0x8000 also exempts from the automatic compression **M** |
| 0x40000 | animation parameters present |
| 0x80000000 | changes the vertex format of the material |

Most frequent values: `0x00020018`, `0x00000018` (mips, filter 1), `0x00020098` (with key), `0x0002001A`
(render target).

Port: reads the name, the flags 0x80 (key) and the animation of the first stage; not the key colour, not the mips
per stage, not the bias, not the other stages.

### 4.5 Shader levels and base stage

- Each material has three levels (`L0…`, `L1…`, `L2…`), each with its list of stages. The game uses the
  **current level** of the material (internal field, value 1 to 3) for everything: creation of the textures, addressing, drawing
  (`sub_5D7BF0`, `sub_5D7C80`). **H** How this level is chosen (video options, capabilities of the card): **?** →
  shaders agent.
- The **base texture** is the first stage of the current level. The livery replaces the texture of **this** stage (§6.3).
- In 99.5 % of the car materials, the first stage carries the same texture at the three levels. Exceptions: headlight
  glows of the Hammer (`HLIGHT_GLOWA.TGA` at level 0, `HLIGHT_GLOYA.TGA` at level 2), helmets and suits in
  `.TGA` at level 0 and `.DDS` at level 2, missing levels (`MIRROR.BMP` has nothing at level 2). **H**

Port: level 0 always. To be aligned with the level that the shaders agent keeps.

### 4.6 Addressing, filters, texture matrices

- **Addressing (wrap / clamp / mirror)**: it does **not** come from the GMT. At the construction of a primitive, each
  stage of the current level receives its modes U, V, W and two indicators from the **description of the shader** (files
  of the `ShadersDir`, `GameData\Shared`): value 1, 2 or 0 per axis (`sub_5DB570`). **H** on the origin, **?** on the
  exact meaning of the values → shaders agent. The game's UVs often go out of 0–1 (v from −1 to 0 for the NSC, from 1 to 2
  for the AE86): the base texture must be in repetition.
- **Texture matrix**: each stage has a 4×4 matrix, **identity at the start**. No field of the GMT fills it.
  It serves only the texture animations (type and rate, §4.4) and the effects of the engine. **H**
- **Filter**: option `Texture Filter` (0 bilinear, 1 trilinear, 2 to 5 anisotropic ×2 to ×16), mip filter of
  the stage (flags 0x10/0x20), bias "w132".

Port: all the 3D textures in repetition, linear filter, mips only on the "repeated" textures (§5.3).
No texture matrix (conforming for the installed models: none declares one).

### 4.7 Texture animation

Pictures `<base>00<ext>`, `<base>01<ext>`… (`%.2d`), reading order of the file's list, rate. The brake glow
and the headlights choose their picture according to the state of the light. The port reads the rest picture and the order (`seq`) of the
first stage: conforming for the lights and the LEDs.

### 4.8 Global registry of the materials

- The materials are **global, by name** (`sub_5D88D0`). A material already known is not recreated: the second GMT that
  cites it uses the first loaded; if they differ, messages "Materials with same name [%s] have different
  number of stages" or "… texture stage %d type". **H**
- The generic materials are renamed per car (§2.1, step 5); those that have a stage 0x100 receive a
  unique suffix at each loading (4 characters drawn from a pseudo-random generator). **H**
- Consequence: two NSC share `STK_SIDEWALL`, `STK_CHASSIS`… and their textures; only the generic maps
  are each car's own.

Port: one material per GMT, textures shared by file name (`g_reg`, key `m:<name with extension>#image`).

### 4.9 Encrypted GMT

Described in `gmt.c` and `PORTING.md` §10. The port's decryption opens all the GMT of the BMW, of the Formula IS,
of rF3 and of Panoz noted here (64 failures out of 43,712 installed car GMT, all in mods).

---

## 5. Textures

### 5.1 Search of the file and registry key (`sub_5D1B20`)

- The extension of the stage's name is set aside. The **registry key** is the **name without extension**, in
  capitals, followed by `00` for an animated texture. `STK_BODY.TGA` and `STK_BODY.DDS` are therefore the same texture. **H**
- File tried: **`<name>.DDS` first**, then `<name><original extension>`. For an animated texture:
  `<name>NN.DDS`, then `<name>NN<ext>`, for each picture NN. Nothing else (no replacement `.TGA` or `.BMP`). **H**
- Message if nothing: "Error loading texture %s for material %s".
- The two names are two whole lookups (read again on 5 December 2026): `sub_5D1B20` gives `sub_5D0FD0` the name
  `<name>.DDS`, which finds the file through `sub_5CCC70` and `sub_5DE270` (the game's folder, the scene's folders,
  then its archives, the first found wins); only when that fails, `<name><ext>`. A `.DDS` anywhere in the window comes
  before a `<name><ext>` earlier in it. **H**

Port: `spin.c` `texture_files` gives the game's two names in its order (the port's first versions read the name as
written first, then `.dds`, `.tga`, `.bmp`). A showroom pack's MAS of another folder (a port choice) come last for
both names: `docs/PORTING.md`, "The showroom picked (port choice)".

### 5.2 Formats and transparency key

- DDS: any format that Direct3D 9 can read, **uncompressed included**. Installed formats: DXT1, DXT3, DXT5, and
  uncompressed DDS (format code 0: `STK_CHASSIS_B.DDS`, `STK_COCKPIT_1_B.DDS`, `STK_COCKPIT_3_B.DDS` in
  `NSC06.MAS`, 4 in `commonmaps.mas`, 26 livery files in the RALLYWORLD mod). **H** Its texture keeps the file's
  format, never compressed by `Compressed Textures`; an uncompressed level's rows are copied as they are, so a format
  the texture does not keep (24-bit, L8, A8L8, A8B8G8R8...) is drawn as its bytes fall (`spec_materiaux_textures` §12.2,
  5 December 2026). **H**
- Every picture kind D3DX reads (`spec_materiaux_textures` §12.3, 5 December 2026): TGA of 15 / 16 / 24 / 32 bits,
  grey (8 bits) and colour-mapped, BMP of 1 to 32 bits (palettes, RLE, bit fields), JPEG, PNG, PPM, PFM, HDR.
  `Compressed Textures` (PLR, `spec_materiaux_textures` §6) makes a picture of at least 16 px, in a stage without 0x1
  or 0x8000, DXT5 when D3DX reads it A8R8G8B8, X8R8G8B8 or A4R4G4B4, DXT1 otherwise. **H** A texture not found or
  refused loses its whole GMT (`spec_materiaux_textures` §12.1). **H**
- **Transparency keys** (`spec_materiaux_textures` §9, read on 21 November 2026): a DDS is never keyed; a picture loses
  its opaque magenta texels, or with the flag 0x80 its magenta and opaque black ones, whatever the colour "w120". **H**

Port (since 21 November 2026): the rule of `spec_materiaux_textures` §9 for the cars and the tracks (`image.c`
`image_stage_key`, `image_stage_keys`).

- **PNG** (measured on 28 November 2026, `d3dx9_30`'s `D3DXGetImageInfoFromFileInMemory`): D3DX reads it like any
  picture, whatever its stage; its format: RGB 8 bits X8R8G8B8, RGBA A8R8G8B8, grey L8, grey with alpha A8L8, a palette
  P8 (with or without `tRNS`), 16-bit grey L16. SSTR's BMW M4 F82 draws its lamps from PNG files
  (`TEXTURE_BMW_M4_F82_TAILLIGHT_ADDITIVE.PNG` and 9 more in `BMW_M4.mas`; 5 cars of SSTR name PNG maps). Port
  (`image.c`, 28 November 2026): read with `png.c` (until then not read: the stage drew without its map); the alpha kept
  for RGBA, grey with alpha and a palette with `tRNS`; `Compressed Textures` makes DXT5 of the 8-bit RGB and RGBA,
  DXT1 of the others.

### 5.3 Mips

- With `MIP Mapping` on and a stage 0x4 or 0x8: the texture has its mips. Number of levels = "w68" if it is
  positive; otherwise all. A file that has only one level (TGA, BMP, DDS without mips) receives its **complete
  generated chain**. **H**
- Without `MIP Mapping` or without these flags: a single level, no mip filter.
- Almost all the base stages have 0x18: **the game draws almost all the textures with their mips**.

Port: mips only for an RGBA in a power of two, or for a DDS of a "repeated" car (UV ≥ 2, decoded
to RGBA); the other DDS keep their single base level (limit of vitaGL). The rule "UV ≥ 2" is a substitute of the
port, not a rule of the game.

### 5.4 Detail reduction

Described in `spec_cameras.md` §5.2.4 (n = 3 − level, floor 16 px, a texture too large for the hardware is
first divided and is no longer reduced). Addition: the stage with the flag 0x1 is never reduced, and a texture already in the
registry keeps its size (first loaded). The port applies n to all the textures of the car, without the flag 0x1,
and additionally caps the opponents' liveries at 256 px (memory choice of the port, already noted in `PORTING.md`).

### 5.5 Sharing

`spec_shared.md` §3: global registry, the first texture of a name serves everybody (track included).

---

## 6. Liveries

### 6.1 Generic materials and suffixes (table of the game at 0x742990 and 0x7429F0)

| Slot | Material | Suffix of the file |
|---|---|---|
| 0 | `wccarbody` | (nothing) |
| 1 | `wcspinner` | (nothing) |
| 2 | `wcwindow` | `window` |
| 3 | `wcrims` | `rims` |
| 4 | `wcdriver` | `driver` |
| 5 | `wcarms` | `arms` |
| 6 | `wcwing` | `wing` |
| 7 | `wchelmet` | `helmet` |
| 8–11 | `wcpitbody`, `wcpithelmet`, `wclollipop`, `wcrefueler` | `pitbody`, `pithelmet`, `lollipop`, `refueler` |
| 12–21 | `wcextra0` … `wcextra9` | `extra0` … `extra9` |
| 22 | `pitbox` | `pitbox` (only on request: pit box) |

The name must be exact: `WCWINDOWS` (with an S) of the NSC windows is **not** generic and keeps `STK_E_WINDOWS.DDS`.
The port has the same table, without `pitbox` (`NSC06_01pitbox.dds` is not used).

### 6.2 Candidate files (`sub_58B0A0`, `sub_5898C0`)

For each slot, at most **three** candidates, in this order: **H** (meaning of `Misc\`: **M**)

1. a name imposed for the car: the **skin** chosen by the player (profile, key `Skin=` of the car), or the livery
   received in multiplayer; for the helmet (slot 7), the **driver's helmet** if he has one (`HelmetsDir`);
2. the same name stored in a sub-folder `Misc\` (local copy of the liveries received online; exact rule, and case
   without an imposed name, in §6.4.3);
3. the `TrackLivery` of the current event (`TrackLivery="TRACK, PREFIX"`: the track is compared with the `EventName` of the
   GDB, without case);
4. for the slots 8 to 11, the `PitcrewLivery`;
5. the `DefaultLivery`.

Each candidate becomes: folder of the VEH + prefix without extension + suffix of the slot + **extension of the
candidate** (or `.dds` if it has none). For the extras, `ExtraN="…"` of the VEH replaces the suffix `extraN`. If fewer
than three candidates exist, the rest is `<material>_nnn.dds`. The first file that loads wins; otherwise
"Unable to adjust texture for material" and the material **keeps its own texture** (`STK_COCKPIT_1.DDS` for
`WCEXTRA0` of the NSC, `RFACTOR_HELMET.TGA` for its helmet).

The loading of the file goes through the rule of §5.1: `NSC06_01.DDS` is tried as `.DDS`, then with its extension.

Skins (`sub_47ADE0`): pictures `.dds`, `.tga`, `.bmp` found under the folder of the VEH whose base name is that of the
VEH, or stored in a folder `<VEH>Skins` or `Skins`; a `.txt` of the same name gives `description` and `painter`. **H**
Complete rule, menu, saving and pit box: §6.4.

What **does not exist** in the exe of rFactor 1: `AltSkin`, `_region`, `Skin=` in a `TEAM` or a VEH (none of
these strings). They are notions of other games. **H**

### 6.3 Where the map is set

In the renamed generic material (`WCCARBODY_000`…), the texture of the **first stage of the current level** is
replaced (`sub_5D99E0`); the other stages (specular map `STK_BODY_S`, bump `STK_BODY_B`, environment
`CAR_CUBE_DX9`) stay those of the GMT. For an extra, `ExtraNTexStage=k` (VEH) chooses the stage k of the level. **H**

The livery is therefore set **through the UVs of set 0 of the mesh**, without a matrix, without a second set, without a region: it is a
plain base texture in repetition. The UVs of the NSC go from v = −0.99 to −0.01: the repetition (or
the equivalent `v + 1`) is needed to fall back into the picture.

### 6.4 Menu skins and pit box (annex)

Noted on 13 November 2026 on the copy `p1_aero\rf.i64` (redone from `p1_frmot`: the old copy no longer
opened) and on the player's files (`GameData`, `UserData`, read only).

#### 6.4.1 List of the skins of a car (`sub_47ADE0`)

- **When.** Once per VEH, at the loading of the car catalogue (`sub_47D9D0`); redone for all the VEH in
  multiplayer when liveries have been received (`sub_5229E0`). Not redone on entering the menu. **H**
- **Folders walked.** Root = folder of the VEH, **recursive** walk at any depth (`sub_60E1C0`): for
  each folder, first its sub-folders, in the order in which the system lists them, then its own files. **H**
  On NTFS, this listing is alphabetical without case. **M**
- **File kept**: extension `.dds`, `.tga` or `.bmp` (without case) and at least one of these conditions: **H**
  1. name of the file without its last extension = name of the VEH file without extension (without case);
  2. **immediate parent** folder of the file named `<VEH name>Skins` (without case);
  3. immediate parent folder named `Skins`.

  For a picture placed directly in the folder of the VEH, this "parent" is the folder of the VEH itself.
- **No suffix filter.** Outside the `Skins` folders, condition 1 sets aside by itself `NSC06_01pitbox.dds`,
  `…window`, `…rims`, `…helmet`, `…extraN` (the name is not exactly that of the VEH). In a folder `Skins` or
  `<VEH>Skins`, **all** the pictures enter, slot maps included, each one as an entry. **H**
- **Entry**: label, path of the picture **relative to the folder of the VEH, with its extension** (`NSC06_01.dds`,
  `Skins\Foo.tga`), painter, list of free lines. **H**
- **Text file**: same path, extension replaced by `.txt`. Each line first goes through the common reader of the
  settings files (`sub_60AE60`): leading and trailing blanks removed, `//` cuts the line, **outside quotes everything
  goes to capitals** and the blanks between parentheses are removed; between quotes the text stays as it is. Then
  (`sub_60B1B0`): **H**
  - `description=value`: the value **replaces the label**;
  - `painter=value`: the painter;
  - the value is the text that follows the first `=` up to the next quote, leading quotes skipped: a value
    between quotes keeps its case, a bare value is in capitals; an empty value (`Painter=`) **is not
    recognised**;
  - any other non-empty line (among which an empty `Painter=`) is added, as normalised, to the free lines;
  - the last `description` or `painter` read wins. Without a `.txt` or without `description`, the label is the name of the
    file without extension.
- **Order.** The order of discovery. The game passes the list through a merge sort (`sub_4794C0`, `sub_477880`), but the
  comparison (`sub_4756A0`) tests only the equality of the paths without case: the sort moves nothing. **H**

#### 6.4.2 What the menu shows and saves

The menu holds **one current skin**, global (`dword_754FB0`): the relative path of an entry, or the empty string.

| Moment | Effect | Landmark | Certainty |
|---|---|---|---|
| Choice of an owned car in the garage's list | current skin = `Skin=` of this car in the `.cch` | `sub_4CB7B0` | H |
| Validation, after a change of car (called at four places of the menu) | the current skin stays if it is the path of an entry (without case); otherwise the entry whose path equals the `DefaultLivery` (without case, extension included); otherwise the **first** entry; empty list → empty string | `sub_4789D0`, `sub_4D04F0` | H (moments of the calls: M) |
| List `APP_Selbox_SkinList` (list of type `L`) | one row per entry, text = label; marked row = entry of the current skin; no row if the list is empty | `sub_4D5710`, `sub_4E19F0`, `sub_4E1830` | H |
| Choice of a row | current skin = path of the entry; if the car is owned in the career, its `Skin` = this path | `sub_4D57C0` | H |
| Arrow selector `APP_SpinBox_SkinSelector` | shows the label of the current entry, or `<default>` if the list is empty; arrow = next or previous entry, in a loop, then refresh | `sub_4D0520`, `sub_4D05F0` | M (link to the widget) |
| `APP_Selbox_SkinDescription` | `Painted by: ` (passed through the translation table) + painter + line break, then each free line + line break; the `description` is not repeated there | `sub_4D5A60` | H (content), M (link to the widget) |
| Entry into and exit from the page | car and current skin kept at the entry, restored if one cancels | `sub_4CB810`, `sub_4CB860` | M |

There is **no "none" entry**: `<default>` appears only if the list is empty, and the current skin is then
empty. **H**

**Saving.** `Skin="<relative path with extension>"` in the block of the car of the `.cch` (`sub_46D2F0`,
between quotes, so case kept; read back by `sub_46D0C0`). Examples: `Skin="NSC06_01.dds"`, `Skin="Skins\Foo.tga"`.
The value changes only at the choice of a row; otherwise it keeps what it had. **H**

**Preview of the menu** (showroom `vview.scn`): at the loading of the car (`sub_4E8190`) then at each change of skin,
without reloading the model (`sub_4C04F0`), the 22 slots of the car receive the current skin as an imposed name
(the helmet: that of the profile if its file exists), by `sub_589FA0` → `sub_5898C0` in the mode "all the
slots", which excludes the pit box. The materials of the showroom are not suffixed. **H**

#### 6.4.3 In the race; opponents

- **Car of the local player** (`sub_590CB0` → `sub_58B0A0`): imposed name = current skin of the menu, unless an
  internal state of the player's car (+0x1FB4) is −1 or 2 (**M** on the meaning). The skin is applied at the **loading**
  of the race car and no longer changes during the session. **H**
- The skin is a prefix like the others (§6.2): `Skins\Foo.dds` gives `Skins\Foo.dds`, `Skins\Foowindow.dds`,
  `Skins\Foohelmet.dds`… under the folder of the VEH. **H**
- After the body (slot 0), the car keeps in its imposed name (+0xB48) the file really loaded (relative
  to the folder of the VEH, or its base name), empty if nothing loaded. This name then serves the pit box (§6.4.4)
  and the multiplayer. **H**
- **Offline opponents: never a skin.** They have no imposed name; their chain is that of §6.2 without the
  first candidate. **H**
- **Multiplayer**: each remote car receives the name sent by its driver (his current skin, reduced to the file
  name if it is 24 characters or more, `sub_52C6E0`). This name is looked for as a **substring** in the prefixes
  `TrackLivery`, then in the paths of the skin list of the VEH; the last entry that contains it gives the
  prefix (`sub_58B0A0`). **M**
- **Correction of §6.2, candidate `Misc\`** (`sub_5898C0`): with an imposed name N, even empty, the next candidate is
  `<folder of N>\Misc\<base name of N>` (the `Misc` is stored next to the skin); **without** an imposed name (opponents), the
  first candidate is `Misc\<base name of the DefaultLivery>`. The empty name of a player without a skin gives a candidate
  `Misc\` without a name, which loads nothing but takes one of the three places. Extension of a candidate: from its
  **first** dot; name cut at the **last** dot. Without effect on the installed files: no folder `Misc`,
  no active line `TrackLivery` nor `PitCrewLivery`. **H**

#### 6.4.4 Pit box (slot 22)

1. **Instances** (`sub_483920`, at the loading of the track): for each pit p from 0 to 51, the door `PDOOR` p, the
   tent `PTENT` p and the box **`PITBOX` p+1** (two digits). `pitbox01` is the box of pit 0. **H**
2. **Pit of a car**: field +0x5D3C, from 0 to 51, set by `sub_480190` from the `PitGroup` of the VEH and the
   `PitGroupOrder` of the rFm (`sub_483220`, order reversed by `ReversePitOrder`); see `spec_placement.md` §3.9. The
   player follows the same rule. **H**
3. **Car that gives its map** (`sub_483830`): for each pit whose instance `PITBOX` exists and that has at least
   one car, a single car: the one with the smallest **slot number** (slot), player included; in the **race**
   (session 7), the one with the smallest **grid place** (+0x3D18, `spec_drapeaux.md`). **H**
4. **Material aimed at**: the livery chain (§6.2, `sub_58B0A0` → `sub_5898C0`) is played for slot 22
   alone, with, in place of the car's suffix `_nnn`, the **number of the pit + 1 on two digits**. The material
   is therefore **`PITBOXnn`** (generic name `pitbox` + `nn`), looked for by its exact name, in capitals, in the global
   registry of the materials (`sub_5D98B0`). As for the other liveries, the texture of the **first stage of the current
   level** is replaced (§6.3); the other stages stay. The name of the instance does not come into play: it is only needed
   that `PITBOXnn` exists as an instance. **H**
5. **Files tried**: prefix = imposed name of the car (player: the current skin, then, once the car is loaded, the
   body file used; opponent: the body file used), its `Misc\`, the `TrackLivery`, the
   `DefaultLivery`, at most three; each one + `pitbox` + extension (`NSC06_01pitbox.DDS`, tried as `.DDS` first,
   §5.1). With fewer than three candidates, the rest is `pitboxnn.dds` (name of the material). **H**
6. **Without a file**: message "Unable to adjust texture for material: pitboxnn…" and the material **keeps its texture
   of the moment**: that of the track, or the one a car set there before (the replacement is lasting, never
   undone). **Without a material `PITBOXnn`** on the track: nothing, without a message. Pit without a car: nothing is touched.
   **H**
7. **When**: at each start of a session (end of `sub_489470`), then at the update that follows a change of pit
   of a car (`sub_480190`) or the loading of a car model (`sub_590CB0`). These two functions raise a
   flag of the steward (+0x1150, `byte_9D5BC0`), tested at each update (`sub_48B630`) outside playback, and cleared
   by `sub_483830` and `Steward::Setup` (`sub_4848E0`). **H**
8. **Occupation** (`sub_4839D0`, called at the placing back of a car, at the removal of a car and at the
   reloading of the garages): a pit is occupied if at least one car has this number. Occupied: door hidden, tent and
   box shown; free: the reverse. The effect holds for the instance and its children, and also changes a second instance
   flag (0x40000, no doubt the collision: **M**). The map is set even if the box is hidden. **H**
9. **VisGroups**: in addition to the occupation. A box is drawn only if it is shown **and** all its bits
   are in the current mask (`spec_circuits.md` §1.6). **H**
10. **Not to be confused**: `sub_483640` sets on materials `PBOX00`…`PBOX51` team logos
    (`Logo<4 letters of the group><4 digits of the mod name>.bmp`, then `Logo<4 letters>.bmp`, then `PBOXnn.bmp`, taken
    in `LOGOMAP.MAS`). No installed track has a material `PBOXnn` and no `LOGOMAP.MAS` is installed: without
    effect here. **H** (reading)

#### 6.4.5 Check values

Skins (rule of §6.4.1 applied to the 2,584 VEH of `GameData\Vehicles`):

- No folder `Skins` nor `<VEH>Skins` installed (`RALLYWORLD4.0\…\extrskins` and `…\206 skins` do not answer the
  rule). Each VEH therefore has **at most one** entry, its picture of the same name: 2,466 have one, 118 none (FormulaIS 20,
  `form06_01.veh` for `Form_01.DDS`; Panoz 23; RALLYWORLD4.0 59; rTrainer 12, `a_Trainer01`…`12`; FBMW07 2, `NH07`
  and `RK07` for `BMW.DDS`; safety cars 2). For these 118, the selector shows `<default>` and the list is
  empty.
- NSCRS: `NSC06_01.veh` → one entry `NSC06_01.dds`, label "NSC 2006 #01 rFactor Centennial", chosen by default
  (`DefaultLivery="NSC06_01.DDS"`). `NSC06_01pitbox.dds` is not in the list. The 34 NSC `.txt` have an empty line
  `Painter=`: the description shows `Painted by: ` then a line `PAINTER=`.
- AE86CLUB: 72 VEH, all with an entry and a `.txt`. `ADVAN_L25`: "ADVAN COROLLA(JTC 1985 Gr.A Color)", painter
  `jillnoy`.
- OWChallenge: `r_Trainer12` (the player's car) "Academy Racer #12", `ISI Mike D`; `rF305` "rF3 number 05",
  `L2o`; FormulaIS: `<default>`.
- SRGrandPrix: `rfactor_20` "#20 ISI Works Team". RALLYWORLD4: `Proton01`, without a `.txt`: label `Proton01`,
  description `Painted by: ` alone.
- 46 VEH have an entry different from their `DefaultLivery`: the player drives with the entry, the opponent with the
  `DefaultLivery`. Examples: `Panoz\EspGTS\RoadRunners\GTS_13.veh` (`DefaultLivery=GTS_12.DDS`, entry `GTS_13.dds`:
  the player has `GTS_13.dds` and `GTS_13window.dds`, the opponent livery 12);
  `RALLYWORLD4.0\GrA8\EVOIVTR\teams\evoivtrck_01\evoivtrck_01.veh` (`DefaultLivery="evovitrck_01.dds"`, absent:
  the opponent keeps the texture of the model, the player has `evoivtrck_01.dds`).
- The player's `.cch` (`UserData\xfg`, 5 careers): `Skin=""` everywhere; the current skin resolves to the entry of the
  `DefaultLivery`.

Pit box:

- Installed `pitbox` maps: 7 NSC only (`NSC06_01`, `_4`, `_8`, `_11`, `_19`, `_22`, `_99`), DXT5 256², 9 mips.
- **Brianza_JR**: `pitbox01`…`pitbox27`, `VisGroups=(225)`; meshes `PITBOX01.GMT`… of `Brianza.mas` with **a single
  shared material `PITBOX`** (`PITBOX.DDS` of `BrianzaMaps.mas`, base stage 0x18). No `PITBOXnn`: **no
  car sets its map there**, the boxes always show `PITBOX.DDS`, and only in warm-up and in the race, at
  track detail 3, outside the mirror, in front of an occupied pit. 27 doors `pdoor00`…`pdoor26`, no tent.
- Northamptonshire (39 boxes) and Nuerburg (33): same shared material `PITBOX`, same result.
- **Jacksonville500**: 43 instances `Pitbox01`…`Pitbox43`, `VisGroups=(36)`, each with **its material
  `PITBOXnn`** (base stage `PIT_BOX.TGA`, loaded as `PIT_BOX.DDS` of `JACKSONVILLE_MAPS.MAS`): the only installed track
  where the map of a car shows. With NSCRS06 (`PitGroupOrder` = `Group1`…`Group17`): `NSC06_01` (`Group1`,
  pit 0) → `PITBOX01`; `NSC06_8` (`Group6`) → `PITBOX06`; `NSC06_11` (`Group7`) → `PITBOX07`. `NSC06_4`, `_19`,
  `_22`, `_99` have groups absent from the list (43, 35, 36, 30) and take the fallback pit of
  `spec_placement.md` §3.9. The other occupied pits keep `PIT_BOX.DDS` (no file, message in the trace).
- Lienz, Orchard Lake, Toban: doors and tents only, no `PITBOX`.

#### 6.4.6 Port: state and changes, file by file

Already conforming: `track.c` `pit_object` (`PITBOXnn` = pit nn − 1, `PDOOR`/`PTENT` = pit nn) and
`track_occupy_pits` (door, tent, box, collision), session mask of the VisGroups; `career.c` reads and writes
`Skin=` between quotes; `spin.c` has the table of the 23 slots with `pitbox` outside the car and the chain of the
candidates.

| File | Today | To change |
|---|---|---|
| `apps.c` | `LIST_SKINS`: one row, the `DefaultLivery` or "Default"; `LIST_DESC_SKIN`: description of the VEH + `DefaultLivery`; no choice possible | list of §6.4.1 (labels, order of discovery, row of the current skin marked, no row if empty); choice of a row → current skin, `Skin` of the owned car, `spin_set_skin`, reapplication on the showroom; description `Painted by: ` + painter + free lines; validation of §6.4.2 at each change of car; current skin taken from the `.cch` at the choice of a car of the garage; arrow selector: `<default>` if empty, loop |
| car catalogue (module of the port that reads the VEH) | nothing | recursive search per VEH (sub-folders first, then files; sort each folder by name without case, the Vita does not list in the alphabetical order of NTFS), conditions 1 to 3, `.txt` normalised as in §6.4.1 |
| `career.c` | reads and writes `Skin=` | keep the value as it is (path relative to the folder of the VEH, with extension); nothing else |
| `spin.c` | `spin_set_skin` never called; `player_livery` puts this skin first; candidate `Misc\` placed in front of the prefix (`Misc\Skins\Foo`) and only if there is a skin; `spin_pitbox_tex` never called, starts from the `DefaultLivery` | call by the menu; candidate `Misc\` of §6.4.3; keep per car the body file really loaded; `spin_pitbox_tex`: prefix = this file (player: his skin), fallback `pitboxnn.dds`; showroom: reapply the 22 slots at the change of skin without reloading the model |
| `track.c` | no map set on the boxes | at the loading, mark the batches whose GMT material is called exactly `PITBOXnn` (without case); function that sets a texture on these batches (the field `tex` of the batch already serves the lights) and keeps it until the next replacement; nothing if the track does not have this material |
| `ai.c` / `race.c` | `track_occupy_pits` at the placing of the field | at each start of a session, then after any change of pit or loading of a car: for each pit that has an instance `PITBOX`, choose the car (smallest slot; in the race smallest grid place), ask for its map from `spin_pitbox_tex`, set it through `track.c`; nothing in playback |

#### 6.4.7 Uncertainties

1. Link of the menu functions to the widgets: `sub_4D0520` and `sub_4D05F0` for `APP_SpinBox_SkinSelector`,
   `sub_4D5A60` for `APP_Selbox_SkinDescription` (deduced from the list of type `L` and from the text "Painted by").
2. Meaning of the field +0x1FB4 of the player's car (−1 or 2: no skin).
3. Listing order of the system (NTFS alphabetical): counts only for a VEH with several skins, absent from the
   installed files.
4. Meaning of the instance flag 0x40000 changed by the occupation (probably collision).
5. Fallback pit of a car whose group is missing from the `PitGroupOrder` (reference to `spec_placement.md`).
6. Free lines of the description in capitals: read in the normalisation, not seen on the screen.

#### 6.4.8 Landmarks

List `sub_47ADE0`; recursive search `sub_60E1C0`; lines `sub_60AE60`, `sub_60B1B0`; sort `sub_4794C0`,
`sub_477880`, `sub_4756A0`; menu `sub_4789D0`, `sub_4D04F0`, `sub_4D0520`, `sub_4D05F0`, `sub_4D5710`, `sub_4D57C0`,
`sub_4D5A60`, `sub_4E1830`, `sub_4E19F0`, `sub_4CB7B0`, `sub_4CB810`, `sub_4CB860`; current skin `dword_754FB0`;
showroom `sub_4E8190`, `sub_4C04F0`, `sub_589FA0`; `.cch` `sub_46D0C0`, `sub_46D2F0`; liveries `sub_58B0A0`,
`sub_5898C0`, `sub_5BDDC0`, `sub_5D98B0`; multiplayer `sub_52C6E0`, `sub_5229E0`; pits `sub_483920`,
`sub_483830`, `sub_4839D0`, `sub_483640`, `sub_483220`, `sub_480190`, `sub_489470`, `sub_48B630`, flag
`byte_9D5BC0`.

### 6.5 Opponents

Same mechanism for all the cars, with the opponents' detail reduction. The watched car is not reloaded
(`spec_cameras.md` §5.2.5). No menu skin for them offline (§6.4.3).

### 6.6 Port

`upload_generic` (player) and `livery_tex` / `hd_livery_tex` (opponents): candidates = `DefaultLivery` alone,
extension of the VEH then `.dds`, `.tga`, `.bmp`, in the folder of the VEH. Missing: the player's skin, `TrackLivery`,
`PitcrewLivery`, the driver's helmet, `ExtraN`, `ExtraNTexStage`, `pitbox`, the order `.DDS` first. (State of 13 November
for the skin and the pit box: §6.4.6.)

### 6.7 The pit crew and the lane worker (23 November 2026, copy `p2_crew`, outputs `v01.txt`, `v10.txt` and `v11.txt`) [H unless stated]

- The load of the local player's car (`sub_47FF90`) makes, in this order: the GEN's rewrite (`sub_58C300`), the pit
  object (`sub_5626D0`: the two crews, instances of `STARTBOX.GMT`, and the lane worker, `TRACKWORKERLEFT.GMT` and
  `TRACKWORKERRIGHT.GMT`; `spec_stands` §8.2 and §8.4), then the car's model (`sub_590CB0`: the scene `sub_5E0FF0`, then
  `sub_589120`, which renames the generic materials, then `sub_58B0A0`, which sets the liveries of the 23 slots).
- The list of the materials is global, by name, and the first loaded wins (`spec_materiaux_textures` §1.2). A generic
  material of these meshes (one of the 23 names of §6.1) is therefore found by `sub_589120`, renamed `<NAME>_nnn` with
  the number of the player's car, and receives the livery of its slot by the same chain of candidates as the car (§6.2:
  the player's skin as the imposed name, `Misc\`, `TrackLivery`, `PitcrewLivery` for 8 to 11, `DefaultLivery`, then
  `<material>_nnn.dds`). The first file that loads replaces the texture of the first stage of the current level (§6.3);
  otherwise the material keeps its own.
- It is the one path of the slots `pitbody`, `pithelmet`, `lollipop` and `refueler`: through the materials
  `wcpitbody`, `wcpithelmet`, `wclollipop` and `wcrefueler` of the meshes loaded during the car's load. The only readers
  of the two tables (the names at 0x742990, the suffixes at 0x7429F0) are `sub_589120` and `sub_5898C0`.
- A material of the car itself with the same generic name takes the definition of the crew's, loaded before it [M: the
  first-loaded rule, not followed on a file].
- The opponents have no crew (`spec_stands` §8.2): their slots 8 to 11 serve only their own meshes.
- Installed: the materials of `STARTBOX.GMT` (`pits.mas`) are `PIT_GUY`, `IN`, `BLACK`, `CABLE_SUIT` and `SHADOW`; the
  two lane workers' have no generic name either (the port's journal, line `pitcrew: ... materials`). No file
  `*pitbody*`, `*pithelmet*`, `*lollipop*` or `*refueler*` is installed, nor any active `PitcrewLivery` line: the rule
  has no effect on the installation, but a mod that ships a crew with generic materials dresses it in the colours of the
  player's car.
- Port (rfvita, branch `crewvis`): `track.c` marks the batches of a generic material of the crew and the lane worker
  (`Batch.livery`); once the player's car is loaded, `race.c` `crew_liveries` gives them the car's map for that slot
  (`spin.c` `spin_player_slot_tex`, the car's chain of candidates), kept with the pit boxes' maps until the next load.
  Before, these materials kept their own map. The port's animated crew (a port feature) receives the same maps for the
  materials the `Livery=` line of its `crew.ini` names. Checks: `docs/PORTING.md`, "The pit crew and the lane worker at
  the monitor and in a replay, and the car's livery on them (the game's rule)".

---

## 7. Mosaic of the stock cars: diagnosis

(Corrected on 22 November 2026: the diagnosis of 12 November 2026; the fix, every DXT3 texture decoded and sent in RGBA on the Vita, was ported on 13 November 2026, manual "Loading the car models (13 November 2026, `spec_modeles_voiture.md` §3–§7, §9 steps 1 to 4 and 6, §9.5 read only)".)

### 7.1 What is checked

- Screenshot `ux0:picture/SCREENSHOT/gg/2026-11-12-144549.png`: an NSC in the garage of Orchard Lake, seen at the monitor. The
  pieces `WCCARBODY` (body, nose, bonnet, fenders, wing, bumpers) are covered with a tight grain of black, yellow,
  white and pink, without any recognisable drawing (neither the "01", nor the orange stripes). Windows (`WCWINDOWS` →
  `STK_E_WINDOWS.DDS`, DXT5), cabin (`WCEXTRA0` → `STK_COCKPIT_1.DDS`, DXT5) and wheels are right.
- **Model**: `STK_E_Body_01.gmt` = one primitive (871 vertices, flags `20004035`), material `WCCARBODY`, base stage
  `STK_BODY.DDS` at all the levels, "w112" = 0, 4 identical UV sets: u 0.006–0.992, v −0.733–−0.006.
  Traced on `NSC06_01.dds`, the triangles fall exactly on the drawn sides, roof and bonnet. The port reads
  the same bytes (`gmt.c`).
- **File**: the port does send `NSC06_01.DDS` (via `DefaultLivery`) into the piece `WCCARBODY`.
- **Rule "UV ≥ 2"**: not at fault. The player's livery is sent with `tiled = 0`; the extent of the UVs of these
  pieces is less than 1.
- **Sending path**: the player's car (`upload_generic` → `upload_tex`) as the watched car
  (`hd_livery_tex`): compressed DDS sent as it is (`glCompressedTexImage2D`, base level alone). The 68
  NSC liveries are **DXT3**, 1024 × 1024, 11 mips. The liveries of the AE86 (DXT5 2048) and of the BMW (DXT5 2048) follow
  the same path and are right on the same console (screenshots of 12 November at 16:16).
- **vitaGL** (installed library `r1488 g2bdbe89`, disassembled): DXT3 → GXM format UBC2, DXT5 → UBC3; the
  shuffling of the blocks ("swizzle") and the copy are **the same code** for both.

### 7.2 Conclusion

The reading of the model is not at fault. The defect is in the content of the livery as the console
samples it. The only trait of the stock cars' own among the cars seen on the console is the **DXT3 format** of
their livery, sent compressed (UBC2). Most probable cause: **the compressed DXT3 path on the real console**
(UBC2 decoding of the GPU or copy of vitaGL for this format). Vita3K decodes in software and does not show it.

Other installed DXT3 liveries, which must show the same defect as the player's car or as the watched car:
Formula IS (36 files 1024²), Panoz ALMS (4 files 2048²). The unwatched opponents are decoded on the
processor (`livery_tex`, cap 256) and must be right.

### 7.3 Decisive test (a single build)

Send any **DXT3** DDS decoded on the processor (`image_dds_decode`, already right for the DXT3) as RGBA with its
mips, like the opponents' liveries. If the NSC becomes right on the console, the cause is confirmed. Check without a
build: take the Formula IS as the player's car on the console (DXT3 livery); the mosaic must appear.
Memory cost of an NSC livery in RGBA: 4 MiB + 1.3 MiB of mips instead of 1 MiB.

### 7.4 Other visible difference on the same pieces

The NSC bonnet and fender GMT (`STK_E_SW_HOOD_01`, `…LFFENDER_01`…) have a second primitive, material `TEMP`,
texture `STK_TEMP.DDS` (plain grey 123/124, opaque), vertex colour 0xFF808080, **placed exactly on** the
body primitive (same vertices, same direction). The port draws the pieces in the order of the file with
`GL_LEQUAL`: the grey surface, drawn after, covers the livery where it exists. **?** Which surface the game
keeps (order of its batches per material, depth test `LESSEQUAL` by default): to be compared on a PC screenshot.

---

## 8. Check values (the player's files)

### 8.1 NSC (series NSCRS, `Vehicles\NationalStockCar\Season_2006`)

- VEH `Centennial\NSC06_01\NSC06_01.veh`: `DefaultLivery="NSC06_01.DDS"`, `Graphics=NSC06_Upgrades.gen`,
  `Spinner=NSC06_Spinner.gen`, `GenString=` empty, `Number=01`.
- Livery files: `NSC06_01.dds` (DXT3 1024², 11 mips, alpha < 16 on 5.5 % of the pixels), `NSC06_01pitbox.dds`
  (DXT5 256²). No `window`, `driver`, `helmet`, `extraN`: these materials keep their texture.
- GEN: window `SearchPath=<VEHDIR>`, `…\NationalStockCar`, `…\Season_2006`, `MASFile=…\NSC06.mas`, `cmaps.mas`.
  Instance `SLOT<ID>` at the MAX level: `STK_E_Body_01` (0–20 m), `_02` (20–40), `_03` (40–65), `_04` (65–1000),
  `STK_E_Chassis_01`, `STK_Rollcage_01/02`, `STK_Dash_01`, `STK_Shadow_Obj` (`ShadowObject=(True…)`),
  `STK_Collision_Obj` (`Render=False`). Upgrades "Track Configuration", level 0 "Speedway": nose, bonnet,
  fenders `STK_E_SW_*`, windows `STK_E_SS_Windows_*`.
- Material `WCCARBODY` (flags 0x68900003, blend 2/1, power 15):
  - L0 `L0CMAPT0`: `STK_BODY.DDS` (type 1), `CAR_CUBE_DX9.DDS` (type 11, operation 5, factor 0.35), `MATH`;
  - L1 `L1CMAPADDALPHAREFLECTT0`: `STK_BODY.DDS`, `CAR_CUBE_DX9.DDS`, `MATH`, `MATH`;
  - L2 `L2BUMPCMAPSPECMAPADDALPHAREFLECTT0`: `STK_BODY.DDS`, `STK_BODY_S.DDS` (type 2), `STK_BODY_B.DDS` (type 5),
    `CAR_CUBE_DX9.DDS`, `MATH`, `MATH`;
  - base stages: flags 0x18, "w68" −1, bias "w132" −1.
- UV (set 0 = sets 1 to 3): body u 0.01–0.99 / v −0.73–−0.01; SW bonnet u 0.70–0.94 / v −0.50–−0.22; left fender
  u 0.70–0.88 / v −0.71–−0.50; right fender v −0.22–−0.01; rear bumper u 0.67–0.99 / v −0.94–−0.63; wing
  u 0.02–0.97 / v −0.99–−0.22.
- Others: `WCWINDOWS` (windows, `STK_E_WINDOWS.DDS` DXT5 1024², not generic), `WCEXTRA0` (cabin, chassis,
  roll cage, `STK_COCKPIT_1.DDS`), `WCDRIVER` (`RFACTOR_DRIVERSUIT.TGA`), `WCHELMET` (`RFACTOR_HELMET.TGA` at L0,
  `.DDS` at L2), `TEMP` (§7.4). Uncompressed DDS textures of the MAS: `STK_CHASSIS_B`, `STK_COCKPIT_1_B`,
  `STK_COCKPIT_3_B` (bump maps).

### 8.2 AE86 (`Vehicles\AE86_N2`, Levin ADVAN)

- VEH `ADVAN_L25.veh`: `DefaultLivery="ADVAN_L25.dds"`, `Graphics=Levin\AE86_Levin_N2_Upgrades.gen`,
  `GenString=S`, `Number=25`.
- Livery: `ADVAN_L25.dds` (DXT5 2048², 12 mips), `driver` and `window` (DXT5 1024²), `helmet` and `extra2` (DXT5
  512²), `extra1` (DXT5 1024 × 256).
- MAX body: `Levin_Carbody.gmt` (0–8 m), `…MID` (8–20), `…LOW` (20–300). Material `WCCARBODY`: L0 `L0DIFFUSET0`
  with `LEVIN_CARBODY.DDS`; L2 `L2BUMPCMAPSPECMAPADDALPHAREFLECTT0` with `LEVIN_CARBODY_S`, `LEVIN_CARBODY_N`,
  `EMAP.DDS`. UV u 0.10–0.99, **v 1.01–1.98** (repetition indispensable), 4 identical sets, 1,596 vertices
  (`20004035`).
- Other materials of the same GMT: `LEVIN_CARBODY2`, `AE86_SUSP`, `AE86_TSTRAP`, `LEVIN_ENGROOM`, `LEVIN_RLIGHT`,
  `AE86_WIPER` (L0 named `L1SPECULARMAPT0`), `AE86_ROLLCAGE` (UV up to 3.7: repeated), `LEVIN_FLIGHT` (blend 5/6),
  `AE86_ENGINE`.

### 8.3 FBMW07 (`Vehicles\FBMW07`, NH07)

- VEH `NH07.veh`: `DefaultLivery="BMW.DDS"`, `Graphics=BMW.gen`, `Spinner=BMW_Spinner.gen`, `GenString=BMW09`,
  `Number=09`. `<12345>` gives `BMW09`: body `BMW09_BODY_HI.GMT` (encrypted) and LOD 1 to 5.
- Livery: `BMW.dds` (DXT5 2048², 12 mips), `BMWWING.dds` (DXT5 2048²), `BMWDRIVER.dds` (DXT1 1024²), `BMWEXTRA0`
  (DXT5 2048²), `BMWEXTRA1`/`2` (DXT1 2048 × 1024), `BMWEXTRA3` (DXT5 1024 × 512).
- `BMW09_BODY_HI.GMT`: `WCWING` (3,373 vertices), `WCCARBODY` (1,246), `WCEXTRA0` (3,081); base stage named
  `WCWING.DDS`, `WCCARBODY.DDS`, `WCEXTRA0.DDS` (replaced by the livery); L2 with `BMWS`/`BMWB`, `BMWWINGS`/`BMWWINGB`,
  `BMWEXTRA0S`/`B`, `CAR_CUBE_DX9.DDS`. UV u 0–1 / v −1–0. Carbon `CARBFBD`: UV u −8.6–9.2 / v −8.7–1.6 (repeated
  ×18). Window `WCWINDOW` (blend 5/6): **set 2 different** from the others (u −0.17–0.17). Chrome `CHROME` + `CHROME_CUBE`.
- Showroom: `ShadowObject=(Dynamic, Solid, 256, 256)` on the body (§3.4).

---

## 9. Changes to be ported (in the advised order)

1. **Mosaic**: do the test of §7.3; if confirmed, send the DXT3 DDS decoded (RGBA and mips) or find the
   defect of the UBC2 path. Then review the NSC, the Formula IS and the Panoz ALMS on the console.
2. **Texture files** (§5.1, §5.2): `.DDS` first then the original extension; registry key without
   extension; reading of the uncompressed DDS; transparency keys per stage (flag 0x80, `spec_materiaux_textures` §9) instead
   of the global magenta for the model textures.
3. **Liveries** (§6): complete chain of the candidates (skin, `Misc\`, `TrackLivery` with the `EventName`, `PitcrewLivery`,
   `DefaultLivery`), the driver's helmet, `ExtraN`, `ExtraNTexStage`, `pitbox` for the pit box. List of the skins
   of the menu and setting of the map `pitbox` on `PITBOXnn`: detail file by file in §6.4.6.
4. **GEN** (§3.3–3.5): `VisGroups` of the car instances (and the bit 32 of the mirror), `Render=False` of an instance,
   `ShadowObject` whatever the mode, `BACKFIRE` loaded, LOD defaults read in the GMT and factor 1.0001,
   `LODOut ≤ LODIn` kept as it is. Keep `Deformable`, `ZBias`, `ZBuffer`, `Visible` for the shaders agent and the
   damage.
5. **GMT** (§4): keep the three levels and all the stages of each material, the 4 UV sets, the vertex
   colours, the bump vectors, the colours and the power of the material, the stage fields (type, operation,
   factor, mips, bias, key). Materials shared by name, the first loaded wins; generic ones each car's
   own.
6. **Mips** (§5.3): replace the rule "UV ≥ 2" with the game's rule (flags 0x4/0x8, "w68", option
   `MIP Mapping`), within the limit of vitaGL; note the memory cost.
7. **Named instances** (§3.6): `AUX…TIRE`, wipers, `SUSPENSION`. (3 December 2026: the wipers are done.)
8. **Showroom**: repetition of the upgrade block (§3.1), reflection plane `ReflectPlane` (with the shaders agent).

Each step is checked on all the installed series (AE86, rTrainer, OW, NSCRS, Panoz, Hammer…), never on a particular
car.

---

## 10. References to the "shaders" agent (drawing)

- Choice of the shader level of the material (L0, L1, L2) and what each shader name does (`L0CMAPT0`,
  `L2BUMPCMAPSPECMAPADDALPHAREFLECTT0`, `L0DIFFUSET0T1`…), among which the UV set of each stage.
- Stage operations (`sub_5D0700`), factor, specular and bump maps, cube maps
  (`CAR_CUBE_DX9.DDS`), tables `SPECPOWER`, cube normaliser.
- Addressing U/V/W and indicators drawn from the description of the shader (§4.6); mip bias.
- Drawing order by category (material flags 0x20 transparent, 0x100, 0x120, 0x10020, 0x40000), alpha test
  (0x800), blends, `ZBias`, `ZBuffer=False`, colours of the material and of the vertices, `TEMP` placed on the bodywork.
- Shadows (`ShadowCaster`, `ShadowObject`, `ShadowReceiver`), reflections (`Reflect`, `ReflectPlane`).

---

## 11. Uncertainties

1. **Exact hardware cause** of the DXT3 on the console (GPU or vitaGL): to be settled by the test of §7.3.
2. Exact meaning of "w112" (stage number, rather than UV set), "w124", "w140"; order of the four colours of the
   material; meaning of the values 1 and 2 of the addressing.
3. Choice of the shader level by the game according to the options and the graphics card.
4. `ShadowObject=(Dynamic…)` on the body of the BMW and Formula IS showrooms: visible or not in the game.
5. Which surface wins between `WCCARBODY` and `TEMP` on the NSC in the game.
6. The 6 floats of the GMT header (0x13C) and the records of 32 bytes (0x17C); the stream of 32 bytes (bit
   0x20) of the primitives, present in the files but not sent.
7. Global setting that triggers the automatic compression of the TGA/BMP.
8. Instance `SpinBody<n>` shown by the game's showroom when the upgrade block is repeated.
9. Menu skins and pit box: §6.4.7.

## 12. Landmarks

GEN rewriting `sub_58C300`; car loading `sub_47FF90`, `sub_590CB0`; scene `sub_5E0FF0`, `sub_5E0AF0`;
instance `sub_5DFD30`; mesh `sub_5D4E20`, `sub_5D4A10`; materials `sub_5D9830`, `sub_5D92A0`, `sub_5D7AA0`;
primitives and vertex buffers `sub_5DB570`; textures of a material `sub_5D86F0`, `sub_5D1B20`, creation
`sub_5D0FD0`, reduction `sub_5D0A40`; current level `sub_5D7BF0`, `sub_5D7C80`; generic ones `sub_589120`; liveries
`sub_58B0A0`, `sub_5898C0`, `sub_5BDDC0`, `sub_5BDA90`, `sub_5D99E0`; VEH `sub_47D9D0`; skins `sub_47ADE0`;
grid sign `sub_485650`; LOD `sub_5DAE60`. Menu skins and pit box: §6.4.8. Display of the
instances (§3.8): mode `sub_58D060`, camera → mode `sub_439780`, putting on the track `sub_47FB90`, reset
`sub_590210`, bits `sub_5D2FC0` / `sub_5D2840`, pre-renderings `sub_436D90` and `0x436F90`, car multiplier
`sub_58B640` / `sub_59FA10`.

Local survey scripts (outside the repository, the session's scratch folder): MAS/GMT reader with decryption, survey of the
stage fields on the 43,712 car GMT, tracing of the UVs on the livery.
