# Materials and textures: registries by name, candidates `<mat>_nnn`, reduction, level bias, compression, depth of the blended ones

Behaviour note (clean-room) read in `rFactor.exe` 1.255, IDA copy `p2_g4\rf.i64` (16 November 2026,
work item g4). Prose only; the addresses are landmarks. Certainty: **H** (read in the code), **M** (deduced,
several concordant readings), **B** (hypothesis). References: `spec_modeles_voiture.md` §4.4, §4.8, §5, §6.2;
`spec_shared.md` §3; `spec_shaders.md` §6; `spec_pc_video.md` §1.4; `spec_cameras.md` §5.2.4; `spec_effets.md` §1.

## 0. What to remember

1. **A single registry of materials, by name, for the whole scene** (track, cars, showroom): the first material
   loaded with a name serves all the GMTs that cite it afterwards; the definition of the following ones is thrown away. It lives as long
   as a primitive uses it. The generic materials of the cars (`WCCARBODY`…) are renamed per car
   (`WCCARBODY_005`) after the loading of that car: they are shared **inside** a car, never
   between two cars. (§1)
2. **A single registry of textures, by base name** (without extension, without case, `00` added for an animated one):
   the first texture created with a name serves all, track and cars, with the size, the levels and the compression of
   its creation. The track being loaded before the cars, a car that names a texture of the track takes that of
   the track (`CAR_CUBE_DX9`, `CAR_CUBE` of Jacksonville, Orchard Lake…: the reflections of the cars). A stage with the flag
   0x100 is never shared. Reference counter, freed at the last one. (§2)
3. **Candidates `<mat>_nnn.dds`**: when a livery has fewer than three candidates, the remaining places are
   `<generic material>_<slot number on 3 digits>.dds` (`wccarbody_005.dds`), looked for like any texture.
   (§3)
4. **Reduction**: `n = 3 − level` levels skipped at the creation, as long as the sides exceed 16 and more than
   one level remains; `Texture Detail` for the scene and what is created during it (effects included), the car's detail
   during the loading of a car; **n < 0 (`Texture Detail` = 4) reduces to the end** (16 px or one level);
   the stage flag 0x1 (`Pixel=NoReduceDetail` of the effects) exempts; a texture too large for the card is
   first divided and is no longer reduced. (§4)
5. **Level bias**: `D3DSAMP_MIPMAPLODBIAS` of the sampler i = global bias (always 0 in 1.255) +
   bias of the stage i of the drawn level (the float "w132" of the GMT), set at each material. (§5)
6. **`Compressed Textures`** (PLR, 1 by default): a picture's texture (never a DDS's, §12.2), of at least 16 × 16 after
   reduction, without a stage flag 0x1 or 0x8000 (neither cube nor render target) becomes DXT5 if its source format is
   A8R8G8B8, X8R8G8B8 or A4R4G4B4, otherwise DXT1, with its levels. (§6)
7. **Depth**: test "<" everywhere; depth writing **on for the buckets 2, 3 and 4** (the bucket 4 of the
   blended 0x40000 ones writes it), **off for the buckets 5, 6 and 7**; sky (buckets 0 and 1) without test or writing.
   The depth state does not depend on the material, only on the bucket. (§7)
8. **Transparency of a texture**: a DDS is loaded as stored, never keyed (its own alpha: DXT1's fourth colour, DXT3 /
   DXT5, an uncompressed alpha channel). A picture (TGA, BMP, JPEG) loses its **opaque magenta** texels in every stage;
   in a stage with the flag 0x80 it loses its **magenta and its opaque black** texels instead, whatever the colour the
   GMT stores for the stage ("w120": only its alpha byte counts, 0 in all the installed files). The lost texels become
   transparent black; they stay transparent only if the texture keeps an alpha channel (a 32-bit TGA, or a DXT made by
   `Compressed Textures`), else they are opaque black. The material's alpha test and blending do the rest. (§9)
   A **32-bit BMP** has an alpha channel as soon as one texel's fourth byte is not 0 (D3DX reads it A8R8G8B8, its
   alpha as stored); with all of them at 0 it is X8R8G8B8, opaque. (§9.3, §9.8)
9. **Every file kind** D3DX reads is a texture (§12): TGA of 15 / 16 / 24 / 32 bits, grey and colour-mapped, BMP of 1
   to 32 bits, RLE and bit fields, JPEG, PNG, PPM, PFM, HDR, and the DDS; a DDS is never compressed by the option, its
   uncompressed rows copied as they are into its texture. **A texture not found or refused loses its whole GMT.**

---

## 1. Registry of the materials

### 1.1 Reading a material library (`sub_5D92A0`) (H)

For each material of the GMT, after its complete reading (colours, levels, stages), the engine looks **by exact name**
(`strcmp`, the names are as in the file; those of the installed files are in capitals) in the global list
of the materials (`unk_B24DA0`, list at +0x2C; search `sub_5D88D0`). The name is the material's first 64 bytes, read as
they are into the material (read again on 27 November 2026): every byte up to the first NUL counts, a byte above 126
too. 36 material names of the installed cars hold one (3ds Max's French `MATéRIAU #N`, 0xE9 for "é", in rF3's
`COCKPIT.GMT` and steering wheels and RallyWorld's WSL; German names: `LüFTUNGSGITTER` in F1 2000's safety car's
`slk_chassis*.gmt`, 0xFC "ü", its exporter having put the ASCII letters only in capitals, and `RÜCKLEUCHTE`,
`RÜCKLICHT`, `LÜFTUNG`, 0xDC "Ü", in RallyWorld's Calibra and Mercedes DTM); no track has any. A stage's texture name
is read the same way, its 64 bytes (the stage + 12) up to the first NUL (`sub_5D92A0`): the 18 stages of the safety
car's `slk_chassis*.gmt` name `LüFTUNGSGITTER.DDS`, its MAS's member `lüftungsgitter.dds` (`spec_shared` §2.3, §3;
until 27 November 2026 the port cut both names, `L` and `l`). Until 27 November 2026 the port cut a name at its first byte outside 32..126: rF3's three `MATéRIAU #2`, `#5`
and `#6` became one `MAT`, drawn with the windscreen's definition (its mirrors without their rear view), its wheel's
`#71` with it too:

- absent: the material is added to the list (`sub_5D8DD0`) and marked (bit 0x1);
- present: the material just read is **destroyed** (`sub_5D9010`, `sub_5D7990`, freeing); the first one stays.

At the end of the loading of the mesh (`sub_5DB570`), each primitive takes the material of the registry of its name
(`sub_5D8B10` then `sub_5D88D0` on the global list) and keeps a pointer to it (+0x38). (H)

Consequence: the colours, flags, blendings, shader levels, stages and textures of a material are those of the
**first loaded GMT** that defines it; a second GMT that gives another definition under the same name is drawn with
that of the first. (H)

A mesh that is **not drawn** counts all the same (read on 28 November 2026): the instance's reader (`sub_5DFD30`)
loads each `MeshFile`'s GMT (`sub_5D4E20`) before it reads the line's other keys, so a mesh written `Render=` /
`Visible=` other than `TRUE` (flag 0x1000000), one of an instance written `Render=False`, a `ShadowObject` it keeps
(its shadow made, or `CollTarget=True`) and the showroom's `COCKPIT` and `MIRROR` instances (switched off after the
loading, `sub_4CD6F0`) register their materials in the GEN's order like the others. Only a `ShadowObject` thrown away
(no shadow made, not `CollTarget`: `spec_modeles_voiture` §3.4) lets its materials go with it. In SSTR, the
`Render=False` `WCCARBODY.gmt` of the series' `shared.mas`, first line of many spinner GENs, defines
`GENERIC_GLASS`, `GENERIC_WINDOWS` and `WCCARBODY` before the car's own meshes: the Ferrari 360 Modena's headlights
and speedometer take its clear glass, its body its car paint. (H; the port did not load these meshes until
28 November 2026, and kept the later definitions.)

