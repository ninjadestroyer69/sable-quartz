# Behaviour note: the loading screen and what remains of the display (rFactor 1, exe 1.255)

Clean-room study of `rFactor.exe` 1.255 written on 16 November 2026 (sub-work item `g8` of the rendering), IDA working copy
`p2_g8/rf.i64` (queries `q.py` read from `cmd.txt`, raw outputs `g8_01.txt` to `g8_77.txt`). Decompilation and
disassembly read for the behaviour only: no listing or pseudo-code is reproduced here; the `sub_XXXXXX`, the
`dword_XXXXXX` and the offsets are **search landmarks**. The decompiler of this copy shifts by 0x30 the address
of a few global variables (for example `sub_5C95D0`, `sub_5DFC10`): every value cited here was read again in the
disassembly. Files read without modification: the rFms, `UserData/xfg/xfg.PLR`, `Config.ini`, the list of the pictures
`*_loading.*` of the tracks, `GameData/Vehicles/rFHUD.mas` (names only), the import table of `rFactor.exe`.

Certainty: **H** seen in the code, **M** deduced (adjacency, data, role of a virtual call), **B** assumption.

Neighbouring notes (not modified; this note completes or corrects them, §7): `spec_pc_video.md` (§1.4, §4.3, §4.7, §5.2,
§8, §9.9, §9.11), `spec_effets.md` (§14.1, §17 point 12), `spec_commandes.md` (§11.3), `INVENTAIRE.md` (§6, §8).

---

## 0. What to remember

1. **The loading screen** is the picture `<scene>_LOADING.JPG` (otherwise `.BMP`, otherwise `.TGA`) placed next to the
   track's scene file, stretched over the interface area, with below it a **white frame of one pixel** and a **solid bar**
   of the colour `Loading Bar Color` of the rFm (default orange 0xFF9900), at 5 % from the left edge of the area and 92 % of its height,
   90 % of its width and 2 % of its height. **No text.** Without a picture, nothing is drawn or presented during the whole
   loading: the screen keeps its last frame. (H)
2. **When**: 0 to 0.8 during the scene (one unit per mesh loaded out of the number of `MeshFile` of the scene, one frame
   **at most once per second**, the first one at once), 0.8 at the end of the scene, then 0.8 + 0.2 × k / n after each
   car k out of n, then 1: the picture is freed. (H)
3. **`Gametitle.jpg`**: 0 s when the check of the installation made by the publisher at the first call of the launch
   succeeds, 4.5 s otherwise. The port does not have this check and follows the case of the checked installation: 0 s; no
   `Gametitle.jpg` is installed anyway. (H)
4. **DISPLAY preset**: 16 keys (17 with `Low Detail UI`) rewritten by Basic, Normal, High, Ultra; **Ultra sets
   `Special FX` to 4** (and not 3: `spec_effets` §14.1 is corrected). **Auto** = the preset max(min(`ObjDetail` + 1;
   `TexDetail` + 1); 3) then five keys taken from `Config.ini`. The kept preset is **applied again at every frame** as long as
   its spinner is shown, and a **new profile** sees any preset other than Custom forced to Ultra. (H)
5. **`Low Detail UI`**: the game imports `d3dx9_30.dll`, present on the machine (32 and 64 bits): the rounding rule of the
   A4R4G4B4 conversion and the DXT encoder can be measured as a black box (§4).
6. **Frame counter**: Ctrl+F cycles through **four states** (counter alone, memory gauge alone, both, none);
   the counter shows the number of frames of the last second in Arial 12 bold white at the top right of the area; the
   gauge is a bar of texture memory at the top left of the screen. Hidden at the start, and at each loading of a
   scene. (H)
7. **`Logo Seconds`**: `RFACTOR_LOGO.TGA` of `rFHUD.mas`, a square of 16.25 % of the screen's height in the top left
   corner of the screen, which grows in 1.5 s from its centre at the start of the session and shrinks during the last 1.5
   seconds of the N, on the session clock (stopped during a pause), only without replay bands. (H)

---

## 1. The loading screen (`sub_48FC10`)

### 1.1 One frame of the loading (H)

`sub_48FC10(first, f)`; `first` is passed in a register, `f` is the fraction.

