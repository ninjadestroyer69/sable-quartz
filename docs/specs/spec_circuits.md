# Clean-room specification — Tracks: scene, materials, moving and destructible objects (rFactor 1.255)

12 November 2026. Note prepared to port "exactly like the game" what rFactor loads of a track: the SCN file, the part of the GDB that concerns the track, the TDF materials, and the free objects (cones, posts, signs, detached parts).

**Sources.**
- `rFactor.exe` 1.255, private copy `p2_tracks/rf.i64`. Queries `p2_tracks/q.py`, raw outputs `p2_tracks/o1.txt` to `o39.txt`. Read for the behaviour only.
- Player's files, read without modification: the 37 SCN of `GameData\Locations`, `terrain.tdf` and the 9 track TDF, `Brianza_JR.gdb`, `Orchard_Lake_Oval.gdb`, `Brianza_JR.AIW`, the SFX of the cars, the GMT of the collision meshes (read in memory, nothing is extracted).
- Local counting scripts (not delivered) in the session's temporary folder: inventory of the SCN keys, moving objects per track, materials of the collision meshes matched with the TDF, instances loaded per level of detail, VisGroups per session.
- Port: `game/track.c`, `track.h`, `spin.c`, `sound.c`, `race.c`, `docs/PORTING.md`, read only.

**Notes cited, not redone here.** `spec_collisions_joueur.md` (§3 triangles tested, §11 effects of the track contact, §12 objects), `spec_contact.md` (§5.4, §10), `spec_pneu_joueur.md` (§3.14, §4.1), `spec_physique_inventaire.md` (§4.13.19), `spec_shared.md` (search window of a scene), `spec_perf.md` (mirror, `Rearview Cull`, LOD, `Auto Detail Framerate`), `spec_cameras.md` (`.cam` file), `spec_replay.md`. The drawing (shaders, blends, shadows) is described by `spec_shaders.md`; here only the reading is described.

**Conventions.** "Pass" = general pass at 40 Hz (every 9 steps of 1/360 s). The `sub_XXXXXX`, addresses and offsets are search landmarks, not code to copy. Sessions: 0 test day, 1 to 4 practice, 5 qualifying, 6 warm-up, 7 race.

---

## 0. What to remember

1. **The SCN is read line by line.** The keys are case-insensitive and the values are put in capitals. `CollTarget=TRUE` (a line of `Lienz_RHC`) is therefore worth `CollTarget=True`. The port compares case-sensitive strings.
2. **`Moveable=True` changes everything for the collision.** A moving instance never enters the list of the track's fixed surfaces. If its name begins with `CONE`, `POST`, `SIGN`, `WHEEL`, `WING` or `PART`, it becomes a **free object**, with its physics. Otherwise it has **no collision**. The port ignores `Moveable`: the 26 cones and the 6 signs of Brianza_JR are **fixed walls** in it.
3. **Free objects**: rigid bodies that sleep as long as nothing touches them. A hit wakes them. They are integrated at 40 Hz (two half-steps of 12.5 ms), with gravity, drag, spring-damper-friction contact with the ground. They go back to sleep when they are almost still.
   - After `Debris Removal` seconds stopped (PLR, 30 s by default), an object stopped **on the road** is removed. An object stopped in the grass stays.
   - At **each new session**, all the objects of the track come back to their original place.
4. **Objects present on the installed tracks**: 742 cones, 408 posts, 570 signs, no `WHEEL`, `WING` nor `PART` placed on a track. Brianza_JR: 26 cones and 6 signs. Orchard Lake: no free object (only two score towers that turn).
5. **VisGroups at the loading**: the `Track Detail` level removes the bits 1, 2, 4, 8 and 16 as the port already does.
   **VisGroups during play**: the game also hides instances **according to the session** (bits 64, 128, 256, 4096) and **according to day or night** (bits 512 and 1024). The port knows only bit 32 of the mirror. At Brianza_JR in detail 3, 75 instances (pit boxes, crowd, tents) are hidden in practice and 52 in qualifying.
6. **`ROTATE…` instances**: a moving instance whose name contains `ROTATE` turns on itself. The name gives the axis, the speed in rpm, the angle and the pause (`RotateY10_ScrTwr01`: axis Y, 10 rpm). The port leaves them still.
7. **Lighting**: the SCN only gives the starting lighting. The game's weather module then replaces the ambient, the colour and the direction of the sun and the colour of the fog. It takes them from the keys of the GDB (`Day…RGB`, `Sunrise…RGB`, `SkyBlendSunAngles`, latitude, date, time of the session). The port keeps the values of the SCN.
8. **TDF**: each material of the scene gets the first `[FEEDBACK]` block (order of the file) one of whose `Materials` prefixes begins its name, like the port.
   - The block also gives three **sounds** (rolling, sliding, hit) and **effects** (`Reaction=`).
   - `SINK` has only one reader: the **ground height of the free objects** (height of the triangle + `SINK` + 2 cm).
   - The tyre wall of Brianza has no `Sound=`, but `InsideColl` and `OutsideColl` (sound of a hay bale). The port gives it the sound of a hard wall.
9. **Weather of the GDB**: the game takes the `Weather` block **of the session** (with a fallback), not the first value of the file. At Orchard Lake, the race is at 28 °C of air and 32 °C of track; the port takes 30 and 36 (those of practice 1).
10. **Replay**: each waking and each stop of an object is a replay event (class 0, types 0 to 5). At playback, the object starts again from the recorded state and the physics replays it. `spec_replay.md` attributed these types to the camera director: to be corrected.

---

## 1. SCN file

### 1.1 Reader (`sub_5DE5A0`, `sub_5DD7A0`, `sub_5DDD60`, `sub_5DDB10`)

- The file is read **one line at a time**. Each line is cleaned:
  - the leading blanks, the carriage return, the `//` comment and the trailing blanks are removed;
  - a blank or comment line is skipped;
  - a line that ends with `}` (or with a blank after the cleaning) closes the current block;
  - the **key names** are put in capitals; a value between quotes is kept as it is;
  - the blanks after a comma or doubled are removed.
- A `{` line carries no key: it is read as a line without meaning. The keys of a block are therefore on the lines between `Instance=…` (or `View=`, `Light=`) and the `}` line that closes it.
- Search for a key in a line:
  - line with a single `=`: the key must be at the head;
  - several keys: pairs `KEY=value` separated by blanks, comparison without case.
- Reading of a value: split on `(` and `,`, each piece **put in capitals** and cut at the `)`. The tests `TRUE`, `FALSE`, `STATIC`, `DYNAMIC`, `LINEAR`, `DIRECTIONAL`… are therefore made without regard to case. The numbers are read as integers (`VisGroups`, colours) or floats (`FOV`, `LODIn`…).
- The first line `CUBEASF` of the 37 SCN has no `=`: it is ignored.

### 1.2 Keys of the scene (outside a block, `sub_5E0AF0`)

| Key | Reading | Effect | Installed tracks |
|---|---|---|---|
| `IncludeFile` | name | reads another scene file at this place | none |
| `SearchPath`, `MASFile` | path | search window of the scene (`spec_shared.md` §2) | all |
| `GroupMethod` | `DYNAMIC` or `LINKSINGLE` | grouping flag of the instances for the engine (0x2000 or 0x1000); drawing only | 27 `Dynamic`, 10 `LinkSingle` |
| `AmbientColor` | 3 integers 0–255 | **starting** ambient colour (§2.2) | all |
| `FogMode` | `LINEAR`, `EXP`, `EXP2` | fog mode | 33 `LINEAR` |
| `FogColor`, `FogIn`, `FogOut`, `FogDensity` | colour; floats | **starting** fog (§2.2) | 33 |
| `ReflectPlane` | 4 floats | reflection plane of the scene | none |
| `MaxShadowRange` | float | range of the shadows (drawing) | 6 (350 m) |
| `View=` | block | view (§1.3) | `mainview` and `rearview` in the 37 |
| `Group=` | block | group of instances (`TYPE` `STORAGE` or `INSTANCE`, `INSTANCE`, `LIGHT`, `LINK`, `ADJACENT`) | none |
| `Instance=` | block | instance (§1.4) | 18,003 in total |
| `Light=` | block | light (§1.5) | 759 |
| `ReflectionMapper=` | block | reflection map (`TYPE` `PLANAR`/`SPHERICAL`/`CUBIC`, `TEXTURESIZE`, `UPDATERATE`, `STATICSWITCH`, `TRACKINGINS`, then `REFLECTOR` lines) | no track |

An error in a block stops the reading of the scene.

### 1.3 Block `View` (`sub_5DE600`)

- Keys read: `View` (child view, nested), `Pos`, `Orient`, `Dir`, `FOV` (two angles in degrees, horizontal then vertical), `Color` (default 72, 72, 72), `ClipPlanes` (near, far), `Size` and `Center` (a value ≤ 1 is a fraction of the screen, else pixels), `Clear`, `BGMap`, `SeparateSurface`.
- The 37 SCN have `mainview` with a child view `rearview`. 20 mirrors have `Size=(1024, 64)` and `Center=(512, 32)`, in pixels.
- What really counts for the track: `spec_cameras.md` and `spec_perf.md` (the LOD comes from the `.cam`; the far plane from the track's `.cam` for a track camera, from `mainview`'s `ClipPlanes` for every vehicle camera, `spec_reglages` §4.1; the view `rearview` gives the planes of the mirror). Nothing new here.

### 1.4 Block `Instance` (`sub_5DFD30`)

An instance holds lines of two sorts. A line that contains `MeshFile=` creates a mesh; its other keys set **this mesh**. Any other line sets **the instance**.

**Instance line** (without `MeshFile`):

| Key | Effect |
|---|---|
| `VisGroups=(n)` | read as soon as it is met. If n has a bit absent from the loading mask (§1.6), the instance **and its whole block** (children included) are skipped and destroyed. Otherwise n is kept for the run-time mask |
| `Instance=` | child instance (recursive) |
| `Light=` | light attached to the instance |
| `Projector=` | projector (headlights of the cars; no track) |
| `Pos`, `Orient` | position and orientation of the instance |
| `Moveable` | `TRUE`: "moving" flag (0x100000) of the instance |
| `Stamp`, `Billboard` | `TRUE`: "moving" flag plus a flag of its own (no track) |
| `Render` | `FALSE`: the instance is not drawn (flag 0x40000) |
| `ReflectPlane`, `Planes` | reflection plane; number of clipping planes (default 6) |
| `Special1`, `Special2` | an integer value stored in the instance (Lienz: `Special2=(1)` on 25 `CrowdRegion`, invisible) |
| `Actor`, `Response` | response to the events (triggers, §1.7) |

`Change=False` (98 lines, on the triggers) is read by nobody.

**`MeshFile` line**:

| Key | Effect on the mesh |
|---|---|
| `MeshFile` | loads the GMT through the scene's search window |
| `LODIn`, `LODOut` | distances of the LOD (§1.5 of the note, chain); **no track SCN uses them** |
| `ZBias` | depth bias |
| `Visible`, `Render` | `FALSE`: mesh hidden (flag 0x1000000), it stays loaded and keeps its collision |
| `Deformable` | `TRUE`: modifiable vertices (deformation); no track |
| `HATTarget` | `TRUE`: **ground** mesh (height under the tyres and the body points), flag 0x400000 |
| `CollTarget` | `TRUE`: **collision** mesh, flag 0x100000 |
| `SphereTarget` | `TRUE`: collision by sphere; no track |
| `ZBuffer` | `FALSE`: drawn without a depth buffer |
| `ShadowCaster=(mode, kind, w, h)` | see below |
| `ShadowObject=(mode, kind, w, h)` | see below |
| `ShadowReceiver` | `TRUE` and shadows active: the mesh receives the shadows |
| `Reflect` | `TRUE`: mesh reflected (no track; used by the cars) |

**Shadows and the option `Shadows` of the PLR** (0 to 4): 1 allows the **fixed** shadows, 2 the **moving** shadows, 3 both, 4 both plus one more level.
- `ShadowCaster` with `STATIC`, `DYNAMIC` or `TRUE`: the mesh casts a shadow if the scene allows the fixed shadows and the instance is **not** moving, or if it allows the moving shadows and the instance **is** moving. `Moveable=True` must therefore be read **before** the `MeshFile` line, which is the case in all the files.
  Example: a cone (`ShadowCaster=(Static, Solid, 32, 32)`, `Moveable=True`) has a shadow only with the moving shadows.
- `ShadowObject`: same rule. When the shadow is created, the mesh becomes a shadow object (flag 0x200) and is not drawn normally.
  Without a shadow, a `ShadowObject` that is also `CollTarget` is **hidden but kept** (collision only). Otherwise it is **removed** from the instance. If the instance no longer has any mesh, it disappears without a message.

### 1.5 End of an instance

- **LOD chain**: in a same instance, if the `LODOut` of a mesh and the `LODIn` of the next are equal (to within 10⁻⁴), the two form a chain. The `LODOut` of the first is multiplied by 1.0001 (slight overlap, no gap) and the two switch together. Used for the cars (GEN); no track has any.
- A top instance that has children is marked as a group.
- An instance without a mesh gives an error message and is removed.

### 1.6 VisGroups

