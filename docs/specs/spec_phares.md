# Clean-room specification — Headlights, rear lights, brake lights, rain light and projection of the headlights (rFactor 1.255)

Recording of 15 November 2026 on the copy `p1_pneu\rf.i64` (database closed without saving, `q.py` in `DBFL_KILL`) and on the player's files, read only (GEN of the cars, GMT of the lights, `coreshaders.mas`, `cmaps.mas`). Everything is written in my own words; the `sub_XXXXXX`, addresses and offsets are only **landmarks**. Certainty: **H** high (read in the code and cross-checked), **M** medium (read, a part of the path not followed or a meaning deduced), **B** low (deduced).

Neighbouring notes: `spec_meteo.md` §2.3 (brightness), §4.5 (rain light), §6.4 (AI headlights, **corrected here** in §3.4); `spec_commandes.md` §7.1 (command Headlights); `spec_modeles_voiture.md` §3.6 (instances looked for by name), §3.8 (display modes); `spec_shaders.md` §5.5 (headlights, **replaced** by §6 here), §6.4 (buckets); `spec_pc_video.md` §1.4 and §5.2 (`Max Headlights`, `Headlights On Cars`); `spec_replay.md` §3.1 (bits of the samples); `spec_cameras.md` §1 (camera modes); `spec_perf.md` §3.8.

Structure landmarks. The car (vehicle object) carries an **included** graphics object at +0xAB0 (its first word points to the vehicle). The "wanted" bytes of the lights are in the vehicle (+0x17A5 to +0x17AD), that is at +0xCF5 to +0xCFD of the graphics object. Another family of functions (playback, network, recording) sees the same vehicle shifted by 4 bytes (+0x17A9 there means the brake, etc.): the offsets below are all given in the frame of the vehicle of `sub_5A6500`.

---

## 0. The essentials

1. **State**: each car has a "headlights" byte (+0x3CBA). The player toggles it with the command `Headlights`; the AI holds it by its rule (brightness of the sun, `HeadlightsRequired`, wet track, engine off in the pits). A "headlights shown" byte (+0x17A9) is its copy at each update; the steward can switch it on himself (§4). **H**
2. **Night without headlights**: the player hears "Headlights Are Now Required" / "Turn On Headlights: <key>"; after **15 s** cumulated (minus 2 s given back at each new warning), he is **disqualified** for "Driving In Dark Without Headlights". **H**
3. **What lights up on the model**: nothing is created or coloured by the code. The game **only changes the image** of the animated textures of the meshes `HLGLO_DS`/`HLGLO_PS` (instances `HLIGHTDS`/`HLIGHTPS`), `BLGLO_DS`/`BLGLO_PS` (instances `BLIGHTDS`/`BLIGHTPS`), and of all the pieces of the instances `REVERSELIGHT`, `RAINLIGHT`, `WARNINGLIGHT`. Image 0 off, 1 on (rear light), 2 braking. The glow comes from the material (emissive 1, blend) as for any piece. **H**
4. **The beam**: the projector `HEADLIGHT` of the GEN (`Projector=Headlight { … }`) is a **texture projector** of the engine: the texture (`HEADLIGHT1.DDS`…) is projected almost parallel along `Dir` onto **the real geometry** (track, objects, and other cars if `Headlights On Cars`), in an additive "screen" pass (`InvDstColor, One`), modulated by the **receiver's texture** and by the orientation of its surface (root of the cosine). There is **no dynamic light** (no omni, no spot) attached to the cars. **H**
5. **Settings**: `Max Headlights` (PLR, 0 to 256, 256) = number of projectors drawn per view, the nearest to the camera first, those of the watched car always at the head; `Headlights On Cars` (PLR, 0/1, 1) = the beam also lights the cars (and the moving objects). The DISPLAY preset sets them to 1/0, 5/0, 12/1, 256/1. **H**
6. **Mirror**: the beam is drawn there only with the driving cameras (nose, cockpit, TV cockpit) and onboard ones; never with the swingman nor the track cameras. The player's car is not in the mirror, but its beam can light there what is behind… in practice it points forwards, out of the field. **H** for the rule, **M** for the case of the main view (always active).

---

## 1. The keys and settings

### 1.1 GEN of the car (`sub_590CB0` at the construction of the car)

The game looks in the car's scene, by exact name (case-insensitive since the names are put in capitals at loading) **H**:

| Role | Instance | Mesh whose image is changed | Remark |
|---|---|---|---|
| left headlight | `HLIGHTDS` | `HLGLO_DS` (the mesh's name: its `MeshFile`'s, below) | image 0 set at creation |
| right headlight | `HLIGHTPS` | `HLGLO_PS` | image 0 set at creation |
| left brake | `BLIGHTDS` | `BLGLO_DS` | image 0 set at creation |
| right brake | `BLIGHTPS` | `BLGLO_PS` | image 0 set at creation |
| rain light | `RAINLIGHT` | all the pieces of the instance | |
| reversing light | `REVERSELIGHT` | all the pieces of the instance | image 0 set at creation |
| warning light | `WARNINGLIGHT` | all the pieces of the instance | texture animation started / stopped |
| beam | projector named `HEADLIGHT` belonging to the car | — | the first found in the list of the "blended" projectors (§6.1); switched with the headlights only if **both** instances `HLIGHTDS` and `HLIGHTPS` exist (§6.1) |