- **First call for a scene file** (`first` true): the colour is read again from the key `Loading Bar Color` of the current
  rFm (decimal integer, `atol`: 16,750,848 = 0xFF9900 in all the installed rFms; default 0xFF9900 without the key); then
  the picture's name is made from the path of the scene file (`dword_752734`, the same path that the scene loader reads),
  put in **upper case**, cut at the **last dot**, followed by `_LOADING` and by `.JPG`; if this file does not load,
  `.BMP`, then `.TGA`. None loads: no picture (variable set back to 0) and the function goes straight on to the rest
  (no drawing). The file is opened by the engine's file reader under this path (the game's folder); it is
  loaded at its size, in the format of its file (no compression, no `Low Detail UI`).
- **Drawing** (only if a picture is loaded):
  1. the picture over the interface area (Xz, Yz, Wz, Hz; `spec_pc_video` §4.1) by the same drawing as the still pictures
     of the start (§1.3 below);
  2. a **frame**: four opaque white segments (0xFFFFFFFF) in transformed screen coordinates, z = 0, which close the
     rectangle from (x0 − 3, y0 − 3) to (x0 + L + 2, y0 + H + 2); with the line drawing rule of Direct3D 9 (each
     segment lights its first pixel and not the last), it is the one-pixel outline of this rectangle, corners included;
  3. the **bar**: a clear (`Clear` of Direct3D, so the colour written as it is, without blending or alpha) of the
     rectangle of corner (x0, y0), of width trunc(L × f) and of height H, in the colour `Loading Bar Color`; nothing if the
     width or the height is zero;
  4. the **presentation** through the limiter `Max Framerate` without `Delay Video Swap` (`sub_48F070(0)`, `spec_pc_video` §9.9).

  with x0 = Xz + trunc(0.05 × Wz), y0 = Yz + trunc(0.92 × Hz), L = trunc(0.9 × Wz), H = trunc(0.02 × Hz)
  (truncations towards zero of the products in double precision). No clear of the screen before: the picture covers the area,
  the bands keep what they had (the black of the menus). **No text** is written. (H)
- **Then**, whether the picture exists or not:
  - f < 1: one round of the reading of the inputs (at zero Δt), **one round of the message loop** with the sleep
    `Active Sleep Time` / `Inactive Sleep Time` (`spec_pc_video` §9.6, §9.9), then the sound is updated;
  - f ≥ 1: the picture is **freed**, then a method of the sound is called with 0 (M: end of the loading's sound).

### 1.2 When a frame is made (H)

- **The scene** (`sub_4900B0`, "VidMan::Init"): before reading the scene, the engine **counts its `MeshFile`**
  (`sub_5DFC10` / `sub_5DFB80`: each `MeshFile` line of each `Instance` block of the scene file, nested instances
  included, **whatever their `VisGroups`**): N. It gives the scene loader the function `sub_48FC10` as a callback
  (`sub_5E8B00`, rate 1 per second) and the scale 0.8 (`sub_5C95D0`: counter c at 0, total N, maximum 0.8).
- **Each call of the callback** (`sub_5C95F0(first)`): c goes up by 1 (beyond N, a warning "Total scene
  callback ins count is incorrect" in the journal); f = min(0.8 × c / N; 0.8). With `first`: the timer (high
  resolution counter) restarts and the frame is made **at once**; without: the frame is made only if **more than one second** has
  passed since the last one (equality excluded); each frame made restarts the timer.
- **The calls**: `first` at the opening of each scene file read (`sub_5E0AF0`: the main file, then each
  `IncludeFile`; a new loading of the picture and of the colour at each, the old picture not being freed: M
  for the effect, no installed scene file has an `IncludeFile`); without `first` at the end of each loaded mesh
  (`sub_5D4A10` → `sub_5DB570`, one per `MeshFile` line of a kept instance, without a cache: the same file loaded twice
  counts twice; an instance ruled out by its `VisGroups` does not load its meshes, the fraction then stays below 0.8).
- End of the scene: the callback is removed (`sub_5E8B00(0, 0)`), then **one frame at 0.8** (`sub_4900B0`).
- **The cars** (`sub_4612F0`, "DynMan::Init"): one frame at 0.8; the cars of the local player are prepared without
  a frame; then, for each car k of the list of the session's vehicles (n cars, `Value`; the list of the
  simulation, player included: M for the player), after the loading of its graphics, one frame at
  f = 0.8 + 0.2 × k / n (computation in floating point on single constants: 0.19999998807907104 and
  0.800000011920929, whose sum is exactly 1: **the last car gives f = 1** and frees the picture); then one
  frame at 1 (without a picture: only the end of §1.1).
