# Shared files, file search, car textures

Behaviour note (clean-room) read in the exe on 12 November 2026, on the `IDA` copy. The addresses are only
landmarks. Nothing in this text copies the code: it describes what the game does.

## 1. References of a VEH (`sub_476440`, called by the VEH reader `sub_47D9D0`)

Each file named by a `.veh` is resolved once, when the list of vehicles is loaded:
`HDVehicle` (default `.HDV`), `Graphics` and `Spinner` (`.GEN`), `Cockpit` and `Upgrades` (`.INI`), the `.SFX`, the
camera (`.CAM`, `default.cam` if the key is missing), the `.TGA` icon.

- If the name has no dot, the default extension is added.
- The name is looked for as it is (it may contain a relative path, for example `rF3\rF3.gen`) in the VEH's
  folder, then in each parent folder, going up **to the `VehiclesDir` folder included** (the test is on the
  length of the path: it stops as soon as the folder becomes shorter than `VehiclesDir`).
- Nothing else: no search of the base name alone, no folder above `VehiclesDir`.
- A `Spinner` not found falls back on the GEN of `Graphics` (message "Could not find special spinner GEN file").
- If an important reference is missing (HDV, GEN, CAM…), the vehicle is not used.

## 1.1 Files named by the HDV (survey of 13 November 2026)

Landmarks: check of the references at the scan `sub_478300` (HDV) and `sub_478080` (MAS of the GEN), called by the
VEH reader `sub_47D9D0`; scan of the VEHs `sub_47E8E0`; reading of the HDV of a car in a session `sub_5AB930`
(engine `sub_5AAD90`); register of the tyres `sub_585510`, `sub_584DD0`, `sub_584CC0`; search of a name
`sub_476440` (that of §1); recursive list of files `sub_60E1C0`.

### 1.1.1 Two moments, two rules

1. **At the scan of the VEHs** (loading of the mod, `sub_4636A0`, called by the rFm loader `sub_4654D0`): the
   **base** HDV (the file, without the `HDV=` lines of the upgrades) is read again line by line and each file it
   names must **exist**. Nothing is loaded here. (H)
2. **When a car is loaded** (session): the HDV merged with the upgrades is written into a temporary file
   `~temp.hdv` then read; each file is searched for again, starting from the folder of the **HDV found at the
   scan** (not of the temporary file, not of the VEH). The tyre follows another rule (§1.1.3). (H)

### 1.1.2 Engine, gearbox, damage, PM: going up from the HDV's folder

Same search as the VEH's references (§1), with another starting point: the name as it is in the HDV's folder,
then in each parent, **up to `VehiclesDir` included**. Nothing else: neither the VEH's folder, nor the rest of the tree,
nor an indexed list, nor the base name alone. The nearest folder wins; a copy of the same name in another
branch is never seen. A path that designates a folder is not taken. (H)

| Key (read in any section) | Default ext. | At the scan (base HDV) | In a session (merged HDV) |
|---|---|---|---|
| `DamageFile` | `.INI` | must exist | going up; read if it is found |
| `TireBrand` | `.TBC` | must exist (going up) | **register by name** (§1.1.3) |
| `PhysicalModelFile` | `.PM` | must exist | going up; path kept if it is found |
| `GearFile` | `.INI` | must exist | going up; read if it is found |
| `Normal` | `.INI` | must exist | going up; read if it is the engine in service |
| `RestrictorPlate` | `.INI` | must exist | likewise (plate of the GDB) |

- **Scan** (`sub_478300`): each line of the file goes through the game's line reader (key without case, `//` outside
  quotes, capitals outside quotes). The key must be stuck to the `=`: `GearFile = x` is not recognised, and a
  value that starts with a space keeps this space. An empty value is not a line. All the lines are
  checked, whatever their section; the check stops at the first file not found. An HDV already carried
  by an accepted vehicle is not checked again. (H)
- **Session**: the lines are taken in the order of the merged HDV. For `GearFile`, `DamageFile`,
  `PhysicalModelFile`, `Normal` and `RestrictorPlate`, a line whose file is not found is ignored; the
  file kept is therefore **the last one found**. An upgrade that names a missing file keeps the file of the base
  HDV (trace message "Could not find"). The `Normal` and `RestrictorPlate` lines are both searched
  for; only that of the current mode (plate of the GDB) is loaded. (H)

