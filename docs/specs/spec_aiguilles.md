# Behaviour spec: the cockpit's instruments (needles, peak needle, displays, LEDs)

Clean-room study of `rFactor.exe` (v1.255) for the Vita port, written on 12 November 2026. The addresses `sub_XXXXXX` serve as search landmarks. No Hex-Rays output is copied: everything is described in prose.

Sources:
- IDA copy `aiguilles/rf.i64`, with the query script `aiguilles/q.py` and the outputs `aiguilles/a1.txt` … `a19.txt`;
- October decompilations `gauges/dec/*.c`, read as landmarks;
- game files, read only: the unencrypted GMTs of the MAS of `GameData/Vehicles` (script `aiguilles/peek/stageflags.py`, flags of the texture stages), the dimensions of the dial pictures (`aiguilles/peek/texdims.py`) and the installed cockpitinfo files.

Certainty: **H** high, **M** medium, **B** low.

---

## 0. Short answer

1. **A needle is neither a turned mesh nor a UV transformation.** It is **drawn into the dial's texture**. This texture is a Direct3D 9 *render target*, created so because the GMT marks it as such. At each frame, the game resets the texture to the file's picture by a GPU copy from a system copy kept at the loading. It then draws the peak needle then the needle: two textured 2D quads, in pixels of the texture, with alpha blending. The cockpit's mesh samples the texture normally. **H**
2. The **digital displays** (gear, speed, place, laps, LCD) follow the same scheme: render target texture reset at each frame, then font glyphs drawn into it. **H**
3. The **LEDs** touch no texture. They are animated materials with two pictures (`xx00` / `xx01`), and the game chooses the picture shown. **H**
4. **Rate**: everything is done again at each frame, for the watched car only, whatever the camera. There is neither an angle threshold nor a change test. **H**
5. The port should do the same on the GPU. Each dial or display would have an FBO target with a single level, like the mirror, onto which the background then the quads are drawn. There would be no recomposition on the processor, no new texture, no mipmaps (§7).

---

## 1. The base: the cockpit's "render target" textures

### 1.1 Marking by the model (GMT)

- In the texture loader of the materials (`sub_5D1B20`), **bit 0x2 of the flags of a texture stage** makes the texture be created as a **render target**. It is the same word as the chroma flag 0x80 already read by `gmt.c`, at offset +64 of the stage record. **H**
- Survey of all the installed unencrypted GMTs (528 encrypted GMTs were not read here). Bit 0x2 is set on the stages of:
  - all the **dial faces**: `AE86_TACH`→`TACH.TGA` (0x2001A), `AE86_OILTEMP`/`WATERTEMP`/`OILPRESS` (0x2009A), `HW_TACH`/`HW_SPEEDO`/`HW_FUELLVL` (0x82), `HAMMER_*`, `RC_*`, `DC_*`, `RHEZ_*`, `STK_*` (0x8083);
  - all the **display backgrounds**: `GEARSBK`, `*_LCDBK`, `LAPSBK(G)`, `PLACEBK(G)`, `SPEEDBKG`, `HAM_LCD`, `EMPTYLCD`;
  - the **mirror** `MIRROR`→`MIRROR.BMP`: same mechanism;
  - also `CLEARLED` (0x82), into which nobody draws. **H**
- It is **not** set on the other materials. For example `TACH_METER` of the AE86 reuses `TACH.TGA` without the bit. **H**
- Creation (`sub_5D0FD0`, `sub_5F1DD0`, `sub_5F1BB0`) of a marked texture:
  - **a single level**: the number of mips is forced to 1, and the target is created with one level and the usage "render target";
  - **never compressed**. A DXT picture is refused ("Source map for render target … CANNOT be a DXTn format") and the material's texture does not load;
  - **size of the file**: no reduction by the texture detail nor mip skipping for player / opponent (§5.2.4 of `spec_cameras.md`);
  - **without a depth buffer** when it serves as a target;
  - a **system copy** of the file's picture is kept next to the video target, and the target receives this picture at the loading. **H**
  - the target is **A8R8G8B8** (the 32-bit render target format when the card accepts it, `sub_5F0830`): the picture's alpha stays, after the keys of its stage (`spec_materiaux_textures.md` §9.3: a keyed stage loses its opaque black and magenta texels to transparent black). The cockpit's material then reads the face like any map, through its own alpha test (a keyed stage, `spec_materiaux_textures.md` §9.1) or blending: where the face is transparent, the meshes behind it show. SSTR's shared `TACHO_COCKPIT.TGA`, `SPEEDO_COCKPIT.TGA` and their kin are wholly transparent: the Ferrari 360 Modena's dials are the art of its interior map, drawn by the panel behind the faces, and the faces add the needles (the user's picture of the real game's cockpit, 28 November 2026). In the installed cars, the small gauges of the NSC (NSCRS06) and of the AE86 have faces with transparent corners: the dashboard shows there, round gauges where the port drew black squares. **H** (the format, read for the displays on 23 November 2026, and the picture of the real game)
  - Installed sizes: faces 128² to 512² (`STK_TACH.TGA` 512²), display backgrounds 32×64 to 256², needles 64×256.