- The instance is looked for recursively in the whole scene of the car; the mesh, **only among the meshes of that instance**, by its name. An `HLGLO_DS` placed in another instance is not controlled. **H**
- The mesh's name (read on 27 November 2026, `spec_modeles_voiture.md` §4.1) is its `MeshFile`'s in capitals without its extension, not the name inside the GMT: the loader renames a mesh after its file whenever the header's name differs (`sub_5D4A10`). `sub_5D2A10` walks the instance's own meshes in the order of its `MeshFile` lines and returns the **first** whose name is exactly `HLGLO_DS` (`strcmp`); the car keeps that one mesh per lamp (four pointers, +0xB68 to +0xB74 of the object `sub_590CB0` fills) and switches it alone (`sub_58D890`). A `BLGLO_PS.GMT` whose header says `blglo_ds` (an exporter's copy of the other side) is the right brake lamp; a glow file named otherwise (`HL_GLOW.GMT`) is no lamp, whatever its header says. **H**
- The meshes of the headlights are controlled only if **both** instances `HLIGHTDS` and `HLIGHTPS` exist; likewise for the brake with `BLIGHTDS` and `BLIGHTPS` (§5.2). **H**
- An instance exists when the GEN makes it, whatever its meshes (read on 28 November 2026, copy `p2_sstrcar`): one whose only mesh is `Render=False` (loaded into it, not drawn: SSTR's Porsche 997s' `HlightDS`, `hlglo_ds.gmt Render=False`) is found by its name all the same (`sub_5D3370`), and its pair is switched; one a VisGroups bit outside the load mask leaves out is not in the scene (`sub_5DFD30`). **H** An instance whose mesh files are all missing stays too (the scene only warns, "Instance %s has no meshes", `sub_5D2A80`). **M**
- The 650 installed GEN all declare `Projector=Headlight` with `Moveable=True Dyn=True Active=False`, `Blend=(InvDstColor, One)`, and `Texmap=headlight1.tga` (or `HEADLIGHT2/3.DDS`): the texture comes from `cmaps.mas` (`HEADLIGHT1.DDS` 512 × 512 DXT5 with its mips, black edges, bright beam at the bottom in the centre, wide at the top). RallyWorld declares two per car, `<SHORTLIGHTS>` (`Pos=(0,0,-26) Dir=(0,-.3,-.7) Radius=10`) and `<LONGLIGHTS>` (`Pos=(0,0,-47) Dir=(0,-.28,-.8) Radius=16`), chosen by the upgrade "luces extra" of the upgrades file (one token is `//`, the other nothing): it is the general rule of the GEN's tokens, nothing specific to the headlights. **H**

### 1.2 Block `Projector=` (`sub_5DF080`)

Keys read (case ignored), with their default **H**:

| Key | Default | Role |
|---|---|---|
| `Pos=(x,y,z)` | (0,0,0) | point the beam passes through, frame of the parent instance |
| `Dir=(x,y,z)` | (0,0,0) | direction of the beam (normalised) |
| `Radius=(r)` | 1 | base half-width (§6.2) |
| `Offset=(d)` | 5,000 | setback of the apex of the projection behind `Pos` |
| `LODOut=(d)` | 10,000 | distance from the camera beyond which the projector is no longer drawn (× LOD multiplier of the view) |
| `Filter=` | — | `OMNILIGHT` or nothing: "light" receivers; `SHADOW`: shadow receivers |
| `Blend=(src, dst)` | (ONE, ZERO) | Direct3D factors, same names as the materials |
| `Texmap=` | — | projected texture |
| `Frames=n`, `AnimRate=`, `AnimType=` | 1 | animated texture (`.BIK`: video); no car GEN uses it |
| `Dyn=` | False | `True`: can light the moving objects (cars) |
| `Active=` | True | on at creation |
| `Moveable=` | False | follows the parent instance at each frame |

- A projector whose blend is not (ONE, ZERO) goes into the "blended" list of the scene (that of the headlights); otherwise into the other one (shadows and opaque projections). **H**
- `Filter` sets the mask of the receivers: everything except `SHADOW` aims at the meshes marked "receives the projected light", which **every mesh** is by default (flag set at the creation of each instance and of each material group). **M** (the exact path of the mesh's flag was not followed to the end).

### 1.3 PLR (`sub_456720`, preset `sub_458600`)

| Key | Value, bounds | Default | Effect |
|---|---|---|---|
| `Max Headlights` | integer 0..256 | 256 | passed to the scene at each start of a game frame (`sub_48F620` → `sub_5E6860`): number of blended projectors drawn per view |
| `Headlights On Cars` | boolean | 1 | scene flag 0x200000 set **at the loading of the track** (`sub_4900B0`): the `Dyn` projectors also light the moving objects |

DISPLAY preset (`Basic Display` 1 to 4): `Max Headlights` 1, 5, 12, 256; `Headlights On Cars` 0, 0, 1, 1. Auto: those of the level retained (High or Ultra). **H**

### 1.4 GDB of the track

`HeadlightsRequired` (read by `Steward::Init`, `sub_48BD00`; `no`, `false`, `0` switch it off; without the key: yes). It does nothing by itself: it enters the AI's rule (§3) and the steward's warning (§4). **H**

---

## 2. Command `Headlights` (player)

(`sub_5A6500`, update of the vehicle in full physics, type 0.) **H**

- Rising edge of the command `Headlights` (key of the controller file `Control - Headlights`, PC: H), except when the driving commands are cut (a global flag that also blocks the horn: menus, playback; **M** on its exact definition).
- Effect: the headlights byte (+0x3CBA) is inverted; the exact message "Headlights Are Now Required" and all the messages that **start** with "Turn On Headlights: " are removed from the HUD.
- At each update, the shown byte (+0x17A9) receives the headlights byte; the shown brake (+0x17A5) = brake pedal > 0.025; the reversing (+0x17A7) = gear −1; the forced rain light (+0x17AD) = **pit limiter available and engaged** (§5.5).
- The headlights byte is reset to 0 by the reset of the vehicle (`sub_5A1630`, loading of the car). It is not reset to 0 at each session otherwise. **M**
- No flashing, no headlight flash, no range setting: a single on / off state.
- Car passed to the AI (Toggle AI, `spec_controle_ia.md`): it is the AI's rule (§3) that holds the byte as long as it drives.

---

## 3. Headlights of the AI (`sub_5976B0`, each update of each AI)

### 3.1 Rule **H**

With b = the brightness of the sun (`spec_meteo.md` §2.3: ‖directional colour‖/255, √3 in full white), w̄ = mean wetness of the track (mean on and off the line), r = a threshold per vehicle (+0x1754), L = 0.94 − 0.9·r:

1. if b < L and the track has `HeadlightsRequired`: headlights **on**;
2. otherwise, if w̄ > r: headlights **on**;
3. otherwise, if b > L + 0.03 and w̄ = 0: headlights **off**;
4. otherwise: unchanged (hysteresis of 0.03 on the brightness; in the rain alone they stay on as long as w̄ > 0).
5. Then, if they are on: **off** if the engine rpm is exactly 0 **and** (the driver is not in the car **or** the car is less than 2 m from its place, §3.3).

### 3.2 The threshold r **M**

No instruction writes +0x1754 (neither in this frame, nor shifted by 4). The field therefore keeps the value of the object's creation, probably **0**: L = 0.94, the AIs switch on as soon as b < 0.94 on a `HeadlightsRequired` track, and as soon as the track is a little wet. (Correction of `spec_meteo.md` §6.4, which looked for a draw.)

### 3.3 The two fields of point 5 **M**

- +0x3178 is the **engine rpm**: it is the quantity passed to the engine's sound with the throttle (`sub_449DA0`). 0 = engine stopped.
- +0x1796 is the "driver present" byte of the graphics object (+0xCE6): set to 1 at the reset, read by the display modes to show or hide the body, the helmet and the arms (`sub_58D060`), recorded in the replay (bit 0x200000 of the second word).
- "Its place" (`sub_595840`, squared distance < 4 m²): the garage place of its pit, or its grid cell when the car is on the grid (`sub_482E80`).
- Effect: an AI parked with the engine off in the garage or on its cell does not have its headlights on, even at night; as soon as the engine runs, the rule applies.

### 3.4 Forced rain light of the AI (`sub_5960C0`) **H** (read again on 16 November 2026, copy `p2_3b`)

- Player's car (control type 0): limiter available and engaged (§5.5).
- Any other car: the light is forced when the three following conditions are met.
  1. **The pit stop state is 2, 3 or 4** (+0x2798 in this frame: the same field as the pit state of `Vehicle Removal`). The entry into the lane (`sub_560290`) sets it to 2 at each entry, stop requested or not; the arrival at the stall sets it to 3; the end of the service to 4; the exit from the lane (`sub_560490`) sets it back to 0. The light is therefore forced from the entry line to the exit line of the lane, service included.
  2. **The car is not both stopped (less than 1 m/s) and less than 2 m from its garage place** (`sub_595840`, the same test as the headlights in §3.3).
  3. **The car has a limiter**: the byte +0x3234 is the key **`SpeedLimiter`** of the car's engine (read by `sub_5AAD90` into the field +0x2304 of the engine data, copied by the reset `sub_5A1630`). Without `SpeedLimiter`, the light is never forced.
- The safety car never goes through `sub_560290` (the lane's polygons ignore it, `spec_safetycar.md` §1): its stop state is never 2, its light is never forced.
- A parked AI has a stop state reset to 0 (`sub_427C20`): leaving its garage outside a race, it does not have the light forced as long as it has not crossed the lane's entry (**M**: exit from the garage not followed step by step).
- The flashing itself follows §5.4 (forced light, or wetness beyond θ).

---

## 4. The steward: night without headlights (`sub_46B7D0`)

Called at 40 Hz (dt = 0.025 s), **only** when the local car of the player is in full physics (type 0); not for the AIs. **H**

Entry conditions, all true:

1. b < **0.5** (brightness, §3.1);
2. the **shown** headlights byte (+0x17A9) is 0;
3. the track has `HeadlightsRequired`;
4. the car is **laterally within the road of its current racing line point** (the point kept by the car's tracking, +0x3350): with the lateral gap e, projection on `wp_perp` of the point's (position of the car, +0x2898) − `wp_pos`, it must be −(w_l + R) < e < w_r + R, strictly; w_r is the road width on the positive side of `wp_perp` (+0x5C of the point, the field that `Vehicle Removal` reads on this side), w_l that on the negative side (+0x58); R (+0x3424 of the car) is the largest distance of its 13 contact points (+0x336C, maximum kept in +0x3420 by the reset `sub_5A1630`) to its origin, **plus 0.1 m** (`flt_673E68`). Outside this band (car off the road, in the scenery, garage far from the lane), the steward does nothing and the warning is marked inactive. **H** (read again on 16 November 2026; it is not a test along the point, as had been written);
5. the car is not less than 2 m from its place (§3.3).

Then:

- if the car has **neither** of the two headlight instances on its model: the pointers of the instances `HLIGHTDS` and `HLIGHTPS` of the graphics object (+0xB4C and +0xB50 of this object, that is +0x15FC and +0x1600 of the car; `sub_590CB0` looks for them by name at the construction, `sub_590450` resets them to 0) are both null. Then the shown byte goes to 1, without a message or a counter: the headlights "switch on by themselves", without touching the command's byte; the next update of the vehicle sets it back to the command's state, the next pass of the steward sets it back to 1. **H** (read again on 16 November 2026: these are not input coefficients, and neither Autopit nor "the game drives" have anything to do with it; nothing else writes these two fields);
- otherwise (at least one of the two instances exists), if the session has not already disqualified this driver (finish status different from 3):
  - a counter t (per driver, kept for the whole session) receives dt;
  - if t ≤ 15 s: if the warning was not active at the previous pass, t is first reduced by **2 s** (at most down to 0); then, **if the command Headlights has a key**, the two messages "Headlights Are Now Required" and "Turn On Headlights: <key name>" are posted (duration 3, the game's colour); the warning is marked active;
  - if t > 15 s: the two messages are removed and the driver is **disqualified** for "Driving In Dark Without Headlights" (`sub_467D60`): message "Disqualified: Driving In Dark Without Headlights (−N credits)", N = 2 % of max(career money ; 5,000) rounded by the game's function; status 3, result event.
- Outside these conditions the warning is marked inactive; t is not reset to zero (it only goes down by 2 s at each new warning).

Without a key for Headlights, there is neither a message nor a way to switch on: the disqualification falls all the same after 15 s. **H**

---

## 5. What changes on the model (`sub_58D890`, each frame and each car)

### 5.1 Changing an image

- "Set image k" of a mesh (`sub_5D0950`): for each of its materials whose base texture has **more than one image**, the current image becomes k **if k is lower than the number of images**; otherwise nothing changes (the previous image stays). For an instance (`sub_5D1960`), the same thing on each of its meshes. **H**
- The images are `<base>00`, `<base>01`, `<base>02` of the material's animated texture (`spec_modeles_voiture.md` §4.7).
- An image is set again only when the wanted state changes (the graphics object keeps the applied state; it is reset to "unknown" at creation and at each change of display mode, for the headlights).
- The materials of the installed lights have an **emissive of 1** (AE86 `LEVIN_BGLOW`, `LLIGHTGROW`; Hammer `HLGLOWA`, `HAM_BLGLOWA`; `HAM_TAILLIGHTS` 0.9), blends (SRCALPHA, INVSRCALPHA), (SRCCOLOR, ONE) or opaque: their glow comes from there, the game does not draw them "without light" separately. **H**

### 5.2 The states and their images **H**

| Light | Condition | Image |
|---|---|---|
| headlights `HLGLO_DS`, `HLGLO_PS` (if `HLIGHTDS` **and** `HLIGHTPS`) | headlights shown | 1, otherwise 0 |
| brake `BLGLO_DS`, `BLGLO_PS` (if `BLIGHTDS` **and** `BLIGHTPS`) | brake shown (pedal > 0.025) | 2; otherwise 1 if headlights shown; otherwise 0 |
| `REVERSELIGHT` (the whole instance) | gear −1 | 1, otherwise 0 |
| `RAINLIGHT` (the whole instance) | §5.4 | 1 or 0 |
| `WARNINGLIGHT` (the whole instance) | warning byte | 1 and animation started, otherwise 0 and animation stopped |

- The rear lights are therefore image 1 of the brake meshes; a brake texture with **two** images does not light up when braking (image 2 out of range: the image stays the previous one). **H**
- The brake of the AIs, of the player and of the cars played back follows the same rule (pedal > 0.025). The reversing of the AIs too (their gear). **H**
- **Warning light**: the warning byte is written, for a local car, only by the reset (0). Only the cars played back or remote can have it at 1 (bit 0x400000 of the second word). In solo it stays off, **except on the safety car**: its "active" byte (+0x17AF) is this byte, at 1 as long as it leads (corrected on 16 November 2026, `spec_circuits.md` §11.3: image 1 then play, image 0 then stop). **H**

### 5.3 Display modes (`sub_58D060`)

- Mode 0 exterior, 1 cockpit, 2 TV cockpit, 3 car absent (not on the track). The instances of the lights are part of the bodywork: visible in exterior, hidden in cockpit (the body is hidden), visible in TV cockpit according to the rule of that view (`spec_modeles_voiture.md` §3.8). **H**
- A change of mode resets the applied state of the headlights to "unknown": the projector is re-evaluated at the next frame. **H**

### 5.4 Rain light (`spec_meteo.md` §4.5, completed)

On if (forced light **or** w̄ > θ) and (game time mod P) < 0.335 s; θ = 0.01 + 0.14u drawn at each reset, P = 0.67·(1 + ν/32) s. **H**. The "forced light" (+0x17AD, graphics byte +0xCFD) is written at each update of the vehicle: player = limiter available **and** engaged; AI = §3.4. (Correction of `spec_meteo.md` §4.5, which said it was never set.) **H**

### 5.5 Limiter

The "limiter available" byte is that of the engine of the player's car (`SpeedLimiter`); the "engaged" byte is the switch of the command Speed Limiter (message "Speed Limiter: On/Off", or "Pitlane speed limiter is not available" without a limiter). **H**

---

## 6. The projected beam

### 6.1 Switching on the projector **H**

- At creation it is off (`Active=False` in all the GEN).
- When the applied state of the headlights changes (or after a change of mode), the projector `HEADLIGHT` is **switched on** if the headlights are shown **and** the car is on the track (byte +0x5F08, set by the placing on the track `sub_47FB90`, false for a car removed from the world); otherwise **switched off**. Nothing else switches it on (no night condition: by day, headlights that are on also project their beam, hardly visible on a lit track since the blend is "screen").
- **Only when both instances `HLIGHTDS` and `HLIGHTPS` exist** (read on 28 November 2026, copy `p2_sstrcar`): the projector's switch (`sub_5E6C90` on, `sub_5E6CC0` off, on the projector kept at +0xB84) sits in `sub_58D890`'s block of the head lamps, behind the same test as their glows (the two instances, +0xB4C and +0xB50, §5.2), whatever their meshes: a mesh that is not `HLGLO_DS` / `HLGLO_PS` (an upgrade's token there, `<HLIGHTDS>`, `<SPOTSON>`) changes nothing. A car without one of the two instances keeps its projector as `Active=` left it at creation (`sub_5DF080`, §1.2): **off for good** with `Active=False` (every installed GEN's value; without the instances: RallyWorld 4.0's 27 rallycross cars, its 6 hill climb cars and one of ROC3, which have no head lamp instance; 3 SSTR cars, `Ferrari_599_GTO`, `Mercedes_AMG_GT_R`, `Mk1GolfgtiRabbit`; none of the stock game's 23 GENs), **on for good**, by day as by night, with `Active=True` or without the key. **H**
- The upgrades' tokens are replaced before any of this (`sub_58C300`, the race's car: the installed level of each type, level 0 without one; `<UPNUMBER>` writes nothing there, the showroom's repetition writes `_<n>`), so that an instance `HlightDS<UPNUMBER>` is `HLIGHTDS`, and a mesh `<HLIGHTDS>` the file its level names. The Dodge_ChargerDAY of SSTR ("Front Lights Style", level 0 "Closed Lights"): both instances take `HLGLO_PS.GMT`, a mesh of its tail lamps alone (x -0.90 to +0.90 m, z +2.63 to +2.68 m, the nose at -2.84): `HLIGHTPS`'s switches, `HLIGHTDS`'s does not (it is not `HLGLO_DS`), and the beam lights the road ahead, as the user saw in the game; "Open Lights": both take `HLGLO_DS.GMT`, the head lamps and the tail lamps (z -2.76 to +2.68 m), `HLIGHTDS`'s switches. **H**

### 6.2 Geometry (`sub_5E7960`, `sub_5E6BD0`, `sub_5E6A70`, `sub_5E78A0`, `sub_5E7030`) **H**

The projector is a camera:

- forward axis d = `Dir` normalised; up axis u = d turned by 90° upwards in its vertical plane (for a plunging beam, u points upwards and forwards); right axis = d × u; zero roll;
- apex A = `Pos` − `Offset`·d (5,000 m behind by default: almost parallel projection);
- horizontal **and** vertical opening angle: 2·atan(1.3·R / `Offset`); at the height of `Pos`, the projected square has a half-width of **1.3·R**;
- near and far planes at `Offset` − 2.5·R and `Offset` + 150·R from the apex (that is from 2.5·R behind `Pos` to 150·R in front);
- `Moveable`: at each frame, position and axes are recomputed from the world matrix of the parent instance (the car).

Texture coordinates of a point p (world frame): x, y, z = components of p − A on the right, up, forward axes; then **per vertex** (the vertex shader divides), s = x/z and t = y/z; finally u = 0.5 + 0.5·s / tan(opening/2) + 0.5/texture width, v = 0.5 − 0.5·t / tan(opening/2) + 0.5/height (Direct3D's half-texel). The top of the image (v = 0) is therefore the upper side of the square, that is **the far side** on the ground.

### 6.3 In which views, how many (`sub_6017A0`, `sub_600E40`) **H**

- The pass of the blended projectors is drawn **after bucket 7** (after all the transparent objects of the view), in each view whose "projectors" flag is set. The main view has it; the mirror has it only for the driving cameras (nose, cockpit, TV cockpit) and onboard ones (`sub_439840`), not for the swingman, the track cameras and the internal cameras 5 to 8 (unchanged).
- For each projector that is on: visible if the distance from its point `Pos` (world) to the camera ≤ `LODOut` × LOD multiplier of the view, and if its volume (8 corners) is not entirely outside a plane of the view.
- Sort key: 0 for a projector of **the watched car** (reference set at each frame, `sub_497010`), otherwise the distance² to the camera. If more than `Max Headlights` are visible: increasing sort, the first `Max Headlights` are kept; otherwise all, in the order of the list (loading order).
- `Max Headlights` = 0: no beam. 1: only that of the watched car (if it is visible).

### 6.4 The receivers (`sub_5E8200`, `sub_5E7A60`, `sub_5E7370`, `sub_5E6F00`) **H** unless stated

- Lists of the scene: the **fixed** instances (track) and, if `Headlights On Cars` **and** the projector has `Dyn=True`, the **moving** instances (the cars, the `Moveable` objects of the track). The car **that carries** the projector is always excluded: a beam never lights its own car.
- An instance enters if its bounding sphere is not entirely outside one of the 6 planes of the projector; then **all its meshes** (those that have the "receives the light" flag, that is all of them, §1.2) whose sphere passes the same test and that the engine draws, with **all their material groups** (except those of a hidden piece).
- The list is **remade at most every 0.1033 s** (timer per projector); in between, the old list serves (the placement of the texture, for its part, follows the car at each frame). Details of 16 November 2026 (copy `p2_4`, `sub_5E8200`, `sub_5E7A60`, `sub_5E4630`, `sub_5E4750`): the timer is a stopwatch of the machine's clock (real time, not the session's time), reset to zero at each remake; the pass marks the projector "to remake" at each frame where it draws it, and the list is actually remade only if the stopwatch has exceeded the interval (float +320 of the projector); the list is that of the projector, not of the view (the first view that draws it after the deadline remakes it); it is drawn **whole** in each view (the GPU clips what leaves the view), the meshes of an instance with the flag 0x20000 do not enter it.

### 6.5 The drawing (`sub_600E40`, `SHADOW.GFX`: `L0ProjectStrip`, `L1ProjectStrip`, `…BumpStrip`) **H**

- Depth: test "≤" of the view, without writing, with the near / far planes of the view moved back by +0.0008 / +0.01 (slight shift forwards); no fog (`USE_FOG` disabled in the shader).
- Blend: that of the projector (`InvDstColor, One`: result = destination + source × (1 − destination), a "screen"); but (SRCALPHA, INVSRCALPHA) on a receiver material marked transparent (flag 0x20 of the material, or texture whose first word is negative); **M** on the exact meaning of these two marks.
- States per receiver material: its culling, its addressing, its depth bias.
- Program: level DX8/DX9 `L1ProjectStrip` (DX7 `L0ProjectStrip`, same computation in fixed stages). Vertex colour c = √(max(0 ; N·l)), N the world normal of the receiver, l the vector (0,0,−1) of the projector's camera brought back to the world, that is **towards the lamp** (−d). Pixel: (projected texture) × c × (base texture of the receiver, at its own UV); alpha × ambient alpha of the material. The projected texture is sampled **clamped** in both directions and **without filtering between levels**: at the start of the pass the engine sets on the stage of the projected texture the addressing "Clamp" in u and in v and the mip filter "none" (`sub_600E40`: `sub_5FC4E0(1)`, `sub_5FC540(1)`, `sub_5FC600(0)` on the stage +0xAF0 of the device; 1 = Clamp in the engine's enumeration, read again on 16 November 2026, copy `p2_4`); the other stage (+0xBE8) takes the base map of the receiver with **its** addressing, **its** mip mode and **its** level bias (global bias of the device + bias of the GMT's stage). **H** for the formula and for the addressing.
- "Bump" variant: same computation, another vertex declaration (meshes with tangents).

### 6.6 What this gives

- At night, the road in the beam shows **its own texture**, lit by the shape of `HEADLIGHT1` (bright and narrow near the car, wide and weak far away), attenuated on the slopes that turn away from the beam (√cos). A wall or a car in front receives the beam on its face turned towards the car.
- By day, the same "screen" addition on a bright surface changes little.
- The beam of an AI is drawn like that of the player (within the limit of `Max Headlights`).
- The beam of the player's car is visible from the cockpit (it is the scene that receives it), even if the body is hidden.

---

## 7. Playback and network (`sub_480530`, `sub_480F30`) **H**

Car sample: first word bit 0x800 = brake > 0.025, bit 0x80 = forced rain light, bit 0x400 = horn; second word bit 0x100000 = headlights, 0x200000 = driver present, 0x400000 = warning; the gear (reversing). In playback, these bits give back the shown bytes (brake, reversing, headlights, warning) of each car; the images and the projector follow the same update as live.

---

## 8. Dynamic lights

- The `Light=` blocks (types `OMNI`, `SPOT`…) exist in the scenes (track: only `Joesville_Speedway.scn` declares omni lights, `spec_shaders.md` §5.4); **no car** declares any, and the code of the cars creates none. The headlights therefore light neither per vertex nor per pixel: only by the projection of §6. **H**
- `L2LightFlare` / `L2LightFlareHeadlights` (`GameData\Shared\LIGHTFLARE.GFX`, mod of 2009): **material** shader of some glow meshes (AE86 `LLIGHTFLARE`, RallyWorld); it enlarges a panel turned towards the camera when one looks along the axis. Nothing in the exe controls it: it follows the material's image like any glow. **H**

---

## 9. For the port (plan)

1. State: headlights byte per car (player: command; AI: §3 with r = 0, engine and place); shown byte; removal of the messages at the command.
2. Steward: §4 at 40 Hz for the player when driving, disqualification like the port's other ones.
3. Lights on the model: meshes by **internal name** in their instance, mandatory pairs, image unchanged out of range, no "lighting cut" specific to the lights; reversing of the AIs; rain light forced by the limiter.
4. Beam: replace the quad laid on the ground with the game's projector (§6): pass after the transparent objects of each view, sort and `Max Headlights`, receivers (track by pieces, moving objects and cars if `Headlights On Cars` and `Dyn`), list remade every 0.1033 s, "projection" program on both machines (gfx.h).
5. Settings: `Max Headlights`, `Headlights On Cars` read from the PLR, and in the DISPLAY preset.

---

## 10. Uncertainties

1. ~~Meaning of the two "input coefficients" (+0x15FC, +0x1600)~~: they are the pointers of the instances `HLIGHTDS` and `HLIGHTPS` of the model (§4, read again on 16 November 2026). **H**
2. +0x1754 (threshold r) never written: 0. **H** since 16 November 2026 (no writer, neither direct nor from the base shifted by 4; the neighbouring block +0x1740 to +0x1750 is reset to 0 by `sub_5A7520`, not +0x1754; global table of the vehicles reset to zero).
3. ~~Pit phases 2 to 4 of the AI (+0x2798) and byte +0x3234~~: stop state 2 to 4, from the entry to the exit of the lane, and key `SpeedLimiter` of the engine (§3.4, read again on 16 November 2026). **H**
4. Flag that blocks the command (`byte_AB8ADC`): menus / playback. **M**
5. ~~Addressing of the projected texture (clamped or repeated)~~: clamped, without mip filtering (§6.5, read again on 16 November 2026). **H**
6. "Transparent" marks of the receivers that switch the beam to (SRCALPHA, INVSRCALPHA). **M**
7. ~~Fields of the racing line point of the test of point 4~~: lateral test, road widths +0x58 and +0x5C, radius +0x3424 (§4, read again on 16 November 2026). **H**

---

## 11. State of the port (15 November 2026)

Ported on the port's branch (rfvita, commits 89a6c9f to f0eee99 rebased on e54af45; manual: `docs/PORTING.md`, "Headlights (the game's rule)"): §2, §3.1–§3.3, §4 (except point 4, and "the game drives" taken as Autopit), §5.1–§5.5 (except the forced light of the AI, §3.4), §6 whole (receivers tested by pieces of 384 indices at each frame instead of meshes every 0.1033 s), §7 (headlights, brake, reversing), §1.3. Choice of the console: `~Max Beams` 4 and `~No Beams On Cars` 1 (the PC follows the game's rule). Corrections made to the neighbouring notes: `spec_meteo.md` §4.5 (the forced light is set: limiter) and §6.4 (r never written, meaning of +0x3178 and +0x1796); `spec_shaders.md` §5.5 (geometry and formula of the projection, §6 here).

Continuation of 16 November 2026 (branch `gfx3`): the receiver lists follow the game: per mesh (sphere of the mesh against the volume), remade when 0.1033 s of the machine's clock have passed since the last remake of the projector, kept in between; the track draws the whole meshes of the list on PC, and on the Vita only their pieces that the volume and the view touch (choice `~Beam Pieces`). The cars: answer taken per mesh at the remake, kept until the next one. The projected texture was already clamped and at one level: conforms to §6.5.


## 12. Differences of the port found on 16 November 2026 (copy `p2_3b`)

(Corrected on 22 November 2026: the four points below are in the port today, the line numbers are those of 16 November 2026: `race.c` `dark_tick` takes the lateral gap to the road of the car's waypoint with the reach of its feelers + 0.1 m, and shows the headlights of a car without `HLIGHTDS` and `HLIGHTPS` by themselves, without a warning; the AIs' rain light is forced by `SpeedLimiter` in the lane (`ai.c` `ai_rain_forced`, `race.c`); an AI's headlights go off with its engine stopped within 2 m of its place or without its driver (`race.c` `car_ai_head`, `ai_in_garage`, `ai_driver_out`). Kept as history.)

- **Steward, point 4**: `race.c:2331–2332` (`dark_tick`) does not have the lateral test: the port also warns a car that left the road. To add: the lateral gap to the current racing line point, compared to the road width on that side plus the radius of its contact points plus 0.1 m.
- **Steward, automatic switching on**: `race.c:2333` takes it on Autopit in the lane. The game takes it on the absence of both instances `HLIGHTDS` and `HLIGHTPS`, everywhere. A car that has its headlights modelled must be warned then disqualified at night, Autopit or not; a car without these two instances must have the shown byte at 1, without a warning, wherever it is.
- **Forced rain light of the AI**: `race.c:5203` passes 0 for all the AIs. To set: key `SpeedLimiter` of the car, car between the entry and the exit of the lane, except stopped less than 2 m from its garage place (§3.4).
- **Headlights of an AI whose driver has got out**: `race.c:5125` switches them off with the engine stopped only in the garage; the game also switches them off when the driver is absent (`spec_replacements.md` §8.3).

## 13. The two points left in §6.4, read again on 16 November 2026 (copy `p2_2`) — H

- **The sphere of a mesh.** The test of a mesh against the volume of the projector (`sub_5E7370` → `sub_5E6F00`) takes the
  sphere of the mesh in the world (centre +60, radius +72 of the mesh's object, valid with its flag 0x80000): it is
  the sphere of the GMT file (radius at byte 8, centre at byte 0xCC, the radius being the largest distance from a vertex to the
  centre), put into the world by the pose of the instance, the same as for the omni lights (`spec_eclairage.md` §2.1).
  The instance is first tested by its own sphere (`sub_5D2A80`: centred on the place of its first mesh, radius
  up to the farthest vertex of all its meshes).
- **The flag 0x20000 of an instance** (`sub_5E7930` excludes it from the lists) is its "off" state: neither it nor its
  descendants are walked (`spec_modeles_voiture.md` §3.8.2; `sub_5D3620` does not set again an instance that has it). An
  instance that is off is therefore neither drawn nor a receiver.
- Port: the receivers of the track take the sphere of the file (the box only for a file that has none), those
  of the cars too (+ 0.5 m for a wheel or a steering wheel, which turn in place); an instance that is off is not drawn,
  its meshes are never receivers. The pre-test by the sphere of the instance is not done (it only removes a
  mesh whose sphere would exceed that of its instance).

## 14. The projected picture's texture (read on 26 November 2026, `pits` decompilation; read to its end on 27 November 2026) — H

- **The stage.** `sub_5E7FD0` builds a stage object (`sub_5D0B10`: its flag word 0, one picture, **one level wanted**
  (the stage's level count is 1), stage type 1, its key word 0), names it with `Texmap` through `sub_5D0C90`, whose third
  argument (0x80) is or-ed into the flag word: **the projector's stage is keyed** (flag 0x80). It gives it the
  projector's `Frames` (an animation when more than one, a video for a `.BIK`) and has the textures' registry make it
  (`sub_5D1B20`, `spec_materiaux_textures` §2.1). **H**
- **The search** (`sub_5D1B20`, as for any stage, `spec_modeles_voiture` §5.1): the name's extension set aside (`sub_5D77C0`:
  `.BMP` when the name has none), `<name>.DDS` first, then `<name><its extension>`; nothing else. The registry's key is
  the base name: a name already made by a stage of the scene (a projector of a car loaded before, or a material) is that
  texture, nothing is read (a stage without the flag 0x100, which the projector's has not). **H**
- **The creation** (`sub_5D1B20` then `sub_5D0FD0`): the stage has neither 0x4 nor 0x8, so the texture gets one level
  whatever `MIP Mapping`; its flag 0x80 makes its creation keyed (0x200: a picture loses its opaque magenta and opaque black
  texels, made transparent black, `spec_materiaux_textures` §9; the key word's alpha byte 0). One level: **the detail's
  reduction never runs** on it (`sub_5D0A40` halves only while more than one level remains), whatever `Texture
  Detail` or the car's detail; nor does the card's division (a side of 512 or 1,024). `Compressed Textures`
  (`spec_materiaux_textures` §6: neither 0x1 nor 0x8000 on the stage) makes a picture that is not DXT already DXT5 (a
  32-bit TGA: A8R8G8B8) or DXT1 (24 bits), at its whole size, one level; a DDS keeps its format and gives its first
  level (the pass samples without mips, §6.5). Without the option: the file's own format. **H**
- The pass samples it without mips (§6.5): at a grazing angle, far ahead, its texels are minified without filtering
  between levels.
- What the installation holds (survey of 26 November 2026, every `HEADLIGHT*` member of the installed MAS files and the
  picture each of the 647 GENs with a projector names): `HEADLIGHT1.DDS`, `HEADLIGHT2.DDS`, `HEADLIGHT3.DDS`
  (`Vehicles\cmaps.mas`'s are 512 x 512, DXT5, 10 levels; RallyWorld's `stex.MAS` and `Stex2.MAS` hold another
  `HEADLIGHT1.DDS`, DXT3, and `COCKPITWRC3.MAS` a third, DXT5 with 6 levels), `LONGHEADLIGHT1.DDS` (512 x 512, DXT3 or
  DXT5: the RallyWorld cars whose GEN names it first), `TRANSITSV3_HEADLIGHT1.DDS` (1). `HEADLIGHT1.TGA` (512 x 512 or
  1,024 x 1,024, 32 bits) is in six RallyWorld MAS files (`GrA6\AE86\tcl.mas`, `GrA6\civicmk4`, `GrA6\EscortRS1600`,
  `GrA8\tcl.MAS`, `GrA8\E190`, `GrA8\SierraRS500`): the ten GENs that name `headlight1.tga` and have one of them in their
  window also have `STEX.MAS` (or `cmaps.mas`) there, so the game finds `HEADLIGHT1.DDS` first and never reads their TGA
  (survey of 27 November 2026). No installed car's projector is a picture that `Compressed Textures` changes; the rule
  serves a mod whose window has the picture without a DDS of its name. No GMT material of the installation names one of
  these pictures (every GMT of every MAS read): the registry shares them between the cars' projectors only. In a DXT block
  a brightness of 0 to 0.3 has 10 levels of red and blue and 19 of green (the end points' 5 and 6 bits), and each block
  of 4 x 4 texels its own two end points.
- Port (27 November 2026, `spin.c` `upload_projector`, `projector_texture`): the search, the registry (one texture per
  base name for the scene's car models, the first made serving the later ones: their pictures' size with it) and the
  creation as above (one level, keyed, `Compressed Textures`' DXT through the port's encoder of D3DX, no reduction).
  Until then the port read the name as written first, then `.dds`, `.tga` and `.bmp`, the file as stored and
  per car: the ten GENs above showed their TGA. `~Beam Light`'s stencil and the lamps' colour are made from the same
  file's bytes (`PORTING.md`, "Headlight beams as light (port choice)"), shared with the texture.