The messages "Materials with same name [%s] have different number of stages / level N shader / texture stage %d
type" exist in the exe without a reference from the code: they are not written (M).

### 1.2 Scope and lifetime (M)

- The list is global to the engine: track, cars, showroom, objects. Loading order of a session: the track
  (`sub_4900B0`, VidMan::Init), then the cars (the player first). A car that defines a name already taken by the
  track or by a car loaded before it takes their definition.
- Freeing: a freed primitive lets go of its material (`sub_5DB3E0` → `sub_5D9250`); at the last user, its
  stages free their textures (`sub_5D9010`) and the material leaves the list (`sub_5D8DB0`). The end of the scene
  (`sub_48FA10`, VidMan::Post: back to the menus) frees everything; the registry starts again empty for the next scene.
- **Generic materials** (table at 0x742990: `wccarbody`, `wcspinner`, `wcwindow`, `wcrims`, `wcdriver`, `wcarms`,
  `wcwing`, `wchelmet`, `wcpitbody`, `wcpithelmet`, `wclollipop`, `wcrefueler`, `wcextra0`…`wcextra9`, `pitbox`:
  23 names): after the loading of a car's scene, `sub_589120` renames each one (search without case
  `sub_5D98B0`) as `<name>_%03d` in capitals, the number being that of the car's slot (+23852 of the vehicle
  object, the same as `<ID>` of the GEN). During the loading of a car, its GMTs therefore share the first
  `WCCARBODY` read (for example `BMW_BRAKE_LF.GMT` and `FORM_SHAD.GMT` of the F1 BMW do not have the same definition:
  the first loaded wins); the next car no longer finds it and registers its own. (H for the renaming, M for
  the consequence)
- A stage with the flag 0x100 gives the material and its texture a unique suffix at each loading
  (`spec_modeles_voiture` §4.8): such a material is never shared. (H)

### 1.3 Check values (installed files, `tools/matsurvey.py` of the work item)

- Within one track, 12 names have two different definitions (Essington `GURDRA`, `GURDRC`, `CMWLC`; Lienz
  `PEDBRIDGE`, `RGVL_TRACKS`, `RMBL_STRIP`; Toban `CMWLALOGOA`, `TREELRGXXX`; Jacksonville `GARAGECEILING`;
  Jiading `ROAD_PITA`; Mills `FPOSTWDB`; Orchard Lake `GIRDER`).
- 20 pairs track / vehicle folder share a name defined otherwise: RallyWorld (`SKY`, `WATER`, `WINDOWS`,
  `SHADOW`, `DOORS`, `REFLECTOR`), rF3 (`FENCEPOLES`, `MUSCOLIGHT`).
- 213 names are defined otherwise by several vehicle folders (`MIRROR`, `CHROME`, `LED182`, `DISCGLOW`,
  `HLGLOWA`… generic ones excluded): in a mixed field, the first loaded sets the definition for all.

## 2. Registry of the textures

### 2.1 Search and key (`sub_5D1B20`, `sub_5D8930`, `sub_5D2400`) (H)

- The texture of a stage (types other than `MATH`, cube normaliser and power table, generated apart) is
  looked for in the global list of the textures (`dword_B24E48`) **by name**: the stage's name is cut of its
  extension and put in capitals; for an animated texture, `00` is added (the entry is the array of all its
  pictures). The comparison is made on the names registered also without extension (`sub_5D7840`, `sub_5D7890`):
  `STK_BODY.TGA` and `STK_BODY.DDS` are the same texture.
- Found **and** the stage without the flag 0x100: its counter (+108) increases, nothing is read. Otherwise: each picture is
  looked for as `<name>.DDS` then `<name><original extension>` (`spec_modeles_voiture` §5.1), created (`sub_5D0FD0`) and
  added.