### 1.1.3 Tyres: register of the TBCs, by name

- **Building** (`sub_585510`, when the mod is loaded, before the scan of the VEHs): all the `*.tbc` under `VehiclesDir`,
  subfolders included, are read and entered in a list. Order of the list (`sub_60E1C0`): in each folder,
  first its subfolders (order of the system, recursively), then its own files (order of the system). The
  first file is read twice (without effect). (H)
- **Name** of a TBC in the register: the file name without folder, at most about 63 characters, cut at its
  **last dot**, in capitals. No check of duplicates: two files of the same name are both entered.
  (H; M for the exact bound of 63)
- **Search** (`sub_584CC0`): the value of the last `TireBrand` line of the merged HDV (replaced by
  `TireBrandOverride` of the GDB if it exists) is cut at its last dot (a leading dot does not count), then
  compared without case with the names of the register, in order: **the first one wins**. The HDV's folder plays no role;
  a TBC stored anywhere under `VehiclesDir` is found; a value that carries a folder (`Pneus\X.tbc`) never finds
  anything. (H)
- **Not found**: traces "Non-existent tire brand "%s"" and "*.hdv file references unknown tire compound "%s"";
  the car is not refused, its brand pointer stays empty (`sub_57F6F0`). What follows (the maker's tyres or
  a crash) was not followed. (M)
- Consequence: the TBC of the base HDV must be findable **by going up** (otherwise the car is ruled out at the scan,
  §1.1.6), but the data read are those of the **first copy of the register** carrying this name, which may be another
  file.

### 1.1.4 Default extension

`sub_476440` adds the extension when the name contains **no dot**, wherever it is (folder included). A name that
contains a dot is taken as it is, even if it ends with another extension. The extension added is in capitals
(without effect on a system without case). (H)

| File | Ext. | File | Ext. |
|---|---|---|---|
| `HDVehicle` | `.HDV` | `DamageFile`, `GearFile`, `Normal`, `RestrictorPlate` | `.INI` |
| `Graphics`, `Spinner` | `.GEN` | `TireBrand` (scan) | `.TBC` |
| `Cameras` (default `default.cam`) | `.CAM` | `PhysicalModelFile` | `.PM` |
| `HeadPhysics`, `Upgrades`, `Cockpit` | `.INI` | `MASFile` of a GEN (scan) | `.MAS` |
| `Sounds` | `.SFX` | icon | `.TGA` |

Examples: `Normal=A7_engineT` → `A7_engineT.INI`; `PhysicalModelFile=GTONE` → `GTONE.PM`;
`Normal=Engine\AE86_N1_Engine.ini` as it is; `TireBrand=RAID` → `RAID.TBC` for going up and `RAID` for the
register; a name like `V8.v2` or `Mod.1\engine` receives nothing. In a session, `TireBrand` receives no extension:
it is removed (§1.1.3).

### 1.1.5 File not found: messages

No dialog box: only trace lines (trace level ≥ 1). At the scan: "Could not find %s" (name
with extension, only the first one missing of the HDV; nothing for an empty name), "May have failed to find HDV
references for %s", "Couldn't find cam file or load cam file %s for vehicle %s" (written also when the HDV or its
references are missing), "Not using vehicle %s because one or more important references could not be found", then
"Did not add vehicle %s (either because it did not pass filter or error)". No default value is
substituted at the scan: the VEH is ruled out. (H)

### 1.1.6 Catalogue: which VEHs enter the list

Scan `sub_47E8E0`: all the `*.veh` under `VehiclesDir`, subfolders included, in the order of §1.1.3. For each one:

1. file name (with `.veh`) of more than **23 characters**: ruled out ("exceeds the maximum length");
2. file name equal, without case, to that of a vehicle **already accepted**: ruled out ("matches an existing
   vehicle"); a VEH ruled out earlier does not count;
3. reading of the VEH (`sub_47D9D0`): class filter of the rFm (`Vehicle Filter`), then the references:

| Must be found (otherwise VEH ruled out) | Optional |
|---|---|
| `HDVehicle` and each file of its HDV (§1.1.2) | `Spinner` (falls back on `Graphics`) |
| `Cameras`, or `default.cam`; the file must open (M) | `Upgrades`, `Cockpit` |
| `HeadPhysics` | `.TGA` icon |
| `Sounds` | |
| `Graphics`, and each `MASFile` of this GEN, searched for by going up from the GEN's folder (`.MAS`); once per GEN | |

4. a VEH ruled out enters **no** list (cars, opponents, showroom, career). (H)

A VEH without `HDVehicle` (empty file, or only comments) has an empty HDV name: the search fails at
once, the VEH is ruled out (these VEHs have no `HeadPhysics`, `Sounds` or `Graphics` either). A VEH whose HDV is
not found is ruled out likewise. (H)

### 1.1.7 Check values (installed files, 13 November 2026)

Simulation script outside the repository, which applies the rules above (line reader, order of the scan, going up,
register) to `GameData\Vehicles` (`VehiclesDir` by default, no rFm moves it):

- **2,584 VEHs listed, 2,565 accepted, 19 ruled out**:

| VEHs ruled out | Count | Cause (first one missing for the HDVs) |
|---|---|---|
| `ROC\LADAREVO\Teams\LADAREVO_01` to `_09` | 9 | `TireBrand=radsr3_ruedas.tbc`; also `radsr3_Susp.pm`, `radsr3_engine.ini`, `radsr3_Gears.ini` |
| `GrA7\MeganeRS\Teams\MeganeRS_01` to `_04` | 4 | `TireBrand=R5GTT_TIRE.tbc` |
| `GrB\Lancia037\TEAMS\L037_01`, `L037_02`; `S2000\MINIS2000\Teams\MINIS2000_01` | 3 | no `HDVehicle` (nor `HeadPhysics`, `Sounds`, `Graphics`) |
| `R4\leona7\teams\LeonGR_07` | 1 | `HDVehicle=FISICALeonGRN.hdv` (also its CAM and its GEN) |
| `WRC1.6\MINIWRC2\Teams\MINIWRC2_05` | 1 | `Cameras=MINIWRC_cam.cam`, stored in the neighbouring folder `WRC1.6\MINIWRC` (the 4 other VEHs have `MINIWRC2_cam.cam`) |
| `ROC\LEGACY\Teams\LEGACY_01` | 1 | same name as `GrA8\Legacy\teams\Legacy_01.veh`, accepted before (`GrA8` is listed before `ROC`) |

  RALLYWORLD 4.0 series (filter `OR: RW`): 16 of these VEHs carry the class `RW` (the three without an HDV have no
  class): **2,193 → 2,177** cars shown. No VEH name goes beyond 23 characters (the longest has 23).
  No `MASFile` of a GEN, no `HeadPhysics`, no `Sounds` is missing elsewhere. None of the keys of the table is
  written with a space before the `=`.
- **TBC**: 249 files, 235 names, 8 names in several copies (`RAID`: `BAJA` and `RAID`; `PROTORWD_RWD` and
  `RUEDAS_PROTORWD_ RWD`: `F2000\BeatleF` and `F2000\SBeatleF`; `HILLCLIMB4X4_TIRES`, `HILLCLIMBGRA2_TIRES`,
  `HILLCLIMBGT_TIRES`: `Hillclimb`, `ROC`, `ROC2`, `ROC3`; `WRANGLER`: `RAID\WRANGLER` and `RAID\WranglerC`;
  `HGT_DUNLOP`: `ROC` and `ROC3`). Among the accepted HDVs, 531 read the file that going up would give and 116
  another copy (the register takes `Hillclimb\…` for the cars of `ROC`, `ROC2`, `ROC3`, `BAJA\raid.tbc` for
  those of `RAID`…): **all these copies are identical to the byte**, no difference of data today.
- **`HDV=` lines of the upgrades**: engine, gearbox and PM named (12 distinct lines): all found by going up.
  TBC: 365 found by both rules; **4 found only by the register**: `R2_GRAVEL.tbc` (stored in
  `R2`) for `GrA6\AE86`, `GrA6\EscortRS1600`, `GrA6\fiestaXR2`, and `MININ2TIERRA.tbc` (stored in `S1600\MININ2`)
  for `N2\SEATLEONSC`; **3 not found anywhere** (empty brand in a session): `H306GRA7_GRAVEL.tbc` for
  `GrA7\306A7` (the file is called `306grA7_GRAVEL.tbc`), `gomas_tierra_WRC.tbc` for `GrA8\sierra4x4` and
  `GrB\GTO`.

### 1.1.8 The reported cases

- **ROC/LADAREVO** (9 VEHs): the HDV is found (`ROC\LADAREVO\LADAREVO.hdv`); `Damage.ini` is found in
  `RALLYWORLD4.0`; `radsr3_ruedas.tbc` is neither in `ROC\LADAREVO`, nor in `ROC`, nor in `RALLYWORLD4.0`, nor in
  `Vehicles` (it is in `Hillclimb\RadSR3`). The check stops there: **ruled out at the scan, absent from the lists of the
  real game**. The register knows `RADSR3_RUEDAS`, but it serves only in a session, never reached. (H)
- **GrA7/MeganeRS** (4 VEHs): `R5GTT_TIRE.tbc` is in `GrA7\R5GTT`, outside the path `GrA7\MeganeRS` → `GrA7` →
  `RALLYWORLD4.0` → `Vehicles`: **ruled out at the scan** (the rest, `A7_*` and `DAMAGE.ini`, is found). (H)
- **R4/leona7/LeonGR_07**: `FISICALeonGRN.hdv` is in `R4\LeonGRN`, outside the path `R4\leona7\teams` →
  `R4\leona7` → `R4` → `RALLYWORLD4.0` → `Vehicles`: **ruled out at the scan**. (H)

### 1.1.9 Differences of the port (reading of the code of 13 November 2026)

- `physics.c` `find_from_hdv`: `walk_find` from the HDV's folder (8 levels, without the `VehiclesDir` bound, then the
  base name alone), then from the VEH's folder. The game: `veh_ref_find` from the HDV's folder only.