- Order: the scene (0 → 0.8) before the cars (0.8 → 1). The `LOADINGSCREENPAGE` that the OSC reader reads is in
  no installed `UI.OSC`: not applicable.

### 1.3 The drawing of a full-frame picture (`sub_510830`) (H)

Common to the loading screen and to the still pictures of the start (`LegalNotice.jpg`, `Gametitle.jpg`, `spec_pc_video`
§9.9):
- the picture is copied into an A8R8G8B8 texture of 1024 × 1024 created at the opening of the video (`sub_510380`,
  "SBUF"): only the top left corner of the picture, **1024 pixels at most** in each direction, is kept (a picture of
  1280 × 575, `spec` of a RallyWorld track, loses its 256 columns on the right);
- a quad with the vertices (Xz − 0.5; Yz − 0.5) and (Xz + Wz − 0.5; Yz + Hz − 0.5) (convention of Direct3D 9: these are
  the edges of the pixels), texture coordinates from (0; 0) to ((w − 0.5) / 1024; (h − 0.5) / 1024), w and h the kept
  size; white colour (no tint);
- filter: the one that the engine sets at the opening of the device (`sub_5F0830` → method +0x26C, `sub_605120`) and at
  each scene (`Texture Filter`): bilinear, or anisotropic for `Texture Filter` ≥ 2, which amounts to bilinear
  on a straight quad without mip levels. (H for the states set, M for the equivalence)

---

## 2. `Gametitle.jpg`: 0 or 4.5 s (`sub_510C10`) (H)

- At each reading of the OSC: `Gametitle.jpg`, not interruptible, by the rule of the still pictures (`spec_pc_video` §9.9),
  duration **0 s** if the state asked of a single object (`sub_546D90`, created at the first call) is "checked", **4.5 s**
  otherwise.
- This state is that of a **check of the installation made by the publisher** (system files, outside the game) at the
  first call of the launch, then kept for the whole launch (`sub_546C70`: a sentinel value, then 2 = checked
  or 0); about thirty other functions of the game (multiplayer in particular) query the same state. It is neither a key, nor
  a file of the game, nor a setting. Nothing of this check is described here.
- **For the port**: it does not have this check; it runs only on the player's installation. It follows the case of
  the checked installation: **0 s**. No `Gametitle.jpg` is installed (neither `UIData` nor `RALLYWORLD4.0_UIData`):
  no picture in any case.

---

## 3. The DISPLAY preset (`Basic Display`, `sub_458600`)

### 3.1 The keys written (H; offsets of the keys in the PLR's object read again with the names registered by `sub_4540C0`)

`sub_458600(v)`: v = −1 takes the kept value of `Basic Display` (default 2, bounds 0..5). Each writing goes through the
key's setter, **bounded** to its bounds.

| Key | Basic (1) | Normal (2) | High (3) | Ultra (4) |
|---|---|---|---|---|
| `Texture Detail` | 0 | 1 | 2 | 3 |
| `Texture Filter` | — | — | — | 3 |
| `Special FX` | 1 | 2 | 3 | **4** |
| `In Car Dash` | 0 | 1 | 1 | 1 |
| `Rearview` | 0 | 0 | 1 | 1 |
| `Rearview Particles` | 0 | 0 | 1 | 1 |
| `Track Detail` | 0 | 1 | 2 | 3 |
| `Player Detail` | 1 | 2 | 2 | 3 |
| `Opponent Detail` | 0 | 0 | 1 | 3 |
| `Garage Detail` | 0.3 | 0.4 | 0.5 | 0.7 |
| `Shadows` | 1 | 2 | 3 | 4 |
| `Shadow Blur` | — | — | — | 1 |
| `Pitcrew Detail` | 0 | 0 | 1 | 2 |
| `Max Headlights` | 1 | 5 | 12 | 256 |
| `Headlights On Cars` | 0 | 0 | 1 | 1 |
| `Max Visible Vehicles` | 9 | 12 | 16 | 30 |
| `Low Detail UI` | 1 | 1 | 1 | — |

Order of writing: that of the table, `Max Visible Vehicles` and `Low Detail UI` last (Ultra writes `Texture Filter`
just after `Texture Detail` and does not touch `Low Detail UI`). The register that gives 4 to `Special FX` for Ultra is set
at the start of the function for all the cases (only High replaces it): this is what `spec_effets` §14.1 had read as 3.