- The key takes into account neither the type of the stage (base, specular map, bump, cube), nor its wanted levels, nor
  its transparency key: **the first creation sets everything** (size after reduction, levels, compression, colour
  key), **a cube or a 2D texture too** (read again on 28 November 2026, copy `p2_sstrpink`: `sub_5D1B20` finds the name
  with `sub_5D8930` and, found, takes it as it is; only a creation looks at the stage's type, 11 making a cube). The
  order of the creations: each GMT as it loads (`sub_5DB570`), its primitives in turn, each one's material once
  (`sub_5D86F0`), its drawn level's stages in order. A `CubeMap` stage whose name a 2D stage created first samples that
  2D texture; Direct3D samples the texture bound with the coordinates the program gives it, a 2D texture at the cube
  direction's x and y (the native drivers; DXVK alike), in the stage's addressing. SSTR writes it on purpose in many
  cars: a material whose stage 0 and stage 1 (its cube) name the same file (`RUBBER_TRIM`: `BLACK.BMP` twice, which
  `CMAPSD1.MAS`'s `BLACK.DDS`, a 2D DXT5, serves; the Laurel C33's `1.DDS`, `UNDERBODY.DDS`, `PLASTIK.DDS`), a cheap way
  to have no reflection.
- Port (`spin.c` `tex_kind_of`, `upload_cube_2d`, 28 November 2026): it keeps base maps, other stages' maps and cube
  maps under three keys (its backends make them differently), so the kind of a name's texture is followed apart: the
  first creation of each name in the load's order (the scene's registry before it: the track's or the showroom's, an
  earlier model's); a cube stage whose name's texture is 2D gets a cube made from that 2D picture, each texel the
  picture at the direction's (x, y) in the stage's addressing (Wrap, or a block's Clamp), RGBA8 with its levels; one
  colour gives that colour. Until then it made such a stage the filled cube of §9.2 (a 2D DDS on a cube stage that
  creates it): magenta of alpha 0 for a DXT3 / DXT5 file, the pink trims of SSTR's Nissan Silvia S13 InitialD and
  Laurel C33. A 2D stage whose name a cube stage created first: counted (`matsurvey`), drawn with its own 2D map.
- Freeing: each stage lets go of its texture (`sub_5D19A0`), destroyed at the last user (M).

### 2.2 Track and cars (H for the registry, M for the order)

The track is loaded before the cars and with its own reduction (`Texture Detail`); a car texture with the same
base name as a texture already created by the track is that of the track, at its size. Installed files
(`tools/texsurvey.py`): 131 pairs track / vehicle folder share at least one texture name; almost all
through **`CAR_CUBE_DX9` and `CAR_CUBE`** (cube maps of the reflections of all the ISI cars, also used by the
objects of Jacksonville, Orchard Lake, Barcelona, Nürburgring, Lienz…): on these tracks the cars reflect the cube
map found by the track. RallyWorld also shares `SKY`, `WINDOWS`, `GRAVEL`, `CONE`…; rF3 `LIGHTPOLE`, `MUSCO`.

## 3. Candidates `<mat>_nnn.dds` of the liveries (`sub_58B0A0`, `sub_5898C0`, `sub_5BDDC0`) (H)

- `sub_58B0A0` builds the suffix `_%03d` of the car's slot number (+23852) when the caller does not give
  one, then `sub_5898C0` makes, for each generic slot, its candidates (at most three, order of
  `spec_modeles_voiture` §6.2).
- **The remaining places** up to three are all `<generic name of the table><suffix>.dds`, without a folder:
  `wccarbody_005.dds`, `wcwindow_005.dds`… (the table is in lower case; the search does not take the case into account).
- `sub_5BDDC0` tries the three in order (`sub_5BDA90` → `sub_5D99E0` → `sub_5D1B20`): each one is therefore looked for
  like a stage texture (`<name>.DDS`, then the name) by the engine's file search (`spec_shared` §2.3),
  outside the scene window (`sub_5BDA90` switches to the permanent lists during the trial, `sub_5C9530(0)`, and adds
  the base folder to them): the name relative to the game's folder, then the permanent folders (among which that of the track of the
  session, set by `sub_4900B0`), then the permanent MAS, among which `TEAM.MAS` of the VEH's folder, which `sub_5898C0` opens
  for the duration of the trials (no `TEAM.MAS` installed). (M for the exact list of the permanent folders) The first
  that loads replaces the stage's texture; otherwise "Unable to adjust texture for material: %s, tex0=%s,
  tex1=%s, tex2=%s" and the material keeps its texture. The candidates with a folder (`<VEH folder>\<prefix>…`) are
  relative to the game's folder.
- No installed file carries this name (no `*_0nn.dds` of a generic material): without effect today, but a
  mod can provide `wccarbody_005.dds` in the car's folder or its `TEAM.MAS` to dress slot 5.
- The pit box follows the same rule with `pitboxNN` (already ported, `spin.c` `pitbox_tex`).

## 4. Reduction of the textures (`sub_5D0FD0`, `sub_5D0A40`, `sub_5C9570`) (H)

- Global reduction `n` (`dword_B24D00`): `3 − Texture Detail` at the start of the loading of the scene (`sub_4900B0`), the
  car's detail during the loading of each car then again `3 − Texture Detail`
  (`sub_590CB0`, `spec_cameras` §5.2.4), 0 at the end of the scene (`sub_48FA10`). Everything created during the scene
  outside the loading of a car (effects, objects, headlights) follows `3 − Texture Detail`.
- Creation of a texture (`sub_5D0A40`): first, as long as it exceeds the card's maximum size, sides divided
  by two (if a side ≤ 16 or a single level, it stops); if it has been divided, no detail reduction.
  Otherwise, if `n ≠ 0`, up to `n` times, as long as width > 16, height > 16 and levels > 1: sides divided by two, one
  level less. The count starts from `n` and stops when it reaches 0: **with a negative `n` it never reaches 0 and
  the texture is reduced down to 16 px per side or one level** (`Texture Detail` = 4, upper bound of the PLR; the menu
  stops at 3).
- Stage flag 0x1 (`a9 & 1`): no reduction (nor divisions for the card: the function is not called).
  The effects (`sub_49BD00`) set this flag with `Pixel=NoReduceDetail` (and 0x80 with `ChromaKey`): without the word,
  the effect's texture is reduced like the rest of the scene.

## 5. Level bias per stage (H)

- `sub_602C40` (method +0x2C of the renderer `cubeDirectX`, vtable 0x701194) walks the stages of the **drawn level** of the
  material (from `a2[295]` to `a2[296]`); stage k goes on sampler k (rank in the level). For each one:
  level filter (+148), `D3DSAMP_MIPMAPLODBIAS` (state 8, `sub_5FC700`) = **global bias (+0x1300 of the renderer) +
  float +132 of the stage**, addressing U, V, W (+152, +156, +160).
- The float +132 is the field "w132" of the stage in the file (the `mip_bias` of the port's reader).
- Global bias: 0 at the constructor (`sub_5EEB40`, `sub_5F63E0`); its only writer (`sub_6046A0`, vtable +0x268)
  has no call in the exe. `Mipmap LOD Bias` of the PLR and `MipmapLODBias` of the `.cam` files have no reader
  (`spec_perf` §3.3). **The bias of a sampler is therefore that of the stage.**
- Same rule in the projection of the headlights (`sub_600E40`): the bias of the receiver's first stage.
- Installed values (`tools/matsurvey.py`, stages of all the levels): tracks 0 (61,485), −1 (42,765),
  −2 (38,412), −3 (2,638), −0.5, −4 (679), −5, −6, −1.9, −0.8, +2, −2.5, −10; cars 0 (310,920), −2 (40,049),
  −1.2 (15,587), −1, −6 (6,305), −1.3, −1.8, −3, −0.5, −4, −10 (1,022), −5, +1, −1.5…
- Direct3D 9 adds this bias to the level computed by the hardware before choosing the level or levels read (bounded by the
  card; the DX9 cards accept at least ±15).

## 6. `Compressed Textures` (`sub_5D0FD0`) (H)

- Read at the start of the scene (`sub_4900B0` → `sub_5C9560`, `byte_B248E5`) from the PLR (`spec_pc_video` §1.4).
- At the creation of a texture from a picture file (a DDS keeps its own format, §12.2): if its format is not already DXT1..DXT5, the option is on,
  the card knows DXT, the stage has **neither 0x1 nor 0x8000** (a cube adds 0x8001, a render target 0x8003) and
  the sides **after the reduction** are at least 16: format **DXT5** if the engine's source format is 3
  (A4R4G4B4), 8 (A8R8G8B8) or 14 (X8R8G8B8), **DXT1** otherwise (R8G8B8, R5G6B5, X1R5G5B5 / A1R5G5B5, P8…).
  Mapping of the formats (`sub_603030`): D3DFMT 20 → 7, 21 → 8, 22 → 14, 23 → 6, 24 and 25 → 5, 26 → 3, 40 and
  41 → 4, DXT1..5 → 9..13. D3DX gives a 32-bit TGA in A8R8G8B8 (DXT5), 24-bit in R8G8B8 (DXT1), a 24-bit BMP
  in R8G8B8 (DXT1), a JPEG in X8R8G8B8 (DXT5), a 32-bit BMP in A8R8G8B8 or X8R8G8B8 (§9.8; DXT5 either way).
- The texture is created by D3DX in this format with its levels (the stage's wanted chain, the reduction already
  removed): each level is compressed. Made precise on 16 November 2026 (H): the picture is read as it is into a source
  texture of one level (`sub_5F3BF0`, `D3DXLoadSurfaceFromFileInMemory`, `D3DX_FILTER_NONE`; a DDS: its
  levels stored, `LoadDDSImage`, no copy, §12.2), then each level k of the texture comes from the level min(k, levels of the source − 1) by
  `D3DXLoadSurfaceFromSurface` in `D3DX_FILTER_TRIANGLE` (`sub_5F2B70`, colour key 0xFFFF00FF, 0xFF000000 with the
  flag 0x200). The DXT encoder, the triangle filter and the reading of the channels of `d3dx9_30` were measured to the bit
  as a black box (rfvita `docs/PORTING.md`, "DXT encoder and D3DX's filter"); the device is created without
  `D3DCREATE_FPU_PRESERVE` (`sub_5F0830`): x87 in 24 bits while D3DX converts.
- Without the option: the file's format (§12.3; a 16 / 32-bit option, `dword_B24D30`, always 0 in 1.255: without effect),
  except R8G8B8 (a 24-bit TGA or BMP), which `sub_5CCB60` makes **A8R8G8B8** (engine format 7 → 8, 32 bits; read on
  30 November 2026, copy `p2_alpha`), the source texture it is copied from being X8R8G8B8 (`sub_5CD150`, 7 → 14). **H**

## 7. Depth of the materials and of the buckets (`sub_6017A0`, `sub_5FEC20`, `sub_601C50`) (H)

- The state word of a material (`sub_5FEC20`) sets culling, specular, alpha test and its reference, blending and its
  factors, shading; **never** `ZENABLE`, `ZWRITEENABLE` nor `ZFUNC`. The drawing of a bucket (`sub_601C50`) touches only
  the fog and the culling per primitive.
- The drawing of the scene (`sub_6017A0`) walks the buckets 0 to 7: depth writing **on** before bucket
  0; bucket 0 (sky): `ZENABLE` off (neither test nor writing), projection of the sky's own; bucket 1 (blended sky): same;
  bucket 2: `ZENABLE` restored, near plane brought forward by 0.0002; bucket 3: `ZENABLE`, **writing on**; bucket 4
  (0x40000): nothing changes, **the depth is written**; bucket 5: **writing off**; buckets 6 (near plane
  brought forward) and 7: still off; after: writing restored.
- Comparison: "<" set at the initialisation (`sub_5F1500`) and never changed by the drawing of the materials; only
  a separate object method (`sub_605610`, objects marked 0x8 at +0x16C) draws in "≤" then sets "<" back. No
  `ZBias` nor `ZBuffer=False` exists in the installed SCN and GEN files.
- So: a blended one of bucket 4 (blurred rim spokes, pit windows, 63 materials) writes the depth; those of the
  buckets 5 to 7 (blended fences, trees, windows, glows) do not write it; all are tested in "<".

## 8. The port before this work item (reading of 16 November 2026)

- Materials: each one taken in its own GMT (`track.c` `mat_for`, `spin.c` `spin_mat_for`, deduplicated by
  content): no "first loaded" rule.
- Textures: two registries, the track (`track.c`, key = name with extension in lower case + `#image`) and the cars
  (`spin.c` `g_reg`, key = base name); a car never takes a texture of the track.
- Liveries: the candidates `<mat>_nnn.dds` were not tried.
- Effects: never reduced (the word `NoReduceDetail` read without effect); `Texture Detail` = 4 gave a null reduction.
- Bias: `GmtStage.mip_bias` read, not applied.
- `Compressed Textures`: not read (the PC kept the file's texels; the Vita compresses the maps of the other stages
  by its choice `PORT_VITA_STAGE_MAPS_DXT`).
- Depth: blended ones without writing in all the buckets (bucket 4 too); "≤" for the track and the blended ones,
  "<" for the opaque ones of the cars.

## 9. Transparency of the textures: colour keys and alpha (H)

Read on 21 November 2026 (copy `p2_5`) after the user saw the paddles of the BMW Sauber 2007 (FBMW07) pink in the
port and transparent in the game. `d3dx9_30.dll` (32-bit, the system's) measured as a black box: probe pictures handed
to `D3DXLoadSurfaceFromFileInMemory` and `D3DXLoadSurfaceFromSurface`, surfaces read back; no code of the DLL read.

### 9.1 The stage's flags and key word

- A material stage (`sub_5D1B20`) of a type other than 4, 10, 11 and 14 (the cube maps among them) with the flag
  0x80 asks its texture for the flag 0x200 ("keyed"); the types 4, 10, 11 and 14 never do. The stage also passes its
  key word "w120" (`spec_modeles_voiture` §4.4) to the creation (`sub_5D0FD0`), which keeps **only its alpha byte**
  (word AND 0xFF000000) when the texture is keyed. The installed GMTs store colours in it (0x00FF00FF, 0x00E100FF for
  the FBMW07's `PADDLE.BMP`, white for the RallyWorld's `M3_FUELLVL.BMP`, black for rF3...) with an alpha byte of 0:
  **the colour stored never counts**.
- The same flag 0x80 makes the material's alpha test (`spec_shaders` §6.2: a chroma stage in the drawn level, the
  reference of the level's first stage).

### 9.2 A DDS

- A DDS file is loaded straight into the texture (`sub_5CD150`: the file's format is a DDS, `sub_5EFA50`; then
  `sub_5F3BF0` → `sub_5F2CF0`, `LoadDDSImage`: the stored blocks or rows copied as they are). **No colour key** at
  all, keyed stage or not. Its transparency is its own alpha: DXT1's fourth colour (transparent black when the block's
  first end point is not above the second), DXT3 / DXT5's alpha, the alpha channel of an uncompressed DDS.
- **A cube stage and a 2D file** (read on 28 November 2026, copy `p2_sstrsh`). A stage of type 11 (`CubeMap`) or 14
  makes its texture a **cube** (`sub_5D1B20`: texture flags 0x14, creation flags 0x8001; `sub_5F1BB0` creates it with
  `D3DXCreateCubeTexture`, of the file's size and format: a cube texture is never made DXT by `Compressed Textures`,
  `sub_5D0FD0`), whatever its file. `LoadDDSImage` (`sub_5F2CF0`) copies the file's faces only when the file's kind
  matches the texture's (`D3DXGetImageInfoFromFileInMemory`: a cube file for a cube texture, a 2D one for a 2D
  texture). Otherwise it **fills** the texture with one constant, 0x00FF00FF read as (red 1, green 0, blue 1, alpha 0)
  by the engine's callback `sub_5EFCE0` (`D3DXFillCubeTexture` for a cube, `D3DXFillTexture` for a 2D texture): a 2D
  DDS on a cube stage gives a magenta cube of alpha 0 in an uncompressed format with alpha or a DXT3 / DXT5, magenta
  of alpha 1 in a format without alpha, and transparent black in a DXT1 (its fourth colour where the alpha is under one
  half, §9.4); a cube DDS on a 2D stage the same 2D colour. **H**
- A picture (TGA, BMP, JPEG...) on a cube stage: `sub_5F3BF0` reads it into the surface of face 0 (+X) of each level
  (`D3DXLoadSurfaceFromFileInMemory`, `D3DX_FILTER_NONE`); the five other faces keep the content of the new texture.
  **M** (the face index of the surface getter was read in the call, the content of the other faces not observed).

### 9.3 A picture (TGA, BMP, JPEG...)

Any file that is not a DDS goes through two loads (`sub_5CD150`). A PNG is such a picture (D3DX reads it, measured on 28
November 2026: RGB X8R8G8B8, RGBA A8R8G8B8, grey L8, grey with alpha A8L8, a palette P8, 16-bit grey L16;
`spec_modeles_voiture.md` §5.2):

1. **The picture is read into a source texture of the file's own format** (`D3DXLoadSurfaceFromFileInMemory`,
   `D3DX_FILTER_NONE`, `sub_5F3BF0`), with a colour key only when the texture is keyed: **0xFFFF00FF** (opaque
   magenta), or `alpha byte << 24` (black of that alpha) when the stage key word's alpha byte is not 0. Direct3D reads a
   24-bit TGA or BMP as R8G8B8 (the source texture: X8R8G8B8), a 32-bit TGA as A8R8G8B8 whatever its attribute bits
   (an alpha of 0 everywhere included), a JPEG as X8R8G8B8, and a 32-bit BMP as A8R8G8B8 or X8R8G8B8 by its texels
   (§9.8). The format is the one `D3DXGetImageInfoFromFileInMemory` gives (`sub_5EF800`, the renderer's image
   information, mapped by `sub_603030`; R8G8B8 made X8R8G8B8 by `sub_5CD150`). **H**