- `physics.c` `name_with_ext`: adds the extension when the name does not end with it. The game: when it has no
  dot (same result for all the installed files).
- `physics.c`: the TBC is searched for by going up; the game takes it in the register (§1.1.3). An upgrade line
  that names a missing gearbox, engine, PM or damage makes the port lose the file; the game keeps the last one
  found.
- `physics.c` `veh_hdv_merged` (`HDVehicle`, `Upgrades`) and `load_head` (`HeadPhysics`) go through `walk_find`, without
  a default extension; the game: `veh_ref_find` from the VEH's folder (`.HDV`, `.INI`).
- `content.c`: the catalogue shows all the readable VEHs; neither references, nor length of the name, nor duplicate name; its
  walk handles a subfolder where it meets it, the game handles them before the files of the folder.

## 2. Scene file: SearchPath, MASFile, search of a file

The track (`.SCN`) and each car (its GEN, rewritten into a temporary file `VehGenN.scn`, see
`spec_cameras.md` §5.2.3) are loaded by the same scene reader (`sub_5E0FF0` → `sub_5E0AF0`).

The file manager has two sets of lists: "permanent" lists and "scene" lists. While a
scene file is loaded (without the flag 0x200), an indicator switches to "scene":

- each `SearchPath=` line adds a folder to the scene list (`sub_5CA540`), in the order of the file;
- each `MASFile=` line opens the archive and adds it to the scene list of the MAS (`sub_5D0470`), in order;
- the permanent lists are **not** consulted;
- at the end of the file (except with the flag 0x4000000, which neither the track nor the cars use), the two scene lists
  are emptied and the MAS closed again. Each car and the track therefore have **their own window**: the MAS of one car
  do not serve another car nor the track.

A line acts only from the place where it is: a `MeshFile` is searched for only in the folders and MAS
declared before it (in the installed GENs and SCNs, these lines are all at the top).

### 2.1 SearchPath (`sub_5CA540`)