### 3.2 Auto (5) (H)

Only with v = −1 (the kept value): the preset p = max(min(`ObjDetail` + 1; `TexDetail` + 1); 3) (`Config.ini`,
`dword_AAD7AC` and `dword_AAD7B0`, defaults 1 and 1) is applied as above (High or Ultra), then: `Texture Detail` =
`TexDetail`, `Track Detail` = `ObjDetail`, `Player Detail` = `ObjDetail`, `Opponent Detail` = max(`ObjDetail` − 1; 0),
`Pitcrew Detail` = max(`ObjDetail` − 1; 0) (each bounded). With the installed `Config.ini` (1, 1): High, then
`Texture Detail` 1, `Track Detail` 1, `Player Detail` 1, `Opponent Detail` 0, `Pitcrew Detail` 0. Called with the value 5
written (v = 5), the function does nothing.

### 3.3 When (H; resolves the "M for the moment" of `spec_pc_video` §5.2)

- **At every frame where the spinner `APP_SPINBOX_GAMEOPT_BASICDISPLAY` is drawn**: the drawing of the pages (`sub_513E70`)
  calls the method +0xA4 of each widget (`sub_500140`: hover state, then +0xAC), which for this class
  (`sub_4DAC80`) calls +0xA0 (`sub_4DACA0`): `sub_458600(−1)`. The kept preset is therefore **rewritten at every frame**
  as long as its page is shown (Basic to Ultra as well as Auto); an arrow of the spinner changes the kept value, the next frame
  applies it. Changing a covered key by hand sets the preset back to Custom (`spec_menus_seance_options` §6.1), which
  writes nothing.
- `sub_4DACA0` also writes into the spinner a state 2 when (kept value − 1) > `ObjDetail`, 0 otherwise (field +0x358);
  **no reader** of this field was found in the exe (search of all the accesses to the offset): no known effect (M).
  The "greyed" of `spec_pc_video` §5.2 is therefore not established.
- **Creation of a profile** (`sub_4EB2B0` → `sub_45C600` → `sub_459800`): if `Basic Display` > 0, it becomes **4
  (Ultra)**; then the presets are applied again with their kept values: Difficulty (`sub_457C80`), Basic Rules
  (`sub_458320`), DISPLAY (`sub_458600(−1)`, so Ultra), Basic Audio (`sub_458C20`). The ordinary loading of a profile
  does not call these functions: a PLR edited by hand keeps its values until the page is shown (the profile `xfg`
  has `Basic Display` 4 with keys that are not those of Ultra).

---

## 4. `Low Detail UI`: the DXT encoder and the A4R4G4B4 conversion of D3DX

- The game imports **`d3dx9_30.dll`** (import table of `rFactor.exe`: `WS2_32`, `binkw32`, `mss32`, `d3dx9_30`, `d3d9`,
  `DINPUT8`…). This DLL is on the machine (`C:\Windows\SysWOW64\d3dx9_30.dll`, the one of a 32-bit process like the
  game; `System32` has its 64-bit version). The conversion of the menus' pictures (`D3DXLoadSurfaceFromSurface`, filter
  `D3DX_FILTER_NONE`, `spec_pc_video` §9.11) and that of the fonts into A4R4G4B4 can therefore be measured: a small 32-bit tool
  loads the player's DLL, gives it pictures and reads what it writes (nothing is embedded in the port).
- **Measurement not made** (sub-work item stopped on 16 November 2026 before the test): the 32-bit tool (zig cc
  `-target x86-windows-gnu`) remains to be written; it creates a `D3DDEVTYPE_NULLREF` device, `D3DPOOL_SCRATCH` surfaces
  in DXT1, DXT5 and A4R4G4B4, converts the menus' pictures into them (`D3DXLoadSurfaceFromMemory`, `D3DX_FILTER_NONE`) and compares
  the blocks with those of the port (`image_dxt_roundtrip`, `image_rgba4444`). It is therefore **not** impossible: the player's DLL
  is there.

---

## 5. The frame counter and the memory gauge (Ctrl+F)

### 5.1 The four states (H; resolves `spec_pc_video` §8 point 10 and `spec_commandes` §11.3)