2. **Each level of the texture is then copied from that source** (`D3DXLoadSurfaceFromSurface`,
   `D3DX_FILTER_TRIANGLE`, `sub_5F2B70`, §6) with a colour key that the texture's flag 0x200 chooses: **0xFF000000**
   (opaque black) for a keyed texture, **0xFFFF00FF** (opaque magenta) for any other.

What D3DX does with a key (measured): a texel of exactly the key's colour becomes **transparent black** (0x00000000);
the key's alpha is compared only when the source format has an alpha channel (a 24-bit file is keyed by 0x00FF00FF as
by 0xFFFF00FF; in a 32-bit TGA only the texels of alpha 255 match 0xFFFF00FF, a magenta of alpha 0 stays as it is); a
transparent black written into a format without alpha (X8R8G8B8) reads back as opaque black.

So, for a picture, the texels lost are:

- **stage without 0x80**: the opaque magenta texels (0xFF00FF; in a 32-bit TGA only those of alpha 255);
- **stage with 0x80**: the key texels of the first load (magenta, as above) **and the opaque black ones** (0x000000; in
  a 32-bit TGA only those of alpha 255): in a 24-bit file the magenta ones became black at the first load and the copy
  cuts all the black ones; in a 32-bit TGA the copy cuts the opaque black ones beside the magenta already cut.