- **Sharing by name.** A texture is created once per name. The **first material that loads it** decides whether it is a render target, the following ones reuse it as it is. In `AE86_METER.GMT`, `AE86_TACH` (marked) comes before `TACH_METER` (not marked). **H**

### 1.2 The two operations on a target

- **Refresh** (`sub_5CDA10` with the surfaces 4 → 8, implementation `sub_5F3370`). The whole system copy is declared modified, then copied into the video target by the texture copy of Direct3D 9 (UpdateTexture). The face becomes again **exactly the file's picture**, without needle or text. **H**
- **Draw into the target** (polygon: `sub_5CB240`, text: `sub_5E3FF0`).
  - The target becomes the render surface: level 0, without depth (`sub_6053B0`). If the texture is bound to a stage, it is removed from it.
  - The viewport covers the rectangle (0, 0)–(width, height) of the texture, and the vertices are expressed **in pixels of the texture**: origin at the top left, y downwards.
  - Once the drawing is finished, the target becomes the frame buffer again. **H**
- The cockpit's mesh then draws its material with this texture as with any other. Nothing is special in the drawing of the mesh. **H**
- **Addressing of the target when the material reads it** (addition of 15 November 2026): that of the material's stage, so **Wrap** like any map of a material shader (`spec_shaders.md` §1.3). **M**: deduced from the sentence above and from `spec_shaders.md`, the exe was not read again for a special case of the targets. The UVs of the installed faces leave 0..1 (survey on the meshes loaded by the port, **H**): dials of the Hammer u 0.06..0.94, v −0.94..−0.06; dials of the NSC and of the Panoz GTS, displays of the Hammer and of the rTrainer, v −1..0; displays of RallyWorld's GT ONE within 0..1. A reading clamped at the edge ("clamp") shows there only the edge of the picture: a black disc, without needle or text (the defect of the port's Vulkan rendering until 15 November 2026).

### 1.3 When

- `sub_5687C0` (instruments of the watched car) is called once per frame by `sub_497010`, from the main loop (`sub_463F90`; `sub_497160` chains `sub_497010` then the rendering of the scene `sub_5EAF70`). The targets are therefore up to date **before** the rendering of the scene. A second caller, `sub_53F0F0` ("MAINVIEW" view), does the same. **H** for the call per frame, **M** for the exact place before the rendering.
- The only condition is that the watched car exists and that its control type is different from −1. **There is no camera test.** The targets are updated in the outside view too, where the steering wheel, its LCD and its LEDs can still be seen. **H**
- Only the instruments connected at the loading are updated (`spec_cameras.md` §5.3, "Load Opponent Cockpits"). **H**
- **Correction of `spec_cameras.md` §5.3.** With "Load Opponent Cockpits" = 0, there does not remain "a needle in the model's pose": the face is never redrawn and shows the file's picture as it was loaded, without a needle. **M**: the copy of the picture into the target at the loading is read in the code, not observed in the game.

---

## 2. Needles (question 1)

### 2.1 Keys of the cockpitinfo (`sub_563BB0`, defaults `sub_563D10`)

Prefixes, in order: `Speedometer`, `Tachometer`, `WaterTemp`, `OilTemp`, `OilPressure`, `FuelPressure`, `FuelLevel`.

| Key | Role | Default |
|---|---|---|
| `<P>Range=(min, max, start, end)` | range of values, angles in degrees | speed 0..400, revs 0..10000: 302→85; water, oil 120..280, oil pressure −3..100, fuel pressure 0..12, level 0..1: 210→330 |
| `<P>Needle=(sx, sy)` | scale of the quad relative to the needle's picture | (1, 1) speed and revs, (0.5; 0.5) the others |
| `<P>Center=(cx, cy)` | pivot, as a fraction of the face | (0.5; 0.5) |
| `<P>Clockwise=` | 1 clockwise, 0 anticlockwise | 1 |
| `<P>Background=` | **texture name** of the face | `SPEEDO_COCKPIT.TGA`, `TAC_01.TGA`, `WATERTEMP_COCKPIT.TGA`, `OILTEMP_COCKPIT.TGA`, `OILPRESS_COCKPIT.TGA`, `FUEL_PRESS_COCKPIT.TGA`, `FUEL_LEVEL_COCKPIT.TGA` |
| `<P>NeedleMap=` | picture of the needle | `NEEDLE_01.TGA` |
| `<P>NeedlePeakMap=` | picture of the peak needle | none (installed: `Hammer`, `hammer_needlepeak.tga` on the rev counter) |

The upgrade lines are merged before the reading (`sub_5662B0` → `sub_5641F0`). `RelativeTachometer` is dealt with in §2.3. **H**

### 2.2 Connection at the loading (`sub_566E00` → `sub_565120`)

- For each dial, the call is made **even if `max` is 0**; it is the update per frame that tests `max > 0`. **H**
- **Recognition of the face** (`sub_5D8930`): the name `Background` is looked up in the **global list of the loaded textures**, in upper case.
  - If the given name contains a dot, the comparison is on the full name, extension included.
  - If it contains none, it is compared with the loaded names stripped of their extension. **H**
  - If the search fails, the rev counter then tries `TACH_01.TGA` then `TACH_COCKPIT.TGA`, and the fuel pressure `FUEL_COCKPIT.TGA`. These fallbacks hold **also** when the cockpitinfo gives its own `Background`. If nothing is found, the dial is not connected. **H**
- **Loads of the connection** (`sub_564B30`, `sub_564B70`, `sub_564BB0`, `sub_564C00`, `sub_564D40`):
  - the picture of the needle and that of the peak are loaded (one level, colour-key flag, see §8): `sub_5D2550` with
    the texture flags 0x204 (0x200 keyed), the stage flags 0x1 (no reduction, never DXT), a key word 0 (read on 30
    November 2026, copy `p2_alpha`). So the keys of a keyed stage (`spec_materiaux_textures` §9.3): the exact magenta
    and the opaque black of the picture become transparent black, which the texture keeps: a 32-bit TGA is
    A8R8G8B8, a 24-bit TGA or BMP is made A8R8G8B8 (`spec_materiaux_textures` §6, §9.4). A needle drawn on a black
    picture without alpha (Shift Street's Caterham R300, `CAT_R300_NEEDLE.TGA`, 24 bits) shows the needle alone; the
    black hub of the Panoz's `ESP_SNEEDLE.TGA` / `GTR1_SNEEDLE.TGA` (32 bits, its centre of opaque black) is a ring.
    **H** (the flags), measured D3DX (the keys);
  - two polygons of four vertices are created, the needle and the peak;
  - a background quad is also created, but it is **never drawn** for the cockpit. **H**
- **Quantities kept, in rounded whole pixels**:
  - width of the quad = width of the needle's picture × `Needle.x`, height = height of the picture × `Needle.y`;
  - pivot = (width of the face × `Center.x`, height of the face × `Center.y`);
  - the peak uses the size of **the picture of the main needle**, not that of the peak's picture. **H**
  - if the needle's picture is missing, no quad is created, neither needle nor peak. The face stays connected and it is still reset at each frame. **H**
- The dial works only if the face found is a **render target** (§1.1). Otherwise the reset and the drawing have no effect. **M**

### 2.3 Value shown, at each frame (`sub_566520`)

| Dial | Source | Unit |
|---|---|---|
| Speed | speed of the **watched car** | **always km/h** (norm of the speed × 3.6); the option "Speed Units" is ignored by the dial |
| Revs | revs of the watched car (rad/s × 9.5493) | rpm |
| Water, oil | temperatures of the **engine of the player's car** (globals of the player's physics), K − 273.16 | °F (C × 1.8 + 32) |
| Oil pressure | the same, player's global | psi (kPa × 0.14503774) |
| Fuel pressure | the player's engine model | psi |
| Fuel level | the local player's car: product of two fields of the car (fraction of the full tank); **any other car: 0.5** | fraction |

- The temperatures, the pressures and the level therefore do **not** come from the watched car when it is an AI. That one shows the values of the player's engine and a half-full tank. **H** for the reading of the code, **M** for the exact meaning of the fields of the level.
- **RelativeTachometer.** Each time the rev limit is computed (`sub_5A1630`, rev limit setting converted into rpm), `sub_566290` replaces the `max` of the rev counter by these revs, if the key is 1. **H**
- If `max ≤ 0`, the dial is neither reset nor redrawn at this frame. **H**

### 2.4 Angle (`sub_564E90`)

- The fraction is f = (v − min) / (max − min), **not bounded**. The needle can go beyond the end of the scale and leave the face. **H**
- Clockwise: if end ≥ start, angle = start − f·(360 − (end − start)); otherwise angle = start − f·(start − end). **H**
- Anticlockwise: if end ≥ start, angle = start + f·(end − start); otherwise angle = start + f·(360 − (start − end)). **H**
- 0° is the +x direction of the face (to the right), and the angle grows anticlockwise in the picture. The conversion uses the constant 0.01745433, and not exact π/180: 0.02° of gap at 360°, negligible. **H**

### 2.5 Geometry of the quad

- The quad is **centred on the pivot**: the centre of the needle's picture falls on the pivot. The installed art (64×256) draws the needle from the centre towards the top of the picture. **H**
- The **top edge of the picture** (v = 0) points in the direction of the angle. The side u = 0 is on the anticlockwise side. When the angle is 90°, the picture appears upright, tip at the top. **H**
- Construction: the half-diagonal r of the quad and the angle α between the diagonal and the axis of the height are taken. The four corners are at pivot ± r·(cos, −sin) of (angle ± α). Each **corner offset is rounded to the whole pixel**.
  - The half-dimensions enter in integer arithmetic (half truncated), so that r is a little shorter than the true half-diagonal for an odd size.
  - The needle therefore advances by steps of one pixel of the face, and the needle's picture is sampled bilinearly. **H**
- The vertices are in screen coordinates (Direct3D 9 rule: centre of the pixels at the integer coordinates), z = 1, white colour. **H**

### 2.6 Draw state

- "Screen" pipeline, textured stage 0, without lighting (`L0SCREENT0`). **H**
- Blending **SRC_ALPHA / INV_SRC_ALPHA** and **alpha test on**, without depth test or write (polygon flags 0x20 and 0xC0, `sub_605F80`). **H** for the blending and the depth, **M** for the threshold of the alpha test, not resolved.
- Order for each dial: reset of the face, **peak**, **needle**. The needle therefore goes over the peak. The dials are handled in the order speed, revs, water, oil, oil pressure, fuel pressure, level. **H**

### 2.7 What it is not

- No code turns an instance or a mesh of a needle, and none modifies the texture matrix of a stage for the dials. The only "Needle" strings of the exe are the keys of the cockpitinfo and `NEEDLE.TGA` of the HUD's rev counter (`sub_51C120`). The latter uses the same needle objects, drawn into the frame buffer instead of a texture. **H**

---

## 3. Peak needle (question 2)

- It is drawn **into the same face**, after the reset and **before** the main needle. It takes the same pivot, the same quad size (that of the needle's picture × `Needle`), the same direction and the same angle formula. Only the texture changes. **H**
- Value: at each update, the peak first keeps the maximum between the peak and the value **of the previous frame**, then the new value (v − min) is recorded. The peak is therefore one frame late. **H**
- Start: the peak is "−infinity" at the creation of the cockpit object (`sub_587AF0` → `sub_564AE0`), and the recorded value is 0. At the first update, the peak becomes 0, which puts the peak needle on the **start of the scale**, and never below. **H**
- No reset was found outside the creation of the cockpit object, that is the loading of the car. **M**
- The peak is drawn only if `NeedlePeakMap` is given and the picture is found. **H**

---

## 4. Digital displays and LCD (question 3)

### 4.1 Recognition (`sub_566E00`)

- `GearsBackground`, `SpeedBackground`, `PlaceBackground`, `LapsBackground` and `LCDBackground` are looked up as **material names**, in the global manager, in upper case (`sub_5D98B0`). **H**
- The target is the texture of the first stage of this material, at the current shader level (`sub_5D7BF0`, `sub_5D7A70`, `sub_5D1350`). It must be a render target (§1.1). **H**
- Defaults (`sub_563B60`): font `FONTREAD`, background `READOUT.BMP`, scale (1, 1), colour `0xFFFFFFFF`. The LCD takes `FTIM24HUD` and `LCD00.BMP`, the aids `FONTAIDS`. **H**
- `AidsFont` / `AidsBackground` are read, but **no aids material is looked up**. The "aids" page is drawn in the LCD (§4.3). **H**
- The fonts come from `CMAPS.MAS` or from the car's MAS. `.BMP` is added to a name without a dot. `<X>Scale` sets the scale of the font at the drawing, and `<X>AlphaColor` (a, r, g, b) is packed as ARGB. **H**
- The displays are connected only for the player, or for all if "Load Opponent Cockpits" is 1. **H**

### 4.2 Update per frame (`sub_5687C0`)

1. **Reset**, at each frame, of the gear, speed, place and laps textures, without a condition. **H**
2. **Power**:
   - local player (type 0): ignition switch (`byte_B1D6BE`, toggled by a command);
   - AI (types 1 and 2): an engine field of the car > 0;
   - type 3: revs > 0. **H** for the code, **M** for the names.
3. If powered, the text is drawn into each target at (0, 0), with the scale and the colour of the display (`sub_5E3FF0`: one quad per glyph, drawn into the target):
   - gear: `R`, `N` or the digit (`sub_565340`);
   - speed on three digits, in the unit of "Speed Units" (`sub_567B30`);
   - place and laps, except in type 3 (`sub_565420`, `sub_565480`).
   Not powered, the displays stay on their background. **H**
4. **LCD** (`sub_5685D0`), according to the current page (`dword_AB8854`). The LCD is reset **at each frame**, then the page draws its text, or a textured polygon for the pages 3 and 4, into the LCD target:
   - page 0: standard information (`sub_566A30` in game mode 7, otherwise `sub_566C20`);
   - page 1: `sub_5654E0`;
   - page 2: pit menu;
   - page 3: state of the car (`sub_565A70`);
   - page 4: aids;
   - pages 5 and 6: extra information.
   **H** for the mechanism; the content of the pages is not detailed here.
   - For an AI (types 1 and 2), the pages 2, 3, 4 and 5 show "Pit Menu N/A", "Vehicle Status N/A", "Driving Aids N/A" or "Extra Info N/A". In type 3, they stay empty. **H**
5. **Aids page**: the vertices of the icons' polygon (72 vertices created at the connection) are computed again only when the state of the aids changes. The polygon is still redrawn at each frame. **H**

---

## 5. LEDs (question 3)

### 5.1 Mechanism

- The LEDs are **materials with an animated texture of two pictures** (`xx00` off, `xx01` on). The game sets the current picture of this material on the instances of the cockpit and of the steering wheel (`sub_566200` → `sub_5D1960` → `sub_5D0950`). No texture is rewritten. **H**
- Names (materials):
  - `<RPMLED>00` … `<RPMLED>31`;
  - failing that, `LED182`, `LED175`, `LED170`, `LED165` for the slots 31, 30, 29, 28;
  - `LEDSL`, `LEDPSY`, `LEDPSR`, `LEDLF`, `LEDFR`, `LEDFY`, `LEDFB`. **H**
- An "all at picture 0" call sets **all** the animated materials of these instances back to their picture 0. It serves when the instrument is not powered, and before the rev LEDs when the status LEDs are not handled (AI outside the pages 0, 1, 6; type 3). **H**
- The blinking follows the global clock (`dbl_9D5C80`): picture 0 during the first half of each second, picture 1 during the second half. **H**

### 5.2 Rev LEDs (`sub_4B80B0`)

- n = round(revs / X × 32), where X is a field of the watched car (the port already identifies it: rev limit − max(0.01; 0.5 × RevLimitLogic)). The game lights the first n slots from slot 0. **H**
- **x86 peculiarity, to be reproduced.** The mask is obtained by shifting 0xFFFFFFFF by 32 − n bits, and the processor keeps only the 5 low bits of the shift. It follows that:
  - if n = 0, that is revs under about X/64, the **32 LEDs are lit**;
  - if n < 0 or n > 32, they are also all lit.
  
  With the player, this can be seen with the ignition on and the engine stopped. **H** for the code, **M** for the look in the game.
- **Chaser.** If the watched car is the player's and a global flag (`dword_B1D86C`, meaning not resolved) is set, a pattern of one LED in four (0x11111111, 0x22222222, 0x44444444, 0x88888888) advances by one notch every third of a second. **H** for the pattern, **B** for the condition.

### 5.3 Status LEDs (`sub_5668A0`), only if powered and player, or AI on page 0, 1 or 6

| LED | Rule |
|---|---|
| `LEDSL` | blinks if the player's oil temperature exceeds a global threshold (`dbl_B1D91C`), if an option and a car are present, and if the watched car is the player's. Otherwise picture 0. Probable meaning: engine warning. **M** |
| `LEDPSY` | lit if the pit state of the car is 1, 2 or 3. **H** |
| `LEDPSR` | tested against "pit state == 2", but the test receives a boolean (0 or 1): **never lit**. **H** |
| `LEDLF` | blinks if the fuel level (same product as the dial) is under 0.05 × a global integer > 0 (`dword_7564AC`, probably the consumption multiplier). With 0, never. **M** |
| `LEDFR` | blinks if the finish status is 3 (disqualified); lit if a penalty of type 0 or 1 is pending; otherwise off. It is **not** a red flag. **H** for the code, **M** for the meaning of the types. |
| `LEDFY` | lit if the car's sector is under yellow. In phase 6 (caution), it blinks, unless the car has status 10, in which case it is lit under a condition. **M** |
| `LEDFB` | lit if the blue flag indicator of the score sheet is set. **H** |

---

## 6. Update rate (question 4)

| Instrument | Rate | Change test |
|---|---|---|
| Analogue faces (×7) | each frame: reset, peak, needle | none, no angle threshold (the needle advances by the pixel through the rounding of the vertices) |
| Gear, speed, place, laps | each frame: reset, text if powered | none |
| LCD | each frame: reset, current page | only to rebuild the vertices of the aids page |
| LEDs | each frame: choice of the material's picture | none (nothing to redraw) |

- Only the watched car is concerned, whatever the camera. The other cars keep their targets in the last drawn state, or in the file's picture if they have never been watched. **H**

---

## 7. In the port (question 5)

### 7.1 Differences point by point (`game/cockpit.c`, `race.c`, `spin.c`)

- **Mechanism of the needles.** The port departs from the game on several points:
  - `cockpit_render` copies the background, then `paint_needle` paints the needle and the peak texel by texel on the processor, in 2×2 buffer, without bilinear filtering;
  - `replace_face` then creates a **new** texture with `glGenerateMipmap`;
  - this happens when the angle changes by a step of **2°**, according to the code (`stamp = floor(angle × 0,5)`), whereas PORTING.md speaks of half a degree.

  The game, for its part, keeps **a single texture with one level**, resets it to the background through the GPU and draws two bilinear quads with alpha blending, at each frame, to the pixel.
- **Recognition.** The port recognises the face by texture name and the display by material name, like the game. Four differences remain:
  - `same_name` removes the extension on both sides, whereas the game compares the extension when the given name has one;
  - the fallbacks `TACH_01` / `TACH_COCKPIT` / `FUEL_COCKPIT` are tried only if `Background` is absent, whereas the game also tries them after the failure of the given name;
  - the stage flag 0x2 is not read (`gmt.c` keeps only 0x80), so the port also connects a face that the game would not animate;
  - the face is capped at 512 px, without effect on the installed cars.
- **Values.**
  - The speed dial follows "Speed Units", whereas the game stays **always in km/h** on the analogue one (the digital display, for its part, follows the option).
  - For a watched AI, the port gives its own temperatures, pressures and level. The game shows the **player's** engine and a level of **0.5**.
- **Peak.**
  - The port updates the peak with the current value. The game takes it one frame late and starts from 0, the start of the scale: its peak never goes below `min`.
  - The port initialises the peak at the connection, the game at the creation of the cockpit object: the scope is the same.
- **Digital displays.** The port composes on the processor and uploads a new texture with mipmaps when the text changes. To limit these uploads, the timer is rounded to the tenth. The game redraws the glyphs into the target at each frame, without this rounding.
- **LEDs.** The mechanism is faithful (pictures 00/01 of the material). Differences of rules:
  - at n = 0, the port turns off all the rev LEDs; the game lights them all (§5.2);
  - no chaser;
  - `LEDSL` is not handled;
  - `LEDFR` is connected to the red flag, whereas the game shows disqualification and penalties there;
  - the phase of the blinking is inverted: the port lights during the first half-second;
  - "powered" means, in the port, revs > 1 (and engine not dead for the player), whereas the game follows the ignition switch for the player.
- **Rate.** The port recomposes only on a change, but each recomposition costs 10 to 12 ms on the Vita. The game redraws everything at each frame, at a negligible GPU cost.

### 7.2 What the port should do instead

Reproduce the game's mechanism on the GPU, with the bricks already present for the mirror:

1. **One target per connected instrument**, faces and displays: a GL texture with **a single level**, `GL_LINEAR` for minification and magnification, clamped edges, attached to an FBO **without depth**. It is `glview_target_create(…, with_depth = 0)`, at the size of the file's picture.
   - The GL id no longer changes during the session: `cockpit_texture` returns it for the material, as for `MIRROR`.
   - The mirror already shows that an FBO texture with one level is displayed correctly on the cockpit's mesh.
   - The failure "FBO → black" noted in PORTING.md came from an **empty** FBO: nothing was drawn into it.
2. **The background** is the file's picture with its stage's keys and its alpha (§1.1; until 28 November 2026 the port brought every texel of alpha under 255 to an opaque black premultiplied by its alpha, which hid the art behind a wholly transparent face), uploaded once as an ordinary texture. It is the equivalent of the game's system copy.
3. **At each update** of a target: bind the FBO, then
   - draw the background over the whole rectangle, blending off: it is the equivalent of the reset;
   - for a face: draw the quad of the **peak** then that of the **needle** (§2.4, §2.5), in pixels of the face, vertices rounded to the integer, blending SRC_ALPHA / ONE_MINUS_SRC_ALPHA, alpha test, white colour, without depth;
   - for a display: draw the glyph quads with the scale and the colour of the display. `draw_text` already has the metrics;
   - unbind.
   
   To fall on the same texels as Direct3D 9, offset the ortho by half a pixel.
4. **Place these passes outside the main 3D scene**, grouped before it, like the game and like the mirror's pass. Each change of target cuts a GXM scene under vitaGL: cutting the track's scene must be avoided.
5. **Port choice, without any difference in the picture, to be labelled as such.** The pass of a target can be skipped when nothing of what draws it has changed: the eight integer coordinates of the two quads, the text strings, the scale, the colour, the power. The game would redraw exactly the same picture. This criterion is exact, unlike the current step of 2°, since the game itself rounds the vertices to the pixel. When driving, typically two or three passes per frame remain (revs, speed, gear) instead of twelve.
6. **Remove** `paint_needle`, `paint_text` on the processor, `replace_face`, the copies `face_px`, and `glGenerateMipmap` for these textures.
7. **The LEDs do not change** mechanism. Only correct the rules of §5.

To be exact on the rest, it would also take:
- reading bit 0x2 in `gmt.c` and connecting only a face created as a target by the first material that loads it;
- the extension rule and the fallbacks of §2.2;
- the sources of the values of §2.3;
- the peak of §3.

---

## 8. Uncertainties

1. **Colour key of the needles.** Resolved on 30 November 2026 (§2.2): keyed, their exact magenta and opaque black
   texels transparent. Installed: 20 needle pictures of 24 bits in Shift Street and RallyWorld (black around the
   needle), and the 32-bit ones with opaque black or magenta texels (the Panoz's two, 140 in the mods). Not yet seen
   in the real game. **H** for the flags, **M** for the picture.
2. **Threshold of the alpha test** of the needle quads: not resolved.
3. **Exact place** of the update before the rendering of the scene: deduced from the call order in `sub_497160`, not traced in `sub_463F90`. **M**
4. **Meaning of several fields**: ignition switch, engine field of the AIs (+0x317C), product of the fuel level, `dword_7564AC`, `dword_B1D86C`, `dbl_B1D91C`.
5. **Encrypted GMTs** (ISI, Panoz, rF3, BMW) not read again here. As their dials work in the game, they surely carry bit 0x2. To be checked with the decryption of `gmt.c`.
6. **Content of the LCD pages** (positions, labels, pages 1, 5 and 6): outside the scope of this note.
7. **Search for a material marked 0x200** in `sub_5D98B0`: the decompilation of this branch is confused. It does not concern the installed display backgrounds, which are simple material names.

---

## 9. Binary landmarks (checking only)

- Loading: cockpitinfo `sub_5641F0` (defaults `sub_563D10`, dials `sub_563BB0`, displays `sub_563B60`); merging of the upgrades `sub_5662B0`; connection `sub_590A50` → `sub_566E00` → `sub_565120`.
- Needle object: creation `sub_564AE0`, release `sub_564DB0`, vertices `sub_564E90`, value and peak `sub_5664F0`, drawing `sub_564E60`.
- Per frame: `sub_463F90` → `sub_497160` → `sub_497010` → `sub_5687C0`.
  - Dials: `sub_566520`.
  - Displays: `sub_565340`, `sub_567B30`, `sub_565420`, `sub_565480`.
  - LCD: `sub_5685D0`, page 3 `sub_565A70`, aids `sub_5684C0`.
  - LEDs: `sub_566850`, `sub_5668A0`, `sub_566200`, `sub_566240`, mask `sub_4B80B0`.
- Textures: search by name `sub_5D8930`, creation `sub_5D2550` / `sub_5D0FD0`, material `sub_5D1B20`, material by name `sub_5D98B0`.
- D3D9 engine (method table at 0x701194): refresh `sub_5CDA10` → `sub_5F3370`; render target `sub_6053B0`; creation `sub_5F1DD0` / `sub_5F1BB0`; restoration after the loss of the device `sub_602740`.
- Polygons and text: 2D polygon `sub_5CB720` / `sub_5CB240` / `sub_605F80`; text `sub_5E3FF0`.
- The HUD's rev counter (same needle object, in the frame buffer): `sub_51C120`.

## 10. Work item 5, from the exe (16 November 2026, copy `p2_5`)

### 10.1 Status LEDs (`sub_5668A0`) [H]

Table of the names (0x7426EC): `LED165`, `LED170`, `LED175`, `LED182`, then `LEDSL`, `LEDPSY`, `LEDPSR`, `LEDLF`, `LEDFR`, `LEDFY`, `LEDFB` (fields +75 to +81 of the cockpit object). Corrections of §5.3:
- `LEDSL` blinks on **overheating** (`sub_4B8CC0`, the HUD's icon 130): the player's oil above H₀ + 3·H₁ of `LifetimeOilTemp` (engine +0x29EC, `dbl_B1D91C`), `Failure Rate` ≠ 0, watched car = the player's.
- `LEDLF` blinks on **low fuel** (`sub_4B8D30`): fraction of the tank of the watched car (its own fuel, not the 0.5 of the dial) < 0.05 × `Fuel Consumption Multiplier` (`dword_7564AC`), never with 0.
- `LEDPSY`: pit state 1 to 3; `LEDPSR`: never (test "= 2" on a boolean).
- `LEDFR`: blinks if disqualified; lit if a stop/go (type 0) or a drive-through (type 1) is due.
- `LEDFY`: the rule of the yellow icon (`sub_4B60D0`, `spec_hud` §14.3), picture set directly (not the blinking of `sub_566240`): in phase 6, lit during the **first** half of each second.
- `LEDFB`: blue flag of the watched car (+15929).
- A blinking through `sub_566240` shows picture 0 during the first half of each second, picture 1 during the second.

### 10.2 Rev LEDs (`sub_4B80B0`) [H]

- n = rounded to nearest, ties to even (`sub_433340`) of revs / X × 32, X = rev limit − max(0.01; 0.5 × `RevLimitLogic`) **of the watched car** (+0x3180 of the physics object).
- **Chaser**: watched car = the player's and `dword_B1D86C` ≠ 0. This word is the state of the **launch control** of the player's engine (+0x293C of the engine object `dbl_B1AF30`: 0 off, 1 armed, 2 at the launch; `sub_57BE30`, next to "Launch control is not available on this vehicle"). The pattern replaces the mask: one LED in four (0x11111111, 0x22…, 0x44…, 0x88…) according to round(3 t) mod 4, t the global clock.

### 10.3 Peak needle (`sub_5664F0`, `sub_566520`) [H]

Confirmed: the peak first takes the value (v − min) **of the previous frame**, then the frame's value is kept; start −∞ and 0. Update only if the top of the scale (after `RelativeTachometer`) is above 0. The peak's quad has the size of the main needle (needle's picture × `Needle`); without a needle picture, neither of the two is drawn.

### 10.4 Faces (`sub_565120`, `sub_5D8930`, `sub_5F3370`, `sub_6053B0`) [H]

- Search in the list of the loaded textures, in upper case, in the loading order: the name `Background` (or the default, with its extension `.TGA`), then the first fallback, then the second. A name with a dot is compared whole; without a dot, with the loaded names stripped of their extension. The first name found decides, whatever the order of the materials.
- The dial is connected even if `max` is 0 (the update tests it).
- Drawing into the face goes through `sub_6053B0`, which asks for the texture's "render target" flag (0x40, set by bit 0x2 of the stage of the first material that loads it): a face that is not one stays the file's picture.