- The value (tokens already replaced for a GEN: `<VEHDIR>` = `VehiclesDir`, relative to the game's folder) is first
  taken relative to the game's folder. If this folder does not exist, it is taken relative to the "base folder" of the
  moment. `.` designates the base folder.
- For a track, the base folder is `TracksDir` (`GameData\Locations\`): `SearchPath=Brianza` designates
  `GameData\Locations\Brianza`.
- For the showroom, `vview.scn` is copied at the top of the spinner's GEN; its `SearchPath=.` and its
  `MASFile=Showroom.MAS` are relative to `VehiclesDir`.
- A final slash is removed. A folder that does not exist, or is already in the list, is ignored.

### 2.2 MASFile (`sub_5CFB00`)

The name is opened relative to the game's folder, otherwise relative to each SearchPath of the list, in order. The first
that exists wins. Otherwise: "Could not locate MAS file", the line is ignored.

Reading of the value (14 November 2026, `sub_5E0AF0` → `sub_5DDD60`, `sub_5DD9F0`, `sub_5DDA60`, `sub_5DDB10`):
- a line that carries only one `=` takes the whole rest of the line, blanks included: `MASFile=Hillclimb\Ferrari 575\575.MAS`
  (RallyWorld 4.0 has about twenty of them);
- a line of several keys takes the word that follows the key, up to the first blank;
- the value is then cut at the `(` and `,` (first value) and at the first `)`, and put in capitals.
- These rules are the scene reader's: they hold for a track's SCN as for a car's GEN (folders with blanks:
  `SearchPath=Era Del Cardon\LasVallas` of RallyWorld, `World Circuits - Endurance 24H\LagunaSeca`).
- `SearchPath=` always takes the rest of the line up to a quotation mark (`sub_5DDB60`). A `..` segment goes up one
  folder, like any Windows path: `SearchPath=<TEAMDIR>..\` (Subaru Impreza '03 of RallyWorld) designates the folder
  of the car, above that of the team.

### 2.3 Search of a file (`sub_5DE270`)

For a name asked for (mesh, texture…):

1. the name as it is, relative to the game's folder;
2. each SearchPath of the window, in order: `<folder>\<name>`;
3. each MAS of the window, in order; in a MAS, the **base name** (after the last `\`) is compared with
   each entry, without regard to case (`sub_5CF9B0`);
4. otherwise "Could not locate file".

The folders therefore come **before** the MAS. There is no going up through the folders and no search elsewhere.

**The name's bytes and their case** (read on 27 November 2026, exe 1.255). The name asked for is copied (767 bytes at
most, `sub_5C9190`) and put in capitals by the C library's `_strupr`; the steps then compare it so:

- **The C library's locale.** `_strupr` and `_stricmp` follow `LC_CTYPE`. The game sets it only from a dictionary's
  `__OSC_LOCALE_STRING` (`setlocale(LC_CTYPE, ...)`, `sub_51EB00`), which no installed `.dic` gives: the locale stays
  "C", where `_strupr` changes the letters a to z only and `_stricmp` (`__ascii_stricmp`) compares the letters A to Z
  without case and every other byte as it is. A byte above 127 is neither changed nor folded.
- **Steps 1 and 2, a loose file.** The capitals are handed to `fopen`, which opens the file through Windows' ANSI calls:
  Windows reads the bytes in the system's ANSI code page (the exe never calls `SetFileApisToOEM`; page 1252 on a
  Western Windows) and the file system compares the names without case for every letter it knows (the upcase tables of
  NTFS and FAT): `LüFTUNGSGITTER.DDS` opens a loose `lüftungsgitter.dds` or `LÜFTUNGSGITTER.DDS` alike.
- **Step 3, a MAS member** (`sub_5CF9B0`): the part after the last `\`, put in capitals, is compared by `_stricmp`
  with each record's name (§2.4). In the C locale `LüFTUNGSGITTER.DDS` (0xFC "ü") finds the member `lüftungsgitter.dds`
  (the same byte, the ASCII letters without case); it would not find `lÜftungsgitter.dds` (0xDC).
- The spotter's script (`sub_548BB0`) looks its files up in the archives it opened by a binary search over their
  records, by `_stricmp` too (`sub_547900`).

### 2.4 Members of a MAS (`sub_5CFB00`, `sub_5CFDF0`)

The header is 16 bytes of signature (`GMOTOR_MAS_2.00` encoded), then 3 words, one of which is the number of entries. Each
directory entry is 256 bytes: a word of flags, the name, then at the end of the entry the position of the member
(counted from the end of the directory), its uncompressed size and its stored size. The bit 0x10 of the flags says that
the member is compressed (zlib); without this bit, the member is read as it is, over its uncompressed size.

The name is the record's bytes from its fifth up to the first NUL, whatever they are (`sub_5CFB00` reads the records as
they are; read on 27 November 2026). 16 members of 7 installed MAS hold a byte above 127: F1 2000's safety car's
`lüftungsgitter.dds`, RallyWorld's `fabiacockpìt.gmt` (`FABIAR5.MAS`) and `FABIACOCKPìT.GMT` (`skoda2.MAS`, 0xEC "ì"),
`tex_rücklicht_reuter.dds` (`CALIBRADTM.mas`), `benz_rücklicht.dds` (`MERCEDES95DTM.mas`),
`TIRE_INTERMEDIATECOROLLAWRCç.TGA` (`TOYOTA COROLLA.MAS`) and ten drivers' bodies and helmets of `comun.mas`
(`udo voßhenrich_body.dds`...); no track's.

### 2.5 "Shared" folders

There is no implicit shared folder. `GameData\Shared\` is the `ShadersDir` (shaders of the engine), it does not serve
the meshes or the textures. A mod that stores common files in a `Shared` folder makes them visible through the
`SearchPath=` and `MASFile=` lines of its GENs (or of its SCNs for a track); that is the only rule. The rFm have no
SearchPath and no MASFile; their `ConfigOverrides` may move `VehiclesDir`, which changes `<VEHDIR>`.

`cmaps.mas` is listed by the GENs themselves; the code of the instruments also opens it separately for the cockpit
(`sub_485650`, "Could not load CMAPS.MAS").

## 3. Register of the textures (`sub_5D8930`, `sub_5D2400`, `sub_5D1B20`)

A material texture is first searched for **by its name** (in capitals) in the list of all the textures
already created, all scenes together (track, cars). If it exists, it is reused (reference counter
increased) without reading a file again. Otherwise it is read by the search of §2.3 and added to the register.

Consequences: two cars that have a texture of the same name share the first one loaded (the track is loaded before
the cars, the player before the opponents); the detail reductions of a car loaded later do not
apply to a texture already present.

The capitals are `_strupr`'s (the asked name in `sub_5D8930`; the registered one in `sub_5D0D80`, the file's name after
its last `\`) and the names are compared by `strcmp`: in the C locale (§2.3) only the ASCII letters change, a byte
above 127 must be the same byte (read on 27 November 2026).

## 4. Detail of the opponents' cars (reminder of `spec_cameras.md` §5.2)

- GEN: player's car → `Player Detail` and `<DASHHIGH>`; other car → `Opponent Detail` and `<DASHLOW>`.
- Textures created while the car is loaded: n = 3 − level (Texture Override if it is ≥ 0), and up to n mips are
  skipped as long as width > 16, height > 16 and more than one mip remains.
- The game draws all the textures with their mip chain (filter of "Texture Filter").

## 5. What the port did (build e4809e6) and why a checkerboard

- GEN: only the `MASFile` were read (8 at most), searched for by going up from the VEH's folder (8 levels, then
  the base name alone); the `SearchPath` were ignored; `cmaps.mas` was added; a file absent from the MAS was
  searched for as a loose file by going up from the VEH's folder. A `MASFile` relative to a SearchPath that is not a parent
  of the VEH (`SearchPath=<VEHDIR>Mod\Shared` + `MASFile=common.mas`) was not found.
- Track: MAS before folders; SearchPath relative to `Locations` only; MAS also searched for by going up from the
  SCN.
- DXT textures: only the base level is sent (vitaGL does not take compressed mips). The repeated textures of fine
  pattern (carbon `CFIBER.DDS` ×12 on the Formula IS, `CARBFBD.DDS` ×18 on the F1 BMW, grille `GRILLE.DDS` ×20 and
  `SILVERPOWDERCOAT.DDS` ×20–30 on the rTrainer) are therefore sampled without mips: seen from afar (the AIs), they
  give a checkerboard or a moiré instead of the mean grey that the game's mips give.
- Beyond 4 different opponent GENs, an AI was drawn with the player's mesh and its own livery
  (UV coordinates of another car).
- The CPU decoding of the reduced mip of the liveries handled the DXT3/DXT5 colour blocks as DXT1 when c0 ≤ c1 (black
  texels: 15 % of the blocks of `form_01.dds`).