- The exact colour only: a near magenta (0xFE00FF, 0xE100FF) or a near black (0x010000) is kept.

### 9.4 What the texture keeps

The format of the texture (§6): with `Compressed Textures` (on by default), a picture of at least 16 × 16 once reduced,
in a stage without 0x1 or 0x8000 (neither cube nor render target), becomes DXT1 (24-bit files) or DXT5 (32-bit files,
JPEG): both keep the lost texels transparent (DXT1 takes its fourth colour where the alpha is under 0.5). Otherwise the
texture keeps the file's format: a 32-bit TGA and a 32-bit BMP read A8R8G8B8 (§9.8) keep their alpha, and so does a
24-bit TGA or BMP, whose texture the engine makes A8R8G8B8 (§6: its lost texels transparent black, every other texel
of alpha 1); a 32-bit BMP read X8R8G8B8, a JPEG or an RGB PNG (X8R8G8B8) has no alpha, **its lost texels are opaque
black**. (Corrected on 30 November 2026: this note said "a 24-bit TGA or BMP has no alpha" until then.) The pictures
of the cockpit's needles are such textures (`spec_aiguilles` §2.2: keyed, never DXT).

A 32-bit BMP read A8R8G8B8 keeps its own alpha in the DXT5 of `Compressed Textures` as in the A8R8G8B8 texture without
it: a material that blends it (0x20, 0x40000) or tests it (a chroma stage) draws it transparent where its texels are.

The material then draws them: alpha test (the chroma stage, reference 1, 127, 191...) or blending
(`spec_shaders` §6.2); a texel lost in a material without either is drawn black.

### 9.5 The shader levels

Each level of a material has its own stages (`spec_modeles_voiture` §4.5): the flag 0x80 and the key word are those of
the stage of the level drawn; the texture registry being by name (§2), the first stage that creates a texture sets its
keys for every later user of that name.

### 9.6 Installed files (survey of 21 November 2026, every GMT under `GameData`, every stage of every level, the frames of the animated ones)

- Keyed stages (0x80) on a picture, render targets aside: 79 files in 8 folders (RALLYWORLD4.0 56, rF3 10, Hammer 4,
  FormulaIS 3, AE86_N2 2, Panoz 2, FBMW07 1, the showroom 1), 366 material uses; no track among them (the tracks key
  only DDS files).