At the end of each frame (`sub_48F620`, menus included), if the keyboard is there and **Ctrl+F** has just been pressed (the
F key pressed this frame with Ctrl held; DIK 0x1D and 0x21):
1. the **counter** goes to mode 0 (hidden) if it was visible, to mode 2 (visible) otherwise;
2. a state counter e goes to (e + 1) modulo 4; the **memory gauge** is shown for e = 2 or 3, hidden for 0 or 1.

At the start (counter hidden, e = 0), the successive presses give: **counter alone**, **gauge alone**, **both**,
**none**, and so on. e goes back to 0 at each restart of the video (`sub_48EB50`, "VidMan::Restart") without
touching the gauge; the counter keeps its mode at the restart, but it is **created again hidden** at the first frame of each
loaded scene (`sub_48D840` then mode 0: a variable that would make it visible at the start is written nowhere).

### 5.2 The counter (`sub_48D840`, `sub_48D990`, `sub_48DA40`) (H)

- **Font**: `ARIAL.TTF` 12 points, weight 800, text colour white (−1), background colour black, flags
  0x80009: system TrueType font rendered by GDI into a texture (`sub_5E39C0`, `sub_5E2160`), **characters 32 to 57
  only** (space to `9`, flag 0x80000); scale (Wz / 1024; Hz / 768).
- **Place**: (Xz + 2; Yz + 2) at the creation; in mode 2, x = trunc(Xz + Wz / 1024 × 992) (modes 1 and 3:
  Wz / 1024 × 900); y stays Yz + 2.
- **Each frame** (`sub_48DA40`, before the presentation): the number of frames goes up; mode 0: when one second has
  passed (timer), the number is kept in a minimum and a maximum (never shown), then set back to 0, nothing is
  drawn; **mode 2**: the same, and the text becomes this number (decimal integer); the text is drawn at every frame (at the
  start "`- - `" until the first second); modes 1 ("`Ins: %3.2f`", 2 / the duration of two frames) and 3
  ("`Ovr: %d`", frames of the scene / time of the scene) exist but **no** writing of the game chooses them.
- **Drawing of the text** (`sub_5E3FF0`, `sub_5E2980`, flag 0x40: place in pixels, size to scale): for each
  character, a quad of the glyph's cell in the texture, from the point (x + 0.5; y + 0.5) (convention of Direct3D 9)
  of size (width of the cell × Wz / 1024; height × Hz / 768), white colour; the pen advances by
  trunc(width of the cell × Wz / 1024).
- **The font's texture** (`sub_5E2160`): GDI draws each character (`DrawTextA`) in white on black into a
  32-bit picture of 256 × 64 (256 × 256 for a font of 20 points at most, height divided by 4 with 0x80000), from
  left to right, a new row when the widest cell no longer fits; each texel becomes: background colour → transparent black, text colour →
  opaque white, other (smoothed edge) → GDI's colour with an alpha 0.30 R + 0.59 G + 0.11 B. Font created with the quality
  "antialiased" (`ANTIALIASED_QUALITY`), height −MulDiv(12, LOGPIXELSY, 72), default character set.

### 5.3 The memory gauge (`sub_602890`, `sub_5FF5E0`) (H)

"Bar" mode (the only one that Ctrl+F shows): four clears (`Clear`) per frame, after the rest:
- R1 (black): from (trunc(0.004 W); trunc(0.005 H)), width trunc(0.0834 W), height trunc(0.02 H);
- R2 (white): from (trunc(0.006 W); trunc(0.007 H)), width trunc(0.08 W), height trunc(0.01 H);
- R3 (colour): same left, top and bottom as R2, width trunc(m / m0 × 0.08 × W); green (0x00FF00) as long as the engine
  has never flushed its textures, yellow (0xFFFF00) after one flush, red (0xFF0000) after two;
- R4 (red, only if textures have been created since the previous frame): from (trunc(0.006 W);
  trunc(0.0178 H)), width trunc(0.08 W), height trunc(0.004 H);

with W × H the screen (origin 0, 0: **not the area**), the place fractions 0.004 and 0.005 of the constructor (the
constants are single floats, the products in double, truncations towards zero), m the available texture memory
(`GetAvailableTextureMem` of the device, at every frame) and m0 the same measurement made just after the opening of the
device. The engine flushes all its textures (at most twice per launch) when m falls below 4 MiB or when a
texture has not found room more than twice; these counters are set back to zero at each flush. The "text" mode
(Tahoma 10, `%3.3u,%3.3u,%3.3u.%d.%d.%d.%d`) is never chosen by the game.