**At the loading (mask `dword_B248F0`, `sub_4900B0`).** The mask has all the bits at the start. Only the bits 1 to 16 depend on `Track Detail` (PLR, 0 to 3):

| Track Detail | Bits 1, 2, 4, 8, 16 kept |
|---|---|
| 0 | 16 |
| 1 | 4, 8 |
| 2 | 2, 4, 8 |
| 3 | 1, 2, 4, 8 |

An instance is loaded if all its bits are in the mask. It is the port's rule (`visgroup_mask`, `track.c`).

**During play (mask `dword_B24D20`, test `sub_5D28C0`).** A loaded instance is drawn only if all its bits are in this second mask. It has all the bits at the start, then:

| Bit | Who changes it | On | Off |
|---|---|---|---|
| 32 | mirror (`spec_perf.md` §1.7) | main view | mirror with `Rearview Cull` |
| 64 | start of a session (`VidMan::Restart`, `sub_48EB50`) | qualifying, warm-up, race | test day and practice (0 to 4) |
| 128 | same | practice, warm-up, race | qualifying |
| 256 | same | practice, qualifying | warm-up and race |
| 4096 | same | practice, qualifying, race | warm-up |
| 512 | weather, passage day/night (`sub_5C3C80`) | day | night |
| 1024 | same | night | day |

Outside the sessions 0 to 7, the bits 64, 128 and 256 are off. At the passage to night, the game also switches on the headlights and makes certain materials luminous.

This mask is the drawing's only: an instance it hides keeps its collision (§14.1, 1 December 2026).

**Check values.**

| Track | Instances hidden per session |
|---|---|
| Brianza_JR | practice: 75 (27 `pitbox`, 31 crowds, 6 `BBrd` signs, 5 tents…); qualifying: 52; warm-up and race: 2 (`BridgeDnoad`, `BridgeEnoad`, `VisGroups=(292)`) |
| Orchard Lake Oval | practice: 29 (11 `peoplesit`, 11 `seats_race`, 6 tents, `rva`); qualifying, warm-up, race: 11 (`seats_prac`) |
| Lienz_24H | practice: 25; qualifying: 13; day only (512): 14; night only (1024): 10 (searchlights `ROTATEY…_Searchlight`, `Deer`) |

The `pitbox01` to `pitbox27` of Brianza_JR have `VisGroups=(225)` = 1 + 32 + 64 + 128: loaded only in detail 3, absent from the mirror, and **invisible in practice and in qualifying**, whatever the occupation of the pit (§1.7).