- 10 of them hold opaque magenta that the game makes transparent (62 material uses): `PADDLE.BMP` of FBMW07 and of
  rF3 (the paddles behind the steering wheel, 7,168 of 16,384 texels; key word 0x00E100FF in FBMW07), `RPMLED00/01.TGA`
  of rF3 (456 of 1,024) and of Panoz (348), `M3_FUELLVL00/01.BMP` (65,513 and 63,831 of 65,536, key word white) and
  `OVERHEAT200/201.BMP` (4,096 and 3,521 of 4,096) of RALLYWORLD4.0's MoTeC dashes.
- 19 hold opaque black that the game makes transparent too (111 material uses): rF3's `F3_TR_WALL00/01/02.TGA` (the
  hubs of the turning wheels, 324 to 15,311 of 131,072), AE86_N2's `T_LFLARE00/01.TGA` (lens flares, all or mostly
  black), Hammer's `HAM_RTEC_BAR00.TGA` (all black), RALLYWORLD4.0's `MOTECDISP00/01.BMP`, `PUNTO BADGING.TGA`,
  `EMZONE_GROTELES.TGA`, `NODAMAGENISSANSENTRA.TGA`, `182GLOW01.TGA`, `LFGLOW01.TGA` and five others with fewer than
  900 texels each, the showroom's `HOOK.TGA` (9 texels).
- No stage key word with an alpha byte other than 0; no picture of a stage without 0x80 with opaque magenta.
- Keyed stages on a DDS (never keyed): 590 files, 9,005 material uses (fences, windows, wheels, glows...).
- Keyed render targets' source maps (the dials, flag 0x2): 99 pictures in 9 folders; their target's format belongs to
  the gauges (`spec_aiguilles`), not read here.

### 9.7 The port before this reading

- Cars: the stage's colour (0x00RRGGBB) taken as the key, matching only texels of that colour **with alpha 0** (the
  paddles' 0xE100FF matched nothing: pink; `M3_FUELLVL.BMP`'s white neither); opaque black never cut; a keyed DDS
  decoded and keyed too, and a keyed DXT1 / DXT5 without its mips.
- Tracks: every base map picture took the HUD's magenta (red and blue above 250, green under 8: near colours too), the
  RGB kept under alpha 0; the flag 0x80 ignored.

### 9.8 A 32-bit BMP (read and measured on 30 November 2026)

Seen by the user in the port (30 November 2026): the rear badges of Shift Street's Dodge Viper GTS ACR 1999 ("DODGE",
"VIPER GTS") drawn in an opaque grey rectangle, and a flat white square on its rear panel; their material
`BADGE_VIP_E` (`DOD_SRT10_BODYWORK_LODA.GMT`, flags 0x68900823: blended 0x20, double-sided 0x800; blend SRCALPHA /
INVSRCALPHA; `L2DIFFUSET0`) draws `NODAMAGE.BMP` of `Dodge_ViperGTS.mas`, a BMP of 1,024 × 1,024 at 32 bits per texel
(`BITMAPINFOHEADER`, `BI_RGB`) whose fourth bytes are an alpha: 747,190 texels at 0 around the letters, 287,147 at 255.

**The game** (copy `p2_alpha`): the renderer's image information (`sub_5EF800`, method +0x12C of `cubeDirectX`) takes
the width, the height and the format `D3DXGetImageInfoFromFileInMemory` gives, mapped to the engine's format
(`sub_603030`); `sub_5CD150` makes the source texture of that format (R8G8B8 made X8R8G8B8), loads the file into it
(`sub_5F3BF0`) and makes the texture of that format, or DXT5 / DXT1 with `Compressed Textures` (§6), copied level by level
(`sub_5F2B70`). **H**

**D3DX** (`d3dx9_30.dll`, the system's 32-bit copy, measured as a black box: probe files handed to
`D3DXGetImageInfoFromFileInMemory`, then loaded by `D3DXLoadSurfaceFromFileInMemory` into A8R8G8B8 and X8R8G8B8
surfaces of the `D3DPOOL_SCRATCH` and read back; no code of the DLL read):

| 32-bit BMP | format given | texels' alpha in an A8R8G8B8 surface |
|---|---|---|
| `BI_RGB`, every fourth byte 0 (header of 40, 56 or 124 bytes, an alpha mask in the header or not) | X8R8G8B8 | 255 |
| `BI_RGB`, any fourth byte not 0 (one texel at 1 among 255 at 0, all at 128, all at 255, half at 0 and half at 255) | A8R8G8B8 | as stored (the one at 1 stays 1, the others 0) |
| `BI_BITFIELDS`, header of 56, 108 or 124 bytes with the alpha mask 0xFF000000 | A8R8G8B8 | as stored, every fourth byte 0 included |
| `BI_BITFIELDS`, header of 56, 108 or 124 bytes, alpha mask 0 | X8R8G8B8 | 255 |
| `BI_BITFIELDS` after a 40-byte header (three masks after it) | refused (`D3DXERR_INVALIDDATA`) | — |

A 32-bit TGA is A8R8G8B8 whatever its texels (all at 0 included) and its attribute bits (8 or 0); an RGBA PNG is
A8R8G8B8 even when it is opaque everywhere. The keys (§9.3) compare the alpha of an A8R8G8B8 BMP as of a 32-bit TGA:
in `NODAMAGE.BMP` keyed by 0xFF000000, the 874 black texels of alpha 255 become transparent black, the black of alpha 0
stays as it is.

So the game draws `NODAMAGE.BMP` with its alpha (DXT5 with `Compressed Textures`, A8R8G8B8 without), and `BADGE_VIP_E`
blends the letters alone; the white square of the rear panel is a part of the same map opaque only inside a black
circle (the port, once the rule followed, draws a round lock there).

## 10. Uncertainties

1. Exact freeing of a shared texture at the last user (`sub_5D19A0`): M.
2. DXT encoder of D3DX: resolved on 16 November 2026 (measured to the bit, see §6).
3. Objects drawn in "≤" by `sub_605610` (bit 0x8 at +0x16C): not identified (no link with the materials).
4. Meaning of the buckets 2 and 6 ("certain instances", `spec_shaders` §6.4): their brought-forward near plane is noted here,
   the instance that leads to them is not (work item of the SCN keys).