---

## 6. `Logo Seconds` (`sub_4371A0`, `sub_436210`) (H)

- **The picture**: `RFACTOR_LOGO.TGA` of `RFHUD.MAS` (in `VehiclesDir`, `GameData\Vehicles\rFHUD.mas` here: the file is
  there), loaded with the HUD; drawn with alpha blending (flag 0x20), texture coordinates (0; 0) to (1; 1).
- **When**: at each frame of the drawing over the view (`sub_4BAE20`, before the HUD), if the replay bands are
  fully open (fraction 0), `Logo Seconds` (N, PLR, default 0) ≠ 0 and the picture exists.
- **Size**: S = 0.1625 × height of the **screen**; with t the session clock (`dbl_9D5C80`, stopped during a pause):
  t < 1.5 → s = S × sin(t × 1.0471976) (π/3: full at 1.5 s); t > N − 1.5 → s = S × sin(max((N − t) × 1.0471976; 0));
  otherwise s = S; nothing if s ≤ 0 (so nothing after N seconds, and nothing at t = 0).
- **Place**: a square of side s centred in the square (0, 0, S, S): corner (m; m), m = (S − s) / 2, top left corner of
  the **screen** (not the area); vertices without the half-pixel offset (convention of Direct3D 9: the edges of the square are
  in the middle of the pixels).

---

## 7. Corrections and additions to the existing notes

- `spec_effets.md` §14.1 (last bullet) and §17 point 12: Ultra sets `Special FX` to **4**; the five settings of Auto are
  those of §3.2 here. `rfvita` `settings.c` followed the 3 of `spec_effets`.
- `spec_pc_video.md` §5.2: the moment of Auto is established (§3.3: at every frame where the spinner is shown, and at the creation
  of a profile); the greyed state has no reader found. §8 point 10: resolved (§5). §1.4 and §4.7 (`Logo Seconds`): made precise
  (§6). §9.9: the source of `Loading Bar Color` is the rFm (H), the state of `Gametitle.jpg` is in §2.
- `spec_commandes.md` §11.3: the "display setting 0 to 3" of Ctrl+F is the sequence of the four states of §5.1.

---

## Appendix: landmarks

| Landmark | Role |
|---|---|
| `sub_48FC10` | one frame of the loading: colour, `_LOADING` picture, frame, bar, presentation, message loop |
| `sub_5C95D0`, `sub_5C95F0`, `sub_5E8B00` | callback of the scene loader: total, fraction 0.8, one frame per second at most |
| `sub_5DFC10`, `sub_5DFB80` | count of the `MeshFile` of the scene |
| `sub_5E0AF0`, `sub_5D4A10`, `sub_5DB570` | opening of a scene file ("first" callback), mesh loaded (callback) |
| `sub_4900B0`, `sub_4612F0` | "VidMan::Init" (scene, 0.8), "DynMan::Init" (cars, 0.8 → 1) |
| `sub_510830`, `sub_510380` | drawing of a full-frame picture, texture 1024 × 1024 "SBUF" |
| `sub_5CD7C0` → method +0x158 (`sub_5F35D0`) | bar: `Clear` of a rectangle |
| method +0x218 (`sub_603ED0`) | frame: list of segments in screen coordinates (`L0SCREENT0`) |
| `sub_510C10`, `sub_546D90`, `sub_546C70` | `Gametitle.jpg`, state of the installation |
| `sub_458600`, `sub_4DACA0`, `sub_4DAC80`, `sub_459800`, `sub_45C600`, `sub_4EB2B0` | DISPLAY preset, its application at every frame, creation of a profile |
| `sub_457C80`, `sub_458320`, `sub_458C20` | presets Difficulty, Basic Rules, Basic Audio |
| `sub_48D840`, `sub_48D990`, `sub_48DA40`, `sub_48F620` | frame counter, Ctrl+F |
| `sub_602890`, `sub_5FF5E0`, `sub_5EEF20` | texture memory gauge |
| `sub_5E39C0`, `sub_5E2160`, `sub_5E2980`, `sub_5E3FF0` | TrueType font through GDI, its drawing |
| `sub_4371A0`, `sub_436210`, `sub_433740` | replay bands and logo, loading of `RFACTOR_LOGO.TGA` |