**Instances loaded** (the game's rule, all blocks counted):

| Track Detail | Brianza_JR | Orchard Lake Oval | Lienz_24H |
|---|---|---|---|
| 0 | 297 | 155 | 499 |
| 1 | 466 | 203 | 604 |
| 2 | 504 | 270 | 725 |
| 3 | 531 | 275 | 725 |

### 1.7 Instances recognised by their name

The game looks up certain instances by their name (in capitals) after the loading:

| Name | Landmark | Role |
|---|---|---|
| `SKYBOXI`, its children `CLOUDS`, `CLOUDSNY`, `CLOUDRNY`, and any instance that begins with `CLOUDSNY` or `CLOUDRNY` | `sub_5C2F80` | sky and cloud layers; scrolling speeds drawn at random; the bounding box of `CLOUDSNY` bounds the scrolling |
| `SUNRISE`, `SUNSET`, `NIGHT`, `CLOUDY` and a fifth name (day) under the sky | `sub_5C6860` | sky domes faded according to the hour (§2.2) |
| `XPITIN`, `XPITOUT`, `XFINISH`, `XSECTOR1`, `XSECTOR2` | `sub_48BD00` | triggers; get the special values −11, −25, 0, 1, 2; absent: message "No … poly found". Excluded from the collision |
| `STARTLIGHT`/`STARTGLOW`, `PITLIGHTIN`/`PITGLOWIN`, `PITLIGHTOUT`/`PITGLOWOUT` | `sub_482CF0` | lights (already ported, PORTING §11) |
| `PDOOR%02d`, `PTENT%02d`, `PITBOX%02d` | `sub_483920` | dressing of the pits (already ported) |
| `HELICOPTER` | `sub_551590` | moving helicopter; no installed track |
| name that contains `ROTATE` (moving instance) | `sub_4971E0` | rotation animation (§1.8) |
| name that begins with `CONE`, `POST`, `SIGN`, `WHEEL`, `WING`, `PART` (moving instance) | `sub_444640` | free object (§4) |

### 1.8 `ROTATE` animations

At the loading, each **moving** instance whose name contains `ROTATE` gets a rotation animation:
- **Axis**: `ROTATEX` → x, `ROTATEZ` → z, `ROTATEY` or `ROTATE` alone → y.
- The text that follows the prefix (`ROTATEX` = 7 letters, `ROTATE` = 6), up to the first `_`, is split on `P`, `D` and `_`:
  1. first number: **speed in rpm** (× 2π/60); default 0.2 rad/s;
  2. second number (after `D`): **angle in degrees**; the duration of a sweep is angle / speed; default: endless (continuous rotation);
  3. third number (after `P`): **pause** in seconds; default 0.
- Installed examples:
  - `RotateY10_ScrTwr01` (Orchard Lake): axis y, 10 rpm, continuous;
  - `RotateY1_BalloonA` (Lienz): axis y, 1 rpm;
  - `RotateZ4D120P2_TimeMarkIn` (Barcelona): axis z, 4 rpm, 120°, 2 s of pause;
  - `Rotate_ScrTwr`: axis y, 0.2 rad/s.
- 93 `ROTATE` instances on the installed tracks. The exact law of a sweep with a pause (back and forth or not) is in the per-frame update, not read again (§8).

### 1.9 Lights (`sub_5DEA20`)

- Keys: `Type` (`DIRECTIONAL`, `OMNI`, `VOLUME`, `SPOT`), `Pos`, `Dir`, `Color` (0–255), `Range=(a, b)` (b = range, default 100 m; a not used), `Attenuate`, `Hotspot` (degrees, cone of a spot), `Intensity` (default 1, multiplies the colour), `Active` (default true), `CastShadow`, `Moveable`, `Plane0` to `Plane5` (volume).
- A light in an instance is attached to it.
- Installed tracks: 37 directional (one per SCN) and 722 omni (Orchard Lake 27, Lienz_24H 46…), all `Active=True`. The omni lights are the night lighting.
- The drawing of these lights belongs to `spec_shaders.md`. The directional light is then driven by the weather (§2.2).

---

## 2. The GDB beyond what the port reads

### 2.1 How the game reads the GDB

- The GDB is loaded as a **tree** (nested `{ }` blocks). The top block bears the name of the track (`Brianza_JR`).
- A track key is looked up in this top block (`sub_476C70`, `sub_476CD0`), without case. A sub-block (`Weather`, `Qualifying`, `RaceEvents`, `PitStopStrategies`) is read only by its reader.
- The port reads all the lines `key = number` of the file flat, sub-blocks included. The first value wins (`tdf_load`, `track_gdb_value`). The values of `Weather` are therefore wrongly taken (§2.3).

### 2.2 Lighting and hour (`sub_5C6860` at the initialisation, `sub_5C3C80` at the update)

Keys read in the top block:

| Key | Reading |
|---|---|
| `Latitude`, `NorthDirection`, `RaceDate` | position of the sun |
| `TestDaystart`, `Practice1Start` … `RaceStart` | start time of the session (already read by the port for the clock of the MFD) |
| `SunriseAmbientRGB`, `SunriseDirectionalRGB`, `SunriseFogRGB` | sunrise |
| `DayAmbientRGB`, `DayDirectionalRGB`, `DayFogRGB` | day |
| `SunsetAmbientRGB`, `SunsetDirectionalRGB`, `SunsetFogRGB` | sunset |
| `NightAmbientRGB`, `NightDirectionalRGB`, `NightFogRGB` | night |
| `SkyBlendRange=(a, b, c, d)` | four blend thresholds, strictly increasing (else message and values ignored) |
| `SkyBlendSunAngles=(a, b, c, d)` | the same as angles of the sun (degrees), stored as sines |
| `ShadowMinSunAngle` | minimum angle of the sun for the shadows (stored as a sine) |
| `NightLightThreshold` | switching-on threshold of the night lights |

Behaviour (principle, the exact law was not read again in full):
- The update (at every frame; Corrected on 22 November 2026: this said "every `Sky Update Frames` frames", which paces only the fixed shadows, `spec_ciel.md` §1.1 and §3.1, `spec_meteo.md` §2 and §5.6) computes the height of the sun from the latitude, the north, the date and the current time of the session.
- The height is compared with the four thresholds of `SkyBlendSunAngles`: night → sunrise → day → sunset. The ambient, directional and fog colours are faded between the corresponding sets of keys.
- The result **replaces** the ambient of the SCN (`AmbientColor`, same writing function), the colour of the fog (`FogColor`, same function) and the direction and the colour of the directional light.
- When the sun goes below the horizon: switch of the VisGroups 512/1024 (§1.6), headlights on.
- Fog: `FogIn`, `FogOut` and `FogDensity` are faded between three states (dry, intermediate, downpour) according to the rain and the wetness. The rain states come from the AIW (`RainyFogPlanes`, `RainyFogColor`, `FogDensity`, `RainyDarkness`). In dry weather, the "dry" state is probably that of the SCN (not checked).
- **Brianza_JR, race at 14:00 on 10 September, latitude 47.65**: the sun is high, the "Day" colours are expected: ambient (80, 89, 126), sun (255, 255, 255), fog (203, 214, 236). The SCN gives (126, 126, 126), (220, 220, 220), (194, 236, 236), which the port shows. To confirm on the game (§8).

### 2.3 Weather and temperatures (`sub_5C26A0`)

- Source: the `Weather` block of the GDB when the weather setting is "track"; else a file `weather.txt` or an internal table.
- Session block looked up in this order:

| Session | Order |
|---|---|
| practice 1, race | the session, then the qualifying |
| practice 2 | the session, practice 1, qualifying |
| practice 3 and 4 | the session, qualifying, practice 1 |
| qualifying | the session, practice 1 |
| warm-up | the session, race, qualifying |

- Keys of a session block: `Conditions`, `TrackWetness`, `OnPathWetness`, `OffPathWetness`, `AmbientTemp` (default 20 °C), `TrackTemp` (default `AmbientTemp` + 1.5), then `Minute` sub-blocks (hour, `Conditions`, `AmbientTemp`) that make the session evolve.
- Check values:
  - **Brianza_JR**: no `Weather` block: 20 °C of air, 21.5 °C of track in all the sessions;
  - **Orchard Lake Oval**: race 28 / 32 °C; qualifying 29 / 34; warm-up 24 / 29; practice 1 30 / 36.
- Temperatures and tyres: `spec_pneu_joueur.md` §4.1. The rain (phase 4 of the physics) is not described here.

### 2.4 Multipliers of the track (`sub_49EEB0`, at the end of the reading of the TDF)

- `AIDryGrip`, `AIWetGrip`: by default, the `DRY` and the `WET` of the material under **grid cell 0** (vertical ray); the GDB replaces them. The port takes 1.
- `AITireWear`, `AIFuelMult`, `PlayerTireWear`, `PlayerFuelMult`: default 1 (already read by the port).
- `TerrainDataFile`: name of the TDF (§3.1).

### 2.5 Race settings read with the track (`sub_48BD00`, `Steward::Init`)

`ParcFerme`, `BlueFlags`, `TrackType` (oval if `superspeedway`, `superspeedway oval`, `speedway`, `speedway oval`, `short track`, `short track oval`, without case), `HeadlightsRequired` (`no`, `false`, `0` turn it off), `NumStartingLights`, `PitOrderByQualifying`, `FreezeOrder`, and the rule keys already covered by `spec_drapeaux.md`, `spec_formation.md`, `spec_stands.md`.

Remark: the port declares "oval" any value that contains `oval` or `speedway`. For the installed tracks, it is the same thing.

### 2.6 Other keys of the GDB

- `CONE`, `POST`, `SIGN`, `WHEEL`, `WING`, `PART` and the name of an object instance: properties of the free objects (§4.3). No installed GDB has any.
- `Scoreboard…` (`ScoreboardFont`, `ScoreboardBackground`, `ScoreboardMaxEntries`, `ScoreboardStartX/Y`, `ScoreboardIncX/Y`, `ScoreboardScaleX/Y`): texture of the pylon of the numbers: §11.1 (ported on 16 November 2026).
- `GarageDepth` (already read), `SettingsFolder`, `SettingsCopy`, `SettingsAI` (setups), `Qualifying`, `RaceEvents`, `PitStopStrategies` (simulated sessions), `Filter Properties`, `Attrition`, display texts.

---

## 3. Materials of the track (TDF)

### 3.1 File and loading (`SpecialFX::Init`, `sub_49EEB0`)

- Name: `terrain.tdf` in `TracksDir`, unless the GDB gives `TerrainDataFile`. In that case, the extension is replaced by `.tdf` and the path is relative to the GDB's folder. Brianza_JR: `..\Brianza.tdf`; Orchard Lake: `..\orchard_lake.tdf`.
- Reading in two passes, line by line:
  - **`[TRACKVARS]`**: `name=value` (name of fewer than 32 characters). If the GDB has a key of the same name, its value wins. A value of `[FEEDBACK]` can be a name of this list.
  - **`[FEEDBACK]`**: one block per material, up to the next `[`.
    - `IncludeTracks=` and `ExcludeTracks=` filter the block by track name (name of the GDB's top block, substring search without case). An excluded block does not exist.
    - Each line of the block goes through the key reader (§3.2). The keys can therefore be spread over several lines.
    - Each `Reaction=` line adds an effect to the block; two identical effects are shared.
  - **`[LOOSE]`**: effects outside a material (sparks, smoke, flames, rubber, wall marks), plus `SearchPath` and `MASFile` for their textures.
  - Global key `HATFilterMethod` (0 to 2, elsewhere in the file): filtering of the ground; no installed TDF.
- At the end, each material of **the whole scene** gets its block (§3.3).

### 3.2 Keys of a `[FEEDBACK]` block (`sub_49A1E0`, defaults `sub_499F90`)

| Key | Field | Default | Storage | Known use |
|---|---|---|---|---|
| `FilterID` | +100 | 0 | byte 0 to 254 (else message) | not followed |
| `Legal` | +101 | **false** | true only if `TRUE` | track limits (not followed here) |
| `Dry` | +8 | **0** | dry μ; also sets +12 = `Dry` and +16 = 0.65·`Dry` + 0.35 | tyre grip; AI grip |
| `Wet` | +12 | — | stored as `Dry` − `Wet` | grip under rain. **Without `Wet`, the wet value is 0** |
| `Resistance` | +20 | 0 | | rolling of the tyre |
| `Wear` | +24 | 1 | | wear |
| `BumpAmp` | +28 | 0 | × 0.25 | relief |
| `BumpWavelen` | +32 | k = 2π/0.1 | k = 2π / max(value; 0.4) | relief |
| `Spring`, `Damper` | +36, +40 | 0 | | **no reader found** |
| `CollFrict` | +44 | 0 | | body–ground contact (`spec_collisions_joueur.md` §11.1) |
| `Sparks` | +48 | 0 | byte | sparks (rim, wall) |
| `Scraping` | +49 | 0 | byte | jolt at the scraping |
| `WallSkids` | +50 | 0 | byte | marks on the wall |
| `Sound` | +52, +56, +60 | 17, 34, 40 | three sound numbers (§3.5) | rolling, sliding, hit |
| `InsideRoad`, `OutsideRoad` | +52 | — | rolling = 23 and a sound file of its own | no installed TDF |
| `InsideColl`, `OutsideColl` | +60 | — | hit = 51 and a sound file of its own | Brianza and 6 others: tyre walls |
| `Sink` | +104 (double) | 0 | | **ground height of the free objects** (§4.4); no reader on the tyre side |
| `TopSpeed` | +112 | 1/104 | 1 / max(value; 1) | speed at which the dust is the densest |
| `Materials` | — | — | capitals, blanks and empty elements removed | prefixes of the material names |
| `Reaction` | +64… | — | list of effects of the block | §3.6 |

The relief, the grip, the resistance and the wear on the tyre side are described by `spec_pneu_joueur.md` §3.14 and `spec_physique_inventaire.md` §4.13.19. Nothing changes there, except `Sink` (§7).

### 3.3 Link triangle → material → block (`sub_49B600`, `sub_49A880`, `sub_49A020`)

- For each GMT material of the scene, the name is put in capitals. The **first block** is taken, in the order of the file (excluded blocks removed), one of whose `Materials` elements is a **prefix** of the name. The block is stored in the material (+332).
- A ground or collision triangle keeps the block of its material (+84 of the triangle).
- No block matches: the material has no block (null pointer). What the tyre then does was not followed (§8).
- The order counts. Orchard Lake puts `Materials=roada,roadb,rdaxroa` (relief 0.001) **before** `Materials=road`: a track in `ROADA…` takes the first.

### 3.4 Physical use, in summary

- **Tyre** (`spec_pneu_joueur.md`): `Dry`, `Wet`, `Resistance`, `Wear`, `BumpAmp`, `BumpWavelen`, `Sparks` (rim).
- **Feeler–track contact** (`spec_collisions_joueur.md` §6, §11): μ = 0.25 fixed, **not** `CollFrict`; `Sparks`, `Scraping`, `WallSkids`, hit sound; "surface without grip" flag if `Dry` = 0.
- **Body–ground contact**: `CollFrict`.
- **Free objects**: `Sink` (§4.4).
- **AI**: 0.65·`Dry` + 0.35 and the values of §2.4.

### 3.5 Surface sounds

The numbers refer to the sounds of the car's SFX (prefixes `VS_INSIDE_` and `VS_OUTSIDE_`; `sub_5B0380`):

| `Sound=` | Rolling | Sliding | Hit |
|---|---|---|---|
| (none) or `dry` | 17 `ROADNOISE_DRY` | 34 `SKID_DRY` | 40 `HIT_WALL_1…5` |
| `wet` | 18 `ROADNOISE_WET` | 35 `SKID_WET` | 40 |
| `grass` | 19 `ROADNOISE_GRASS` | 36 `SKID_GRASS` | 45 `HIT_OTHERCAR_1…5` |
| `dirt` | 20 `ROADNOISE_DIRT` | 37 `SKID_DIRT` | 45 |
| `gravel` | 21 `ROADNOISE_GRAVEL` | 38 `SKID_GRAVEL` | 45 |
| `rumble` | 22 `ROADNOISE_RUMBLESTRIP` | 34 | 40 |
| `tirewall` | 45 | 45 | 45 |
| `solidwall`, `guardrail` | 40 | 40 | 40 |
| `InsideColl` / `OutsideColl` | — | — | 51 (file of the TDF) |

- Hit: volume a = (J − 1000)/4000, bounded to 1, played if a > 0.01; 40 and 45 are followed by bound[0; 3](rounding(3a)) + 1 one time out of two (`spec_collisions_joueur.md` §11.2).
- 50 = `VS_HIT_CONE`, probably the hit against a free object (§8).

### 3.6 Effects (`Reaction=`, `sub_49BD00`): reading only

- Types: `dust` 0, `dirt` 1, `whitesmoke` 2, `tiresmoke` 3, `blacksmoke` 4, `flames` 5, `spray` 6, `skid` 7, `softskid` 8, `wetskid` 9, `groove` 10, `wetgroove` 11, `particle` 12, `spark` 13, `rain` 14, `wallskid` 15. An unknown name gives a message.
- Keys: `Scale`, `Growth`, `GrowthVel` (3 floats), `Duration`, `ASDEnvelope` (attack, sustain, decay), `Distrib` (2 values bounded to [0; 1]), `Power`, `RampSpeed` (≥ 1), `OffsetVel`, `Max` (number, or `NumWaypoints` = number of points of the AIW), `Tex`, `Mat`, `GMT` (`.BMP` or `.GMT` added without an extension), `EMap`, `Shader` (`NoShade`, `FlatShade`, `GouraudShade`, `AlphaChannel`, `Specular`, `EnvirMap`, `GlobalShadow`), `Pixel` (`NoReduceDetail`, `ChromaKey`), `Chroma`, `Color`, `Particle` (`Plane`, `Box`, `Cross`, `GMTFile`, `Stamps`, `Billboards`, `Deformable`, `SingleSided`), `DestBlend`, `SrcBlend`.
- Global effects kept: `spark`, `rain`, `whitesmoke`, `blacksmoke`, `flames`, `wallskid`.
- The drawing is left to `spec_shaders.md`. The port has none of these effects.

### 3.7 Check values

**Brianza_JR** (`Brianza.tdf`, 18 blocks). Collision meshes: 102 (58 collision only, 44 collision + ground). "Used" = number of collision meshes that have at least one material of the block.

| Block | Used | Dry / Wet | Resist. | Relief (amp. / length) | Sink | Sparks | Scraping | WallSkids | Sound |
|---|---|---|---|---|---|---|---|---|---|
| `road` | 65 | 1.00 / 0.80 | 0 | 0.007 / 9.0 | — | 1 | 1 | — | dry |
| `bmpb` | 3 | 1.0 / 0.8 | 0 | 0.020 / 4.0 | — | 1 | 1 | — | dry |
| `bmpc` | 6 | 1.0 / 0.8 | 0 | 0.014 / 7.0 | — | 1 | 1 | — | dry |
| `rdcp` | 29 | 0.9 / 0.7 | 0 | 0.007 / 9.0 | −0.014 | 1 | 1 | — | dry |
| `rged` | 27 | 0.99 / 0.76 | 0 | 0.007 / 9.0 | — | 1 | 1 | — | grass |
| `gras` | 29 | 0.65 / 0.45 | 100 | 0.050 / 8.0 | 0.014 | 0 | 0 | — | grass |
| `grvl` | 20 | 0.52 / 0.50 | 5000 | 0.052 / 4.0 | 0.017 | 0 | 0 | — | gravel |
| `rmbl` | 17 | 0.995 / 0.65 | 0 | 0.010 / 8.0 | — | 0 | 1 | — | rumble |
| `twal` | 8 | — | — | — | — | 0 | 0 | 1 | `InsideColl=Secondary\haybale_in` |
| `cem,wall,cmwl` | 6 | — | — | — | — | 0 | 1 | 1 | solidwall |
| `grdr` | 13 | — | — | — | — | 0 | 1 | 1 | guardrail |
| `bmpa`, `ovalrd`, `rdax`, `rdta`, `grxs`, `dstg`, `safer` | 0 | | | | | | | | |

Collision materials **without a block**: `CRNRSTAT` (26 meshes: the cones), `PROPSTMRKRS` (6: the signs), `SECTORMAT` (5: triggers), `PROPSSAFETYFENCE` (4), `PROPSMETALGREEN` (4), `TREEWALLB` (3), `SAFETYTALL` (1).

**Orchard Lake Oval** (`orchard_lake.tdf`, 15 blocks). Collision meshes: 77 (50 collision only, 27 collision + ground).

| Block | Used | Dry / Wet | Relief | Sound |
|---|---|---|---|---|
| `roada,roadb,rdaxroa` | 64 | 1.00 / 0.80 | 0.001 / 13.0 | dry |
| `road` | 45 | 1.00 / 0.80 | 0.010 / 13.0 | dry |
| `rged` | 19 | 1.00 / 0.80 | 0.010 / 13.0 | grass |
| `gras` | 24 | 0.65 / 0.45 | 0.050 / 8.0 | grass |
| `grvl` | 4 | 0.52 / 0.50 | 0.052 / 4.0 | gravel |
| `rmbl` | 5 | 1.00 / 0.60 | 0.015 / 8.0 | rumble |
| `twal` | 2 | — | — | tirewall |
| `cem,wall,cmwl` | 28 | — | — | solidwall |
| `grdr` | 13 | — | — | guardrail |
| `safer` | 20 | — | — | guardrail |

Without a block: `PDOOR` (40), `FENCEB` (5), `FENCEC` (5), `CONCA` (3), `FENCEPOLES` (3), `GURDRA` (2), `RDPITLTA`, `GRPITLTA`, `LIGHTA`, `YLOPITLTA`, `CAUTIONLIGHTFRAME` (2 each). `GURDRA` is not a rail for the TDF (the prefix is `grdr`).

---

## 4. Moving and destructible objects

### 4.1 Recognition (`CollObjects`, `sub_444640`, at the loading of the track)

1. The SCN is read again as text. For each line `Instance=` whose name begins (without case) with `CONE`, `POST`, `SIGN`, `WHEEL`, `WING` or `PART`, the name is stored with a **number within its type**, in the order of the file. This number is stable: the replay uses it.
2. Then all the loaded instances of the scene are walked:
   - **moving** instance (`Moveable=True`) whose name begins with one of the six prefixes: object of this type, with the number of step 1;
   - **moving** instance without this prefix: **neither object nor collision** (`barrel` of Essington, `TrnMrkrTypeB` of Brianza_HistB, sky, `ROTATE…`);
   - **fixed** instance whose **first mesh** is `CollTarget`: fixed collision surface, except the five `X…` triggers (`spec_collisions_joueur.md` §3.1).
3. Each type also reserves places for the **pieces of the cars**: 420 wheels (105 cars × 4), 210 wings (× 2), 1,260 pieces (× 12, `DEBRIS0` to `DEBRIS11`). These places are before those of the track.

An object instance does not count `CollTarget`: a moving cone without `CollTarget` stays an object. On the installed tracks, all the objects have `CollTarget=True`.

### 4.2 Inventory of the installed tracks

| Track | Cones | Posts | Signs | `ROTATE` |
|---|---|---|---|---|
| Barcelona_GP | — | — | 1 | 18 |
| Brianza_Full | 17 | — | 6 | — |
| Brianza_HistA | 20 | — | 7 | — |
| Brianza_HistB | 27 | — | 10 | — |
| Brianza_ItalianGP | 6 | 6 | 30 | — |
| **Brianza_JR** | **26** | — | **6** | — |
| Brianza_Oval | 23 | — | — | — |
| Essington_Long | 17 | — | — | 1 |
| Jacksonville500 | 3 | — | — | 3 |
| China_West_Long / Short | 5 / 10 | — | 9 / 5 | — |
| Chinese_GP | — | — | 19 | — |
| Joesville_Speedway | — | — | — | — |
| Lienz (24H, Foothills, GP, InnerCity, MiniGP, RHC) | 4 to 12 | 12 to 78 | 5 to 64 | 10 to 12 |
| Mills (Long, Long_Rev, Short) | 14 / 14 / 15 | — | — | — |
| Montreal_GP | — | — | — | — |
| NAS (BritishGP, International, National) | 75 / 65 / 38 | 25 / 13 / 13 | 30 / 21 / 19 | — |
| Nuer (EuropeanGP, Sprint) | 38 / 33 | 11 / 7 | 20 / 21 | — |
| **Orchard_Lake (Oval, RC)** | — | — | — | **2** (`RotateY10_ScrTwr`) |
| S_Heights (Long, Short) | 14 / — | — | 20 / 28 | — |
| Toban (5 variants) | 50 | — | 12 to 13 | — |
| **Total** | **742** | **408** | **570** | **93** |

No track has a `WHEEL`, `WING` nor `PART` object: these types serve only the pieces of the cars.

### 4.3 Properties

**Defaults per type** (`sub_443930` to `sub_443CA0`):

| Type | Mass (kg) | Inertia (kg·m²) | Stiffness (N/m) | Damper (N·s/m) | Friction |
|---|---|---|---|---|---|
| 0 cone | 2.5 | 0.25 / 0.2 / 0.25 | 1,425.6 | 72 | 0.8 |
| 1 post | 1.2 | 0.5 / 0.1 / 0.5 | 400 | 40 | 0.8 |
| 2 sign | 5.0 | box of the mesh: (5/12)(Δy² + Δz²), (5/12)(Δx² + Δz²), (5/12)(Δx² + Δy²); without a mesh 4 / 2 / 6 | 1,024 | 44.8 | 0.7 |
| 3 wheel | 15 | 0.7 / 0.5 / 0.5 | 5,625 | 45 | 1.0 |
| 4 wing | 10 | 1.0 / 0.5 / 1.5 | 3,600 | 60 | 0.6 |
| 5 piece | 10 | 1.0 / 0.5 / 1.5 | 3,600 | 60 | 0.6 |

Common defaults of the body (`sub_557700`):
- quadratic drag 0.001 (linear) and 0.0005 (angular), 0.005 and 0.005 for a sign;
- **kept awake** 25 s after a hit (50 s for a wheel);
- **falling-asleep rate** 0.04 (0.02 for a wheel);
- end of life: never (pieces: §4.6).

**Override by the GDB** (`sub_443510`). In the top block of the GDB, the game first reads the key of the type (`CONE`), then the key of the instance's name (`CONE_01`); the second comes after. Format: `CONE = ( mass, Ix, Iy, Iz, stiffness, damper, friction )`.
- 0 keeps the default;
- a negative number multiplies the default by its absolute value;
- without a parenthesis: message "Found loose object key …".
- No installed GDB has any.

**Centre of gravity** (`sub_442B20`). Point of the mesh = 0.3 × mean of the vertices + 0.7 × centre of the box (sign: 0.65 × mean + 0.35 × centre). The instance is moved onto this point and the vertices are recentred (`sub_442A20`). The pose of the object is therefore that of its centre of gravity.

**Radius**: radius of the mesh's sphere, for the grid and the tests.

**Points of contact with the ground**:
- wheel: 8 points on a cylinder (radius and half-width of the wheel), plus the centre;
- objects of the track: points taken from the mesh (`sub_557E50`, not read again in detail, §8).

### 4.4 Physics (`sub_4441B0`, `sub_559C50`, `sub_558BF0`, `sub_557A60`)

**Where, in the 360 Hz loop** (`spec_collisions_joueur.md` §2.1), every 9 steps:
1. advance of the awake objects;
2. pass of each car (cars, then **objects**, then track);
3. pass of the awake objects (object against object and against car).

**Sleep.** An object at rest is not in the list of the awake objects and costs nothing. It stays in the 8 × 8 grid of the scene, where the cars find it.

**Waking** (`sub_444000`, `sub_443D40`, `sub_558B70`): an impulse J at the point P (hit by a car or an object).
- If the object was asleep: two replay events (§4.8), and it enters the list.
- The impulse is added to the velocity and to the rotation.
- The end time of the keep-awake becomes "now + 25 s" (50 s for a wheel).

**Advance of an awake object**, at each pass:
1. If it has no mesh (empty piece place): leaves the list.
2. **As long as the end time of the keep-awake and the end of life are not reached**: two half-steps of 12.5 ms (midpoint scheme). Then the pose of the instance is copied (position and three angles): it is the one that is drawn.
   - **Fall**: vertical speed under −100 m/s → velocities set to 0, the object stops.
   - **Falling asleep**: let τ be the time since the last hit and N the number of objects integrated at the previous pass.
     - k₁ = bound[1; 5](5·τ·rate): with 0.04, k₁ goes from 1 to 5 in 25 s;
     - k₂ = max(1; 0.05·N);
     - the object stays awake as long as |v| ≥ 0.2·k₁·k₂ m/s, or |ω| ≥ 0.03·k₁·k₂ rad/s, or the resulting effort is not yet small;
     - otherwise the velocities are set to 0 and the end of the keep-awake becomes "now".
3. **Otherwise** (keep-awake over or end of life): the object is frozen. When "end of keep-awake + `Debris Removal`" (or the end of life if it comes before) has passed:
   - if the object is **removable**, it is sent to 10⁹ m (it disappears);
   - in all cases it leaves the list (replay event, update of the grid).

**Forces of a half-step** (`sub_558BF0`):
- **gravity** −9.81·m on y;
- **drag** −c·v² per axis, sign opposite to the velocity, on the velocity and on the rotation, with a cap;
- **ground**:
  - if the object is **on the road** (closer than "half-width of the road + 0.5 m + radius" to the nearest AIW path, search redone when the object has moved by more than 0.75 m): height and normal of the ground by a vertical ray on the HAT surface, height = triangle + `Sink` of the material + 0.02 m;
  - otherwise: the collision triangles of the track;
- **contacts with the ground**: a segment goes from the centre of gravity of the previous pass to the current centre, then from the centre to each contact point. A segment that passes from above to below the ground gives an interpolated contact point and a normal. For each point:
  - normal force F = stiffness·depth − damper·v_n, divided by 2 if it pulls, bounded to ±131,072 N;
  - friction = friction × F, opposite to the sliding (direction normalised beyond 1 m/s, proportional below);
  - several points: each force × (the largest / the sum).
- If the centre crossed the ground during the step, the object is put back on the ground (+0.01 m) and its velocity towards the ground is removed.

**Car–object contact** (pass of the car): `spec_collisions_joueur.md` §12.1 and §12.2.
- Cones, posts, wheels, wings, pieces: vertices of the object in the box of the car, depth 10 %, μ = 0.2.
- Signs: segments against the mesh, μ = 0.25.
- The object gets the opposite impulse (waking above).
- These records enter the normalisation and the damage of the car.
- Sharp puncture for the wings and the pieces.

**Pass of the objects** (`sub_557A60`):
- each awake object looks for its contacts within a radius max(0.05·|v|; radius);
- max/sum normalisation as for a car;
- impulses applied to both sides;
- position correction shared according to the masses (the mass of a car is taken as 1 in this sharing, probable reading, §8).

### 4.5 What breaks or moves an object

- A car (player or AI) that touches it, and another moving object.
- Nothing else: no wind, no blast. An object does not "break": it moves, turns over, then it is possibly removed.

### 4.6 Removal and lifetime

- `Debris Removal` (PLR, default 30 s, from 0 to 10⁹): "seconds before a stopped debris is removed from the track".
- **Removable**:
  - cones, posts, signs: only if the object is **on the road** (lateral distance to the AIW path, minus the half-width on that side, smaller than radius + 1 m). A cone turned over in the grass stays visible until the next session;
  - wheels, wings, pieces: always.
- `Parts Duration` (PLR, default 1,000 s): end of life of a detached part, counted from the breakage.
- `Vehicle Removal` (PLR, default 30 s) concerns the stopped cars, not the objects.

### 4.7 Putting back in place

- **At each start of a session** (`DynMan::Restart`, `sub_461680`, then `sub_4440C0`, then `sub_443E60` and `sub_558A20` per object): each cone, post and sign, and each track object of the three other types, comes back to its **original pose** (position and angles read at the loading).
  - It is stopped, put to sleep, leaves the list and comes back into the grid.
  - The places of the pieces of the cars are not touched here.
- **In a race, between two sessions, nothing puts an object back in place**, except the removal. There is no putting back per lap.
- At the reloading of the track, everything is read again.

### 4.8 Drawing and replay

**Drawing.**
- The object is drawn by its instance, at the **dynamic pose** copied at each half-step.
- The mesh, recentred at the loading, keeps its materials and its VisGroups.
- A removed object is at 10⁹ m: out of any view.
- Shadow: only with the moving shadows (§1.4).

**Replay** (`sub_441C90`, `sub_445660`, `sub_491C60`).
- An event of **class 0, type = object type (0 to 5)** carries:
  - the number of the object, the time and the session (bits 24 to 28);
  - the position, the orientation matrix, the velocity and the rotation.
- It is written:
  - at the **waking**, twice: the state of rest at the time of the last event (at most 5 s back), then the state just before the hit (now − 0.01 s);
  - at the **exit from the list** (stop, removal).
- At the **playback**, each event puts the object back in the recorded state (`sub_444220`) and wakes it. The object's physics then replays it until the next one.
- For a piece of a car not yet detached in the playback, the game first takes the instance of the car (wheel, wing or `DEBRIS`).
- In a network game, the same event synchronises the objects.

### 4.9 Detached pieces of the cars

- Places: wheel = car·4 + wheel, wing = car·2 + (0 front, 1 rear), piece = car·12 + n.
- At the breakage (`sub_445A50`, called by the damage `sub_5A5250`):
  - the object takes the instance of the car;
  - its properties are those of the type, overridden by the damage file (`FrontWingCollParams`, `FrontWingMassInertia`, `Wheel%dCollParams`…, reader `sub_5A8C90`);
  - end of life = now + `Parts Duration`;
  - it gets the launch state and goes to state 2 "detached".
- Afterwards it is an object like the others: it rolls, it hits the cars, it is removed after `Debris Removal` of stop.

---

## 5. The port today (read only)

### 5.1 What `track.c` reads

| Domain | Port (`track.c`, function) | Game |
|---|---|---|
| SCN reading | `parse_scn`: `Instance=`, `View=`, `Light=` without case; `MeshFile=`, `CollTarget=True`, `HATTarget=True`, `Render=False`, `VisGroups=(`, `ShadowObject=` **with** case | everything without case |
| Window of files | `SearchPath`, `MASFile` (`MasSearch`) | same (`spec_shared.md`) |
| View | `FOV` (vertical), `ClipPlanes`; mirror: `ClipPlanes` | same (+ `Size`, `Center`… without a useful effect) |
| Ambient, fog | `AmbientColor`; `FogMode=LINEAR`, `FogIn`, `FogOut`, `FogColor` | starting values, replaced by the weather |
| Lights | first `Directional`: `Dir`, `Color` | all, `Intensity`, omni, `Active`, then weather |
| Sky | instance `SKYBOXI` and its children, drawn at the position of the eye | same, plus clouds, domes per hour, `Skybox Positioning` |
| VisGroups | loading mask of `Track Detail`; bit 32 in the mirror | + sessions (64, 128, 256, 4096) and day/night (512, 1024) |
| `Moveable` | **ignored** | free objects, or instance without collision |
| `ROTATE` | **ignored** (drawn fixed) | animation |
| Triggers | name + `Response=VEHICLE,TIMING/PITSTOP` | by name |
| Pits | `PDOOR`, `PTENT`, `PITBOX` | same + session VisGroups |
| Lights (signals) | `STARTLIGHT`/`STARTGLOW`, `PITLIGHTOUT`/`PITGLOWOUT` | same + `PITLIGHTIN`/`PITGLOWIN` |
| Collision | HAT ground grid (slope < 60°), wall grid, `CollTarget` triangles marked | fixed list without the moving instances |
| TDF | `tdf_load`, `ter_commit`, `terrain_for`: `Dry`, `Wet`, `Resistance`, `BumpAmp`, `BumpWavelen`, `Sink`, `Wear`, `Legal`, `CollFrict`, `Sparks`, `Scraping`, `Sound` | §3.2 |
| GDB | all the lines `key = number` flat, the first wins | tree, blocks per session |
| AIW (addition of 15 November 2026) | `parse_aiw`, `aiw_lines` (AI), `FuelUse` of the garage: the null bytes read as blanks | the game reads its lines beyond them |

Twelve installed AIW (Essington_Long, Joesville_Speedway, Mills_Long, Mills_Long_Rev, Mills_Short, S_Heights_Long, S_Heights_Short, Toban_Long, Toban_Long_24, Toban_Long_Rev, Toban_Short, Toban_Short_Rev) have 12 null bytes from byte 30, in the comment of their first line (`//[[gMa1.000f (c)2005    ]] [[…]]`), like 34 of the 37 `.cam` files. The game drives its AIs there: its reading does not stop at these bytes. Before 15 November 2026, the port's stopped at the first one: no grid, no pits, no AI path, no AI car on these twelve tracks. No installed SCN, GDB or TDF has a null byte.

### 5.2 Differences, from the most visible to the least visible

| # | Port | Game | Visible effect |
|---|---|---|---|
| 1 | The `Moveable` instances are fixed meshes. A `CollTarget` cone or sign enters the wall grid | Free object, absent from the fixed collision | At Brianza_JR, 26 cones and 6 signs stop the car like a wall (and the AI). `barrel`, `TrnMrkrTypeB`: walls instead of nothing |
| 2 | No free object: neither physics, nor `VS_HIT_CONE` sound used, nor removal, nor putting back per session, nor replay | §4 | The cones never move |
| 3 | Session and day/night VisGroups ignored | §1.6 | Pit boxes, crowds, tents, seats visible in all the sessions (Brianza_JR in detail 3: 75 instances too many in practice) |
| 4 | Lighting of the SCN | Colours of the GDB according to the hour | Wrong tint of the scene (Brianza_JR: grey ambient instead of bluish, greener fog) |
| 5 | `ROTATE` fixed | Rotation | Score towers of Orchard Lake, balloons and searchlights of Lienz still |
| 6 | `GDB AmbientTemp`/`TrackTemp`: first value of the file | Block of the session, with a fallback | Orchard Lake in the race: 30/36 °C instead of 28/32 (tyres, engine, brakes) |
| 7 | `InsideColl`/`OutsideColl` not read; tyre wall without `Sound=`: wall sound | Sound of its own (hit 51) | Brianza: sound of a hard wall on the hay bales |
| 8 | Case-sensitive comparison of keys | Without case | `Lienz_RHC`: `treeline07` (`CollTarget=TRUE`) without collision |
| 9 | Detached parts: visual simulation of its own (`spin.c`, 240 Hz, corners of a box, real clock, sleep after 1 s, no collision with the cars) | Objects of §4.9 | Different movement, parts that one drives through |
| 10 | No TDF effects (marks, smoke, dust, sparks, rubber) | `Reaction=` | Left to `spec_shaders.md` |
| 11 | TDF defaults: `Dry` 1, `Wet` 0.8 without a key, `Legal` true except `false`, `CollFrict` 0.4, `BumpWavelen` 10 m; `TopSpeed`, `WallSkids`, `FilterID`, `IncludeTracks`/`ExcludeTracks` not read | §3.2 | No installed TDF falls into these cases, except `WallSkids` (marks not ported) |
| 12 | `AIDryGrip`/`AIWetGrip` default 1 | `Dry`/`Wet` of the material under cell 0 | None for the installed tracks (road at 1.0) |
| 13 | Omni and `Intensity` ignored | Night lights | Night only (Lienz 24H) |
| 14 | `Sink` used for the AI (lowered ground) | Only for the free objects | Small (AI on grass and gravel) |
| 15 | GDB read flat (sub-blocks `Qualifying`, `RaceEvents` mixed with the keys) | Tree | None today, risk of a name clash |

### 5.3 Changes to make, in order

1. **Faithful SCN reader** (`parse_scn`).
   - Keys and values without case, line by line, a `MeshFile` line sets its mesh, another line sets the instance.
   - Read `Moveable`, `Special1/2`, `Pos`/`Orient`, `ZBuffer`, `ShadowCaster`/`ShadowObject` according to the rules of §1.4.
   - Store for each instance: its name, its VisGroups, its moving flag, its pose.
2. **Fixed collision without the moving instances** (`tri_append`).
   - A moving instance no longer sends any triangle into the ground, wall or collision grids.
   - Check at Brianza_JR: the `track:` line must lose the triangles of the 26 cones and 6 signs.
3. **Run-time VisGroups** (`g_run_mask`).
   - Bits 64, 128, 256 and 4096 set at the start of each session (§1.6), bits 512 and 1024 at the passage day/night, bit 32 in the mirror as today.
   - The test stays "all the bits of the instance in the mask", to do also for the objects of the pits.
4. **Complete TDF** (`ter_commit`).
   - The game's defaults; `Wet` absent = 0; `Legal` = `TRUE` only; three sound numbers per `Sound=` (table of §3.5); `InsideColl`/`OutsideColl` and `InsideRoad`/`OutsideRoad` with their file; `WallSkids`, `TopSpeed`, `FilterID`, `IncludeTracks`/`ExcludeTracks`; list of the `Reaction=` kept for the drawing.
   - Block stored in **each** material of the scene, not only those of collision.
   - Remove the use of `Sink` for the AI (`terrain_offset`, `physics.c`) when the AI is touched.
5. **GDB as a tree**: top block, `Weather` blocks per session with the fallback table of §2.3, `AIDryGrip`/`AIWetGrip` by default from the material of cell 0.
6. **Free objects** (new module, for example `objects.c`, called by `race.c` and `physics.c`).
   - Inventory and numbering (§4.1), properties and overrides of the GDB (§4.3), recentring, sleep, waking, advance at 40 Hz (§4.4).
   - Contact with the cars: connect the feeler pass of the player (`physics.c`) and of the AIs, according to `spec_collisions_joueur.md` §12.
   - Sound `VS_HIT_CONE`; removal (§4.6); putting back at each session (`race_load` / start of a session) (§4.7).
   - **Drawing**: each object outside the merged batches, in a batch of its own with a model matrix, like the cars. The LOD and the VisGroups apply as to the other instances.
7. **Replay of the objects** (`replay.c`): events class 0, types 0 to 5, written at the waking and at the stop, replayed at the playback (§4.8).
8. **`ROTATE` animations**: separate batch with a matrix; continuous rotation first; sweep and pause after reading the update again (§8).
9. **Detached parts**: replace the simulation of `spin.c` by the objects of §4.9 (same laws, collision with the cars, clock of the simulation).
10. **Lighting according to the hour**: with `spec_shaders.md`, after a dedicated study of `sub_5C3C80` (position of the sun, blend law, state of the fog).
11. Later: clouds and sky domes, omni night lights, pylon of the numbers (`Scoreboard…`), helicopter.

---

## 6. Check values (for the port's tests)

- **Brianza_JR, SCN counts**:
  - 531 instances, 531 `MeshFile` lines;
  - 102 collision meshes (of which 44 also ground), 44 grounds;
  - 15 `Render=False`, 35 `ShadowObject`, 68 `ShadowCaster`;
  - 34 moving instances (`skyboxi`, `Sky`, 26 cones, 6 signs);
  - 5 triggers, 1 directional light;
  - VisGroups: 0 (210), 36 (125), 32 (87), 225 (27), 38 (22), 100 (18), 228 (17), 230 (8), 4 (7), 102 (5), 292 (2), 34 (2), 2 (1).
- **Brianza_JR, objects**:
  - cones `Cone_01`…: `CONE`, 2.5 kg, μ_ground 0.8, stiffness 1,425.6 N/m, material `CRNRSTAT` without a TDF block;
  - signs `sign_tmrkr…`: `SIGN`, 5 kg, inertia taken from the box of the mesh, material `PROPSTMRKRS`;
  - all with `VisGroups=(32)`: absent from the mirror with `Rearview Cull`.
- **Brianza_JR, test of a cone**: the car touches it at 50 km/h. Expected:
  - the cone flies off, the hit gives the sound 50;
  - it stops within a few seconds;
  - if it stays on the road, it disappears 30 s after the stop;
  - it comes back to its place at the next session;
  - the car undergoes only a small hit (depth 10 %, μ 0.2) instead of a wall.
- **Orchard Lake Oval**:
  - 275 instances, 77 collision meshes (27 also ground), 6 `Render=False`, 8 `ShadowObject`;
  - 4 moving instances (sky, 2 `RotateY10_ScrTwr` without collision, at 10 rpm);
  - 27 omni + 1 directional;
  - no free object;
  - race weather 28/32 °C.
- **Lienz_24H**: 4 cones, 76 posts, 49 signs, 12 `ROTATE`; day/night: 14 day instances, 10 night ones.

---

## 7. Corrections to the existing notes

- **`spec_replay.md`**, class 0, types 0 to 5: these are not events of the camera director. `dword_74EFF8` is the manager of the free objects. The types 0 to 5 are the states of the cones, posts, signs, wheels, wings and pieces (§4.8).
- **`spec_physique_inventaire.md` §4.13.19** and **`spec_pneu_joueur.md` §3.14**:
  - `SINK` has a reader, the ground height of the free objects (§4.4); still none on the tyre side;
  - `TOPSPEED` serves the dust (maximum density at this speed);
  - `SPRING` and `DAMPER`: still without a reader found.
- **`spec_collisions_joueur.md` §12**: to be completed with the properties per type (§4.3), the sleep, the removal, the putting back per session and the replay (§4.4 to §4.8). A moving instance without an object prefix has no collision.
- **`PORTING.md` §11 "ShadowObject / Render / VisGroups"**:
  - "bits ≥ 32 always loaded" stays true at the loading, but the bits 64 to 4096 are filtered at the drawing according to the session and the hour;
  - the entry "`Rearview Cull`: PLR bit not wired" of the uncertainties is already resolved by `spec_perf.md`.
- **`PORTING.md` §14, uncertainty 3 (`AmbientTemp`)**: the game takes the `Weather` block of the session (§2.3).

---

## 8. Uncertainties

1. **Law of the lighting according to the hour** (`sub_5C3C80`): thresholds, fade of the four sets of colours, position of the sun. The "Day" colours expected at Brianza_JR at 14:00 are deduced, not measured. A dedicated study is needed before porting.
2. **`ROTATE` sweep with `D` and `P`**: back and forth or a turn in jerks. The per-frame update was not read again.
3. **Ground contact points of a cone, a post or a sign** (`sub_557E50`): number and place not read again. Starting hypothesis: vertices or corners of the box of the mesh.
4. **Sharing of the object–car position correction**: the mass of the car seems taken as 1 in the pass of the objects. Probably, the car is not moved by this pass.
5. **Fields of the falling asleep**: the third condition ("resulting effort still strong") is deduced from the fields read, not followed up to their writing.
6. **Sound of a car–object hit**: 50 (`VS_HIT_CONE`) probable, not followed in `sub_59AC10`.
7. **Material without a TDF block** under a tyre or in a hit: behaviour not followed (null pointer). The cones and signs of Brianza are such.
8. **`Render=False` on an instance line**: resolved in §10.8 (corrected on 18 November 2026): the instance is not drawn, its children are (**M**); four RallyWorld scenes put it on `skyboxi`, parent of `Sky`.
9. **`Special2=(1)` of the `CrowdRegion` of Lienz**: use not found (zones of crowd noise, probably).
10. **Pieces of the cars between two sessions**: their putting back is done with the car, not by `sub_4440C0`. Not followed.
11. **`Skybox Positioning`** (PLR) and scrolling of the clouds: not read again.
12. **Choice between several `Weather` blocks of the same name** (number linked to the acceleration of time): not detailed; no installed GDB has any.

## 9. Uncertainty resolved (16 November 2026, third pass)

- **§8 No. 10, pieces of the cars from one session to the next** [H]: the reset of a car (`sub_480D90`, at the restart of the session and at the return to the monitor) calls `sub_590210`, which puts the wheels and the wings back on the model (+3301, +3302, then `sub_58D060` which applies the display again; made precise on 25 November 2026: +3301 and +3302 are the flags "wheels present" and "driver present", the pieces, wings, wheels and `DEBRIS`, are put back by `sub_5900A0`, `spec_deformation` §5); only at the restart (first argument 1), `sub_58FAF0` ~~removes from the world the free pieces of this car (its list +1066, `sub_58A830`)~~ brings the body's deformation back to rest and empties its list of operations (its list +1066 is the deformable instances', `sub_58A830`: reading corrected on 23 November 2026, `spec_deformation` §5) and empties its eight slots (the HUD's places). At the return to the monitor, the fallen pieces stay where they are. The port puts the pieces back on the car in both cases (`to_start`: `spin_car_repair`, `phys_take_detached`; the AI is remade at each session); the free pieces of the cars are the work item "Detached parts" (INVENTAIRE §6), which must remove them at the restart of the session only.
- **§8 No. 12, several `Weather` blocks of the same name** [H]: the block is looked up by `sub_60D3A0`, which returns the **first** child of the name (without case); the following ones are ignored (`Weather` = 5, the block of the GDB, `sub_5C6860`; `Weather` = 4, the file `weather.txt`, `sub_5C2B60`). The step at a quarter of the time scale (σ × 4 truncated, bounded to 0..60) is that of the hour, not a choice of block. Ported (`track.c` `gdb_load`, `weather.c` `weather_text_block`: the first `Weather` block and, inside it, the first block of each session); no installed GDB has two.

## 10. Free objects and pieces of the cars: new reading of 16 November 2026 (copy `p1_susp`)

Read in `sub_557700`, `sub_558370`, `sub_558470`, `sub_558680`, `sub_5DD130`, `sub_558BF0`, `sub_5541F0`, `sub_559C50`,
`sub_557890`, `sub_557A60`, `sub_557E50`, `sub_443510`, `sub_441140`, `sub_445A50`, `sub_444220`, `sub_441C90`,
`sub_443D40`, `sub_445660`, `sub_5DFD30`, `sub_5A7BD0`. **H** unless stated. Replaces the parts of §4.3 to §4.9 that it contradicts
and resolves the uncertainties 3, 5, 7, 8 of §8.

### 10.1 Body (`sub_557700`)
Keep-awake 25 s (wheel 50), falling-asleep rate 0.04 (wheel 0.02), drag 0.001 / 0.0005 (sign 0.005 / 0.005). Keys of the
GDB: the key of the type then that of the instance's name, `(m, Ix, Iy, Iz, k, c, μ)`: > 0 replaces, < 0 multiplies, 0 keeps.

### 10.2 Contact points (§8 No. 3 resolved)
- Object (cone to piece, `sub_558680`): the vertices of the **largest** mesh; the farthest from the origin, then each time
  the farthest from those already taken (the first of equals), 8 at most; each pushed out by s = (m/k)√2 + 0.015 m if it is beyond
  s; reach = the farthest; point 0 = the origin, the first one taken goes last.
- Wheel (`sub_558370`, `sub_558470`): 9 points; half-width = box x / 2 + m/k; radius = m/k + max(box y, box z) / 2;
  at each half-step, the bottom of the world in the plane of the wheel: on the side of the lowest x, the rim at the bottom, at +90°, at the top, at
  −90° and the hub; on the other side, at the bottom, +90°, −90°.

### 10.3 Half-step (`sub_558BF0`)
Gravity; drag c·v² per axis (vector of the squares bounded to 16,384); segment 0 from the old centre to point 0, the others from the
centre to the points, radius of the segments = max(|offset|, reach); AIW point redone after 0.75 m; **on the road** if
the lateral distance is within (−(w_l − r − 0.5); w_r − r − 0.5), w = the smallest of the three points (itself and its neighbours) of the
collision widths (`wp_dwidth`): HAT at the N + 1 points, height = ground + `Sink` + 0.02, normal of the curved surface;
**elsewhere**, the track query (grid, list C, last cut). Forces at the touched points 1..N−1: F = kδ − c v_n if
δ ≥ 0 (half if F < 0), bounded to 131,072 N; friction μ F u_t (u_t brought back to 1 if it exceeds 1); sharing largest /
sum. End of the step: if segment 0 cuts, moved by ((H − P₀)·n + 0.01) n, the velocity along n removed entirely.

### 10.4 Advance, sleep, removal (`sub_559C50`, `sub_557890`) (§8 No. 5 resolved)
- If min(end of keep-awake, end of life) ≥ now: 2 half-steps; fall under −100 m/s: stop. Sleep:
  k₁ = bound[1; 5](5 (t − end + keep-awake) rate), k₂ = max(1; 0.05 N); awake as long as |v|² ≥ 0.04 (k₁k₂)²,
  |ω|² ≥ 0.0009 (k₁k₂)², |F|²/m ≥ 0.04 (k₁k₂)² or |I⁻¹T|² ≥ 0.0009 (k₁k₂)²; otherwise velocities zero, end of keep-awake =
  now.
- Otherwise: t₀ = end of keep-awake + `Debris Removal`, at most the end of life; once passed, a removable object goes to 10⁹ m; it leaves
  the list of the awake ones in all cases. Removable: a piece of a car always; a cone, a post or a sign
  if its distance to the nearest AIW point (full search) minus the road width on its side is under reach + 1 m.

### 10.5 Object against object (`sub_557A60`, `sub_557E50`)
Radius max(0.05 |v|; reach); object query; against each other one (A then B): the segments of this object (start moved
by 0.025 × the relative velocity, local frame) against the CollTarget triangles of the other; C = (H + F)/2, n of the face,
δ = (H − F)·n; whole relative velocity brought back to 1 m/s; j = −min(v_n; 0)/K; P = j n − 0.25 j w; sharing; impulse
to both (`sub_444000`); correction: s = δ m/(m + m'), itself δ − s, the other −s along n. The car is not in this
pass (§8 No. 4: it is in its own).

### 10.6 Pieces of the cars (§4.9 completed; `spec_contact` §17.4 to §17.6)
- One object per car and per piece (wheel slot × 4 + wheel, wing × 2, `DEBRIS` × 12), built from the instance of
  the car at the launch: values of the type, keys of the GDB (type, then name of the instance), contact points, **then** the seven
  values of the car's damage file; end of life `Parts Duration` (PLR, 1,000 s); launch state; woken.
- The origin of the object is that of the instance ~~(its pivot): no recentring on a CG (`sub_442B20` serves only the
  types 0 to 2)~~: **corrected on 23 November 2026** (`spec_contact` §18): a wing's or a `DEBRIS`'s instance was centred at
  the car's load by the same `sub_442B20` (0.3 mean of the first mesh + 0.7 centre of the box), a tyre's on the centre of
  its box (+ `WheelOffsets` in x); `sub_443510` recentres only the types 0 to 2 because the pieces already were. Its axes
  are those of the car; its vertices are those of the GMT less the centring, turned by them.
- No event at the launch: the replay has the piece at its first stop; the word of the pieces present on the car makes
  the piece disappear from the car at the right moment.
- Restart of a session (`sub_480D90`, `sub_58FAF0`, the latter: the deformation, `spec_deformation` §5): the free pieces of each car are removed from the world; at the
  return to the monitor, they stay.

### 10.7 Material without a TDF block (§8 No. 7 resolved)
Under a tyre: no ground (`spec_sol_hat` §1). In a hit (`sub_5A7BD0`): the null pointer is tested at each reading:
sound 40 (and its drawn variant), neither sparks, nor marks, nor the flag of +0x3429.

### 10.8 `Render=` (§8 No. 8 resolved; **corrected on 18 November 2026**, copy `p2_2`)
~~`Render=` and `Visible=` are read only on a `MeshFile` line … On the line of an instance, they are ignored: the instance
and its children stay drawn.~~ **Wrong**: `sub_5DFD30` cites `RENDER` twice, the first reading had seen only the
first.

- Line that has `MESHFILE` (branch of the mesh, after its loading): `VISIBLE` then `RENDER`; a value other than `TRUE`
  sets the flag 0x1000000 of this mesh (not drawn), `TRUE` removes it. **H**
- **Any other line of the block** (branch of the instance, with `Pos`, `Orient`, `Moveable`, `Stamp`, `Billboard`,
  `ReflectPlane`, `Planes`, `Special1/2`, `Actor`, `Response`): `RENDER` other than `TRUE` sets the flag **0x40000 of
  the instance**, `TRUE` removes it. `VISIBLE` is not read there. **H**
- A mesh keeps its instance (+0x15C, written by `sub_5D4A10` at the loading of the GMT); the test of a mesh against the view
  (`sub_5E6F00`) returns "not in the view" if its instance has 0x40000: the meshes of the instance are not drawn, at
  each frame, so **whatever the place of the line in the block** (before or after the `MeshFile`). **H**
- The children are separate instances, tested by their own flag: they stay drawn. The same flag is the one
  that `sub_5D2FC0` sets to hide "the instance alone" (`spec_ciel` §3.2). **M**
- The collision (`CollTarget`, search grids) does not read this flag. **H**
- Installed content (150 SCN of the base game and of RallyWorld): 122,935 instances in 134 scenes have `Render=False` on an
  instance line (collision walls `Collision_NN`, `objc_N`, triggers `xfinish`, `xsector1`…), all the scenes of the
  base game included; 103 lines `MeshFile … Render=False`; no `Visible=False`; none on the `Instance=` line
  itself; two after the `MeshFile` (R-DESERT); four hidden instances have a child (`skyboxi` → `Sky`). No car GEN
  (2,642) puts `Render=` on an instance line.

## 11. Animated objects of the tracks and of the cars (16 November 2026, copy `p2_2`)

Read in the exe 1.255 for the behaviour only (no output copied). **H**: read directly; **M**: deduced with good
confidence; **B**: assumed. The `sub_…` are only landmarks.

### 11.0 The engine's texture animation (base of §11.2 and §11.3) — H

- **The animated stage.** A material stage with several images (`<base>NN`) keeps its reading order (of the file
  numbers), a **mode** (the word that follows the order in the GMT) and a **rate** that the loader stores inverted: the
  period is 1 / the value of the file (`sub_5D92A0`). Bits of the mode: the low 4 are the kind (1 loop, 2 once, 3
  back and forth, 4 once then instance switched off, any other: no step); 0x100 "skip entry 0". The materials
  are global by name (`spec_modeles_voiture` §4.8): a same material has only one stage, so only one clock.
- **The clock of the stage** (`sub_5D12F0`, once per frame from the drawing of the scene, on the frame's game time;
  in replay playback, |the playback step|): as long as the period exceeds the accumulated time, the stage is "at rest" and the accumulated time gets
  the frame's time; otherwise the stage is "due" for this frame and the accumulated time becomes the remainder of its division by the
  period (the time of this frame is not added). A rate of 0 gives an infinite period: never due.
- **The counter of the primitive.** Each primitive (a material group of a mesh) has its counter and two
  flags, "stopped" (0x100000) and "held" (0x200000). At each **drawing** of the mesh in a view (`sub_5EAA40` calls
  `sub_5D1400` after storing the primitive), if the stage is due, the primitive is neither stopped nor held and the
  counter is under the number of entries n, the counter advances: loop, +1 and back to 0 at n; once, +1 up to n − 1;
  back and forth, from n − 1 it goes to −(n − 1) then +1 at each step (|counter| is read); "then switched off", +1 and at n
  the instance is switched off and the counter is −1. With 0x100, a counter that reaches 0 goes to 1. A primitive drawn
  in two views (view and mirror) advances twice in the frame where the stage is due.
- **The image shown** (`sub_5D1350`): stopped, the file 00; otherwise the file of the order at |counter|.
- **The four calls** on an instance (each on all the primitives with an animated stage of its meshes): "play"
  (`sub_5D18E0` → `sub_5D1640`) lifts the two flags and sets the counter to 1 with 0x100, else 0; "hold" (`sub_5D1920`
  → `sub_5D1770`) sets "held" and sets the counter likewise; "stop" (`sub_5D18A0` → `sub_5D1510`) sets "stopped";
  "set image k" (`sub_5D1960` → `sub_5D0950`) sets the counter to k if k is under n.
- **At the start** a primitive is neither stopped nor held, counter 0: a stage of kind 1 to 4 **plays by itself** from the
  loading. On the installation (GMT of `GameData\Locations`): 63 stages of kind 1 (flags `flags01.gmt` of Essington
  with 9 images and 50 /s, glows of the pits, caution lights), 3 of kind 3 (`startbox.gmt` of `commonmaps.mas`), 86
  of kind 5 and 948 of kind 6 (without a step: the sky, the lights set by the code).

### 11.1 The pylon of the numbers (`onscreen.cpp`: `sub_4BAF80` reading, `sub_4B7670` at each frame) — H

- **Keys of the GDB**, read at the initialisation of OnScreen (`sub_4BB340`), names put in capitals: `ScoreboardFont`
  (`SCOREBOARDFONT.BMP`), `ScoreboardBackground` (`SCOREBOARDBKG.BMP`), `ScoreboardMaxEntries` (32, integer),
  `ScoreboardStartX` (0), `ScoreboardIncX` (0), `ScoreboardStartY` (10), `ScoreboardIncY` (16), `ScoreboardScaleX` (1),
  `ScoreboardScaleY` (1). The font is an ISI sheet (`PORTING` "Cockpit fonts") loaded to be written into a
  texture, white; the scale is that of the font. The texture aimed at is **the texture of the scene** with the name of
  `ScoreboardBackground` (a texture of a material of the track; none: no pylon). Jacksonville500, Lienz, NAS,
  Nürburgring and Orchard Lake have the keys; Brianza has them as a comment (the defaults have no texture there: nothing).
- **At each frame of a session** (OnScreen, `sub_4BAE20`, in replay playback too), if the font and the texture exist: a
  countdown on the frame's real time; once below 0, it starts again at **1 s** and the texture is remade:
  1. it takes back its original image ("texture refresh" from its system copy, `sub_5CDA10`);
  2. for i from 0 to min(number of cars, `MaxEntries`) − 1: the car in place i + 1 (`sub_483F60`, the order of the
     standings); its number (the `Number` of its VEH, 7 characters at most, `sub_47F890`) is written with the pen at
     x = rounding((IncX·i + StartX) / ScaleX), y = rounding((IncY·i + StartY) / ScaleY), each glyph as everywhere in the
     game (`sub_5E2980`: its whole cell × the scale, corner at (pen + 0.5) × scale, advance by the width of the glyph).
- The stage of the texture carries the bit 0x2 (render target): a single level.

### 11.2 The caution lights of the ovals and those of the pit entry (`steward.cpp`) — H

- **Loading** (Steward::Init, `sub_48BD00` then `sub_487BF0`): for **each instance of the scene whose name contains
  `CautionLight`**, a light whose glow is the instance `CAUTIONGLOW` followed by what comes after `CautionLight` in the
  name ("Could not find light / glow" in the journal if one is missing). The three fixed pairs of the steward are made
  likewise: `STARTLIGHT` / `STARTGLOW`, `PITLIGHTIN` / `PITGLOWIN`, `PITLIGHTOUT` / `PITGLOWOUT`. At the creation, each
  instance found is **stopped and set to image 0** (§11.0: its file 00).
- **Setting a state n** (`sub_487B50`, only if it changes; outside replay playback it is also sent to the replay and to the network):
  n > 0, the light and the glow **play** then take image n; n = 0, they are **held** then take image 0.
- **The caution lights** (`sub_487D30`, called at the changes of phase and of the yellow): phase 7 (session stopped) →
  2; phase under 5 → 0; otherwise according to the state of the steward's yellow: 1 to 5 → 1, 7 → 2, 0 and 6 (the restart) → 0.
- **The lights of the pit entry**: state 1 at the start of each session (`sub_489470`, with the start lights at 0 and those
  of the exit at 2), without any other change in solo.
- Jacksonville500: `CautionLight01` to `10`, without `CautionGlow`; material `CAUTIONLIGHT01` with 3 images, order (0, 1, 2),
  mode 0x101 (loop without entry 0), rate 5: on, they show 1 then 2 alternately every 0.2 s (plus
  one frame); off, the image 00. Brianza: `PITLIGHTIN` (`GRPITLTA` order (0, 1, 0), `RDPITLTA` (0, 0, 1)) and
  `PITGLOWIN` (`GPITGLOWA` (1, 1, 0), `RDPITGLOWA` (0, 0, 1)), mode 6: stopped at the loading (files 00, all off),
  then the state 1 at the start of the session switches on the green.

### 11.3 The roof lights of the safety car (`sub_5B2BA0`, `sub_58D890`) — H

- The graphics object of a car is housed in the vehicle at +0xAB4 (read again on the replay decoder `sub_480F30`: brake
  +0x17A9 ↔ +0xCF5, reverse +0x17AB ↔ +0xCF7, headlights +0x17AD ↔ +0xCF9, warning +0x17AF ↔ +0xCFB). The "active" byte +0x17AF
  of the safety car **is** its warning byte: its update writes it each time, 1 as long as it leads (active;
  on entering the lane, it deactivates and the byte falls back to 0), 0 otherwise. For any other local car, only the
  reset writes it (0).
- At each frame (`sub_58D890`), when the byte changes: on, the instance `WARNINGLIGHT` takes **image 1 then plays**;
  off, **image 0 then is stopped**. Playing after the image sets the counter back to 0 (1 with 0x100): it is the mode of
  the stage that does the rest.
- `Warning Light Anim Speed` (PLR, "Safety car light animation", 4, from 1 to 128) is **registered and never read**:
  no reading of its value in the exe (neither of its address, nor of its offset in the PLR object outside the copies).
- What this gives: the Hammer PC (`HAMPC_BRAKEFLASH` order (0, 1, 2, 3), `SEQLIGHT01` to `03`, all in **mode 6**) stays
  on its entry 0, the file 00, **transparent**: in 1.255 its lights are not seen, on or not. The Samur of
  RallyWorld (`WARNINGLIGHTSAMUR`, mode 0x101, rate 1) shows 1, 2, 3 at one image per second as long as it leads.
- Corrects `spec_phares.md` §5.2 ("in solo it stays off") and `spec_safetycar.md` §3.3.3 ("probably").

### 11.4 The suspensions pulled with the wheels (`vehgfx.cpp`: `sub_58F0A0`, `sub_58B9E0`, `sub_58BF10`) — H unless stated

- **Keys** (`sub_58F0A0`, the damage file read again by the graphics): `FLSuspIns`… (the instance, in capitals) and
  `FLSuspConn=(a, b)`… (two fractions). The constructor does not set `SuspConn`: without the key both are 0 (**M**:
  memory set to zero), which pulls nothing. The 11 installed files that have them write (0.0; 1.0).
  (`spec_physique_inventaire` §4.20 calls them "not read": it is true of the physics' reader only.)
- **At the loading** (`sub_58B9E0`), for each wheel (FL, FR, RL, RR): the instance of its `SuspIns`, else `SUSPENSION`
  (of which only the vertices closer to this wheel than to the three others are then kept, `sub_5891C0`, at the places of the tyres);
  of its meshes, **the last with `LODIn` 0**. Without such a mesh: "Disabling suspension deformation because instance
  has no mesh with an LOD switch in of 0.0", the wheel is not pulled (and `SUSPENSION` is no longer tried for the following
  wheels). For each vertex kept, put in the car's frame: m and M the smallest and the largest |x|;
  inner I = m + a·(M − m), outer E = m + b·(M − m); weight w = (|x| − I) / (E − I) bounded to [0; 1], 0 if E ≤ I;
  and its offset to the wheel in the wheel's frame at the loading (tyre reset: steering 0, its camber).
- **At each frame** (`sub_58BF10`, from `sub_58D890`), for each pulled wheel whose tyre is present: the vertex goes to
  its rest + w × (its recomputed place − its rest), the recomputed place being the current wheel (x and y of the tyre, z of the
  loading) plus its offset turned by the current camber (the vertical of the wheel, without the steering, in the
  x-y plane). The inner vertices stay on the body, the outer ones follow the wheel.
- **When** (`sub_58D890`): only if the car is closer than 400 m to the ground camera (or outside the main
  view), if the view is not a cockpit camera while the front wheels of this car are not drawn there
  (`Wheels Visible In Cockpit` and `FrontWheelsInCockpit`), if it is the watched car with `Player Detail` ≥ 1 **or**
  a replay is being played, and closer than 50 m. Wheels pulled according to the display mode: exterior the four, cockpit the two
  front ones, TV cockpit the four with `Shadows In TV Cockpit`, else the two front ones; mode 3 none. Outside these cases the
  mesh keeps its last shape. The steering wheel and the arms (`spec_cameras` §5.1) follow the same 400 m gate.

### 11.5 What the port does with it (rfvita, branch of work item 7)

- `texanim.c`: §11.0 (clocks per material name, `texanim_tick` once per frame in `track_publish` on the frame's
  game time, the four calls, the step at each drawing). Track (`track.c`): one batch per instance and material for
  each animated material of kind 1 to 4 and for the steward's lamps; the step is made at the drawing of the batch in a view
  (the game: at that of each primitive; a batch of the port is an instance and a material). Cars (`spin.c`): one
  animation per piece of the model, one step per view; the cars of a same model advance together.
- Pylon: `pylon.c` (ISI sheet, background picture, composition on the processor each second of real time, written into
  one of two "face" textures alternately); the batches of the track whose base map bears the name of
  `ScoreboardBackground` show it.
- Lights: `track_caution_lights` (the steward at 40 Hz, `race.c`), `track_pitin_lights(1)` at the start of each session;
  `STARTLIGHT` / `PITLIGHTOUT` keep the port's model (`apply_signals`), which gives the same image after the start of the
  session.
- Roof of the safety car: `spin_set_ghost_warning` (its "leads" from `ai.c`, `AiYellowInfo.sc_on`).
- Suspensions: `spin.c` (`susp_prepare` at the loading of a race model, `susp_begin` / `susp_vbo` at the drawing); the
  pulled vertices of a car are written into a block of the graphics card per car and per frame (ring of 12 per
  piece), kept for its other views of the frame; the camber is not pulled (the port's wheels draw none); outside
  the conditions, the rest shape (the game: the last shape); in a replay, 4 cars at most per frame.
- Steering wheel: the 400 m gate keeps its last angle (`spin.c`).

## 12. Integration of the free objects (new reading of 16 November 2026, night, copy `p1_susp`)

Read in `sub_558BF0`, `sub_559C50`, `sub_557700`, `sub_623410`, `sub_623640`, `sub_6249C0`, `sub_6248A0`, `sub_622FD0`,
`sub_557620`, `sub_623100`, `sub_6231C0`, `sub_5577C0`, `sub_5577F0`, `sub_624710`, `sub_6246E0`, `sub_634B20`,
`sub_633E90`, `sub_557810`, `sub_441BC0`, `sub_444220`, `sub_445A50`, `sub_443510`, `sub_4418D0`, `sub_558B70`,
`sub_557A60`, `sub_557E50`. **H** unless stated. Completes §10.3 and §10.4 (the "half-step").

### 12.1 The body (generic rigid-body class, base of the object at +220)
- **State**: place, axes (3 × 3 matrix, rows: a vector of the body goes to the world through R), velocity, **angular momentum L**
  (world). Derived: the inverse inertia of the world I_w⁻¹ = R diag(1/I) Rᵀ (`sub_622FD0`, redone at each change of the
  axes) and the rotation **ω = I_w⁻¹ L** (`sub_557620`). The rotation is never integrated for itself: no
  gyroscopic term ω × Iω is computed.
- **Mass, inertia**: `sub_5577C0` (m and 1/m), `sub_6231C0` (I and 1/I, without a guard); for a piece, the values of the damage
  file (`sub_4418D0`); spring, damper, friction by `sub_5577F0`.
- **Efforts**: force and torque accumulated; `sub_6249C0` adds F at a point (arm r): force += F, torque += r × F.
- **Impulse** (`sub_6248A0`, called by `sub_558B70`): velocity += J/m, L += r × J (r = point − place), then ω from L.
- **Imposed rotation** (`sub_624710`, at the launch of a piece and at a replay event by `sub_444220`, at the stop):
  ω given, L = R diag(I) Rᵀ ω (`sub_623100`) with the axes of the moment (set just before). Asleep, stopped (fall), frozen:
  velocity, ω and L at 0.

### 12.2 The step of 12.5 ms (two evaluations, `sub_558BF0`)
- **First evaluation** at the start of the step: F₀, T₀; then `sub_623410(h/2)`: the starting state is kept (place, axes,
  velocity, L, and F₀, T₀); place += v·h/2; velocity += F₀/m·h/2; axes ← Rot(ω·h/2)·R; L += T₀·h/2; I_w⁻¹ redone; ω
  from L.
- **Second evaluation** at this midpoint: F₁, T₁; then `sub_623640(h)` starts again from the kept state: place = place₀ + v_m·h;
  velocity = v₀ + F₁/m·h; axes = Rot(ω_m·h)·R₀; L = L₀ + T₁·h; I_w⁻¹ redone; ω from L.
- **Rotation of a vector** (`sub_634B20`): the exact rotation of angle |w| about w (cosine, sine), multiplied on the left
  of the axes (`sub_633E90`); **never an orthonormalisation** of the axes.
- **No control of the step**: `sub_623640` returns a factor (ratio of the variation of the force to the force + 128 m, of that
  of the torque to the torque + 128 I_min, brought back to 0.5 / ratio beyond 0.5), which `sub_558BF0` throws away (`fstp st` after the call);
  `sub_559C50` reads nothing from `sub_558BF0`. Two fixed steps per pass at 40 Hz, always.
- **End of the step** (displacement segment cut at the second evaluation): `sub_557810` moves the place by
  ((H − P₀)·n + 0.01) n **and writes the moved place as the start of the next displacement segment** (+200); the velocity
  along n is removed.
- **Sleep** (`sub_559C50`): |F|²/m of the last evaluation and |I_w⁻¹ T|² with the inverse inertia **of the axes after the
  step** (the one that `sub_623640` has just redone).

### 12.3 Object against object (`sub_557A60`, `sub_557E50`): read again, in line with §10.5
Radius max(0.05 |v|; reach); start of segment 0 moved by 0.025 Rᵀ(v_other − v) (local frame), the others from
the origin; record: C = (H + F)/2, n of the face, δ = (H − F)·n, v_n and effective masses by `sub_624750` for the
two, w = whole difference of the velocities brought back to 1 m/s, j = −min(v_n; 0)/K, P = j n − 0.25 j w; sharing max / sum
for j and for δ (1 if there is only one record); for each record, the impulse to itself then the opposite one to
the other; correction s = δ m/(m + m′), m′ = 1 for a car; itself by δ − s, the other by −s along n.

### 12.4 Consequences (M, deduced from the rules above)
- **Nothing grows without contact**: in flight, L is constant (drag aside), |ω| ≤ |L| / I_min; the contact efforts
  are bounded (131,072 N per point, sharing max / sum). No "not a number" state can arise from the physics; only
  impossible file values (zero mass, inertia or stiffness) could (1/m, 1/I without a guard).
- **Stability of the scheme**: the explicit midpoint at h = 12.5 ms is unstable for a contact point whose effective
  mass m_eff = 1/(1/m + |r × n|²/I) makes c·h/m_eff > 2 (amplification 1 − x + x²/2 of the normal velocity at each step
  in contact) or ω_n·h = h √(k/m_eff) large. The reach of the points depends on the **pivot** of the piece's GMT (the origin of
  the object, §10.6): a piece whose pivot is on it (front wing of the rTrainer: reach 0.59 m, m_eff ≈ 2.9 kg,
  c·h/m_eff ≈ 0.28) is stable; a piece whose pivot stayed at the centre of the car (bodyworks of RallyWorld:
  bumpers at 1.3–2.2 m from their origin, `MassInertia` 10 / 1 / 0.5 / 1.5, `CollParams` 3,600 / 65) gives m_eff ≈ 0.24 kg,
  c·h/m_eff ≈ 3.4: each contact multiplies the normal velocity, the bound of 131,072 N limits each step, and the piece can
  fly off at 100–200 m/s. ~~It is the game with these files.~~ **Corrected on 23 November 2026** (`spec_contact` §18): the
  game centres each wing's and each `DEBRIS`'s instance at the car's load (0.3 mean of the first mesh + 0.7 centre of the
  box), and each tyre's on its box: the object's origin never stays at the car's centre. A thin, long piece keeps its points
  within reach of its half length around its centre (the F1 2000's suspension `DEBRIS8`: farthest vertex 2.14 m from the
  pivot, 0.35 to 0.68 m from the centre; `Part8MassInertia` 9 / 1 / 1 / 1, `CollParams` 3,600 / 65: c·h/m_eff ≈ 3.9 with
  the pivot, 0.2 to 0.5 centred). The fast flights of §12.5 came from the port's missing centring.
- **Object resting on its origin** (all its points above it, same cause): only the displacement segment holds it
  (no friction: it slides until the end of its keep-awake); passing from the ground of the track to the road (HAT + `Sink` +
  2 cm), its origin finds itself under the surface and it goes through it. Outside the collision meshes of the scene (beyond the
  fences), nothing holds an object; the fall stops at −100 m/s (§10.4).

## 13. Drawn wheels, suspensions and animation counters per car (16 November 2026, evening, copy `p2_5`)

Completes §11.0, §11.4 and §11.5. **H** unless stated.

### 13.1 Where the clock and the counter of a texture animation live

- The **clock** is that of the material's stage: a list of the engine (`sub_5D12F0`), one entry per animated stage, advances once
  per frame (§11.0). The materials being global by name, two cars of a same model share the clock.
- The **counter** and the "stopped" / "held" flags are in the record of each primitive **of the drawn
  instance** (132 bytes per primitive, array of the instance; counter at +0x4C). `sub_5D1350` reads the image shown on the
  primitive being drawn, and the four calls (`sub_5D1640`, `sub_5D1770`, `sub_5D1510`, `sub_5D0950`) walk the
  primitives of the instance aimed at. Each car has its instances: each car therefore has its counters, which advance at its
  own drawings (§11.0: one step per view where it is drawn, when the stage is due). Two cars of a same model,
  drawn a different number of times, show different images; the roof light of a car (`WARNINGLIGHT`,
  §11.3) does not touch another car of the same model.

### 13.2 The drawn wheels (`sub_588E20`, `sub_588D50`, `sub_56BBE0`)

- Car of the full physics (the player, and any car driven by the multibody): `sub_56BBE0` gives the graphics,
  for each wheel, the orientation of its body and that of its upright in the frame of the body; `sub_588E20` sets the
  wheel in the orientation of its body (camber, toe and steering together, the wheel's own rotation apart) and
  the upright in its own.
- Car of the AI model: `sub_588D50` turns the wheel only by the steering, about the vertical of the body.

### 13.3 The pulled suspensions

- The turn of §11.4 (`sub_58BF10`) takes the **upright**: its vertical axis in the x-y plane of the wheel (the camber of the
  upright, without the steering). On the AI model, the upright only steers: no turn.
- No limit on the number of cars, in a replay as elsewhere: the conditions are those of §11.4 (400 m, view, watched
  car with `Player Detail` ≥ 1 or replay being played, 50 m).

### 13.4 Port (rfvita, 16 November 2026, evening)

`physics.c` `phys_wheel_axes` (axis of the wheel and vertical of the upright, frame of the body, full physics only);
`spin.c`: wheel and upright in these axes (`wheel_transform`), suspension turned by the camber of the upright,
dynamic ring of blocks (no more limit of 4 cars in a replay), last pull of each wheel kept per car outside the conditions (the last shape of §11.4, `SuspCar`), animations per car (`CarAnim`: a copy of the state
of each animated piece per car drawn with the model, made at its first drawing; the clock stays that of the
material). Check word: `log` writes "wheels drawn: axle tilt …" (camber seen from the four wheels of the player).

### 12.5 Measurements of the port (16 November 2026, night, PC without a window, Brianza_JR, words `walldrive partlog aipart`)

(Note of 22 November 2026: this sub-section of §12 stands after §13 because it was written later; it keeps its number, which other documents cite.)

- **Before** (integration of the port: rotation integrated for itself with the gyroscopic term ω × Iω, axes made
  orthonormal again): with the pieces of RallyWorld (inertias 1 / 0.5 / 1.5, very unequal), the quadratic term makes
  the rotation diverge after the unstable rebounds of §12.4, up to a "not a number" state (632 lines over 11 objects
  in one test). It is a defect of the port: the game does not compute this term (§12.1) and, in flight, |ω| ≤ |L| / I_min.
- **After** (§12.1 to §12.3 ported): no "not a number" state in any test (RallyWorld, rTrainer, SR Grand Prix,
  NSC, Lienz, Panoz; with 0 and 2 threads, identical journals). Speeds of the pieces whose pivot is on them: 18 to
  34 m/s at most. A wing of the rTrainer placed outside the collision meshes falls endlessly and stops at −100 m/s
  (§10.4), as in the game.
- **Fast flights remaining**: only pieces whose pivot is far from the vertices (§12.4). Bodyworks of
  RallyWorld (up to 330 m/s in one test); and the rear wing of the NSC (`STK_E_Spoiler_01.gmt`: vertices 1.85
  to 2.53 m behind the pivot, up to 2.66 m; `RearWingMassInertia` 10 / 1 / 0.5 / 1.5, `RearWingCollParams`
  3,600 / 65; m_eff ≈ 0.15 kg, c·h/m_eff ≈ 5.3): after a hit, two rebounds on the track took it from 25 to
  39 m/s, then from 38 to 152 m/s; it stopped at −100 m/s at about 750 m of height. The contact points do take the velocity of the point
  v + ω × r (read in `sub_558BF0`): ~~these are the game's rule and files, not a difference of the port~~ **it was a
  difference of the port** (corrected on 23 November 2026, §12.4 and `spec_contact` §18): without the game's centring, the
  origin of these pieces stayed at their GMT's pivot, at the car's centre.

## 14. Open tracks and rally stages: what the game draws, tests and finds, and where it puts the cars (1 December 2026, copy `tr_1`)

Read in exe 1.255 for the behaviour only: `sub_444640`, `sub_446AE0`, `sub_445F70`, `sub_5DD5D0`, `sub_5DD440`,
`sub_5D28C0`, `sub_5CDD70`, `sub_48EB50`, `sub_48BD00`, `sub_41CFE0`, `sub_5569B0`, `sub_587C20`, `sub_553BC0`,
`sub_47FA60`, `sub_486A50`. **H** unless stated. Measured with the port's survey of a player's catalogue (test word
`tracksurvey`, `tools/tracksurvey_diff.py`; manual, "Open tracks and rally stages"): 142 scenes, the game's 37,
RallyWorld 4.0's (from its archive and from its folder) and those of three other mods.

### 14.1 What a session draws and what it tests
- The load mask (`Track Detail`, §1.6) drops an instance and its block at the reading: it is neither drawn nor tested.
- The run mask (`dword_B24D20`) is changed by `sub_5CDD70` alone: the session's bits by `VidMan::Restart`
  (`sub_48EB50`, the table of §1.6), the day's and the night's by the weather (`sub_5C3C80`, `sub_5C6860`), bit 32 by
  the mirror. It is read by `sub_5D28C0` alone, the drawing's test, called from the views' walks (`sub_5E6F00`,
  `sub_5D5400`, `sub_5EA9E0`, `sub_54B610`).
- The collision never reads it. The fixed list is made once, at the load (`sub_444640`), from every loaded instance
  (not moving, its first mesh `CollTarget`, the five triggers aside); the track's query (`sub_446AE0` → `sub_445F70`)
  walks that list with the instance's sphere and slabs, then `sub_5DD5D0` → `sub_5DD440` tests the instance's
  `CollTarget` meshes; the one instance skipped there carries the flag 0x20000, which no VisGroups line or mask sets.
  **An instance that its session's (or the hour's) VisGroups hide keeps its collision.** Installed: Targa Florio's
  three scenes have 451 collision instances hidden in practice by `VisGroups=(100)` (spectators' fences `f…`, `fsp…`,
  `topo…`, `r…`), AppenninoAquilano four walls (`wall54_s0`…) of `VisGroups=(1024)` drawn at night only: the game tests
  them in every session, at every hour.
- A mesh hidden by its own lines (`Render=False`, `Visible=False`, a `ShadowObject` whose shadow is not made) or by its
  instance's `Render=False` keeps its collision (§1.4, §10.8): the scenes' invisible walls, on purpose (Targa_rally: 9,572
  such instances, the trees' and the banks' hulls `f_tr…`, `f_srbt…`; the catalogue's scenes 122,070 in all).

### 14.2 The timing triggers
- `sub_48BD00` (the steward's setup) looks the five up by their instance's name, `XPITIN`, `XPITOUT`, `XFINISH`,
  `XSECTOR1`, `XSECTOR2` (the names in capitals, as the reader keeps them), gives each its code (−11, −25, 0, 1, 2) and
  keeps them (the steward's +0xEC0 to +0xED0: `dword_9D5930` to `dword_9D5940`); one not found is said ("No pit-in
  poly found"…).
- `sub_444640` leaves those five instances out of the fixed list (compared by address) and puts them in the search grid
  as entries of type 7, whatever their meshes (`spec_collisions_joueur` §27).
- A car's segments are tested against **every `CollTarget` mesh of the instance**, of any LOD (`sub_5DD5D0` →
  `sub_5DD440`): the fixed list's first-mesh rule does not apply. A cut answers by the instance's response for the actor
  `VEHICLE` (`Response=VEHICLE,TIMING` or `…,PITSTOP`, `spec_collisions_joueur` §26); without one it does nothing. A
  trigger is never a wall. Its meshes are drawn as their lines say (every installed trigger has `Render=False`).
- RallyWorld's triggers hold two planes or more (`xsector1.gmt`, then `xsector1001.GMT`): 274 instances in 93 of the
  140 scene files of the installation, RallyWorld's folder and the other mods (at LaSerraDalmos the first planes stand
  on the stage, the second ones by its start); Targa_rally's `xsector1.GMT` and `xsector2.GMT` hold 8 quads or more each
  over
  the circuit's 72 km of roads, its `xfinish.GMT` 8. None of them is a wall in the game.

### 14.3 The AIW's path
`sub_41CFE0` reads `number_waypoints` and makes a table of that many entries of 0x1CC bytes (`operator new`): no bound.
Installed: Targa Florio's three AIWs hold 14,773 points, rondecevenole's 8,660, PUECHARNAL's 8,549 (the game's tracks
2,000 at most).

### 14.4 A ground triangle with a corner of no number
`spec_sol_hat` §8: left out of the ground as a flat triangle is (one installed: a mesh of RallyWorld's
BalcondeBizkaia/Goiuriaoiz).

### 14.5 Where the cars start, an open stage included
- A car's reset (`sub_47FA60`: a session's start, the return to the garage, the placing on the grid) asks `sub_486A50`
  for its place: the grid (`sub_482DF0`; `GridIndex` = the starting position − 1) when the session is the race (7) and
  its phase calls for the grid (the start's phases; **M** for their meaning), else its team's garage (`sub_482E80`,
  `GarPos`/`GarOri`); a special vehicle takes the `[AUX]` places (`sub_41B740`). `sub_59C540` then puts the car's
  point R on the place and sets it back on the ground (`spec_placement` §3.4, §3.5). A rolling start takes the
  `[TELEPORT]` places (`sub_4863B0`).
- Nothing there reads the track's shape: an open stage (its start and its finish apart, its path closed by a road back
  or a jump) is placed as a circuit is, by the AIW's places alone: practice, qualifying and warm-up from the garages,
  the race from the grid (`spec_placement` §8).
- The places are the mod's. JouxVerte's AIW is another scene's: its 3,709 path points span x −3,486 to 3,507 m and z
  −3,794 to 3,769 m, its 406 ground meshes x −2,181 to 1,335 m and z −642 to 961 m. Its grid, teleports and stalls lie
  off the ground (no surface under them: the setting back finds none and leaves the car at the place's height), its
  eleven garages are one spot of a field 2.2 km from the path, the car's nose across a road. The game puts the cars
  there too.

### 14.6 The files of a scene
Unchanged (§1.2, `spec_shared` §2): a `SearchPath` that names a folder already in the window (`PEYREGROSSE` then
`PEYREGROSSE\`) or no folder (`PUECHARNAL\PUECHARNAL`, which the mod does not have) is ignored; a mesh or a map is found
in the folders before the MAS files, by its base name, the ASCII letters without case. A GMT of no primitive (its count,
at 0x174, is 0: 55 meshes of RallyWorld's scenes, among them LaSerraDalmos's `t9_s0.gmt`, `wall0_s1.gmt`, `wall33_s0.gmt`,
`wall35_s0.gmt`) loads as an empty mesh: nothing drawn, nothing tested.

### 14.7 Uncertainties
1. The start's phases for which `sub_486A50` takes the grid (its values of `dword_9C8150` and `dword_9D4B3C`) are read,
   not followed to their meaning.
2. A car with no ground under its wheels (JouxVerte's grid): the tyres' search failing is `spec_collisions_joueur` §23
   No. 3, still open.