5. The keys of §9 are read in the code and measured on D3DX, not seen in the game: the opaque black cut by a keyed
   picture (rF3's turning wheels, frames `F3_TR_WALL01/02`) is to be checked against the real game (M). The copy of the
   stage key word's alpha byte into the picture's source texture (`sub_5CD150`) is read through a doubtful
   decompilation; no installed file has such a byte (M).

6. What an instance draws when one of its GMTs is lost by a texture (§12.1): not read further than the GMT's load (M).

## 11. Landmarks

| Landmark | Role |
|---|---|
| `sub_5D92A0` | material library: first loaded kept, next one destroyed |
| `sub_5D88D0`, `unk_B24DA0` (+0x2C) | search by name in the global registry of the materials |
| `sub_5DB570`, `sub_5D8B10` | primitive → material of the registry |
| `sub_5DB3E0`, `sub_5D9250`, `sub_5D9010`, `sub_5D8DB0` | letting go of a material, its stages, removing it |
| `sub_589120` | renaming of the 23 generic ones as `<name>_%03d` |
| `sub_5D1B20`, `sub_5D8930`, `sub_5D7840`, `sub_5D7890`, `dword_B24E48` | stage texture, registry by base name |
| `sub_58B0A0`, `sub_5898C0`, `sub_5BDDC0`, `sub_5BDA90` | livery candidates, `<mat>_nnn.dds` |
| `sub_5D0FD0`, `sub_5D0A40` | creation: reduction, automatic compression |
| `sub_4900B0`, `sub_48FA10`, `sub_5C9550`..`sub_5C9580` | start / end of the scene, global options of the textures |
| `sub_603030` | D3DFORMAT → engine format |
| `sub_5EF800` | the renderer's image information: width, height and format of `D3DXGetImageInfoFromFileInMemory` (a DDS's size checked) |
| `sub_602C40`, `sub_600E40`, `sub_5FC700`, `sub_6046A0` | sampler states per stage, bias |
| `sub_6017A0`, `sub_5FF110`, `sub_5FEC20`, `sub_601C50` | buckets, depth writing, states of a material |
| `sub_49BD00` (0x49C3E8) | `Pixel=NoReduceDetail` / `ChromaKey` of the effects |
| `sub_5CD150`, `sub_5EFA50` | a DDS loaded as stored, any other file through a source texture and a copy |
| `sub_5F3BF0`, `sub_5F2CF0` | a level loaded from the file: `D3DXLoadSurfaceFromFileInMemory` (key 0xFFFF00FF or the alpha byte when keyed), `LoadDDSImage` |
| `sub_5F2B70` | the copy of each level: `D3DXLoadSurfaceFromSurface`, key 0xFF000000 (keyed) or 0xFFFF00FF |
| `sub_5D4A10`, `sub_5D86F0`, `sub_5D9830` | a GMT's load: its materials' stages loaded, a failure loses the GMT (§12.1) |
| `sub_5D7AA0` | a material's stages, at most 16 |
| `sub_5D99E0`, `sub_5D5170`, `sub_5E7FD0` | the other callers of `sub_5D1B20` |

## 12. Every file kind the game reads: textures, materials, shaders (read and measured on 5 December 2026)

Read after a tester saw white parts on Shift Street cars (the treads of the Supra MA70, `MARCJZ`: `TOYO_PROXES*.TGA`,
TGA files of type 3, 8-bit grey, which the port refused). Copy `p2_texfmt`; `d3dx9_30.dll` (the system's 32-bit copy)
measured again as a black box: probe files handed to `D3DXGetImageInfoFromFileInMemory`, loaded into surfaces and
textures made as `sub_5CD150` makes them, read back; no code of the DLL read, the probes and their results outside the
repository. Every installed file was classified by its header (the mods of the user's `Mods` folder, read only, and a
clean rFactor; counts below).

### 12.1 The load of a stage's texture, and its failure (H)

- A stage's texture (`sub_5D1B20`) is looked for as its name with `.DDS`, then as its name as written (§2.1); the
  registry by base name (§2) gives an existing one first. A new one is created (`sub_5D0FD0`, `sub_5D0A40`) and loaded
  (`sub_5CD150`). A file not found, or one D3DX refuses, logs "Error loading texture %s for material %s" and the stage
  fails.
- The stages of a GMT's materials are loaded with the GMT (`sub_5D4A10` → `sub_5DB570` → `sub_5D86F0`, one call a
  material). When a stage fails, `sub_5DB570` logs "Error loading global material %s" and gives −1, and the GMT's load
  frees the mesh it read and gives −1 ("Error reading material lib from GMT file %s" is the other failure): **a texture
  not found or refused loses the whole GMT, not only the stage**. **H** for the chain; what the instance draws without
  that GMT (nothing of it) **M**.
- The livery candidates (`sub_5BDA90` → `sub_5D99E0`, §3) go through the same `sub_5D1B20`; a candidate not found is
  passed over. Other callers: `sub_5D5170`, `sub_5E7FD0`.
- A GMT is read only as version `GMOTOR_GMT_2.20` or `GMOTOR_GMT_2.02` (`sub_5D4A10`); a material of more than 16
  stages is refused ("Too many textures stages specified for material", `sub_5D7AA0`). Every installed GMT is 2.20
  (or encrypted 2.20), none has more than 16 stages; two SSTR GMTs too small to hold a header are refused by both.
- Shader files (`spec_shaders`): `.GFX` blocks, `.VSH` / `.PSH` in HLSL (`D3DXCompileShader`) or in assembler
  (`ps.1.1`, some behind `#if` lines; `D3DXAssembleShader`); no other kind is installed, and the port reads them all
  (`hlsl.c`'s preprocessor, `asm.c`).

### 12.2 A DDS (H, D3DX measured)

- The format is the one `D3DXGetImageInfoFromFileInMemory` gives (`sub_5EF800`), mapped to the engine's by
  `sub_603030`. Measured:

| DDS pixel format (masks red / green / blue / alpha) | D3DX | engine |
|---|---|---|
| FourCC DXT1..DXT5 | DXT1..DXT5 | 9..13 |
| 32 bits 0xFF0000 / 0xFF00 / 0xFF, alpha 0xFF000000 or none | A8R8G8B8 / X8R8G8B8 | 8 / 14 |
| 24 bits 0xFF0000 / 0xFF00 / 0xFF | R8G8B8 | 7 |
| 16 bits 565; 555 without or with the alpha 0x8000 | R5G6B5; X1R5G5B5 / A1R5G5B5 | 6; 5 |
| 16 bits 4444 with the alpha 0xF000 | A4R4G4B4 | 3 |
| 32 bits red 0x3FF, blue 0x3FF00000, alpha 0xC0000000 (D3DX's naming) | A2R10G10B10 | 15 |
| X4R4G4B4, R3G3B2, A8R3G3B2, A8B8G8R8, X8B8G8R8, the other 10-bit order, G16R16, L8, L16, A8L8, A4L4, A8, V8U8, FourCC 113 | their own | 255 |
| a palette (P8), an unknown FourCC (RallyWorld's A45Sport `int_digi_tach_bars_alpha_mask.dds`, "U8") | refused | — |

- The texture is made in the DDS's own format (`sub_5CD150`): R8G8B8 made X8R8G8B8, 255 made A8R8G8B8 (the format
  the engine has no D3DFORMAT for: D3DX's own choice, measured). **`Compressed Textures` never applies to a DDS** (§6:
  the file's format is kept; an uncompressed DDS stays uncompressed). Its levels are those stored, reduced as in §4.
- `LoadDDSImage` (`sub_5F2CF0`) copies a level of each face: the blocks of a DXT as stored; an uncompressed level row
  by row, **each row of the file (its width times the file's bytes a texel) copied as it is to the start of the
  texture's row**, the rest of the row left as the new texture holds it (zero, measured). So a file whose format the
  texture keeps (A8R8G8B8, X8R8G8B8, R5G6B5, X1R5G5B5 / A1R5G5B5, A4R4G4B4, A2R10G10B10) is read exactly (an X1R5G5B5
  file's unused bit is read as the alpha of the A1R5G5B5 texture; an A2R10G10B10 one's red and blue swapped, D3DX's
  naming); any other one is drawn as its bytes fall: a 24-bit DDS three bytes a texel read four at a time (the texels
  shifted, the row's last quarter black), an L8 or A8 one four texels in a texel, an A8L8 one two, an A8B8G8R8 one red
  and blue swapped. A cube file on a cube stage, a 2D one on a 2D stage, else the filled colour of §9.2.

### 12.3 A picture (TGA, BMP, JPEG, PNG; D3DX measured)

What D3DX gives (then §9.3 for the keys, §6 for the texture):

| File | D3DX | engine |
|---|---|---|
| TGA type 2 / 10 (true colour, RLE): 15 bits; 16 bits; 24; 32 | X1R5G5B5; A1R5G5B5 (the top bit the alpha, whatever the attribute bits); R8G8B8; A8R8G8B8 | 5; 5; 7; 8 |
| TGA type 3 / 11 (grey, RLE): 8 bits only | L8 | 255 |
| TGA type 1 / 9 (colour map, RLE): 8-bit indices, entries of 15, 16, 24 or 32 bits | P8 | 4 |
| BMP 24 bits; 32 bits `BI_RGB` | R8G8B8; A8R8G8B8 / X8R8G8B8 by its texels (§9.8) | 7; 8 / 14 |
| BMP 1, 4, 8 bits (a palette; RLE4, RLE8); 16 bits `BI_RGB` | P8; X1R5G5B5 | 4; 5 |
| BMP `BI_BITFIELDS` with a header of 56 bytes or more: 565, 555, 1555, 4444; 32 bits BGRA / BGRX; RGBA order | R5G6B5, X1R5G5B5, A1R5G5B5, A4R4G4B4; A8R8G8B8 / X8R8G8B8; A8B8G8R8 | 6, 5, 5, 3; 8 / 14; 255 |
| JPEG (baseline, progressive); grey | X8R8G8B8; L8 | 14; 255 |
| PNG RGB; RGBA; palette; grey; grey with alpha; 16-bit grey | X8R8G8B8; A8R8G8B8; P8; L8; A8L8; L16 | 14; 8; 4; 255 |
| PPM; PFM, Radiance HDR | X8R8G8B8; A32B32G32R32F | 14; 255 |
| refused | TGA of other types or depths (8-bit true colour, 16-bit grey, a type 1 / 9 without a map or with 16-bit indices), BMP of 2 or 64 bits, `BI_BITFIELDS` after a 40-byte header, a CMYK JPEG, GIF, PSD, a file cut short | — |

- Reading (measured): a TGA's ID field and a colour map before true-colour texels are passed over; its right-to-left
  and top-origin bits are honoured; a colour map's first index is honoured; an RLE file stored top row first whose
  packet crosses the end of a row is refused (bottom row first, it is read across). A BMP's core header (12 bytes) is
  read; its palette's count (`biClrUsed`) is honoured, its entries opaque; RLE texels a packet leaves are index 0. A
  file whose texels are cut short is refused (D3DX's information answers, its load does not).
- The texture without `Compressed Textures`: the source format, except R8G8B8 (7), P8 (4) and 255, made A8R8G8B8
  (§6); A1R5G5B5 (any 16-bit file, X1R5G5B5 included), A4R4G4B4, R5G6B5, X8R8G8B8 kept. It has an alpha channel unless
  it is X8R8G8B8 or R5G6B5: a 24-bit file's or a grey file's lost texels stay transparent.
- With `Compressed Textures` (§6): DXT5 for the engine formats 3, 8 and 14, DXT1 for every other one (a grey file, a
  palette, a 16-bit one, 255). The DXT encoder reads the source channels at the format's own depth: 5 / 5 / 5 / 1 bits
  for A1R5G5B5, 5 / 6 / 5 for R5G6B5, 4 / 4 / 4 / 4 for A4R4G4B4, 8 for the others (D3DX widens a channel by repeating
  its bits).

### 12.4 Installed files (5 December 2026)

Counts of files by kind, every series (`Mods`: SSTR, RallyWorld, OrF_Historic, F1 2000, Metro, C1 Outer, Bryce, the
showroom; and a clean rFactor): DDS DXT1..DXT5 (cubes and volumes included) 232,644; TGA of types 2 / 10 at
24 or 32 bits 55,506; BMP 24 / 32 bits 11,935; JPEG 5,658; PNG 554. Kinds the port refused before
this reading, all read by D3DX: TGA grey (type 3 and 11) 92 files (SSTR 33, RallyWorld 56, OrF_Historic 3), TGA 16-bit
61, TGA colour map 3, BMP 8-bit 49, BMP 16-bit 17, BMP bit fields 2. Uncompressed DDS: about 6,100 of a format the
texture keeps (exact), and 125 drawn as their bytes fall (24-bit 83 of which 44 cubes, A8B8G8R8 17, L8 14, A8 5,
A8L8 4, G16R16 2). Refused by D3DX and by the port: 58 empty files, 3 unknown headers, the "U8" DDS, PSD 463 and GIF 13
(source files left in the archives). No PPM, PFM or HDR file.

### 12.5 The port before this reading (`main` a25bbdc5)

- Refused: TGA types 1, 3, 9, 11 and 15 / 16-bit, BMP of 1, 4, 8 and 16 bits, bit fields, RLE, core header. The
  stage was drawn without its map (white where the material is lit), and `matsurvey` said "not found".
- An uncompressed DDS read by its masks (exact colours where the game's are garbled), and made DXT by `Compressed
  Textures`.
- A texture not found or refused: the stage without its map, the rest of the GMT drawn (the game loses the GMT,
  §12.1): **still so** after this reading (a decision of the port's owner: see `docs/ROADMAP.md`).
- PPM, PFM and Radiance HDR files, which D3DX reads (§12.3): still refused by the port; no installed file is one.
