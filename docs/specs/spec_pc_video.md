# Behaviour note: the display on the PC and the 2D interface according to the resolution (rFactor 1, exe 1.255)

Clean-room study of `rFactor.exe` 1.255, written on 14 November 2026 for step D of the PC version (`rfpc`). IDA working
copy `p1_pneu/rf.i64` (queries `vq.py` read in `vcmd.txt`, run by `vrun.sh`, raw outputs
`vid01.txt` to `vid62.txt`). Decompilation and disassembly read for the behaviour only: no listing nor
pseudo-code is taken up here, the `sub_XXXXXX` and the addresses are **search landmarks**. Files read without
modification: `Config.ini`, `UserData/xfg/xfg.PLR`, `UIData/UI.OSC` and the list of `UIData`, `MovieFiles`, `RFM`, and
the strings of `rF Config.exe` (reading of bytes, nothing run).

Certainty: **H** seen in the code, **M** deduced (adjacency, data, role of a virtual call), **B** hypothesis.

Neighbouring notes, to which this note refers instead of repeating them:
- `spec_hud.md`: the HUD area (§2), the elements and their coordinates (§4 to §8), the fonts of the HUD (§1);
- `spec_lcd_tableau.md`: the LCD display of the cockpit (§1.3 for `WidescreenUI`);
- `spec_perf.md`: the loop, the limiter, `Auto Detail Framerate`, the mirror, the details (§1 to §3);
- `spec_cameras.md`: `Fov=(a, b)` of the cameras (§3.6, §4.5), the reduction of the textures (§5.2.4);
- `spec_shaders.md`: `ShaderLevel` (§1.3), the render states;
- `spec_modeles_voiture.md`: mips, filter, compression of the textures (§4.6, §5.2, §5.3);
- `spec_menus_avant_piste.md` §1.1 and `spec_menus_seance_options.md` §6.1: origin `Pos-w-h` of the pages, presets;
- `menu_audit.md`: bounds and defaults of the menu's settings.

---

## 0. What to remember

1. **The game never chooses its mode itself.** `Config.ini` gives an **index** (`VideoMode`) in a list of modes
   that the engine builds by enumerating the adapter `VideoDriver`. If the card's identifier (`VideoGUID`) does not
   match, or if the index is outside the list, the game **launches `rF Config.exe` and stops**. The resolution, the
   refresh rate and the windowed mode never change during the game. (H)
2. **`VideoRefresh` is not read**: the refresh rate is part of the entry of the list (each refresh rate is a mode).
   `RenderMethod`, `RenderTexSize`, `CustomVidRes`, `RenderTargetParms` are named neither by the game 1.255 nor by its
   launcher: dead keys. `Synchronization`, `Flush Previous Frame`, gamma and brightness **do not exist** in
   rFactor 1.255. (H)
3. **Vertical sync only in full screen.** In windowed mode, the presentation is always immediate. `Delay Video
   Swap` replaces the wait for the card with a presentation "without waiting": the frame is dropped if the card is
   busy. (H)
4. **Anti-aliasing**: `FSAA` is a number of samples (2, 3, 4, 6, 16 only) or 32 to 36 for the "non-maskable"
   quality levels 0 to 4 of the driver. A value not handled gives **no** anti-aliasing, without a message. (H)
5. **Field of view "Hor+"**: the **vertical** field is fixed (the camera's, or `Vertical FOV Angle`, bounded to
   34..100); the horizontal one is deduced from the width/height ratio **in pixels of the view**. The 3D view always fills the whole
   screen, whatever `WidescreenUI`. (H)
6. **The interface lives in an "area"** (Wz × Hz at the origin Xz, Yz) computed once at the start: full screen in
   4:3 and narrower; in wide screen, full screen if `WidescreenUI=1` (default), otherwise a centred 4:3 band;
   beyond a ratio of 3.70 (triple screen), the central third. **Menus, HUD, fonts, videos and mouse** are all
   referred to this area. (H)
7. **Menus: virtual space of 800 × 600**, stretched linearly over the area (x × Wz/800 + Xz, y × Hz/600 + Yz), fonts
   of the menus at the scale (Wz/800, Hz/600) × the scale of the OSC's font. The HUD keeps its fractions of the area and its
   fonts at (Wz/1024, Hz/768) (`spec_hud`). With `WidescreenUI=1` on a wide screen, **everything is stretched
   horizontally**; with `WidescreenUI=0`, black bands on either side in the menus. (H)
8. **Mouse**: Windows cursor (files `cursor0..3.cur` of `UIData`, otherwise those of the exe), position of the window
   brought into the 800 × 600 space **of the area**. Hidden in the car and during the videos. (H)
9. **Loss of the focus**: in a session and outside multiplayer, the game **pauses** by itself and resumes at the return.
   Exclusive full screen: the loss of the D3D device is handled at the presentation (waiting, `Reset`, rebuilding).
   (H)
10. **Rate**: the simulation stays at 1/360 s whatever the display; the rendering shows the state at the last step. Nothing
    caps the frame rate above 60 Hz apart from the sync and `Max Framerate`. A few settings count in
    **frames** (`Sky Update Frames`, `Shadow Updates`): at 144 or 240 Hz, they run more often, as in the game. (H)
    `Sky Update Frames` paces only the recomputation of the static shadows; the sky, the colours, the fog and the light
    follow the frame (§9.5; note of 22 November 2026).
11. **Current difference of the two versions**: the Vita draws the menus in centred 4:3 whatever `WidescreenUI` (port
    choice `~Menus 4:3`) and the PC refers the mouse to the whole window. The PC must follow the game's area (§7).
    (Corrected on 22 November 2026: the PC follows it since 15 November 2026: the mouse is brought into the zone's 800 × 600, `display.c`
    `display_mouse_to_menu`, manual "Menu mouse (PC) and touch screen (Vita)", §9.8.)

---

## 1. The display keys: `Config.ini`, PLR, launcher

### 1.1 Who writes, who reads, when (H)

- **`rF Config.exe`** ("gMotor 2.0 Config", "::: rFactor ::: Video Setup") writes all the keys of `[COMPONENTS]`
  tied to the machine: `VideoDriver`, `VideoGUID`, `VideoMode`, `VideoRefresh`, `WindowedMode`, `FSAA`, `VSync`,
  `ShaderLevel`, `WidescreenUI`, `SubViews`, `ObjDetail`, `TexDetail`, `CPURating`, `SystemRAM`, `VideoRAM`,
  `RunBenchmarks`, `MinimumVidRes`, `MaximumVidRes`. Its screen: card and driver, "Resolution" (width × height ×
  bits), "Refresh Rate", "Anti Aliasing", "VSync On", "Windowed", "Widescreen UI", "Shader Quality",
  "Object Detail Level", "Texture Detail Level", "Run Benchmark". It requires 64 MiB of video memory and a
  DirectX 9.0c card. It shares the engine's enumeration code: its mode number designates the same entry as the
  game's on the same machine.
- **The game** reads `Config.ini` at the start (`sub_495250`, called by the entry function `sub_4661E0` and by
  `sub_4654D0`, ten callers not detailed). It writes it **only if it cannot load it**: it then creates a
  file with its defaults (`sub_4941E0`, "Could not create config file"). It never writes it again afterwards. The file it writes: §1.9.
- The video keys serve only once, at the opening of the video (`sub_48E5E0`, "VidMan::Enter"); changing
  `Config.ini` while the game runs has an effect only at the next launch.
- **The PLR** is read at the loading of the profile and written again by the game when the options change (like all the keys of the
  PLR, outside the scope). Its graphics keys apply at different moments (§1.4).

### 1.2 The keys of `[COMPONENTS]` (H, unless stated)

Default = value set by the constructor of the configuration (`sub_493780`), therefore that of a missing key.

| Key | Default of the exe | Player's file | Read? | Effect |
|---|---|---|---|---|
| `VideoDriver` | 0 | 0 | yes | number of the Direct3D adapter (the system's order): the screen used |
| `VideoGUID` | empty | `D7B71E3E-…` | yes | identifier of the adapter (its device GUID, written in hexadecimal). Different from that of the adapter `VideoDriver` → launcher and stop (§2.2) |
| `VideoMode` | 0 | 117 | yes | index in the list of modes (§2.1); outside the list → launcher and stop |
| `VideoRefresh` | 0 | 0 | read, **never used** | the refresh rate comes from the entry `VideoMode` |
| `WindowedMode` | 0 | 0 | yes | windowed (§2.2) |
| `FSAA` | 0 | 35 | yes | §1.5 |
| `VSync` | 0 | 0 | yes | §1.6, full screen only |
| `ShaderLevel` | 0 | 3 | yes | `spec_shaders.md` §1.3; 1, 2, 3 become the engine's level flags, 0 imposes none (M on 0) |
| `WidescreenUI` | 1 | 1 | yes | area of the interface (§4.1) |
| `SubViews` | 0 | 0 | yes | 2 = side views (§3.3); no other value is tested |
| `MinimumVidRes` | (800, 600) | (800, 600) | yes | filter of the list of modes |
| `MaximumVidRes` | (8000, 6000) | (8000, 6000) | yes | filter; the height is compared with the maximum **width** (M: reading of the disassembly) |
| `ObjDetail` | 1 | 1 | yes | default of `Player Detail` and `Opponent Detail`, preset "Auto" (§5.2) |
| `TexDetail` | 1 | 1 | yes | default of `Texture Detail`, preset "Auto" |
| `CPURating` | 1 | 5 | yes | default of `Basic Audio` (2 or 3 for 2 to 5) (M) |
| `SystemRAM`, `VideoRAM`, `RunBenchmarks` | 0, 0, 1 | 2044, 4094, 0 | read, **never used** | launcher only |
| `RenderMethod`, `RenderTexSize`, `CustomVidRes`, `RenderTargetParms` | — | present | **no** | no string of the game or of the launcher 1.255 names them: written by another tool, dead (`spec_perf.md` §1.5 for `RenderTexSize`) |

### 1.3 What does not exist in 1.255 (H)

- **`Synchronization`, `Flush Previous Frame`**: no string in the exe, the launcher or the PLR. The only rate
  settings are `VSync` (`Config.ini`), `Max Framerate`, `Delay Video Swap`, `Auto Detail Framerate`, `Active Sleep
  Time`, `Inactive Sleep Time` (PLR).
- **Gamma, brightness, contrast**: no option. The hardware gamma ramp serves only the fades (§1.7).
- **Colour depth**: no key; it follows the desktop (§1.8).
- **Command line**: no video setting. The options found are `+fullproc`, `+highprio`, `+connect`,
  `+profile`, `+gentelem`, `+nosound`, `+logtime` and those of the server (§6.1 for `+fullproc` and `+highprio`).

### 1.4 The keys of the PLR that touch the display

The PLR stores each key with its value, its default and its bounds (`spec_perf.md` §1.1); the values read are
bounded. Base of the values: `dword_7525D8` + offset of the key + 0x14 (landmark: `Max Framerate` = `dword_755094`).

| Key | Default, bounds | xfg | Effect, moment | Reference |
|---|---|---|---|---|
| `Vertical FOV Angle` | 34, **34..100** | 34 | 34 = the camera decides; otherwise vertical field of the vehicle's cameras. Impossible to go below 34 | §3, `spec_cameras` §4.5 |
| `Texture Detail` | `TexDetail`, 0..4 (menu 0..3) | 3 | mip levels skipped for the scene, n = 3 − level, set at the loading of the scene (`sub_4900B0`); 4 gives −1, effect not followed (B) | `spec_perf` §3.5 |
| `Texture Filter` | 1, 0..5 | 3 | 0 bilinear, 1 trilinear, 2 to 5 anisotropy ×2, ×4, ×8, ×16, **capped at the card's maximum**; set at the first frame after each loading of a scene (`sub_48F620`) | `spec_modeles_voiture` §4.6 |
| `MIP Mapping` | 1, 0..1 | 1 | mips allowed (global indicator of the engine) | `spec_modeles_voiture` §5.3 |
| `Compressed Textures` | 1, 0..1 | 1 | automatic compression into DXT1 (DXT5 if alpha) of the uncompressed textures of at least 16 × 16 without stage flag 0x1 nor 0x8000, if the card knows DXT (`sub_5D0FD0`). It is the "global setting" of `spec_modeles_voiture` §5.2 (H) | |
| `Play Movies` | 1, 0..1 | 1 | videos in the scene textures (`sub_5D0D10`) and end-of-championship videos (`winRace.bik`, `windrivers.bik`, `winconstructors.bik`, `Championship.bik`); **not** the introduction videos (§4.7) | `spec_menus_seance_options` |
| `UI Background Animation` | 1, 0..1 | 1 | animated Bink backgrounds of the OSC: 1 they advance, 0 they stay on their first frame (H, §9.15) | §4.7 |
| `Low Detail UI` | 0, 0..1 | 0 | pictures and fonts of the interface and the HUD created in 16 bits if the card has this format (`sub_516600`, `sub_516760`, `sub_519810`, `sub_4B5800`, `sub_566E00`) (M on the exact format) | §4.4 |
| `Widescreen Overlays` | 1 (boolean) | 1 | **no reader** | `spec_hud` §2 |
| `Allow Letterboxing` | 1 (boolean) | 1 | replay bands (§4.7) | |
| `Logo Seconds` | 0, 0..2³¹−1 | 0 | animated logo in a corner for N s at the start of each session (`sub_4371A0`) | |
| `Max Framerate` | 0, any integer | 0 | limiter, §6.2 | `spec_perf` §2.4 |
| `Delay Video Swap` | 0 (boolean) | 0 | §1.6 | |
| `Auto Detail Framerate` | 0, 0..2³¹−1 | 0 | factor f | `spec_perf` §2.5 |
| `Screenshot File Type` | 0, 0..4 | 0 | format of the screenshots (0 jpg by default, 1 bmp, 2 jpg, 3 png, 4 dds) | |
| `Max Headlights` | 256, 0..256 | 256 | cap of lights passed to the engine | `spec_perf` §3.8 |
| `In Car Dash` | 2, 0..2 | 1 | dashboard in the cockpit (not detailed) | |
| `Basic Display` | 2, 0..5 | 4 | preset, §5.2 | |
| `Mipmap LOD Speed`, `Mipmap LOD Bias` | 100, 0 | | **no reader** | `spec_perf` §3.3 |
| details, shadows, effects, visible cars, mirror, sky | | | | `spec_perf` §1, §3; §5 here |
| keys of the HUD (`HUD`, `HUD MFD`, `Display Icons`…) | | | | `spec_hud` §3 |

### 1.5 Anti-aliasing (`FSAA`) (H)

The game translates `FSAA` into a mask (`sub_493EF0`), then the opening of the device (`sub_5F0830`) tries the
corresponding mode with the format of the back buffer and keeps it if the card accepts it; otherwise no anti-aliasing.

| `FSAA` | Mode requested from Direct3D | Used if |
|---|---|---|
| 0, 1 | none | — |
| 2, 3, 4 | 2, 3 or 4 "maskable" samples | the card announces this type |
| 6, 16 | 6 or 16 samples | same |
| 5, 7 to 15 | — (the mask exists, no trial corresponds to it) | **never**: no anti-aliasing |
| 32, 33, 34, 35, 36 | "non-maskable" type, quality 0, 1, 2, 3, 4 | the driver announces more levels than the quality requested |
| 37 and more | — | never |

- **What the driver announces** (enumeration `sub_5EFFB0`, with `sub_5EF150`): the types 2 to 16 in full screen, and the
  number of levels of the non-maskable type. **If the driver has more than one non-maskable level, the types 2 to 16 are
  removed**: only the values 32 and more work then. It is the case of the NVIDIA and ATI drivers of the time
  (and of today), hence the player's `FSAA=35`. (H for the rule, M for the drivers)
- The meaning of a non-maskable quality (number of samples, CSAA…) is the driver's own. (B)
- The same sample mode is requested for the depth buffer (§1.8). The anti-aliasing works in full screen as well as
  in windowed mode.

### 1.6 Vertical synchronisation and `Delay Video Swap` (H)

- **`VSync=1`, full screen**: presentation at each vertical retrace (interval 1), if the card announces it; otherwise
  immediate. The rate then follows the refresh rate of the mode (`VideoMode`).
- **`VSync=0`, or windowed**: immediate presentation. In windowed mode the key is **ignored** (under Vista and later, the
  desktop compositor displays without tearing all the same).
- **`Delay Video Swap=1`**: the presentation goes through the swap chain with the option "do not wait". If the
  card is still drawing, the call returns without presenting and the frame is **lost** (the next one is displayed). With 0, the
  presentation waits for the card. (`sub_48F070` → `sub_5FF150`)

### 1.7 Gamma: only fades (H)

- No gamma or brightness option. The engine can slide the hardware gamma ramp from one table to
  another in a given time, blocking until the end (`sub_604420`, through `sub_4968D0`). **In windowed mode, nothing is
  done.**
- Known tables (`sub_4964C0`): 0 black, 1 almost white (≈ 92 %), 2 identity, 3 to 6 posterisations to 2, 4, 8,
  16 levels, 7 to 10 gamma curves of exponents 0.364; 0.303; 0.260; 0.227 (≈ 1/2.75; 1/3.3; 1/3.85; 1/4.4).
  Only 0 and 2 serve in the calls found.
- Uses: black → identity in 0.25 s when the legal screen appears (`sub_48E140`); identity → black then black →
  identity in 0.25 s each at the end of each full-screen video (`sub_48F2E0`); identity → identity in 0.1 s
  (without visible effect) in the box "saving the replay" (`sub_5149C0`).

### 1.8 Colour and z depth (H, unless stated)

- **Colour**: each mode of the list carries the depth **of the desktop** (32 bits on any machine for a long time)
  (M: reading of the disassembly of the enumeration). Back buffer 32 bits: A8R8G8B8 if the card accepts it, otherwise
  X8R8G8B8; in 16 bits: A1R5G5B5, X1R5G5B5 or R5G6B5. The game's colours are already those of the screen (no
  sRGB conversion).
- **Depth** (`sub_5F2450`): surface created separately (no automatic depth), tried in the order **D32,
  D24X8, D16**, with the same anti-aliasing; the first accepted wins ("Error creating zbuffer" otherwise). **No
  stencil.** In practice D24X8 (the D3D9 cards do not offer D32).
- The device is created without the option that preserves the precision of the coprocessor: Direct3D 9 then puts the x87 in
  single precision. The game goes back to double precision during the simulation (`sub_4625A0`) and the time measurement
  (`sub_48F620`, `sub_48F070`), then restores (`sub_60CB00`, `sub_60CB40`). Not applicable on x64 (SSE), noted for
  the record. (H for the calls, M for the effect of Direct3D)

### 1.9 `Config.ini` missing: the file the game writes (H, 27 November 2026)

Read in the copy `p2_cfgini/rf.i64` (landmarks: `WinMain` `sub_4661E0`, the reading `sub_495250`, the writing
`sub_4941E0`, the defaults `sub_493780`, the file layer `sub_60A720` and `sub_60A110`, the automatic launch's object
`sub_5BD010`).

- **When.** `WinMain` first takes `config=<file>` from its command line (`sub_494970`; without it, `Config.ini`), then
  reads the configuration (`sub_495250`) before anything else; the same reading comes again at each mod's load
  (`sub_4654D0`). When the file does not open for reading, the game **writes** it with the values it holds (at the
  start: the constructor's defaults), opens it again and reads it; a failed writing gives "Could not create config
  file" and the reading returns 0. The file is never written again after that (but in the case of Windows XP, NT,
  2000 and Vista below).
- **Where.** On Windows XP, NT, 2000 or Vista, for a user who is not an administrator (`sub_4949C0` names the system,
  `sub_494DD0` tests the administrators' group), the file is taken in `My Documents\rFactor\` (the folder made and
  `Config.ini` copied there when it is missing; the relative folders `ControllerDir`, `ReplayDir`, `ScreenShotsDir`,
  `SupportDir`, `LogDir`, `SaveDir` made again under it; the configuration written again at the end of the reading).
  Anywhere else (and on Windows 8 to 11, which `GetVersionEx` without a manifest names "Windows" 6.2): the current
  folder, the game's. The port does the second case only.
- **The content** (written in text mode, `"wt+"`: CR LF line ends):
  - the file layer's header line (`spec_replay` §8.1): `//[[gMa1.002f (c)2007    ]] [[            ]]`;
  - `[COMPONENTS]`, then in this order: `GamesDir=RFM\`, `SoundDir=GameData\Sounds\`, `VehicleSound=GameData\Sounds\`,
    `OptionsAnim=UIData\Movies\`, `OptionsFlags=GameData\Nations\`, `OptionsSounds=UIData\UISounds\`, `OSCFile=ui.osc`,
    `OptionsDir=UIData\`, `ReplayDir=ReplayFridge\Replays\`, `ReplayPluginsDir=ReplayFridge\Plugins\`,
    `PluginsDir=Plugins\`, `MovieDir=MovieFiles\`, `TracksDir=GameData\Locations\`, `PitsDir=GameData\Scripts\`,
    `VehiclesDir=GameData\Vehicles\`, `DriversDir=GameData\Talent\`, `HelmetsDir=GameData\Helmets\`,
    `CommentaryDir=GameData\Commentary\`, `CommentaryFile=CommentaryEnglish-USA.ini`, `LogDir=UserData\Log\`,
    `SaveDir=UserData\`, `MusicDir=Music\`, `CameraEditorResourceDir=DevFiles\CamEd\`, `ShadersDir=GameData\Shared\`,
    `ControllerDir=UserData\Controller\`, `ScreenShotsDir=UserData\ScreenShots\`, `SupportDir=Support\`,
    `LanguagesDir=Support\Languages` (without a final `\`: the reading adds one to a folder it reads),
    `LanguagesFile=GAME.DIC`, `CPURating=1`, `SystemRAM=0`, `VideoRAM=0`, `ObjDetail=1`, `TexDetail=1`, `VideoGUID=`
    (empty), `VideoDriver=0`, `VideoMode=0`, `VideoRefresh=0`, `WindowedMode=0`, `RunBenchmarks=1`, `FSAA=0`, `VSync=0`,
    `ShaderLevel=0`, `SubViews=0`, `WidescreenUI=1`, `MinimumVidRes=(800, 600)`, `MaximumVidRes=(8000, 6000)`;
  - an empty line, `[INSTALL]`, `InstallFrom=`, `InstallTo=`;
  - an empty line, `[AUTOLAUNCH]`, `Mode=Off` (the automatic launch's mode 0; the others: QuickRace, Replay,
    MultiServer, MultiClient, Movie), `LaunchTime=600` (its time, 600 s, as its object starts);
  - an empty line, `[VERSION]`, `Version=1.255000g` (the constant 1.255 written with `%f` and a `g` after it, in the C
    library's "C" locale: a point, as the player files the game writes under a French Windows), **without a line end**.
- **The language.** No registry key and no language of the system: the exe holds no registry path for its
  configuration. The default dictionary is `Support\Languages` + `GAME.DIC`, which no installation holds: a game whose
  `Config.ini` was written so is **in English** (`spec_langue` §1.1 for the fallback). An installation's language
  comes from its own `Config.ini` (this machine's: `FRENCH.DIC`, with folders in capitals and the 2006 header line of
  `rF Config.exe`, which writes the same file), never from the game.
- **After it.** An empty `VideoGUID` matches no adapter: at the opening of the video the game starts `rF Config.exe`
  and stops (§2.2); `rF Config.exe` writes the file again with the machine's keys.
- **The reading sees the sections**: the keys are read in `[COMPONENTS]`, `[INSTALL]`, `[AUTOLAUNCH]` and `[VERSION]`
  only (a key before the first of them is not read), and an empty line ends the reading of a section (its next keys
  are not read until a section's line comes).
- **The port** (PC): `platforms/pc/shared/orf_config.c` writes these bytes; `rfpc` writes them at its start in an
  Open-rFactor copy that has no `Config.ini` (never in the player's own installation, whose defaults are read without
  a file, as before); the installation and its update write them in the copy; the launcher starts from them when it
  writes in the `Config.ini` of a copy that has none (PC manual, "Installer and launcher").

---

## 2. Choice of the mode, fallback, loss of the device

### 2.1 The list of modes (`sub_5EFFB0`) (H, unless stated)

For the chosen adapter:
- formats enumerated in this order: X1R5G5B5, R5G6B5, A8R8G8B8, X8R8G8B8 (Direct3D 9 returns no mode for
  A8R8G8B8);
- for each mode (width, height, refresh rate): kept if at least 16 bits, width ≥ minimum, height ≥ minimum,
  width and height ≤ maximum (§1.2);
- **one entry per (width, height, format of the engine, refresh rate)**: each refresh rate is an entry; a duplicate
  is not added; the order is that of the first appearance;
- an entry is marked "possible in windowed mode" if the desktop's format accepts it;
- no mode → "No video modes found for this driver".
- Peculiarity: a card of vendor identifier 0x104A (PowerVR) receives a limit of 1024 × 768 (B on the meaning).

`VideoMode` is therefore an index **specific to the machine and the driver**: the same number designates another mode elsewhere.

### 2.2 The opening (`sub_48E5E0`, "VidMan::Enter") (H)

1. Filter `MinimumVidRes` / `MaximumVidRes` passed to the engine, then initialisation of the engine ("gMotor 2 Error" in a message
   box if it fails).
2. The GUID of the adapter `VideoDriver` is compared with `VideoGUID` ("No Device" without an adapter). **If they differ,
   or if `VideoMode` is not in the list**, the game launches `"rF Config.exe" "<path of rFactor.exe>"
   config=<configuration file>` and the opening fails: the game stops (M for the stop). A `Config.ini`
   created again by the game (empty GUID) therefore always leads to the launcher.
3. The entry `VideoMode` gives width, height, format and refresh rate (defaults 640 × 480, 60 Hz if nothing is read).
4. **Window** (`sub_466A00`), title "rFactor v1.255g":
   - **full screen**: a window without a border, topmost, of the size of the mode; the cursor is confined to the
     rectangle of the screen;
   - **windowed**: a window with a title bar (close and minimise, **neither resizing nor maximising**), whose
     client area is exactly the size of the mode, centred on the desktop, with a child rendering window; the
     cursor is free.
5. Area of the interface (§4.1, `sub_48DFA0`), then Direct3D device (`sub_48DEA0` → `sub_5E53C0` → `sub_5F0830`):
   - full screen: refresh rate = that of the mode, sync according to §1.6;
   - windowed: refresh rate 0; a mode missing from the list is created on the fly;
   - anti-aliasing §1.5, depth §1.8, hardware vertex processing if possible.
6. Screen cleared and presented.

**Resolution other than 4:3**: accepted as it is, as long as it is in the list. Only the horizontal
field (§3) and the area of the interface (§4.1) change.

**Change of mode in the game**: impossible. No other call opens the video; one must quit, go through the
launcher and launch again.

### 2.3 Focus, Alt-Tab, loss of the device (H)

- **Messages of the window** (`sub_4664B0`):
  - Alt alone does not open the system menu; the screen saver and the screen's standby are refused;
  - mouse: left, right, middle buttons, wheel and movement passed to the commands module (§4.6);
  - the close button acts only in one state of the game (7, not identified); otherwise it is ignored; the destruction of
    the window hides it and ends the program (M on state 7).
- **Loss of the focus** (deactivation): if a session is loaded, outside multiplayer, outside a frozen replay and if the game
  is not already paused, it **pauses** and cuts the sound, remembering that it did so. **Return of the focus**:
  restart of the input devices, resumption if it was the one that paused, force feedback effects
  updated. In the loop, `Inactive Sleep Time` (25 ms) sleeps at each round as long as the game is not in the foreground
  (`spec_perf` §2.4).
- **Exclusive full screen** (`sub_5FF150`, at each presentation): if the presentation signals the loss of the
  device, the game tests the cooperation at each frame; when Direct3D allows the reset, it releases the
  resources of the video memory, clears its cache of states, redoes the `Reset` with the same parameters, creates again and
  restores. Then, at the end of the frame, it rebuilds two dynamic geometries (`sub_49AB20`, `sub_41FBB0`: the lines of
  landmarks drawn from the waypoints) (M on their role). Failure: "Cannot reset device" / "Device lost".
- In windowed mode, Alt-Tab only does the pause above.

---

## 3. Field of view and proportions

### 3.1 The rule (H)

- Each view receives a vertical field v; the horizontal one is 2·atan(tan(v/2) × width / height), width and height
  **in pixels of the view** (`sub_5CBB10`). The horizontal field `a` of the `.cam` files is ignored (`spec_cameras`
  §3.6). It is a "Hor+" field: the wider the screen, the more one sees on the sides, the height does not change.
- **Main view**: always the whole screen, even with `WidescreenUI=0` (the area of the interface does not touch it).
- **Vertical field**: that of the camera (`Fov=(a, b)`, `b`), replaced for the vehicle's cameras by `Vertical FOV
  Angle` if it differs from 34 (bounds 34..100: one can widen, not narrow). Track cameras: the file, with their
  zoom (`spec_cameras` §3.6, §4.5).
- **Mirror**: 1024 × 64, about 126° × 14° (`spec_perf` §1.5). **Showroom of the menus** ("SPINNERVIEW"): a rectangle
  of the OSC placed in the area of the interface, with its own ratio; the car is therefore not distorted even when
  the interface is stretched (`sub_500C90`).

### 3.2 Wide screens and several screens (H, unless stated)

- **Ordinary wide screen** (16:10, 16:9, 21:9, 32:9): one view, horizontal field deduced (examples with v = 34°:
  44.4° in 4:3, 57.1° in 16:9, 71.9° in 21:9 of 2.37, 94.8° in 32:9, 117.0° on 5760 × 1080).
- **Several screens**: a single adapter and a single surface (`VideoDriver` chooses the screen); the "triple screen"
  is a very wide surface (boxes of the time, today Surround / Eyefinity). Beyond a ratio of 3.70,
  the interface goes into the central third (§4.1).
- **`SubViews=2`** (`sub_4379A0`, at the taking of the main view): if the area of the interface is narrower than
  the screen, the main view is reduced to the **central third** and two views `LEFTVIEW` and `RIGHTVIEW` fill the left
  and right thirds, **the camera turned by ± the horizontal field of the third** (§9.10, read again on 16 November 2026: three
  views in a fan; the "off-centre joined projection" first written here was wrong), same vertical field, same
  clipping planes.
  They are enabled and cut with the main view at the changes of screen (`sub_4BB500`). (H for the setting
  up, M for the exact geometry of the off-centre projections.)
  - Probable consequence: the overall picture stays that of a single plane (no angled screens nor frame
    correction); the split serves the culling and the detail per view. (B)
  - Literal reading: the condition "area narrower" is also true in 16:9 with `WidescreenUI=0`; with
    `SubViews=2`, the central view would then be a third of the screen. Case not checked in the game. (M)

---

## 4. 2D interface

### 4.1 The area of the interface (`sub_48DFA0`) (H)

Computed **once**, at the opening. Hz = height of the screen, Yz = 0. With r = width / height:

| Ratio | `WidescreenUI=1` (default) | `WidescreenUI=0` |
|---|---|---|
| r ≤ 1.34 (4:3, 5:4) | full screen | full screen |
| 1.34 < r < 3.70 | full screen | centred 4:3 band: Wz = integer part of width × (1.3333332538 / r), Xz = (width − Wz) / 2 rounded down |
| r ≥ 3.70 (r + 0.05 ≥ 3.75) | central third: Wz = width / 3, Xz = width / 3 | same |

The constant is the float just below 4/3: the band loses one pixel compared with exact 4/3.

| Screen | Area `WidescreenUI=0` (Wz, Xz) | Scale of the menus `WidescreenUI=1` (x, y) | `WidescreenUI=0` |
|---|---|---|---|
| 800 × 600 | 800, 0 | 1, 1 | 1, 1 |
| 1280 × 1024 | 1280, 0 | 1.6; 1.707 | same |
| 1680 × 1050 | 1399, 140 | 2.1; 1.75 | 1.749; 1.75 |
| 1920 × 1080 | 1439, 240 | 2.4; 1.8 | 1.799; 1.8 |
| 2560 × 1440 | 1919, 320 | 3.2; 2.4 | 2.399; 2.4 |
| 3840 × 2160 | 2879, 480 | 4.8; 3.6 | 3.599; 3.6 |
| 2560 × 1080 | 1439, 560 | 3.2; 1.8 | 1.799; 1.8 |
| 3440 × 1440 | 1919, 760 | 4.3; 2.4 | 2.399; 2.4 |
| 3840 × 1080 (32:9) | 1439, 1200 | 4.8; 1.8 | 1.799; 1.8 |
| 5760 × 1080 | third: 1920, 1920 | 2.4; 1.8 | same |
| 960 × 544 (Vita) | 725, 117 | 1.2; 0.907 | 0.906; 0.907 |

The engine also keeps the area for its own 2D drawing (fields of the device), and an indicator "centred area"
when it is narrower than the screen (4:3 band or third).

### 4.2 Menus: space of 800 × 600 (H)

- The pages of the OSC are in coordinates **800 × 600**: 134 pages have `Pos-w-h=(0,0,800,600)`, the dialogs
  `(188,277,424,46)`, the top bar `(0,0,800,25)`. Origin of the widgets: `spec_menus_avant_piste.md` §1.1.
- **Mapping to the screen**: x_screen = x × Wz / 800 + Xz, y_screen = y × Hz / 600 + Yz, rounded to the pixel (landmarks
  `sub_4C5940`, `sub_512DD0`, `sub_5130A0`, `sub_5149C0`; constants 1/800 and 1/600 everywhere in the classes of
  widgets `sub_50xxxx`, `sub_51xxxx`). The sizes too: a rectangle of the OSC is stretched like its corners.
- **Stretching or bands**:
  - `WidescreenUI=1` on a wide screen: menus **stretched** over the whole screen (different scales in x and in y);
  - `WidescreenUI=0`: menus in the 4:3 band, **black bands** on the left and on the right. The game clears and presents
    the whole screen four times at the transitions between the track and the menus (`sub_4BB500`, called by `sub_4BC330`,
    `sub_4BC3B0`, `sub_4BC7C0`, `sub_533310`) so that the bands do not keep the last 3D frame;
  - triple screen: the menus in the central third, same clearings.
- Texts and widgets that overflow: a tooltip is pushed back to fit in 800 × 600 (`sub_512DD0`), an example
  of the general rule "everything is thought in 800 × 600".
- A few paths of the code mix pixels and 800 × 600 units by adding Xz to a value already converted
  (`sub_505FA0`, `sub_509F60`); without effect as long as Xz = 0 (default case). (M)

### 4.3 Fonts (H)

- **Menus**: each font of the OSC (`OptionsFont`, bitmap of `UIfont.mas`) has `Scale=(sx, sy)`; the text is drawn at
  the scale (sx × Wz/800, sy × Hz/600) (`sub_511F60`), measured at the OSC's scale (`sub_511EC0`). So 1:1 in
  800 × 600, ×1.8 in 1920 × 1080 with the 4:3 band, and ×2.4 in width for ×1.8 in height in wide full screen
  (**widened letters**). `TabFontScale` and `ToolTipFontScale` of the OSC are added for the tabs and tooltips.
- **HUD**: base scale (Wz/1024, Hz/768), needle of the rev counter (Wz/800, Hz/600), dial kept round
  (`spec_hud.md` §1, §2, §4, §5).
- **Frame counter** (`sub_48D840`, `sub_48D990`): font `ARIAL.TTF` 12 points, scale (Wz/1024, Hz/768), at the top
  left of the area (+2, +2); four states that a key combination cycles (keys not identified). (M)
- **Help of the replay** (in band mode, §4.7): font of the HUD, uniform scale screen width / 1024.
- The fine positioning follows the convention of Direct3D 9 (centres of the pixels at the integer coordinates: quads shifted
  by half a pixel, glyphs set at the pen + 0.5, `spec_hud` §1).

### 4.4 `UIData` (H)

- **What it contains**: `UI.OSC` (pages, widgets, fonts, attributes), the MAS `UIbkgd`, `UIbttn`, `UIfont`,
  `UIlogo`, `UIslbx`, `uiFridge`, the templates `.uit` (texts with tags `<…>` of the records of series, team, circuit,
  car), `credits.txt`, icons, `banner.jpg`, `LegalNotice.jpg`, `legal256.bmp`, `UISounds`, `movies` (`main.bik`,
  `logo.bik`, `ffo.bik`). A mod can have its own `UIData` (here `RALLYWORLD4.0_UIData`).
- **There is neither `.gfx` nor `.inc` of interface in rFactor 1**: the only `.GFX` are the shader descriptions of
  `GameData\Shared` (`spec_shaders.md`). All the coordinates and anchorings of the interface are in the OSC (`Pos-w-h`,
  `WIDTH_HEIGHT`, `OFFSET_PAIR`), in 800 × 600; no anchor "on the right" or "at the bottom": everything stretches with the area.
- **Pictures**: put in a texture of a power-of-two size, texture coordinates = size of the picture /
  size of the texture, a single level (`sub_516600`) (M on the rounding). With `Low Detail UI`, in 16 bits.
- The scoreboard of the circuits (`ScoreboardFont`, `ScoreboardStartX`… read in the circuit's data,
  `sub_4BAF80`) is a texture of the 3D scene, not the interface.

### 4.5 HUD, MFD, LCD (references)

- Positions in fractions of the area, backgrounds of the atlas `HUDTEXTURE.TGA`: `spec_hud.md` §4 to §8. The HUD never uses
  the pixels of the whole screen: in a 4:3 band, it stays in the band.
- LCD display of the cockpit (render target, not the screen): `spec_lcd_tableau.md`; only its standings depend on Xz
  (§1.3 of that note).
- Icons, messages, Automap: area (`spec_hud` §3).

### 4.6 Mouse and cursor (H)

- **Cursor**: a **Windows** cursor. Four shapes: `cursor0.cur` to `cursor3.cur` read in `OptionsDir`
  (`UIData\`), otherwise the resources 105 to 108 of the exe (`sub_4A7A40`, `sub_4A5B50`); there is no `.cur` in
  `UIData` here, so they are those of the exe. The current shape is set again at each cursor message.
- **Visible** in the menus and at the monitor, **hidden** in the car and during the videos (calls of `sub_4A5CB0` /
  `sub_4A5CD0` at the changes of screen: `sub_4BC3B0`, `sub_4BBA80`, `sub_4BC7C0`, `sub_4D26F0`, `sub_48F2E0`…).
- **Position**: at each movement, the point of the client area (pixels) is bounded to the screen then normalised on
  [0; 2] (divisors width − 1 and height − 1) (`sub_4A7AE0`). The menus receive it in 800 × 600 units
  (`sub_511250`):
  - x = (xn − (1 − Wz/width)) / (Wz/width) × 400, i.e. 0 at the left edge of the area and 800 at the right edge;
  - y = yn × 300 (0 at the top, 600 at the bottom).
  In the black bands, x goes out of [0; 800]: nothing there can be clicked.
- **Captured mode** (`sub_4A5D50`, free view): cursor hidden, brought back to the centre at each movement, movement
  accumulated; the cursor is confined to the window.

### 4.7 Videos, backgrounds, legal screen, replay bands (H, unless stated)

- **Introduction** (first reading of the OSC, `sub_510150`, once per launch, **independent of `Play
  Movies`**): `MovieDir\ISILogo.bik`, then `MovieDir\<name of the rFm>.bik` or failing that `MovieDir\PreGame.bik`, then
  `LegalNotice.jpg` for 0.1 s (§9.9). A key of the keyboard skips each video. Here `MovieFiles` contains
  `ISILogo.bik` and `PreGame.bik`. Details and `MovieDir` of the rFm: §9.15.
- **Playback of a video** (`sub_48F2E0`, `sub_510640`): cursor hidden, **music** paused if it was playing and resumed
  at the end (nothing else of the menus' sound is touched: corrected on 15 November 2026, §9.15), the video copied in 32 bits
  with alpha into a square texture (side = the largest dimension, adjusted by the device) and **stretched over the whole
  area** (without keeping its proportions); sound of the video at the volume `SoundFX Volume`; end: fade to black and back,
  0.25 s each (§9.9, §9.15).
- **Session videos** (§9.15): `winRace.bik` (championship race won), `windrivers.bik` (drivers' title),
  `winconstructors.bik` (constructors' title), `MovieDir\<track>.bik` (next track of the championship) and
  `Championship.bik` (departure for the track of a championship race), subject to `Play Movies`; the button that plays
  `Championship.bik` at the end of the season does not look at the key.
- **Backgrounds of the menus**: pictures of the MAS of the OSC, drawn like any widget (stretched with the area). Animated backgrounds (§9.15):
  `APP_Picture_TeamThemeMainBink` always plays `RFM\<current rFm>.bik` (the `Caption1` of the OSC is ignored),
  `Generic_BinkAnimation` the file of its `Caption1`; without sound, in a loop, at the pace of the video;
  `UI Background Animation=0`, or a second caption "no" or "off", leaves them on their **first frame**
  (`sub_4DED90`, `sub_505640`) (H, resolved on 15 November 2026).
- **Replay bands** (`sub_4371A0`): two solid bands at the top and at the bottom, each of height f × 10 % of the screen,
  f sliding towards its target at a constant speed; only if `Allow Letterboxing`. HUD hidden (`spec_hud` §3). In a banded
  replay, a help of the keys is displayed at the bottom.
- **Logo** (`Logo Seconds`): a square of 16.25 % of the screen height that grows and shrinks (sine) in a corner.

---

## 5. The game's graphics options on the PC

### 5.1 What each option sets (references)

| Option (menu) | Key | Effect in the game | Where |
|---|---|---|---|
| CIRCUIT DETAIL | `Track Detail` | mask of the `VisGroups` loaded | `spec_perf` §3.4 |
| PLAYER / OPPONENT DETAIL | `Player Detail`, `Opponent Detail` | lines `<LOW>`…`<MAX>` of the GEN, `<DASHHIGH>`/`<DASHLOW>`, mips | `spec_perf` §3.5 |
| TEXTURE DETAIL | `Texture Detail` | mips skipped, shadow caches | `spec_perf` §3.5, `spec_cameras` §5.2.4 |
| TEXTURE FILTER | `Texture Filter` | bilinear to ×16, cap of the card | §1.4 |
| SPECIAL EFFECTS | `Special FX` | factor on the number of particles, emitters of the wheels | `spec_perf` §3.7, `spec_effets` |
| SHADOWS, SHADOW BLUR | `Shadows`, `Shadow Blur`, `Shadow Cache`, `Shadow Updates` | categories of shadows, updates per frame | `spec_perf` §3.6 |
| VISIBLE VEHICLES | `Max Visible Vehicles`, `Extra Visible Vehicles` | N cars drawn | `spec_perf` §3.1 |
| MIRRORS | `Rearview` and the mirror's keys | view rendered at each frame | `spec_perf` §1 |
| AUTO DETAIL FPS | `Auto Detail Framerate` | factor f | `spec_perf` §2.5 |
| VERTICAL FOV | `Vertical FOV Angle` | §3 | |
| MOVIES | `Play Movies` | §1.4 | |
| (PLR only) | `MIP Mapping`, `Compressed Textures`, `Low Detail UI`, `UI Background Animation`, `Sky Update Frames`, `Max Headlights`, `Headlights On Cars`, `Garage Detail`, `Pitcrew Detail`, `In Car Dash` | §1.4, `spec_perf` | |

### 5.2 Preset "DISPLAY" (`Basic Display`, `sub_458600`) (H)

The spinner rewrites these keys ("—": the key is not touched). `spec_menus_seance_options.md` §6.1 left these keys
"not assigned".

| Key | Basic (1) | Normal (2) | High (3) | "Ultra" (4) |
|---|---|---|---|---|
| `Texture Detail` | 0 | 1 | 2 | 3 |
| `Texture Filter` | — | — | — | 3 (×4) |
| `Special FX` | 1 | 2 | 3 | 4 |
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

- **Custom (0)**: nothing. **Auto (5)**: applied only when the function is called again with the kept value (page
  displayed, `sub_4DACA0`): first the preset max(min(`ObjDetail` + 1; `TexDetail` + 1); 3), so High or
  Ultra, then `Texture Detail` = `TexDetail`, `Track Detail` = `Player Detail` = `ObjDetail`, `Opponent Detail` =
  `Pitcrew Detail` = max(`ObjDetail` − 1; 0). (H for the values, M for the moment)
- A preset whose level − 1 exceeds `ObjDetail` is greyed (`sub_4DACA0`).
- The presets Basic, Normal **and High** set `Low Detail UI` to 1 (only "Ultra" does not touch it): many
  profiles of the time have an interface in 16 bits.

### 5.3 On the PC

All these options apply **with the game's values, without any cap of the Vita** (textures at their size,
mirror at the game's size and rendered at each frame, `Rearview Cull`, shadows, particles, 105 visible cars, dials
by the GPU, anisotropy up to ×16: `PORTING_PC.md` §4, `AGENTS.md`). The DISPLAY preset rewrites the same keys
as the game.

---

## 6. Rate

### 6.1 The loop (reference and additions) (H)

- Order of a frame, fixed step of 1/360 s, AI at 40 Hz, cap of 0.5 s per frame and of 181 steps: `spec_perf.md` §2.
- **Clock**: high-resolution counter (`QueryPerformanceCounter`), measured at the end of the frame **after** the
  presentation and the limiter (`sub_48F620`); the Δt therefore includes the wait for the sync.
- **A single core**: without `+fullproc`, the process pins itself to the first processor of its mask (`sub_4661E0`).
  `+highprio` puts it at high priority.
- No `timeBeginPeriod`: the `Sleep` of the limiter and of `Inactive Sleep Time` have the resolution of the system's
  clock (15.6 ms by default at the time, unless another program lowered it).
- The rendering reads the current state of the cars after the catching up (`spec_perf` §2.3); no interpolation between two steps
  was seen on this path; for the AIs, the question remains open. (M)

### 6.2 Limiter and presentation (H)

`Max Framerate` (`sub_48F070`):
- 0: nothing;
- F > 0: if less than 1/F s has elapsed since the last exit from the limiter, sleep of (1/F − elapsed) in
  **whole** milliseconds (truncated, 1 s at most). With a system clock at 15.6 ms, the limit is coarse:
  the real sleep rounds to the step of the system's clock and the rate obtained departs from F;
- F < 0: busy waiting (sleeps of 0 ms) up to 1/|F| s, at most 1 s: precise, at the price of a busy core.
Then presentation (§1.6). Dedicated server: neither rendering nor limiter.

### 6.3 Above 60 Hz (144, 240 Hz)

What does not move:
- **The simulation**: 360 steps per second, 40 AI passes; the physics, the AI and the results are the same at any
  rate (apart from the cap of 0.5 s).
- The timings in seconds (messages of the HUD, smoothing of the cameras in dt, replay bands, fades).

What follows the rate, in the game:
- **Simulation steps per frame**: 360 / rate. 60 Hz → 6, 72 → 5, 90 → 4, 120 → 3, 144 → 2 or 3 (2.5 on average),
  165 → 2 or 3, 180 → 2, 240 → 1 or 2, 360 → 1, beyond that some frames do not advance the simulation. Without
  interpolation, a rate that does not divide 360 shows differences of one step (1/360 s) from one frame to the next: at
  80 m/s, 22 cm of difference of advance between two neighbouring frames, instead of 0. (H for the rule, M for the visible)
- **Counters in frames**: `Sky Update Frames` (150 frames) recomputes the static shadows every 1.04 s at 144 Hz,
  0.63 s at 240 Hz, instead of 2.5 s at 60 Hz (Corrected on 22 November 2026: this said "sky and lighting", which follow the frame, §9.5); `Shadow Updates` (8 static shadow maps per frame) redoes 2.4
  times more per second at 144 Hz (`spec_perf` §3.6).
- **Vibrations of the cockpit** (`Cockpit Vibration Freq1/2`, 31 and 37 Hz): evaluated at each frame; the comment of the
  PLR says it ("higher framerates allow higher rates"). At 60 Hz they are aliased, at 144 Hz well rendered. (M)
- `Auto Detail Framerate` measures frame durations (without effect with 0).
- The sync (full screen) aligns the frame on the refresh rate of the chosen mode: a 144 Hz mode gives 144 fps if the machine
  keeps up. Nothing in the exe caps at 60.

---

## 7. For the PC port

### 7.1 What the game does (summary)

Mode fixed at the launch by the launcher (index specific to the machine); exclusive full screen or fixed window; sync
only in full screen; anti-aliasing of the driver; z 24 bits without stencil; Hor+ field over the whole screen; interface
in an area (full screen, 4:3 band or third) in stretched 800 × 600; mouse referred to the area; pause at the loss of the
focus; fades by the gamma ramp; 360 Hz of simulation without interpolation; a single core.

### 7.2 What the PC does by default (active from the start: lifts a limit without changing the picture or the behaviour)

| Subject | Default of the PC |
|---|---|
| Resolution, refresh rate, mode | Those of `rfpc.ini` (`Width`, `Height`, `Fullscreen`), otherwise the desktop in borderless full screen at its refresh rate. Any modern resolution and refresh rate, no filter 800 × 600 / 8000 × 6000 nor indexed list. No launcher. |
| Window | Resizable; at each change of size, the area of the interface and the horizontal field are recomputed with the game's rules (the game does not know resizing: it is the same rule applied more often). |
| `WidescreenUI`, `SubViews`, `ShaderLevel`, `FSAA`, `VSync` | Read in `Config.ini` (defaults of the exe if missing: 1, 0, 0, 0, 0); `rfpc.ini` can override them. |
| Area of the interface | Exactly §4.1 (constant just below 4/3, truncations), on the real size in pixels of the surface (high density included). **Menus and HUD** in the area: the common code must receive (Wz, Hz, Xz, Yz) instead of the virtual screen of 960 × 544 and the fixed 4:3 of the Vita's menus (`main.c`, `ui_init`: the Vita's choice, to be kept there in `port.h`). |
| Fonts | Menus (sx·Wz/800, sy·Hz/600), HUD (Wz/1024, Hz/768): stretched like the game. No half-pixel offset of Direct3D 9: in Vulkan the centres of the pixels are already at +0.5, putting the quads at the game's integer coordinates gives the same placement. |
| Mouse | Formula of §4.6 on the area (replaces the "finger on the touch screen" referred to the whole window, `PORTING_PC.md` §11); system cursor visible in the menus and at the monitor, hidden in the car and during the videos. Shapes: `UIData\cursor0..3.cur` if they exist (the game's rule), otherwise the system's arrow (B: reading the resources 105 to 108 of the player's exe would be the only other faithful source). |
| Sync | `VSync=1` → FIFO (aligns on the refresh rate, like interval 1). `VSync=0` → MAILBOX if available: unthrottled like the game, without tearing, like the game's windowed mode under a compositor; IMMEDIATE otherwise. Applied also in windowed mode (the game was unthrottled there). |
| `Max Framerate` | Same rule (positive: sleep; negative: precise waiting), with a high-resolution timer (already `timeBeginPeriod(1)` and precise timer in `plat_pc.c`): the limit becomes exact, which the game did not guarantee. |
| `Delay Video Swap` | Read; with MAILBOX it does not apply. With FIFO, wait for no free image of the chain: if none is free, the frame is dropped (same effect as the game). |
| Anti-aliasing | `FSAA` 2, 4, 16 → MSAA 2, 4, 16 if the card has them; 3 → 4 and 6 → 8 (no 3 nor 6 in Vulkan: rounded up, port choice); 32 to 36 → MSAA 2, 4, 8, 8, 16 (B: correspondence of quality specific to the driver, port choice); 5, 7 to 15, 37 and more → none, **like the game**. |
| Depth | D24 (X8 or S8) to keep the precision and the behaviour of the game's bias (`Overlay Z Bias`); floating D32 with the same projection where D24 is missing (AMD cards). Colour 8 bits per channel, UNORM (already the case). |
| Anisotropy, mips, compression | `Texture Filter` up to ×16 (cap of the card), `MIP Mapping`, `Compressed Textures` like the game; no reduction of the port's own. |
| Gamma fades | The fades of §1.7 (0.25 s) done by a full-screen multiplier, **also in windowed mode**: it is the game's picture in its default mode (`WindowedMode=0`). |
| Focus | Pause at the loss of the focus in a session outside multiplayer, resumption at the return; `Inactive Sleep Time` respected. No loss of the device to handle as in Direct3D 9 (the swap chain is redone at the size). |
| Videos | Behaviour of §4.7 (introduction, end of championship, animated backgrounds) as soon as a Bink decoder exists; until then, like the Vita: nothing in its place, and the legal screen alone at the introduction. (Corrected on 22 November 2026: the decoder exists, on both machines, since 15 November 2026: `bink.c` through FFmpeg, manual "Bink videos", §9.9, §9.15.) |
| Rate | Simulation at 360 Hz whatever the refresh rate; no cap at 60; counters in frames like the game (`Sky Update Frames`, `Shadow Updates`). All the cores (step E): the game pinned itself to one core, which the PC has no reason to do. |
| Graphics options | All those of §5 with the game's values, without the caps of the Vita. `Low Detail UI` honoured (16-bit pictures of the interface: it is the game's picture for this profile). |
| Screen | `VideoDriver` replaced by a screen number of `rfpc.ini` (SDL); triple screen by a wide surface, rules §3.2 and §4.1. |

### 7.3 Options off from the start (they change the picture or the behaviour, each named and documented)

| Option proposed | Effect |
|---|---|
| `UseConfigVideoMode` | Take exactly the mode of `Config.ini`: redo the game's enumeration (§2.1, same order, same filters, same duplicates) with Windows' Direct3D 9 to translate `VideoMode` into width, height and refresh rate. |
| `ExclusiveFullscreen` | Exclusive full screen at the requested refresh rate (the game's behaviour, latency and Alt-Tab included). |
| `Tearing` | IMMEDIATE presentation with tearing, like the game's full screen without `VSync`. |
| `RenderInterpolation` | Interpolate the displayed positions between two steps of 1/360 s (removes the differences of one step above 60 Hz). Changes the picture. |
| `FovBelow34` | Allow `Vertical FOV Angle` below 34° (the game bounds to 34..100). |
| `ModernAA` | Anti-aliasing beyond what `FSAA` requests (forced MSAA, FXAA, supersampling). |
| `FullColorUI` | Ignore `Low Detail UI` (interface always in 32 bits). |
| `NoFocusPause` | Do not pause at the loss of the focus. |
| `ReversedZ` | Reversed floating depth (less flicker in the distance, bias to be readjusted). |
| `SkyUpdateSeconds` | Count `Sky Update Frames` and `Shadow Updates` in time (as at 60 Hz) rather than in frames. |
| `VideoAspect` | Keep the proportions of the Bink videos instead of stretching them over the area. |

No option "undistorted 4:3 interface": it is exactly `WidescreenUI=0`, a key of the game; reading it is enough.

### 7.4 Points to take up in the common code and the PC

1. **Area of the interface**: a common function that computes (Wz, Hz, Xz, Yz) from the real size and
   `WidescreenUI` (§4.1), read by the menus, the HUD, the videos, the showroom and the mouse. The Vita keeps its choice
   (4:3 menus in 960 × 544, HUD according to `WidescreenUI`) as a line of `port.h`, off on the PC.
2. **Mouse of the PC**: coordinates of the window → 800 × 600 space through the area (§4.6), clicks outside the area ignored.
3. **Reading of `Config.ini`** for `WidescreenUI`, `FSAA`, `VSync`, `SubViews`, `ShaderLevel` (`PORTING_PC.md` §12).
4. **Horizontal field** recomputed on the size in pixels of each view at each change of size; `SubViews=2`
   (side views) when the area is narrower than the screen.
5. **Clearing of the bands**: clear the whole surface at each frame before the menus (modern equivalent of the four
   clearings of the game).

---

## 8. Uncertainties

1. **Stop after the launcher**: the opening returns a failure after having launched `rF Config.exe`; that the game quits
   at once is deduced from the caller (`sub_463840`), not followed to the end. (M)
2. **Colour depth of the modes**: the disassembly of the enumeration gives the mode the format of the **desktop**, which
   would merge the 16- and 32-bit modes of the same size and refresh rate; to be confirmed by a real list (launcher).
   (M)
3. **Maximum height** compared with the maximum width (`MaximumVidRes`): reading of the disassembly, without effect with
   8000 × 6000. (M)
4. **Non-maskable qualities** (`FSAA` 32 to 36): the number of samples depends on the driver; the correspondence of §7.2
   is a choice. (B)
5. **`SubViews=2`**: exact geometry of the off-centre projections (the decompiler mixes the arguments) and case 16:9
   with `WidescreenUI=0`. (M / B)
6. **`Low Detail UI`**: exact 16-bit format (with or without alpha) and condition "the card has this format" read through
   virtual calls. (M)
7. **`UI Background Animation`**: role of the caption "no" and exact frozen picture. (M)
8. **Duration of the legal screen**: value of the call (0.1) and waiting loop badly decompiled. (B)
9. **Interpolation of the AI cars** at the display between their 40 Hz passes: not looked for (`spec_perf` §2.3). **Resolved on 16 November 2026**: extrapolation of the last step up to the frame's clock by the velocity and the angular velocity, for all the vehicles (`spec_perf` §6).
10. **Frame counter**: keys that cycle it not identified; role of the four states. (M)
11. **Vibrations of the cockpit** evaluated per frame: according to the comment of the PLR, mechanism not read again. (M)
12. **`Texture Detail` = 4** (allowed by the key, not by the menu): skip of −1, effect not followed. (B)
13. **Geometries rebuilt after a `Reset`** (`sub_49AB20`, `sub_41FBB0`): role deduced (track landmarks
    drawn from the waypoints, effects). (M)
14. **Shapes of the cursors** 105 to 108: not looked at (resources of the exe). (B)
15. **Texture of the videos**: size rounded to a power of two by a virtual call (`sub_510640`). (M)

---

## 9. Additions for step D2 (common part)

Research of 14 November 2026 on the copy `p1_aero/rf.i64` (outputs `d2_01.txt` to `d2_31.txt`), same rules as
the rest of the note. This section makes §2.3, §4.2, §4.3, §4.6 and §6 precise; it **corrects** §6.3 and point 10 of
§0 on `Sky Update Frames` (§9.5). In case of a difference, it prevails.

### 9.1 Rounding of the menus (800 × 600 → screen)

There is **no single rule**: each family of drawing has its own. (H for each path, unless stated)

- **Pictures of the widgets** (the bulk of the menus: backgrounds, buttons, thumbnails; `sub_506210` → `sub_515180`, `sub_515330`):
  **no rounding**. The origin is set as a float at x × Wz/800 + Xz − 0.5 and y × Hz/600 + Yz − 0.5 (the − 0.5 is the
  adjustment of Direct3D 9); the size is computed **separately**, size × scale (w × Wz/800, h × Hz/600), then added to
  the origin (no difference of two transformed corners). The size of a picture is that of its file in pixels, read
  as 800 × 600 units: a picture of the OSC is drawn at its size × the scale of the area.
- **Solid rectangles and lines** (`sub_510450`, `sub_510480`, in integers): the rounding depends on the calling widget.
  - `sub_4C5940` (two-point gauge of the OSC, probably those of the commands page, M on the page): the **two
    corners** are transformed, then converted by `sub_433340`, which uses the x87 integer store instruction:
    **to the nearest according to the current rounding mode**. Direct3D 9, created without preservation of the coprocessor, sets this mode to
    the nearest, ties to even (M for the mode: documented behaviour of Direct3D, the game does not change it).
    The size is the **difference of the rounded corners**; the fill of the gauge is (fraction × height + 0.5)
    truncated.
  - `sub_512DD0` (box of four lines pushed back into 800 × 600): origin **and** size computed separately, value ×
    scale **+ 0.5 then truncation** (C conversion, towards zero); Xz and Yz added after the rounding.
  - `sub_5130A0` (drag-and-drop icon, `NoDropIcon0000.bmp`, after 0.2 s of left button held): **truncation
    without + 0.5**, size × scale. Peculiarity: the scale **Wz/800 also serves in y** (position and height). The icon
    keeps its proportions, but its vertical position follows the cursor only in 4:3 or with `WidescreenUI=0` (literal
    reading, M on the visible effect).
- **Tooltips** (`sub_5125B0`, background `ToolTip_bg_01.tga`, font `FTIM14BLKOUTLINED`, scale 1.2): everything is computed in
  fractions of the area and passed to the 2D engine as floats, without rounding at this level.
- **Text of the menus** (`sub_511F60` → `sub_5BDC80`):
  - the point (x, y), in 800 × 600 units, becomes a fraction (x/800, y/600) in single precision; the justification
    (`sub_5BD950`: 0 left, 1 right, 2 centred; 3 to 5 the same aligned at the bottom; 6 to 8 centred vertically) removes the
    **measured** width or height, brought to a fraction of the area, then Xz/Wz and Yz/Hz are added;
  - **starting point** = fraction × Wz + 0.5 and fraction × Hz + 0.5, **truncated**: to the nearest, half upwards;
  - **advance of the glyphs** (`sub_5E3FF0`, `sub_5E2980`): the pen is an integer; each glyph advances by its width ×
    sx converted to an integer **glyph by glyph** (+ 0.5 then truncation; truncation alone for a font whose bit
    0x2 of the options field is set). The gap therefore accumulates along the line. The quad of the glyph is set as a float
    at the pen + 0.5, of width w × sx and height h × sy, not rounded;
  - **the font sheets** (`sub_5E39C0` for a `.TGA` / `.BMP` name, then `sub_5E3370` for 32-bit texels, `sub_5E30F0` for
    16-bit ones; corrected on 21 November 2026, the port measured its own widths): the same ISI bitmap format as the HUD's
    and the cockpit's fonts. The three key colours are the last three pixels of the last row but one (from the right: the
    grid line, the background, the end-of-glyph marker); the cell width is where row 1 meets the grid colour from x = 1,
    the cell height where column 1 meets it from y = 1; columns and rows are the sheet's size divided by these, glyphs
    from code 32 in rows. Glyph g starts inside the grid line at (column × cell width + 1, row × cell height + 1); its
    **width is the x of the first end-of-glyph pixel on its top row** (cell width − 1 without one); its texels are cell − 1
    wide and high from there; the three key colours become transparent black. The drawn quad is the whole cell (cell width
    × cell height times the scales, `sub_5E2980`), the pen advancing by the glyph's width. In `UIfont.mas`: `12fonttest`
    cells 16 × 16 (marker blue), `r_font16` 21 × 21, `r_font_header` 28 × 28, `12fontupgrades` (a `.BMP`) 18 × 18. The
    widths are 1 to 3 pixels less than the ink's right edge + 1 that the port used before: its texts were spread wider
    than the game's on every page;
  - **measurement** (`sub_5E2E70`, called by `sub_511EC0` and for the justification): sum of the widths **at scale 1**,
    then × sx and **a single truncation**; height = truncation of (height of the font − 2) × sy. The measured width
    can differ by a few pixels from the sum of the drawn advances: centring and right alignment slightly
    shifted, as in the game.
- **Anomaly**: `sub_512DD0` passes to `sub_511F60` coordinates **already in pixels** (origin + Xz) whereas the
  function expects 800 × 600 units: without effect at 800 × 600; beyond, the text of this box would be placed at
  pixels × scale, outside the box (literal reading of the order of the arguments in the disassembly, not checked in the game,
  M). Same family as `sub_505FA0` and `sub_509F60` (§4.2).
- **For the port**: reproduce each path (pictures as floats without rounding, corners of the gauges to the nearest even,
  + 0.5 truncated for the boxes and the starting point of the text, truncation for the drag icon, advance rounded
  glyph by glyph). In Vulkan, omit the − 0.5 of the pictures (§7.2).

### 9.2 Shapes of the cursor

- **Loading** (`sub_4A7A40`, at the entry of the commands module `sub_4B3A70`): `cursor0..3.cur` of `OptionsDir`,
  otherwise resources 105 to 108; current shape 0. (H)
- **Only `sub_4A5C70` changes the shape** (`SetCursor`, index kept in `dword_AB27AC`). Its callers (complete list
  of the references, H): the initialisation (shape 0); the cursor message of the window (`sub_4664B0`), which applies the
  current shape again at each message (the cursor of the window class never serves); `sub_5113F0`, the shape of the
  menus' manager, also kept in its own fields. Callers of `sub_5113F0`:
  - `sub_4654D0` (loading of a rFm, the one that writes "Season name … for RFM … too long"): shape **1** during the whole
    loading, then the shape from before is put back (H for the saving and the putting back, M for the value 1, read in a
    register set higher in the function);
  - `sub_4E21F0` (page of the choice of the vehicle, the one that displays "Additional experience points needed:"): after a
    choice, `sub_4D6980` arms a timer of 0.01 s (`flt_73C268`); at its expiry, shape **1**, call of the loading
    of the page (virtual method +0xAC, the model of the showroom), then shape **0**;
  - `sub_4BFDB0`: shape 0.
- **Shapes 2 and 3**: loaded, **never chosen** (no other call). (H)
- Reading: **0 = normal cursor, 1 = wait** during a blocking loading. The drawing of the resources 105 to 108 is
  not readable in IDA (resources not loaded): probably an arrow and an hourglass (B; completes uncertainty 14 of
  §8). There is no "drag" shape: the drag and drop draws its own icon (§9.1).
- **For the port**: shape 0 = `cursor0.cur` or the system's arrow, shape 1 = `cursor1.cur` or the system's wait
  cursor, set during the two loadings above.

### 9.3 Visibility of the cursor

`sub_4A5CB0` repeats the showing until the Windows counter is positive, `sub_4A5CD0` the hiding until
it is negative: each call **forces** the state, whatever the number of previous calls. (H)

| Moment | Cursor | Landmarks, certainty |
|---|---|---|
| Launch (entry of the commands module) | hidden | `sub_4B3A70` (H) |
| Videos (introduction, end of championship, `Championship.bik`) | hidden | `sub_48F2E0` (H) |
| Entry into the menus (creation of the options object, or return from another state) | visible | `sub_4EF050`; `sub_4BC9E0`, which also starts the music of the menus (H) |
| Leaving the menus for the loading of a session | hidden, loading screen without a cursor | `sub_4EF050` (states 1 and 6), before `sub_4BC330` (H for the call, M for the meaning of the states) |
| Monitor of a session (return from the car) | visible | `sub_4BC7C0`, called by `sub_4BD0B0`, `sub_529880`, `sub_52C540`, `sub_5BCF50` (H) |
| Entry into the car | hidden | `sub_4BC3B0` (H) |
| In the car, Esc box ("Exit Confirmation") | **visible** while the box is open, hidden at its closing | `sub_4BD440` (H) |
| Replay in 3D (replay mode) | hidden with capture of the mouse when the indicator `byte_AB4C30` is set (camera with the mouse), otherwise capture released and cursor visible | `sub_43B8E0` (H for the calls, M for the indicator) |
| Replay page of the menus, mode without interface | hidden when the interface is hidden, visible when it comes back | `sub_4D26F0` (M on the role of the button) |
| Change of screen imposed by the multiplayer | hidden | `sub_4BBA80` through `sub_52C540`, `sub_52DB60` (M) |

- **Esc box in the car** (`sub_4BD440`): Esc (key code 1) leads to the monitor. With `Exit Confirmation` (PLR,
  `dword_755BC4`, default 1, bounds 0..2, "0=none, 1=race only, 2=always"), a box opens first: with 2
  always; with 1 only in a session of type 7 (the race) and under two conditions not identified, one of which
  is on the player's car; with 0 never. (H, M on the two conditions)
  - At the opening, outside multiplayer, the game pauses the session and suspends the sound if it was not already paused,
    opens the box and **shows the cursor**.
  - At the closing: resumption of the session if it was the box that had stopped it, sound resumed (by `sub_54A600` or
    `sub_54A620` according to the choice), **cursor hidden**, then effect of the choice (monitor, back to the car, two other
    choices not detailed). The monitor then shows the cursor again (`sub_4BC7C0`).
  - In multiplayer, a car that is moving cannot leave ("Vehicle must be stopped before exiting in
    multiplayer").
- **Capture** (`sub_4A5D50`, by `sub_436970`): cursor confined to the rectangle of the window and, if it is hidden, brought back to the
  centre; released by `ClipCursor(NULL)`.
- The cursor is therefore **never visible in the car**, outside the Esc box.

### 9.4 Wheel, right button, middle button in the menus

- **Collection** (`sub_4664B0` → `sub_4A7AE0`): each wheel message adds +1 (wheel forward) or −1 to a
  counter, **whatever the amplitude** of the message (a mouse with fine scrolling counts one notch per message). The
  menus' manager reads then resets this counter to zero at each frame (`sub_511250`). (H)
- **Event** (`sub_5112C0`): **only one per frame**, by priority wheel > right button > middle button > left
  button. The wheel gives "up" (positive sum) or "down": **several notches received in the same frame count
  only once**. Left double click: two presses within 0.55 s at most. (H)
- **Wheel** (virtual methods +0x64 and +0x68 of the widget under the cursor, `sub_514260`): nothing in the base class.
  Two families handle it (H):
  - **lists** (44 classes; `sub_4FE970`, `sub_4FE980` → `sub_504EA0`, `sub_504EC0`): the first visible line goes back
    or forward **by one line per event**, bounded to [0; number of lines − visible lines] (`sub_5021C0`),
    scroll bar adjusted (`sub_4FE5D0`);
  - **scroll boxes** (13 classes; `sub_503D50`, `sub_503D60` → `sub_501120`, `sub_5011A0`): offset of **32
    units** per event in free mode, or of one element height (or width) plus the spacing in grid mode,
    bounded to [0; maximum];
  - wheel forward = towards the top of the list.
- **Right button**: the base class answers "handled" without doing anything: **no effect by default**, and **no going
  back**. A few classes redefine it (H for the list, M for the roles):
  - three pages of the showroom of the vehicles (`sub_4BFD70`, `sub_4BFD80`): the press and the release drive a drag
    indicator that, in the game as it is set, changes nothing visible: it is the left drag that turns
    the car (§9.8.10, which corrects this point);
  - three classes answer "not handled" to the right press: it then triggers **the action of the click** of the widget;
  - a list of drivers and cars (`sub_4C1130`), a switch of an option of the PLR (`sub_4E0600`), a widget with
    states (`sub_5009A0`), a bar whose position follows the x of the mouse (`sub_50B380`) and a neighbouring command
    (`sub_50B670`).
    Made precise on 15 November 2026 (outputs `m2_50.txt`, H for the code, M for the pages): the list (`sub_4C1130`) keeps at
    the right press the driver of the line under the cursor when his car exists (a second right press forgets him);
    the switch (`sub_4E0600`) toggles a boolean of the PLR (`byte_755204`); the widget with states (`sub_5009A0`) goes from
    image 0, 6 or 7 to 3, and from 3, 8 or 9 to 0; the bar (`sub_50B380`), outside the states 2 and 3 of the replay, sets
    the replay at the instant that the x of the cursor designates over its width (start + (x − left) ÷ width × duration); the neighbouring
    command (`sub_50B670`) calls its release method and refreshes the replay.
- **Middle button**: its events are computed, but **no case** handles them. (H)

### 9.5 `Sky Update Frames` and `Shadow Updates`

- **`Sky Update Frames`** (PLR, offset 0x25B0, `dword_754B9C`, default 150, bounds 1..2³¹−1, comment "Frames
  between sky and light updates"): **a single reader**, `sub_5C3C80`, called at each round of the loop (`sub_463F90`,
  just after the end of the frame `sub_48F620`), so **once per frame**. (H)
  - **At each frame**, this function computes the time of day, the position of the sun, the ambient colour (`sub_5E8B20`), the
    direction (`sub_5EE5C0`) and the colour (`sub_5EE4D0`) of the sunlight, the fog (`sub_5E8FF0`), the cell
    and the fade of the sky picture (`sub_5D1960`, `sub_5D05E0`), the night lamps and the passage from day to night. (H)
  - The counter (field +0x220 of the sky object) decreases at each frame; at zero, it restarts from `Sky Update Frames`, or
    from −1 (so never again in the scene) if the time scale `dword_753BD8` is 0 (key registered under the name
    `RaceTimeScale`, M on the identification). **Only effect**: bit 0x200 of the sunlight, set by
    `sub_5EE5C0` at each setting of the direction, is **cleared** outside the update frames. This signal "direction
    changed" therefore reaches the engine only one frame in N; it is the one that triggers the recomputation of the **static shadows**.
    (H for the counter and the bit; M for the consumer, according to the comment of `Shadow Updates` and `spec_meteo`
    §2.3)
  - **Conclusion**: `spec_meteo.md` §2.3 is right. "Recomputes sky and lighting every N frames" (`spec_perf.md`
    §3.6, §0 point 10 and §6.3 of this note) is **inexact**: sky, colours, fog and light follow the frame;
    only the **triggering of the recomputation of the static shadows** follows `Sky Update Frames`.
- **`Shadow Updates`** (offset 0x258C, `dword_754B78`, default 8, bounds 0..2³¹−1, "Static shadow updates per frame
  (Shadow Updates * Sky Update Frames should exceed number of static shadows on track)"): a single reader,
  `sub_436D90`, called at the taking of the main view (`sub_4379A0`) and by `sub_43A380`. It gives the engine (field
  +0x54 of the structure `dword_9D5C6C`) the maximum number of static shadow maps redone **per frame**, or 0xFFFF
  (all) as long as the frame counter of the scene (`dword_9D5C5C`, field +0x64 of the video manager, incremented by
  `sub_48F620`, reset to zero at the loading) is 0. (H for the value set, M for the use the engine makes of it)
- **At 144 Hz**: the recomputation of the static shadows is triggered every 1.04 s instead of 2.5 s, and the maps are
  redone 2.4 times faster; the sky gains nothing (it already follows the frame). The option `SkyUpdateSeconds` of §7.3 therefore
  touches only the static shadows.

### 9.6 Loss of the focus and sound

- **What the pause cuts**: `sub_54A5E0` calls the "pause" method of the game's sound system (object `unk_AEDFE0`,
  table `off_6E0478`, entry +0x14 = `sub_548890`), which suspends **each source** of its table and **each stream** of its
  list; the resumption (`sub_54A600`, entry +0x18 = `sub_548900`) restarts them. It is neither a lowering of the main volume
  nor a stop of the mixer: everything the game's sound system plays is suspended (cars, ambience, streams in progress).
  It is the same pair of calls as the Esc box in the car (§9.3) and the switch to the monitor (`sub_4BC7C0`). (H for
  the calls, M for the exact content of the table and of the list)
- **Conditions** (activation message, `sub_4664B0`): a loaded session (state 5), outside multiplayer, outside replay mode
  (`dword_7508EC` = 2), game not already paused. Otherwise only the activity indicator changes. (H)
- **Return of the focus**: restart of the inputs, resumption of the session and of the sound if it was the loss of the focus that had
  stopped them, force feedback sent again to all the cars. (H)
- **Outside a session (menus)**: **no action** on the sound or on the rendering; the music of the menus goes on. (H for the exe)
  Only effects:
  - the message loop (`sub_466D30`, at each round) sleeps `Inactive Sleep Time` ms (default 25, bounds −1..250,
    brought down to 5 ms in multiplayer, client or server; −1 = no sleep) instead of `Active Sleep Time` (default −1 =
    no sleep, bounds −1..25). The rendering goes on, slowed down. This also holds in a session. (H)
  - the keyboard (DirectInput) is no longer read without the keyboard focus (`byte_735FCD`, set by the messages of gain and
    loss of the focus, tested by `sub_4A5920`). (H)
  - DirectSound can itself mute the buffers of an application that loses the focus, according to the creation options
    of the buffers; the game passes its window to Miles (`AIL_set_DirectSound_HWND`), and these options are in the Miles
    library, outside the exe: not established (B).
- **For the port**: in a session, pause of the session and of all the game's sound; in the menus, nothing (the music goes on)
  apart from the sleep `Inactive Sleep Time`; never cut the mixer globally.

### 9.7 `Max Framerate`: check

- **F > 0**: sleep of (1/F − elapsed) × 1000 converted by **truncation** (`__ftol2_sse`), capped at 1000 ms,
  only if 1/F > elapsed; a difference of less than 1 ms gives `Sleep(0)`. Computation in double precision (x87 put in
  53 bits during the limiter, §1.8). (H)
- **Time reference**: the limiter has its own timer (channel 1 of the engine's timers, `sub_5E47E0` →
  `sub_5E45A0`, high-resolution counter); each reading returns the time elapsed since the previous reading **and**
  resets the reference. Channel 1 is read only by `sub_48F070` (the other callers read channel 0), at the entry
  (measurement) and at the exit, after the sleep and just before the presentation. The reference is therefore indeed **the exit from the
  limiter at the previous frame**; the measured gap includes the previous presentation. (H)
- **F < 0**: remainder = 1/|F| − elapsed, capped at 1 s; while it is positive, `Sleep(0)`, then the time elapsed since
  the previous reading of channel 1 is subtracted. It is indeed a busy wait until 1/|F| s after the previous exit
  from the limiter. (H)
- Bounds of the key: any integer, default 0. §6.2 is confirmed as it is.

### 9.8 The mouse and the keyboard in the menus: each kind of widget

Research of 15 November 2026 on the copy `p1_aero/rf.i64` (outputs `mouse01.txt` to `mouse42.txt`), to
port the menus' mouse of the PC exactly. It completes §4.6 and §9.4; the behaviour only, the
`sub_XXXXXX` are landmarks. The objects: the menus' manager (instance `dword_AB9220`, class `off_6CABD4`), the
base class of the widgets (`off_6D0990`) and its derived classes, one virtual table per class (346 tables of widgets).

#### 9.8.1 One event per frame, capture of the pressed widget (H)

- **Reading** (`sub_511250`, at the start of each frame of the menus): the three buttons as the messages of the window
  left them, the counter of the wheel (read then reset to zero), the position in 800 × 600 of the area (§4.6).
- **The event** (`sub_5112C0`) is computed button by button, each block replacing the previous one: left, then middle,
  then right, then wheel (hence the priority wheel > right > middle > left of §9.4):
  - left: pressed and not at the frame before = **press**, or **double click** if less than 0.55 s (comparison "at most
    0.55") have elapsed since the previous left press; in both cases the counter of this delay restarts from 0 (it
    counts the real time of the frames, since the launch of the menus for the first press); held at both frames =
    **held**; let go = **release**; neither = **idle**;
  - middle and right: press, release, held in the same way; wheel: "up" (positive sum) or "down".
  Only one event per frame: a right press at the frame where the left is released erases that release. (H)
- **The targeted widget** (`sub_514260`): on a **press**, a **double click**, at **idle**, at the press of the middle or the
  right, the manager looks for the widget under the cursor (`sub_512CD0`: the last of the page, so the highest,
  whose position test answers yes; failing that those of the layer); **on held and release, it keeps the one of the press**
  (the widget is captured until the release, even when the cursor leaves it). The wheel goes to the widget found at the
  last frame without a button.
- **Hover**: when the widget found changes, the old one receives "leave" (+0x38), the new one "enter" (+0x34);
  the entry answers 0 → the sound `Sound_Focus` of the widget is played. Since the search does not take place while a button is held,
  **no hover changes as long as a button is held**.
- **Dispatch** (virtual methods of the targeted widget):

| Event | Method | Sound played if the method answers 0 (M for the names: order of the keys read by `sub_50F1C0`) |
|---|---|---|
| left press | +0x8C (press); for a left press, the keyboard focus is first taken away from the entry box that had it (`sub_510FE0`) | `Sound_Click` |
| double click | +0x8C (press) **then** +0x48 (double click) | `Sound_Click` |
| held (left or right) | +0x3C at the first frame held, then +0x94 (held) at each frame | `Sound_Drag` at each frame |
| left release | +0x90 (release), then end of a possible drag and drop | `Sound_Release` |
| enter (idle, widget changed) | +0x34 | `Sound_Focus` |
| right press / release | +0x4C / +0x50 | `Sound_Click` / `Sound_Release` |
| wheel up / down | +0x64 / +0x68 | — |
| middle | no case | — |

- **Time held**: the manager counts the real time held (+276), reset to 0 at any frame that is not "left
  held"; the widgets read it during their "held" method, **before** the frame increases it: at the k-th frame
  held it is the time of the k − 1 frames before. (H)
- **Base class**: enter, leave, wheel answer 0 (nothing, sound of the hover); double click, right press and release
  answer 1 (handled, nothing); press, release and held are to be defined by each class. (H)

#### 9.8.2 Button (`Generic_Button_Normal` and the `APP_BUTTON_*` that derive from it) (H)

- **Enter**: image 2 (hover) of the image set, 3 if the button is in the "chosen" state; an inactive (greyed) button does not
  change its image and does not sound. **Leave**: image 0.
- **Press** (`sub_4FD700`): an inactive button does nothing (no sound). Otherwise image "pressed", then the press
  method of the class (+0x98), then the **actions `Actions="Click"`** of the OSC (`sub_4FCDF0`).
- **Release** (`sub_4FD740`): normal image; then, **only if the cursor is still on the button** (position test
  at the release) and the button active: the release method of the class (+0x9C), then the **actions
  `Actions="Release"`** (`sub_4FCE20`). Let go elsewhere: nothing, no sound.
- **The classes' own action is at the release**: LOAD CIRCUIT (`sub_4E3B50`), EXIT (`sub_4DDB30`), the basic
  navigation (`sub_4D8540`), sell (`sub_4CEF70`), Load and Ok of the controllers (`sub_4C31D0`, `sub_4CEEB0`), Delete and
  Rename of the replays (`sub_4CF660`, `sub_4D0240`), Accept of the profile (`sub_4EB2B0`) are all at the entry +0x9C.
- **Held**: nothing (no repeat). **Double click**: nothing more than the press.
- In `UI.OSC`, 571 blocks `Actions="Release"` and 26 `Actions="Click"`; a gizmo can have both (the three
  buttons of the main menu: "SOUND - Click" at the press, "Select Menu One/Two/Three" at the release; a few buttons
  open their page at the press, `Do_Page="BASIC PAGE"`, "CLIENT TEAM SELECT"…, and `GENERIC_BOUNCER` goes back
  at the press). The reader of the actions (`sub_50D820`) recognises `CLICK`, `RELEASE`, `FOCUS` and `LOSTFOCUS` (case-insensitive);
  a block of another name is read then **never run**. The lists `FOCUS` / `LOSTFOCUS` exist, none in
  `UI.OSC`; their moment of execution was not followed (M: enter and leave of the hover).

#### 9.8.3 List (`Generic_SelectBox`, `APP_SELBOX_*`, 45 classes) (H)

Landmarks: press `sub_5053D0`, release `sub_4FE780`, held `sub_4FE7C0`, layout and bounds `sub_5021C0`, one line
`sub_504EA0` / `sub_504EC0`, one page `sub_504F00` / `sub_504F40`, scroll bar ↔ scrolling `sub_4FE5D0` / `sub_4FE610`,
line under the cursor `sub_4FE660`, hover `sub_4FE8D0`.

- **Geometry**: the column of the scroll bar goes from left + Offset_Pair 0.x (excluded) to the right edge of the widget; the
  up arrow is above y = top + Offset_Pair 0.y, the down arrow below y = top + Offset_Pair 1.y,
  the track between the two. The thumb has the height of image 3 of the image set; its travel = length of the
  track − height of the thumb. Visible lines = height of the lines ÷ (height of the font + line spacing); the height
  of the font is that of "Ttgjz" measured in the first font of the `AttributeSet` at the font's `Scale` (`sub_5021C0` →
  `sub_513470` → `sub_511EC0`: the cell less 2, truncated: 14 for `12fonttest`), the line spacing the first number of
  `Caption3` (read when a line is added, `sub_508C20`; 0 by the constructor `sub_508B80`; no installed select box has
  one). The lines start 5 units right of the widget's left (+0x184, `sub_508B80`), each line drawing its columns from the
  widget's `Caption2` (added 21 November 2026; the vehicle list of the real game shows 9 lines of 14 units);
  maximum scrolling = max(0, lines − visible lines); the first visible line is always bounded to [0; maximum].
- **Position of the thumb** = rounding to the nearest (+ 0.5 truncated) of first line ÷ maximum × travel; conversely,
  thumb pulled: first line = rounding (+ 0.5) of position ÷ travel × maximum.
- **Press** (the cursor in the column of the scroll bar):
  - on the **up arrow**: the list goes up by **one line** (image 1 of the scroll bar);
  - on the **down arrow**: goes down by **one line** (image 2);
  - in the **track above the thumb**: goes up by **one page** (the number of visible lines), bounded to 0;
  - in the track **below**: goes down by one page, bounded to the maximum;
  - **on the thumb**: the thumb is **grabbed**; the gap between the cursor and the top of the thumb is kept.
- **Press in the lines** (any x to the left of the column of the scroll bar): a list that is not selectable does
  nothing (no sound); otherwise the line at the height of the cursor (bounded to the visible lines, `sub_4FE660`) is
  **chosen at the press** (method +0xC0 of the class with the texts of the line), then the press method of
  the class (+0x98): for example the list of the commands opens the waiting for an input (`sub_4E33A0` → `sub_4D7150`)
  **at the press** on a line. Nothing acts at the release.
- **Held**: thumb grabbed: its position follows the cursor, y − gap − top of the track, bounded to [0; travel], and
  the first line is deduced from it (rule above): **the thumb follows the mouse in the same direction** (down = the
  end of the list), even when the cursor leaves the list (capture). Arrow held: **repeat** as soon as the time
  held of the manager exceeds **0.25 s** (the test "> 0.2" that goes with it has no effect): **one line at each
  frame** as long as the arrow is held (at 60 frames/s, 60 lines/s; the rate follows the frame, like the game). The
  track does not repeat (one page per press).
- **Release**: the grab and the arrows are forgotten, image 0 of the scroll bar; no action of the OSC.
- **Wheel**: one line per event (§9.4), upwards for the wheel forward; thumb adjusted.
- **Hover of the lines**: the line at the height of the cursor is kept at each frame for the drawing (highlight),
  for any x between the left edge and the right edge of the widget, **scroll bar included** (`sub_4FE8D0`). **Nothing makes the content slide**: the lines are never "pulled", and there
  is **no momentum**; only the thumb, the arrows, the track and the wheel scroll.
- **Double click**: a single class handles it (`off_6BAED8`, `sub_4CEAD0`: the line under the cursor is added to one
  of the two lists of 104 entries `dword_AB8B08` / `dword_AB8CA8`, M: lists of the multiplayer); elsewhere, nothing.

#### 9.8.4 Check box (`Generic_CheckBox`, `APP_CHECKBOX_*`) (H)

- **Press** (`sub_501900`): only if the cursor is **in the box** (strictly between Offset_Pair 0 and 1, in x
  and in y): the state toggles (0 ↔ 1; a state 4, locked, stays 4); then the press method of the class. Elsewhere
  on the widget: nothing changes (the sound of the press is played all the same). No release nor held.
- **Enter** (`sub_5019D0`): state 0 → 2, 1 → 3 (hover images); **leave** (`sub_501A00`): the reverse.

#### 9.8.5 Slider (`Generic_Slider`, `APP_SLIDER_*`) (H)

- **Press** (`sub_502120`), active slider only: if y is in the vertical band of the bar (top + Offset_Pair
  0.y to top + Offset_Pair 1.y), the bar is **grabbed**; the value takes x − (left + Offset_Pair 0.x) (`sub_5020C0`,
  only if the value changes), then press method of the class and actions `Click`.
- **Held** (`sub_5021A0`): bar grabbed: the value follows the x of the cursor, **even outside the widget** (capture).
- **Release** (`sub_4FDDB0`): the grab is forgotten; actions `Release` (wherever it is).
- **Enter**: image 1; **leave**: image 0.
- **Keyboard**: left (DIK 203) and right (205) make −1 / +1 (`sub_500350`, 19 classes) **only when the
  slider has the keyboard focus**; nothing gives it that in the menus of `UI.OSC` (see 9.8.9): without effect in
  practice. (H for the code, M for the absence of effect)

#### 9.8.6 Arrow button, "spinner" (`APP_SPINBOX_*`, 61 classes) (H)

The value spinners derive from the entry box (`sub_509270`: layout of the arrows, repeat active,
"step at the press" active, text not editable).

- **Press** (`sub_4FF7A0`), according to the layout given by the class (A = left + Offset_Pair 0.x, B = left +
  Offset_Pair 1.x):
  - layout 1 (the settings of the options, for example Difficulty): x < A → **left arrow** (image 3), previous
    value; A ≤ x < B → **right arrow** (image 4), next value; x ≥ B (the text of the value) → image 4,
    **next** value, and the box takes the entry focus (without effect: text not editable);
  - layout 0: x < A → previous; x > B → next; between the two: nothing;
  - layout 2: direction reversed.
  The step is made **at the press** when the flag "step at the press" is set (all the value spinners; the drop-down
  list of the profile `APP_DROPDOWNSPINBOX_PLAYERPROFILE`, `sub_4E8B00`, removes it: step **at the release**, according to
  the place of the release). Then actions `Click`.
- **Held** (`sub_4FF6B0`), arrow pressed (image 3 or 4), repeat active: a counter t, reset to 0 at the press,
  receives the time of each frame held; as soon as t ≥ **0.85 s**: d = t − 0.75, t becomes t − 0.5 × d, and the arrow
  makes max(1, min(5, truncate(2 × d))) steps. In practice: **first step repeated 0.85 s after the press, then one step every
  0.05 s** (20 per second; more than one step per frame only for a frame of nearly one second).
- **Release** (`sub_4FF920`): without "step at the press", the step according to the place of the release; images 1 / 2; actions
  `Release`.
- `Generic_DropDownMenuSpinBox` (`sub_500800`): left and right arrows at the press in their rectangles (Offset_Pair),
  drop-down list open: its own scrolling arrows.

#### 9.8.7 Tabs, entry box, bouncer (H)

- **Tab bar** (`Generic_Tab_NavBar`, `APP_NAVBAR_VERTICAL`): nothing at the press; **at the release** (`sub_509CB0`),
  the tab under the cursor is chosen, its children displayed.
- **Entry box** (`Generic_Text_InputBox`): **the press** gives it the keyboard focus (`sub_4FEF20` →
  `sub_5119E0`); nothing at the release.
- **Bouncer** (`Generic_Bouncer`, whole page): the press acts (`sub_501D10`); its actions of `UI.OSC` are
  `Click`.
- **Right button**: see §9.4 (showroom, a few classes); **middle**: nothing.

#### 9.8.8 Keyboard in the menus (H)

- **Queue of the keys**: each frame, the "pressed" keys (§4.1 of `spec_pc_entrees`) go either to the widget that has the
  keyboard focus (flag `dword_AB1CC0` = 4, set by `sub_5119E0`), or to the page (flag 1, set by
  `sub_510FE0` when the focus is removed).
- **Page** (`sub_512C00`): **Enter (DIK 28)** clicks the gizmo named by **`EnterTarget`** of the page; **Esc (DIK 1)**
  clicks that of **`EscTarget`** (key read by the reader of the pages `sub_50F680`, none in `UI.OSC` of version
  1.255: Esc does nothing in the menus of the base game; the OSC of a mod can give one). The "click" of
  `sub_512040`: keyboard focus to the target, its press method, the internal position of the mouse set on the top
  left corner of the target (the visible cursor does not move), its release method: so its actions `Click` **and**
  `Release` and the action of its class. Then the keys method of rFactor's manager (+0x20): empty.
- **Ctrl+F** (code 0x1021 of the queue) toggles a **frame counter of the menus** (`sub_5124E0`: frames ÷ time, recomputed
  every 0.5 s, rounded, written at the top left); resolves the "Ctrl+F" not identified of `spec_commandes` §11.3 for
  the menus.
- **Entry box that has the focus** (`sub_502C10`): characters (according to the language, `spec_pc_entrees` §4.1) as long as the
  room and the maximum width allow; Backspace erases the last one; **Tab (DIK 15)** gives the focus to the
  **next entry box of the page** (the first that accepts it after it, otherwise from the start of the page);
  **Enter** ends the entry (focus given back to the page, end-of-entry method); **Esc** empties the text then ends
  likewise; keypad `*`, `-`, `+` ignored.
- **No navigation with the keyboard**: neither arrows, nor Tab, nor Space move anything between the widgets;
  only the Enter / Esc targets of the page and the entry in a box. (H: no other keys method than the
  four families above: 321 classes without one, 19 sliders, 4 entry boxes, 2 classes of the session)
- In the car, Esc stays the key of the exit (§9.3, `sub_4BD440`).

#### 9.8.9 For the port

- **PC**: the game's mouse, not a finger. One event per frame with the priority above; capture of the pressed widget
  until the release; buttons: actions `Click` at the press, action of the class and actions `Release` at the release **on
  the button**; lists: arrows (one line, repeated each frame after 0.25 s), track (one page), grabbed thumb
  (follows the mouse), lines chosen at the press, wheel one line, **never a slide of the content nor momentum**; spinners:
  step at the press (release for the list of the profile), repeat 0.85 s then 0.05 s; check boxes: in the box; sliders:
  grabbed at the press, follow the mouse; tabs at the release; hover unchanged while a button is held; keyboard:
  Enter → `EnterTarget`, Esc → `EscTarget`, Tab between the entry boxes.
- **Vita**: the touch screen is not the game's mouse; its gestures (press that acts at once, content of the lists
  pulled with the finger, bar followed with the finger) are a port choice.
- **Read afterwards** (15 November 2026, outputs `m2_01.txt` to `m2_49.txt` of the copy `p1_aero`): the showroom (§9.8.10), the
  class of the tree lists (§9.8.11), the lists `FOCUS` / `LOSTFOCUS` (§9.8.12), the floating tooltip (§9.8.13), the
  keyboard queue, the entry and Ctrl+F (§9.8.14), the images of a button (§9.8.15), the Esc box in the car
  (§9.8.16). Still not read: the exact image of the thumb according to the list (the port draws 5 for the trees).

#### 9.8.10 The showroom: the left drag, the right button (H, unless stated)

Research of 15 November 2026 (copy `p1_aero`, outputs `m2_03.txt` to `m2_05.txt`). The three widgets of the showroom
(classes of `APP_Picture_VehicleDisplay`, `APP_Picture_MainPageVehicleDisplay` and of a third page of the vehicle,
tables `off_6BA658`, `off_6BF168`, `off_6CFBF0`) have the same mouse methods:
- **left press** (`sub_4BFD60`): a flag "left drag"; **right press** (`sub_4BFD70`): a flag "right
  drag"; **left release, right release and leaving the hover** (`sub_4BFD80`): both flags dropped.
- **At each frame** (method +0xA4, `sub_4E21F0`): if one of the flags is raised, the camera (`sub_4D5F70`), then, always,
  the rotation of the car (`sub_4CD250`), as long as the model of the showroom is loaded.
- **Rotation** (`sub_4CD250`): a time accumulates; left drag, as soon as it exceeds 0.01 s, the speed takes
  (x − sampled x) ÷ accumulated time × 0.5 (800 × 600 units per second, divided by two) and the yaw of the car
  loses 0.0003 × speed (per sample frame, without a time factor). Without a drag: d = time of the frame bounded to
  [0; 0.05]; the speed is multiplied by (1 − d) (if it fell exactly to 0, it keeps the old one); the yaw loses
  0.0003 × speed, then 0.5 × d if the speed is positive, gains 0.5 × d if it is negative. After 0.01 s accumulated,
  the time restarts from 0 and the pointer is sampled (x and y). Starting speed 0.01: **the car turns by itself at
  0.5 rad/s** (28.6°/s), in the direction that the last drag gave it, with the momentum of the drag that dies out in about one
  second; the yaw is a global value (0 at the start), kept from page to page and from car to car.
- **Camera** (`sub_4D5F70`): y of the pointer minus the last sample; left drag (the unidentified flag
  `dword_75599C` at 0, its default value, §4 of `spec_commandes` point 6): the elevation of the camera loses 0.0055 rad per
  unit, bounded to [−π/2; atan2(0.25; d)], d the distance of the camera (5 at the start); the camera is placed at y =
  sin(elevation) × d − 0.5, z = cos(elevation) × d, tilted by the elevation. Start: height −1 (kept in the form
  sin(elevation) × d), elevation = asin(height ÷ d) at the entry of the page (`sub_4BFD20`): asin(−0.2) ≈ −11.5°, the camera
  above the car.
- **Right button**: with `dword_75599C` at 0, a right drag alone **changes nothing visible** (the camera is recomputed
  at the same place). With this flag raised (role not established, M): right alone changes the distance (−0.025 per unit of y),
  left and right together move the camera (0.0075 per unit in x and in −y), left alone makes the elevation go the full
  round instead of bounding it. This corrects §9.4: **it is the left drag that turns the car of the
  showroom** (and raises or lowers the camera), not the right button.

#### 9.8.11 The tree lists (H)

The factory of the widgets (`sub_4F0170`: 827 names, `off_73C5F0`, then a jump table) gives:
- `APP_Selbox_TrackTreeList` (tree of the circuits): a class derived from the **list** (`off_6BC990`, same press, release,
  held, hover and wheel as `Generic_SelectBox`): **the rules of §9.8.3 apply as they are**.
- `APP_Selbox_VehicleTreeList`, `APP_Selbox_UpgradeTreeList` (and `_MP`): tree classes built on a **scroll
  box** (`off_6C1FF0`, `off_6C20B0`; press `sub_4D4590` / `sub_4D4770`, which first call the press of the tree
  `sub_4D3950`, itself first that of the box `sub_503730`; release `sub_500FA0`; update of each frame
  `sub_503A40`; wheel `sub_503D50` / `sub_503D60`). Their place is in **units** of the 800 × 600 space, not in lines.
- **Scroll box** (values of the constructor `sub_5095A0`: free mode, vertical, step of 10 units, repeat
  delay 0.5 s in grid mode): place from 0 to the maximum; thumb at top + place ÷ maximum × travel (travel = length
  of the track − height of the thumb, as a float);
  - press in the column of the scroll bar, on the track: on the thumb, it is **grabbed** (gap kept as
    a float); below it, **+10 units** then no step beyond the place that the cursor designates (rounded to the nearest of
    (y − height of the thumb − top of the track) × maximum ÷ travel); above, −10, likewise;
  - press on an arrow: ±10 units;
  - **held** (update of each frame, as long as the button is held): arrow: ±10 units **at each frame** (free mode,
    without delay; in grid mode only after 0.5 s, and by one element); track: ±10 at each frame towards the cursor,
    without passing it; thumb: place = rounding to the nearest of (y − top of the track − gap) × maximum ÷ travel;
    in grid mode the place is brought to the nearest multiple of an element;
  - release: everything is forgotten, image 0;
  - **wheel**: **32 units** per event in free mode (one element in grid mode);
  - the update also keeps the element under the cursor (hover).
  Whether the first frame of a held arrow advances by one or two steps (press then update of the same frame) is not
  established (M; the port: one step at the press, then one per frame held).
- **Press of the tree** (`sub_4D3950`): the element under the cursor, in the area of the elements, becomes the chosen one; a folder
  opens or closes; a folder that opens makes the box go down by as many elements as needed to show its
  children (as many as the box holds, minus one); then the press of the class takes the vehicle (or the upgrade).

#### 9.8.12 The lists `FOCUS` and `LOSTFOCUS` (H)

The reader of the `Actions` stores the blocks `Focus` and `LostFocus` in two lists of the widget (+0x110, +0x114), next to
`Click` (+0x108) and `Release` (+0x10C). Only the constructor (set to zero, `sub_4FC8E0`), the
reader (addition, `sub_4FCD60`, `sub_4FCD90`) and the destructor (`sub_506130`) touch these two lists: **they are never run**. Only
`Click` (`sub_4FCDF0`) and `Release` (`sub_4FCE20`) are. A block of another name is stored nowhere (§9.8.2).

#### 9.8.13 The floating tooltip (H, unless stated)

- **Creation** (`sub_513ED0`, constructor of the manager): the tooltip object exists only if the font
  `FTIM14BLKOUTLINED.TGA` (or `.BMP`) loads from `UIfont.MAS`; it is not there in version 1.255 (eight members:
  `R_FONT16.TGA`, `FTFU30WH.BMP`, `FTFRAMERATE.BMP`, `12FONTUPGRADES.BMP`, `12FONTTEST.TGA`, `FTINGAME01.BMP`,
  `R_FONT_HEADER.TGA`, `R_FONT18.TGA`): **with the game's files, the floating tooltip is never displayed**. A mod
  that gives this font has it. The default background `ToolTip_bg_01.tga` is not in `uibttn.mas` either.
- **Conditions** (`sub_5125B0`): a variable of the PLR not zero (the one that the spinner `APP_SpinBox_GameOpt_HUD` of the options
  modifies, so `HUD`; M on the identification); the same widget hovered for **0.75 s**; at least one line
  (`TOOLTIP`, `TOOLTIP2`, `TOOLTIP3` of the OSC). The hover time counts as long as the hovered widget does not change (reset
  to 0 otherwise, stopped at 1 s, kept while a button is held, since the hover does not change then).
- **Shape**: at the first display frame for a widget, x of the pointer kept; the lines measured at scale 1
  (width: the largest; line height: the largest). Growth factor f = ((t − 0.75) ÷ 0.25)², then 1.
  Box: width (width + ½ line height) × f, height number of lines × line height × f; text shifted by
  ¼ line height × f, lines at the k/n of the box. Centre in x: the kept x bounded to the sides of the widget, minus the
  half-width, bounded to [0; 800 − width]; y: 3 units below the widget, or, if that exceeds 600 − n × line
  height, 3 units above minus the height; bounded to [0; 600 − height].
- **Style** (keys of the OSC per widget, defaults of the constructor `sub_4FC8E0`): `ToolTipBGColorARGB` (opaque black),
  `ToolTipBGMap` (`ToolTip_bg_01.tga`, looked for in `uibttn.mas`), `ToolTipTextJustification` (0), `ToolTipFont`
  (`FTIM14BLKOUTLINED`), `ToolTipFontScale` (1.2; 1.2), `ToolTipFontColorARGB` (white); text at the scale of the area ×
  `ToolTipFontScale` × f (measured at scale 1: it overflows its box by 20 %, literal reading).

#### 9.8.14 The keyboard of the interface: the queue, the entry, Ctrl+F (H, unless stated)

- **The queue** (`sub_4A5920`, reading of each frame): modifiers Ctrl (29 or 157) 0x1000, Alt (56 or 184) 0x2000, Shift
  (42 or 54) 0x8000, the Num Lock **key** held (69) 0x4000; each "pressed" key of the frame (rule of the modes,
  `spec_pc_entrees` §4.1: repeat at −0.5 s then −0.1 s) enters with these flags; Caps Lock **held** (58) flips the
  Shift flag of the letters (codes of the three rows of letters).
- **The modes**: the page has the keyboard (`sub_4A6B70`): fixed keys (2: left and right Ctrl, left Alt, left
  and right Shift, keypad `*` and `/`, `[` `]`, keypad 1 to 9, Backspace, arrows; 1: `-` `=`; 0: digits, F1 to F11, Space,
  keypad `-` `+`, Pause, Insert, Delete, Home, End, Page Up / Down), then those of the bindings; a box has the
  keyboard (`sub_4A57F0`): all in mode 1, except Esc and Enter (0) and left Ctrl, left and right Alt, left and
  right Shift (2).
- **Routing** (`sub_514260`): the mouse event first (the left press takes the keyboard away from the box that
  had it, `sub_510FE0`), then the queue: to the box that has the keyboard (its keys method) **or** to the page
  (`sub_512C00`: `EnterTarget`, `EscTarget`), according to who has it at that moment; then Ctrl+F (0x1021) among the keys of the
  page. An Enter that ends an entry therefore does not go to the page: **it does not click the `EnterTarget`**; a second
  Enter does it.
- **The box** (`sub_502C10`), each code compared with its modifiers (Shift+Tab is not Tab): Esc (1) clears the
  text then follows the path of Enter; Enter (28) gives the keyboard back to the page (except for a box that keeps it, flag
  of a class, M: the chat) and calls its end of entry (empty for the box classes of `UI.OSC`) and its own
  actions if it has any (M: the chat); Backspace (14); Tab (15): the next box of the page that takes the
  keyboard ("editable" flag), otherwise from the start of the page up to it; the remaining keys of the frame still go
  to the box before; keypad `*`, `-`, `+` ignored; otherwise the character (`sub_4B0C20`), accepted according to the mode of the
  box (`sub_4FEBF0`: mode 1, file names, neither `\` `/` `:` `.` nor a leading space; mode 2: digits, letters, `.`,
  `:`; mode 0: 32 to 252), the room (capacity − 1) and the width (measurement of a reference text).
- **The character** (`sub_4B0C20` → `sub_4AE090`): Space → space; keypad key (7 to 9, 4 to 6, 1 to 3, 0) with the
  Num Lock key held → its digit; otherwise the language = `Keyboard Layout Override` of the controller file, or that of the
  Windows keyboard layout (0): a table of the game for 1030, 1031, 1034, 1035, 1036, 1038, 1040, 1043, 1044,
  1046, 1050, 1053, 2055, 2057, 2058, 2060, 2064, 2067, 2068, 2070, 2077, 3079, 3082, 3084, 4103, 4106, 4108, 4122,
  5127, 5130, 5132, 6154, 6156, 7178, 8202, 9226, 10250, 11274, 12298, 13322, 14346, 15370, 16394, 17418, 18442, 19466,
  20490; the US table for any other language; no table for 1 (Windows conversion). The tables read Shift and Alt
  (AltGr) only (Ctrl held changes nothing) and cover the rows of the digits and the letters with their signs, the
  point of the keypad and (outside US) the key to the left of Z; a key without an entry goes through the Windows conversion (virtual
  key of the layout then character, with the real state of the keyboard).
- **Ctrl+F**: toggles the frame counter of the menus (§9.8.8); font: `SystemFont` of the OSC (`12fonttest` in
  `UI.OSC`), the first font otherwise; the text is written at (its measured width, its measured height) in 800 × 600 units,
  left-justified; 0 until the first computation.

#### 9.8.15 The images of a button (H)

States (`sub_4FD7C0`, `sub_4FD820`, `sub_4FD2C0`): 0 idle, 1 chosen, 2 hovered, 3 chosen and hovered, 4 special.
Enter: 0 → 2, 1 → 3; leave: 2 and 3 → 0; press (method +0xA8 at 1): 0 → 1, 2 → 3; release (at 0): 1 → 0, 3 → 2.
The image drawn (`sub_506D70`) is the frame of that number in the `AttributeSet` (nothing if the image set does not have it); its
`SubAnimFrame` scroll every `AnimDelta` seconds since the change of state (`AnimRule` 0: once, the last one
kept; 1: in a loop). Caption (`sub_4FD4C0`): `Font1` at idle, `Font2` chosen or hovered, `Font3` in 3, `Font4`
inactive. In `UI.OSC`, most buttons have five frames: `b_exit` 0 idle, 1 the same picture, 2 the animated hover
(ten pictures of 0.083 s), 3 the bright picture (pressed under the pointer), 4 greyed. A held button stays in 3 as long as the
button is not released (the hover does not change).

#### 9.8.16 The Esc box in the car and the mouse (H, unless stated)

- **Choice** (`sub_4BB8D0`): as long as the box is open, only the left button counts: held, it arms; released, the line
  under the pointer (`sub_4BB770`) is taken; none, the box stays open. Esc is not read as long as it is open
  (the queue is read only outside the box).
- **Shape** (`sub_4BBBB0`, `sub_4BC010`): it grows at the opening (scale s: root of s² + 10 × time of the frame,
  up to 1, about 0.1 s); width Wz ÷ Hz × 0.25 × s (fraction of the area), height (n + 1) × 0.035 × s, centred;
  line k centred at 0.5 + (k + 1 − (n + 1) ÷ 2) × 0.035 × s; choice rectangle of each line: ± 0.45 of the width
  around the centre, ± 0.45 × 0.035 × s around the line (pointer in pixels of the window). Background: `HUDTEXTURE.TGA` of
  `RFHUD.MAS`, two quadrilaterals stretched over the box, the region (154, 216)–(506, 275) tinted 0xC0204060 and the region
  (154, 278)–(506, 337) in white; one band per line, colour 0x606000 under the pointer, 0x3E4040 otherwise (alpha byte zero
  in the value, M on the blend); text `RFACTORFTHUD` centred, scale Hz × s ÷ 600, yellow under the pointer, white
  otherwise.

#### 9.8.17 The widget of a press: the layer first, then the page; the direction of the showroom's rotation (H, unless stated)

Research of 15 November 2026 (copy `p1_frmot`, outputs `xs01.txt` to `xs10.txt`), after the user's finding on
the PC: in the main menu, the tabs of the navigation bar no longer answered (the port gave the press to the showroom)
and the car turned against the mouse.

- **Search for the widget** (`sub_512CD0`, called by the manager `sub_514260` on a press, a double click, at idle,
  at the presses of the middle and the right): the current object of the manager (+0x18) is the **layer** (its widgets in a list at
  +0x40, its current page at +0x44; `sub_512C80` counts the widgets of the pages of a layer, then its own). The game first walks
  **the widgets of the layer**, keeping the last one whose position test answers yes; **only if none
  answers**, those of the current page, likewise (the last one that answers). A page whose name +0x4C is set is replaced by the page of that name (`sub_5122F0`,
  the last of that name, `sub_511950`): +0x30 is not a flag but the page's layer (set for all), and +0x4C
  comes from the key **`PAGE_POINTER`** of the page in the OSC (`sub_50F680`). The replacement holds for the search, the drawing
  and the updates of the page (`sub_513600`, `sub_513690`, `sub_513730`, `sub_513780`, `sub_513D50`). No installed OSC
  (`UI.OSC`, that of `RALLYWORLD4.0_UIData`, `UIF1_2014.osc`) has a `PAGE_POINTER` (H, 16 November 2026).
- **Drawing** (`sub_513E70`): the current page first (`sub_513730`), then each widget of the layer on top. The order of
  the search is therefore that of the stacking on the screen: the layer is above its page.
- **Position test** (method +0x14 of the base class, `sub_4FD060`, which the three classes of the showroom keep): a
  byte of the widget (+0x71) must be set, and the point in the rectangle of the widget, bounds included. The static pictures
  do not set it (otherwise the full-screen picture `static_overlay` of the layer `MAIN` would take all the presses; M on the exact source
  of the byte).
- **In the main menu**: the showroom of `MAIN MENU` (`APP_PICTURE_MAINPAGEVEHICLEDISPLAY`, (4, 5), 794 × 590) covers almost
  the whole screen, under the layer `MAIN` that carries the navigation bar (`APP_NAVBAR_VERTICAL`, (23, 158), 148 × 424), the
  buttons of the three branches (`LVL1` to `LVL3`, placed after it in the layer), EXIT, the bottom line. A press on a
  tab, a branch button or the bar therefore goes to them, **never to the showroom**; the showroom takes only the presses outside
  any widget of the layer and outside the widgets of the page placed after it. The position test of the bar's class
  was not read (M: that of the base, its rectangle; its tabs, 165 wide, go beyond this rectangle by 17 units).
  Elsewhere in `UI.OSC`, the widgets of the layer `MAIN` cover those of a page only by a few units (the button of
  `DELETE PROFILE` under the bottom of the bar, 4 units; `LVL3` on the left edge of the buttons at x 182 of five pages, 3
  units); `MPHOST` repeats the button `TOREALTIME` at the same place in the layer and two pages.
- **Direction of the showroom's rotation**: the right drag lowers the yaw (§9.8.10). The yaw is the second angle
  of the orientation that `sub_5D2F00` sets (→ `sub_5C7EC0`, angles reduced modulo 2π); for a yaw alone, both forms of
  the matrix send the local z axis to (sin ψ, 0, cos ψ) and the local x axis to (cos ψ, 0, −sin ψ), in the left-handed frame of
  D3D. Wherever the camera is (at positive z facing −z, or the reverse), a yaw that decreases moves
  **the side of the car facing the camera towards the right of the screen**: the car follows the mouse (right drag,
  the face seen goes to the right; left, to the left), and the rotation of its own (speed 0.01 at the start, yaw that decreases by
  0.5 rad/s) turns in this same direction. (H for the matrix and the computation; M only on the absence of a mirroring in the view of
  the showroom, the same as that of the rest of the game.)
- **For the port**: `hit_gizmo` looks in the layer then the page; the press of the game's mouse goes to the navigation bar
  (its tabs and its rectangle) and to the widgets of the layer before the showroom, the showroom takes it only if it is the
  widget found; at the release, the bar chooses the tab under the pointer (§9.8.7); the angle of the port's showroom decreases
  when the game's yaw decreases (in the port's view, rotation around y then z flipped: same direction on the screen).

---

### 9.9 The frames presented outside the loop: limiter, `Delay Video Swap`, still pictures of the start, fades

Research of 15 November 2026 on the copy `p1_pneu/rf.i64` (outputs `disp2_01.txt` to `disp2_38.txt`), same
rules as the rest of the note. It answers the points left open by step D2 and **corrects** §1.7 (fade of the
replay saving box) and §8 point 2.

- **A single exit door** (H): the engine's presentation is called only by the opening of the video
  (`sub_48E5E0`: one clear and one presentation) and by `sub_48F070` (the limiter `Max Framerate` of §9.7, then the
  presentation). **Every frame of the game therefore goes through the limiter**: the end of the loop's frame (`sub_48F620`), the loading
  bar (`sub_48FC10`), each frame of a video and the clear at its end (`sub_510580`), the still pictures of the
  start and the replay saving box (`sub_510610`), the fallback drawing of the menus' manager
  (`sub_510E20`).
- **`Delay Video Swap`** (H): only the end of the loop's frame passes the key to the presentation; all the other calls
  pass 0: the loading bar, the videos and the still pictures always wait for the card.
- **Loading bar** (`sub_48FC10`, H): the colour of the bar comes from a key `Loading Bar Color` (default 16,750,848,
  orange 0xFF9900; source of the key not followed, M), a loading picture drawn over the area of the interface, the bar,
  then the presentation through the limiter; as long as the fraction is below 1, **one round of the message loop**
  (`sub_466D30`): the sleep `Active Sleep Time` / `Inactive Sleep Time` of §9.6 also takes place between two frames of the
  loading, then the sound is updated.
- **Still picture of the start** (`sub_48E140(name, duration, interruptible)`, H; the badly decompiled waiting loop of §8 point
  8 is read in the disassembly): the file under the given name (game folder), otherwise `OptionsDir` + the name; missing: nothing,
  no waiting. Otherwise: the gamma ramp set **to black** at once (`sub_496890(0)`), the picture drawn **stretched over the area
  of the interface** (Xz, Yz, Wz, Hz; the whole rectangle of the picture) and presented **twice** (the two images of the chain),
  **fade black → identity in 0.25 s** (blocking), then a timer started **at the end of the fade**: waiting until the
  duration, without sleeping and without presenting (the picture stays on the screen until the next drawing); interruptible: the keyboard is
  read at each round and the first key pressed down (keyboard present, key counter > 0) ends the waiting. The texture
  is released at the end.
- **The calls** (H): `sub_510150` (reading of the OSC, only caller `sub_4EF050`), the **first time** (byte
  `byte_73E108`): `MovieDir\ISILogo.bik` (any key skips it), then `MovieDir\<name of the rFm>.bik`, otherwise
  `MovieDir\PreGame.bik`, then **`LegalNotice.jpg` for 0.1 s, interruptible**. Then, at **each** reading of the OSC
  (`sub_510C10`): **`Gametitle.jpg`, not interruptible, 0 s or 4.5 s** according to a state of the installation that the research
  did not follow (B). No `Gametitle.jpg` is installed (neither `UIData`, nor `RALLYWORLD4.0_UIData`): nothing. The
  `LegalNotice.jpg` comes from the current `OptionsDir` (`RALLYWORLD4.0_UIData` has one).
- **Fades** (`sub_4968D0` → `sub_604420`, H): in windowed mode **nothing** (neither the ramp, nor the waiting). In full screen: the starting
  ramp set, then, as long as the elapsed time is below the duration, each entry of the three ramps is start + truncation
  of ((end − start) × t / duration), set at each round, **without presenting nor reading the inputs nor sleeping**; at the end, the
  end ramp. Between the tables 0 (black) and 2 (identity), it is a **multiplier** of the displayed picture, from 0 to 1.
- **End of a video** (`sub_48F2E0`, H): fade identity → black in 0.25 s, clear and presentation twice, fade black →
  identity in 0.25 s; during the video, at each frame: presentation through the limiter, reading of the inputs, one round of the
  message loop.
- **Box "Saving Replay"** (`sub_5149C0`, H): the fade identity → identity of 0.1 s of §1.7 is done only if the second
  argument is 0; **its only caller** (`sub_514710`, the drawing of the menus, each frame as long as the message lasts) passes
  1: **this fade never takes place**. §1.7 is corrected on this point.

### 9.10 `SubViews=2`: three views in a fan (H; read again on 16 November 2026, copy `p2_4`)

The first reading (15 November) stopped at the matrix given once to the side views and concluded "not
established". The new reading finds the update of each frame, which settles it: **the side views are the camera of the
main view turned by ± its horizontal field**, each with its symmetric projection: the picture of three screens
set in an arc, not a flat projection cut in three, nor three times the same picture. No capture of the game is
needed any more.

- **When** (`loc_437F20`, at the taking of `MAINVIEW`, H): `SubViews` = 2 (`dword_AAD7BC`), the area of the interface narrower
  than the screen (`dword_9D5C24` ≠ `dword_9D5C10`) and the indicator "centred area" (`byte_9D5C07`, set by
  `sub_48DFA0` for the 4:3 band as for the central third). So: a screen of ratio ≥ 3.70 (three screens in one
  surface), **and also** an ordinary wide screen with `WidescreenUI=0`. Then `sub_4379A0`, once.
- **Setting up** (`sub_4379A0`, H): the number of side views goes to 2 (`dword_74EF3C`); the main view
  is reduced to the central third (fractions 1/3, 0, 1/3, 1 of the screen); `LEFTVIEW` (0, 0, 1/3, 1) and `RIGHTVIEW` (2/3, 0,
  1/3, 1) are created once: same near and far planes, same scene, same callback of the static shadows
  (`sub_436D90`), attached to the main view. The off-centre projection with a zero near plane that the function gives them
  (`sub_5CBE60`: it is simply the writing of the view's projection matrix, +652) never serves: the first
  update of the view recomputes it (`sub_5CB830` with flag 4 → `sub_5C8CF0`, the symmetric perspective of its
  vertical field and of the ratio of its third).
- **At each frame** (`sub_436320`, called by the two camera updates, `sub_43A4C0` for the car's
  cameras and `sub_43ACC0` for the track cameras, when there are side views; H): the main view takes back
  the central third; its horizontal angle h and vertical angle v are read (`sub_5CBEA0`: h is that of its third, recomputed
  on its ratio, Hor+); then, for the left view: its position and its angles (yaw + h), **its view matrix =
  that of the main view × a rotation of h around the vertical axis of the camera** (written as it is at +372),
  its planes, its angles (h, v), its third (0, 0, 1/3, 1); for the right view: yaw − h, rotation of −h, third
  (2/3, 0, 1/3, 1). A point straight ahead of the main camera is on the right in the left view: the latter does look
  to the left. The three pictures join at the two seams (the right edge of the left view is at −h/2 from
  the main axis, the left edge of the centre too), with the change of plane of three angled screens.
- **Each side view is a complete rendering of the scene** (same scene, same planes). They are shown and hidden
  with the main view at the changes of screen (`sub_4BB500`, when `SubViews` = 2).
- **Examples** (vertical field 34°): 5760 × 1080: three thirds of 1920 × 1080, h = 57.1° each, 171° in all;
  1920 × 1080 with `WidescreenUI=0`: three thirds of 640 × 1080, h = 20.5° each, 61.6° in all.
- **M**: what the monitor (television window of the menus) does with the side views; the exact width of the right
  third when the width is not a multiple of 3 (truncated fractions); the orientation of the particles turned
  towards the camera in the side views.
- **For the port**: three renderings of the scene in the rectangles of `display_subviews`, the side views with the
  direction of the camera turned by ± h around its vertical axis (h = `display_hfov` of the third); the Vita keeps one
  view (three renderings of the scene: named port choice).

### 9.11 `Low Detail UI` (H, unless stated)

- **Readers** of the key (`dword_75510C`): `sub_516600` (pictures of the widgets of the menus), `sub_516760` (fonts of the OSC),
  `sub_513ED0` (font of the tooltips `FTIM14BLKOUTLINED`), `sub_519810` (fonts of the HUD of `rfhud.mas`), `sub_4B5800`
  (`RFACTORFTHUD`), `sub_566E00` (fonts of the digital displays of the cockpit, in `cmaps.mas`).
- **Pictures of the menus** (`sub_516600`): when the widget allows it (byte +0x79, set to 1 by the constructor of the base
  class `sub_4FC8E0`; no other writer found, so all of them, M), the texture is made **compressed**: **DXT5** (code 13) if
  the source picture is A8R8G8B8 (code 8), **DXT1** (code 9) otherwise; the conversion is that of D3DX
  (`D3DXLoadSurfaceFromSurface`, filter `D3DX_FILTER_NONE`: without dithering, `sub_5F2A70`). §1.4 ("16 bits") is corrected
  for the pictures.
- **Bitmap fonts** (`sub_5E39C0`, `.BMP` / `.TGA`): the flag 0x100000 is added only if the 16-bit format with alpha
  that the device chose is A4R4G4B4 (`sub_603570(16, 1)` returns code 3); the texture of the font is then in
  **A4R4G4B4** (code 3) instead of A8R8G8B8 (code 8), the picture loaded into a surface of this format by D3DX (filter of this
  conversion not read: rounding to the nearest assumed, M). A card limited to textures of 256 removes the texture use
  (case not applicable).
- **Format codes of the engine** (`sub_603030`, `sub_603330`): 3 A4R4G4B4, 4 P8, 5 A1R5G5B5 (X1R5G5B5 read the same), 6
  R5G6B5, 7 R8G8B8, 8 A8R8G8B8, 9 to 13 DXT1 to DXT5, 14 X8R8G8B8, 15 A2R10G10B10, 16 R16F, 17 R32F.
- `HUDTEXTURE.TGA` and the other pictures of the scene are not touched. The menu does not have the key; the DISPLAY presets
  Basic, Normal and High set it to 1 (§5.2).

### 9.12 `ShaderLevel` (H; resolves the M of §1.2)

- The key (`SHADERLEVEL`, field `dword_AAD7B8` of the configuration) becomes at the opening of the device (`sub_48DEA0`) a
  flag: 1 → 4, 2 → 8, 3 → 0x10, **0 or any other value → none**; `sub_608050` (method +0x2B4 of the device) sets
  it; `sub_5EFE50` starts from the capabilities of the card (versions of the vertex and pixel shaders) and **caps** them: 4 → DX7
  only, 8 → at most vs 1.1 / ps 1.x (DX8), 0x10 → at most vs 2.0 / ps 2.0 (DX9); **without a flag, the capabilities of the
  card**: DX9 on any card of today, so 0 (a `Config.ini` without the key) is the same as 3.
- Peculiarity: in windowed mode, with a mode missing from the list (made on the fly, `sub_5E51A0`), the method that sets the flag
  is not called: `ShaderLevel` does not act there (H for the path, not applicable on the PC).

### 9.13 The list of modes and `VideoMode` (H; corrects §8 point 2)

- `sub_5EFFB0`: for the adapter `VideoDriver`, the modes of the formats X1R5G5B5, R5G6B5, A8R8G8B8, X8R8G8B8, in this order
  and in Direct3D's order, kept if width ≥ minimum, height ≥ minimum, width and height ≤ maximum **width**
  (`MinimumVidRes`, `MaximumVidRes`); each entry carries the format **of the desktop** (the variable is set only once,
  before the loop): **one entry per (width, height, refresh rate)**, the order of first appearance (`sub_5E5090` returns −3
  for a duplicate); mark "windowed possible" set only at the addition. Vendor 0x104A: 1024 × 768 at most.
- `VideoGUID`: the identifier of the adapter (`DeviceIdentifier`) written in upper-case hexadecimal in the format
  8-4-4-4-12 (`sub_5EF0C0`), compared as it is.
- On the user's machine (RTX 4090, Windows 11), read with Windows' Direct3D 9 without opening anything: only
  X8R8G8B8 gives modes (144), **126 entries** after the duplicates; the `VideoGUID` of the `Config.ini` is that of
  adapter 0; **`VideoMode=117` = 3440 × 1440 at 100 Hz**.

### 9.14 The cursors of the exe

- The cursor resources 105 to 108 of the player's `rFactor.exe` (resource directory read, nothing copied): 105 in
  32 × 32 with 16 colours, 106 to 108 in 32 × 32 with 256 colours, hot spot (0, 0) for the four. The game takes them through
  `LoadCursor` on its own module (`sub_4A7A40`) when `cursorK.cur` is missing in `OptionsDir` (§9.2): the size is
  that of the system's cursors.

### 9.15 The Bink videos

Research of 15 November 2026 on the copy `p1_pneu/rf.i64` (outputs `bink_01.txt` to `bink_17.txt`), same rules
as the rest of the note (behaviour only). It completes §4.7 and §9.9 and **corrects** §4.7 on the sound of the
menus. The `Bink*` calls are those imported from `binkw32.dll`; the decoding itself (and so the conversion of the colours)
is in this DLL of RAD, which was not read (its conversion was measured as a black box: end of the paragraph).

**The opening** (`sub_5E65F0` → `sub_5E5980`, H). The name is put in capitals and receives `.BIK` if it does not contain it. A
file already open under the same name is **shared** (list `unk_B2539C`, `sub_5E64C0`, reference counter; the
closing `sub_5E65B0` releases only at the last reference). The sound: with flag 2 (the full-screen videos) and a
DirectSound object given, Bink outputs through **Miles's DirectSound** (`AIL_get_DirectSound_info`, `sub_548140`,
`BinkSetSoundSystem(BinkOpenDirectSound, …)`) and opens the video without a flag (the default sound track, the first, M
according to Bink's API); without a DirectSound object (sound cut, other output) or without the flag (the backgrounds of the menus),
**no track** (`BinkSetSoundTrack(0, 0)` and `BINKSNDTRACK`): the video is mute. If `BinkOpen` fails on the path,
the file is looked for in the search folders then the MAS of the engine (`sub_5DE270`), loaded whole into memory and
opened from memory; otherwise "Error locating BINK file".

**One frame** (`sub_5E5CE0(texture, x, y, flags)`, H). If `BinkWait` says that the next frame is not yet due:
with flag 0x40 (backgrounds of the menus) nothing is copied; without it (full-screen videos, flags 0xA0) the current frame
is copied again. If it is due: `BinkDoFrame`, `BinkNextFrame`, a frame counter goes to (n + 1) modulo the number
of frames (Bink comes back by itself to the first after the last). The copy: the format of the texture gives Bink's
(code 8 A8R8G8B8 → surface 5, 32 bits with alpha; 5 → 9, 6 → 10, 7 → 1, 14 → 3), the whole frame
(`BinkCopyToBuffer` with 0x80000000, full screen) or only the changed rectangles (`BinkGetRects`,
`BinkCopyToBufferRect`, backgrounds of the menus). The function returns 1 when the counter has come back to 0, that is **just after
the decoding of the last frame**. **The rate is that of the video, in real time** (`BinkWait`); at most one frame
decoded per call, none skipped by the game (if the display is slower than the video, the video slows down; what
`binkw32.dll` does on its side is not read, M).

**The full-screen playback** (`sub_48F2E0(path, key, looping, presses)`, arguments read in the disassembly, H). All the
calls found pass the key 133 ("any key"), 0 (no loop) and 1 press.
- **Without a file** (opening failed on the path, then on the same path prefixed with the field +0xC0 of the configuration,
  empty by default: the same trial): the function returns 0 at once: **nothing**, neither cursor, nor music, nor fade, nor waiting.
- Otherwise: cursor hidden (`ShowCursor(false)` until negative, `sub_4A5CD0`); the **music** (the stream of `dword_AEE0AC`,
  that of the menus, at the volume `Music Volume`) **paused if it was playing** (`sub_54A3D0`, `sub_54A3F0`) and resumed at the
  end (`sub_54A420`); the rest of the sound is not touched (§4.7 said "sound of the menus suspended": corrected). The texture
  (`sub_510640`): side = the larger of the two dimensions, passed to the device that can adjust it (method +312, M:
  power of two or allowed size), format A8R8G8B8 ("ABUF"); a quad covering the **area of the interface**
  (Xz − 0.5, Yz − 0.5 to Xz + Wz − 0.5, Yz + Hz − 0.5), texture coordinates (0, 0) to (width / side, height / side):
  stretched without keeping the proportions. The texture is filled with black and presented once before the first frame.
  Volume of the video's sound: **`SoundFX Volume`** of the PLR (`flt_753F7C`, base of the PLR + 0x1990 + 0x14) × 32,768
  (`BinkSetVolume`, track 0; set only if the value is in [0; 1]).
- **The loop**: one frame (`sub_5E5CE0`); as long as it does not return 1: drawing and presentation through the limiter
  (`sub_510580`, §9.9), reading of the inputs (`sub_4A80B0`), test of the key, one round of the message loop
  (`sub_466D30`, sleep of §9.6), then the next frame. The display therefore runs as fast as the
  limiter and the sync allow, the video advances at its own pace.
- **Skipping** (key 133): at each round, if the keyboard is present (`dword_AB1CC0` bit 0) and the counter of the keys
  pressed down is positive (`dword_AB26CC`), a press is counted; at the first, one more reading of the inputs and the exit.
  **Only the keyboard** skips the video (neither the mouse, nor a pad; another value of the key would read the state of a
  command of the game, `byte_AB3A10`, not used). A key still held at the start of the next video skips it too
  (M: the counter is that of the keys pressed down).
- **The end**: when the last frame has just been decoded, the loop stops **without presenting it** (the last frame
  is not seen, M: order read in the disassembly); with "looping" and without a press, it restarts from the first. Then
  fade identity → black 0.25 s, black texture presented twice, fade black → identity 0.25 s (fades of §9.9: nothing
  in windowed mode), closing, release of the texture, resumption of the music. The cursor is not given back here (the menus
  show it again, §9.3).

**The introduction** (`sub_510150`, H). The first reading of the OSC (`byte_73E108`, 1 at the start, set to 0 afterwards), without
looking at `Play Movies`: `MovieDir` + `ISILogo.bik`; then `MovieDir` + the name of the file of the current rFm (`String2`, for
example `SRGrandPrix05.rfm`) without its extension + `.bik`; **only if that one did not play**, `MovieDir` +
`PreGame.bik`; then `LegalNotice.jpg` 0.1 s (§9.9). `MovieDir` is `MovieFiles\` by default (`Config.ini`); at the
loading of a rFm, `Config.ini` is read again then the keys of the rFm's block `ConfigOverrides` replace it (`sub_4654D0`,
`sub_493BA0`, H): with RallyWorld (`MovieDir=MOVIEFILES\RW\`, folder missing here) no video plays. The current rFm
is that of the profile loaded before the first reading of the OSC (M: same path as the `OptionsDir` of the legal screen,
§9.9). Here: `ISILogo.bik` (600 × 450, 30 fps, 172 frames, sound) then `PreGame.bik` (512 × 384, 30 fps, 1,033 frames,
sound); no `MovieFiles\<rFm>.bik`.

**The championship videos** (`dword_755900` = `Play Movies`, base of the PLR + 0x3314 + 0x14; `dword_755B88` = game
mode, 4 championship; `*dword_9C814C` = session type, 7 the race; all the paths = `MovieDir` + the name, played as
above; H unless stated):
- **After a championship race** (`sub_4BDA30`, at the return from the race session in mode 4, and the page actions
  `sub_4C18B0`, `sub_4D91B0` that then leads to `CH_POSTRACEDRIVERSTANDINGS`), in this order: `winRace.bik` if the
  player finished **first** (place = field +15648 of his car, the one of the display "P/N" of the HUD, `sub_4B6F00`) and
  `Play Movies` (`sub_4BCBC0`); the results are carried to the season; if the season is **finished** (state 3,
  `sub_46F690`) and the player is **first of the drivers' standings** (field +45328 of his entry at 0, M on the
  meaning), the count of his titles increases and `windrivers.bik` plays (`Play Movies`); then `winconstructors.bik`
  (`sub_4BCD20`, also the action `sub_4C18F0`) if the season is finished and the player's team is **first of the
  constructors** (1 + the number of teams that have more points, `sub_46E670`: a tie counts as first) and `Play
  Movies`; finally the next race of the season is chosen (`sub_4BD900`) and `sub_4BCDD0` plays `MovieDir` + **the
  last element of the path of the chosen track** + `.bik` if a track is chosen and `Play Movies` (the path is that
  of the entry of the list of tracks, field 0; whether it keeps the extension of the GDB is not established, B).
- **The same track video** when the championship is resumed on its track (`sub_4D8710` → `sub_4BD8B0`, mode 4, before the
  page `CH_RESUME`).
- **`Championship.bik`**: (a) at each departure from the menus towards the track (`sub_4EF050` state 2 → `sub_4BC3B0`) in mode 4,
  race session, with `Play Movies` (M: "each" departure, including from the monitor); (b) by a page
  action (`sub_4C1900`, table `0x6CBF3C`, button not identified, B), after the track video, if the season is finished,
  **without looking at `Play Movies`**, then the page `CHAMPIONSHIP MAIN`.
- None of these videos is installed here (`MovieFiles` has only the introduction).
- **`APP_Button_FullScreenBink`** (read again on 16 November 2026, copy `p2_4`, H): index 135 of the table of the names of the
  factory (`off_73C5F0`, case-insensitive comparison, the value of the `switch` is the index), constructor `sub_4EDB50`, table of
  methods `off_6CBF58` whose entry +0x98 is `sub_4C1990`: at the click, `MovieDir` + the field +184 of the widget, which is its
  **`Caption1`** (the same field gives the file of `Generic_BinkAnimation`, `sub_506810`), played by `sub_48F2E0` (key
  133, without a loop, 1 press), **without looking at `Play Movies`**. The "second caption" written above was wrong.
  `sub_4C3350` does the same for another class (table `off_6CDA..`, not named). The installed OSC has none of these
  buttons.

**The animated backgrounds** (H unless stated; widgets of the OSC whose class inherits from `Generic_BinkAnimation`, constructor
`sub_509450`, destructor `sub_508020`):
- **The file**: `APP_Picture_TeamThemeMainBink` (`sub_4C71F0`, loading `sub_4C7220`): `GamesDir` (`RFM\` by
  default) + the name of the current rFm without extension + `.bik`, **whatever its `Caption1`** (`RFM\ANY_DEV_ONLY.bik` in
  the OSC); `APP_Picture_TeamThemeLogoBink` (`sub_4C7060`, `sub_4C7090`): `RFM\<rFm>_logo.bik`;
  `APP_Picture_TeamColoredBink` (`sub_4C5CD0`) and `Generic_BinkAnimation` (`sub_506810`): the `Caption1`. The name of the
  classes follows the factory's table (`off_73C5F0`, jumps `jpt_4F01B3` read one by one; `Generic_*` through `sub_50E310`).
- **Where it is looked for** (`sub_506810`): the path as it is (game folder, then the engine's search); otherwise
  `OptionsAnim` (`UIData\Movies\` by default) + the path; **otherwise nothing**: the widget has no picture and draws nothing
  (M: no fallback to the `<rFm>.tga`). Here: `rFm\SRGrandPrix05.bik` and `rFm\OWChallenge06.bik` (800 × 336, 15 fps, 200
  and 171 frames, without sound); the other series (NSCRS06, AE86CLUB, Panoz, Lienz2006, RALLYWORLD4…) have none:
  empty banner. The `demobink.bik` of `DEMO_PAGE` (page of the trial version) is not installed. The `main.bik`,
  `logo.bik`, `ffo.bik` of `UIData\movies` are named neither by the exe nor by the installed OSC. (reviewed on 15 November 2026: the only `.bik` strings of `rFactor.exe` are `ISILogo.bik`, `PreGame.bik`, `Championship.bik`, `winRace.bik`, `windrivers.bik`, `winconstructors.bik`, `_logo.bik` and the extension; the OSC of `UIDATA\RALLYWORLD4.0_UIData\`, which RallyWorld takes through its `OptionsDir`, is the same file, byte for byte; its only Bink widgets are the 54 `APP_PICTURE_TEAMTHEMEMAINBINK` and the `GENERIC_BINKANIMATION` of `DEMO_PAGE`, H). They therefore play only with an OSC one of whose Bink widgets names them in its `Caption1` (then also looked for under `OptionsAnim`).
- **Opening and life**: lazy loading at the first drawing of the widget after its creation (flag +120 → method
  +0xA0, `sub_506D70`); loaded again when the current rFm changes (`sub_4C7160`, `sub_505640`); closed at the destruction of the
  widget. Opened **without sound**; at the opening, `BinkGoto` to the first frame. All the widgets of the same file share
  a single decoder (shared opening above): with two visible banners, the first updated after the due time
  takes the frame (M).
- **Drawing**: a picture of the widget whose surface takes the size of the video when it is opened ("binkASurf",
  `sub_5062B0`, `sub_515950`): **the whole video at its own size in the menus' units, from the gizmo's position**, whatever
  its `Width_Height`. Corrected on 21 November 2026 from a capture of the real game (OWChallenge06, French, VEHICLE_PAGE):
  the 800 × 336 banner covers the whole top of the page (x 0 to 800, y 0 to 336, under the left panel and the top bar)
  where the gizmo says 515 × 147 at (0, 0); the earlier reading ("stretched over the rectangle of the gizmo") was wrong.
  M on the path from the surface's size to the drawn quad (`sub_506D70` bounds the frame by the texture's size), H on the
  observation.
- **Animation** (`sub_505640`, each frame of the menus): if `UI Background Animation` = 0 (`dword_7550E8`, base of the PLR +
  0x2AFC + 0x14), or if the second caption (`Caption2`) is "no" or "off" (case-insensitive): **the first frame** is
  decoded and copied once (`sub_5E6250`, `BinkGoto` 1) and stays. Otherwise: a pause time (the first number of
  `Caption2`, in seconds; 0 without `Caption2`, the case of the installed OSC) counts down with the time of the frame; at 0, one
  frame at the pace of the video (`BinkWait`, flag 0x40, changed rectangles); when the last one has just been decoded, the
  pause restarts: **the video loops**, endlessly, with this pause between two rounds (without a pause here).
- `APP_PICTURE_GAMEICONDISPLAY` and `APP_PICTURE_GAMEEXAMPLEDISPLAY` (`sub_4C6870`) open **no** video:
  `GamesDir` + rFm + `.tga` or `_logo.tga`; the `Caption1` in `.bik` of the OSC is ignored.

**Other uses: `.BIK` textures of the materials** (read again on 16 November 2026, copy `p2_4`, H unless stated). A material
stage whose texture name contains `.BIK` is a video (map type 7, `sub_5E7FD0` → `sub_5D1B20`): the video
is opened **without sound** by the shared opening above (`sub_5E5980`, flags 0: so also looked for in the MAS if
the path fails); its texture has the size of the video (`sub_5D0D80(…, width, height, format 0, 4, 4, 0)`), **format 0 =
that of the display mode** (`sub_5CCB60` takes the field +0x2500 of the device, set by `sub_5E51A0` with the mode: X8R8G8B8
on a 32-bit desktop, §9.13), so copied by Bink into surface 3 (32 bits without alpha; R5G6B5 → surface 10 in 16 bits).
Each time a drawing takes the map (`sub_5D1350`) and **only if `Play Movies`** (`byte_B248E7`), `sub_5E6030(…, 0)`:
if `BinkWait` says the next frame is due, `BinkDoFrame`, `BinkNextFrame` (Bink restarts from the first after the last: the
video loops), then the changed rectangles copied into the texture (`BinkGetRects`, `BinkCopyToBufferRect`); otherwise nothing
new. A texture that nothing draws stays on its frame. Installed: `JACKSON_JUMBO.BIK` (256 × 256, 15 fps, 210
frames, in a MAS of Jacksonville) and the `chrono.bik` of RallyWorld (256 × 64, 1 fps, 30 frames).

**Search for a missing file** (`sub_5E5980` → `sub_5DE270`, H): when `BinkOpen` fails on the path, the name is
looked for by the engine (search folders, then the open MAS, by the base name of the file, `sub_5CF9B0`), read whole
into memory and opened from memory (`BINKFROMMEMORY`); otherwise "Error locating BINK file". In the menus, the open MAS
are the `Source_MAS` of the OSC.

**RAD's colour conversion** (16 November 2026, black box, H for the installed videos). The `binkw32.dll` (1.8f)
of the installation loaded by a 32-bit tool (`BinkOpen`, `BinkDoFrame`, `BinkCopyToBuffer`, nothing written in
the installation), its frames compared with the planes that FFmpeg decodes from the same frames:
- the planes Y, Cb, Cr of FFmpeg are those of the DLL (surface 15), to the byte; each pixel takes the Cb and the Cr of its
  2 × 2 block (no interpolation);
- the rule, in sixteenths of a level: l = floor(Y × 19,081 / 1,024); cr = 13 (Cr − 128), minus 1 below 128 (the floor
  of 13.0078125 (Cr − 128)); cb = 6.5 (Cb − 128) rounded away from 0; R = (l + 2 cr − 302) >> 4, G = (l − cb − cr − 282) >> 4,
  B = (l + 5 cb − 307) >> 4, each shift by floor then bounded to 0..255. Found by constraints of differences on
  the tables (R additive from 3 bits of fraction, B from 4), then checked: 7.9 million pixels of seven videos (ISILogo,
  PreGame, the two banners of the rFm, `main` and `logo` of `UIData\Movies`, a `chrono` of RallyWorld) and 27 control
  frames never seen by the fitting (including `ffo.bik`, of odd height): **0 pixels different**. Cb seen from 21 to 183, Cr
  from 67 to 229: beyond, same rule assumed (no saturation possible, the sums fit on 16 bits);
- the **alpha** of surface 5 (A8R8G8B8, full screen and backgrounds of the menus) is 0 for a video without alpha; the game draws
  these two quads as a polygon of type 16 (`sub_5CAEC0(16, 3136)`, `sub_515060` with 0), the full screen with a vertex colour
  of alpha 0 too: the alpha therefore plays no role there (otherwise nothing would be seen). The texture of a material video
  is without alpha (X8R8G8B8).

## Appendix: landmarks

| Landmark | Role |
|---|---|
| `sub_495250` | reading of `Config.ini`; creates the default file if it is missing |
| `sub_4941E0` | writing of `Config.ini` (only at the creation) |
| `sub_493780` | defaults of the configuration (base `dword_AAD678`) |
| `sub_48E5E0` | opening of the video ("VidMan::Enter"): GUID, index, launcher, window, area, device |
| `sub_48DFA0` | area of the interface (Wz `dword_9D5C24`, Hz `9D5C28`, Xz `9D5C2C`, Yz `9D5C30`; screen `9D5C10`/`9D5C14`) |
| `sub_48DEA0` | parameters of the device (windowed, sync, `FSAA`, `ShaderLevel`) |
| `sub_493EF0` | `FSAA` → mask |
| `sub_5EFFB0`, `sub_5EF150`, `sub_5E5090` | enumeration of the modes and of the anti-aliasing, addition of a mode |
| `sub_5F0830` | creation or reset of the Direct3D 9 device (presentation parameters) |
| `sub_5F2450` | depth buffer (D32, D24X8, D16) |
| `sub_5FF150` | presentation, loss and reset of the device, gamma fade in progress |
| `sub_604420`, `sub_4968D0`, `sub_4964C0` | fades of the gamma ramp, tables |
| `sub_466A00`, `sub_4664B0` | window, messages (focus, mouse, system menu) |
| `sub_4661E0` | entry of the program (`+fullproc`, `+highprio`) |
| `sub_4900B0` | "VidMan::Init" at the loading of a scene (`Texture Detail`, `MIP Mapping`, `Compressed Textures`, `Play Movies`) |
| `sub_48F620`, `sub_48F070` | end of the frame (`Texture Filter`, limiter, presentation, time) |
| `sub_5CBB10` | horizontal field deduced from the ratio of the view |
| `sub_4379A0`, `sub_4BB500` | side views (`SubViews`), clearings of the bands |
| `sub_4C5940`, `sub_511F60`, `sub_511EC0` | menus: mapping 800 × 600 → screen, text and measurement |
| `sub_511250`, `sub_4A7AE0`, `sub_4A5CF0` | mouse: window → [0; 2] → 800 × 600 of the area |
| `sub_4A7A40`, `sub_4A5B50`, `sub_4A5C70`, `sub_4A5D50` | cursors, capture |
| `sub_510150`, `sub_48F2E0`, `sub_510640`, `sub_48E140` | introduction, Bink playback, video quad, legal screen |
| `sub_4371A0` | replay bands, logo |
| `sub_458600`, `sub_4DACA0` | DISPLAY preset |
| `sub_48D840`, `sub_48D990` | frame counter |
| `dword_7525D8` | base of the keys of the PLR (value = base + offset + 0x14) |
| `sub_433340` | float → integer by the x87 instruction (current rounding mode): corners of the gauges (§9.1) |
| `sub_515180`, `sub_515330`, `sub_506210` | pictures of the menus: origin and size as floats, without rounding (§9.1) |
| `sub_5BDC80`, `sub_5BD950`, `sub_5E3FF0`, `sub_5E2980`, `sub_5E2E70` | text of the menus: starting point, justification, advance of the glyphs, measurement (§9.1) |
| `sub_512DD0`, `sub_5130A0`, `sub_5125B0` | box of four lines, drag-and-drop icon, tooltips (§9.1) |
| `sub_5113F0`, `sub_4654D0`, `sub_4E21F0`, `sub_4BFDB0` | shape of the cursor (1 = wait during a loading) (§9.2) |
| `sub_4A5CB0`, `sub_4A5CD0`, `sub_4EF050`, `sub_4BC9E0`, `sub_4BC7C0`, `sub_4BC3B0`, `sub_43B8E0`, `sub_4D26F0`, `sub_4BBA80` | visibility of the cursor (§9.3) |
| `sub_4BD440` | in the car: Esc, box `Exit Confirmation` (`dword_755BC4`), pause, cursor (§9.3) |
| `sub_5112C0`, `sub_514260` | mouse events of the menus (wheel, buttons, double click) (§9.4) |
| `sub_504EA0`, `sub_504EC0`, `sub_5021C0`, `sub_4FE5D0`, `sub_501120`, `sub_5011A0` | scrolling with the wheel: lists, scroll boxes (§9.4) |
| `off_6D0990` | base virtual table of the widgets (+0x4C/+0x50 right button, +0x64/+0x68 wheel) (§9.4) |
| `sub_5C3C80` | sky and light at each frame; counter `Sky Update Frames` (bit 0x200 of the sun) (§9.5) |
| `sub_436D90` | `Shadow Updates` passed to the engine, 0xFFFF at the first frame of the scene (§9.5) |
| `sub_548890`, `sub_548900` (`off_6E0478`) | pause and resumption of the sound system (§9.6) |
| `sub_466D30` | message loop, sleep `Active Sleep Time` / `Inactive Sleep Time` (§9.6) |
| `sub_5E47E0`, `sub_5E45A0` | timers of the engine (only the limiter reads channel 1) (§9.7) |
| `dword_AB9220`, `off_6CABD4`, `off_6D0990` | manager of the menus, its class, the base class of the widgets (§9.8) |
| `sub_512CD0`, `sub_510FE0`, `sub_5119E0`, `sub_512040`, `sub_512C00` | widget under the cursor, keyboard focus, click of a target, keys of the page (`EnterTarget`, `EscTarget`) (§9.8) |
| `sub_50D820`, `sub_4FCDF0`, `sub_4FCE20` | reading of the `Actions` (`CLICK`, `RELEASE`, `FOCUS`, `LOSTFOCUS`), execution of the actions `Click` and `Release` (§9.8.2) |
| `sub_4FD700`, `sub_4FD740`, `sub_4FD7C0`, `sub_4FD820` | button: press, release on the button, enter, leave (§9.8.2) |
| `sub_5053D0`, `sub_4FE780`, `sub_4FE7C0`, `sub_504F00`, `sub_504F40`, `sub_4FE610`, `sub_4FE8D0` | list: press (arrows, track, thumb, line), release, held (thumb, repeat after 0.25 s), pages, thumb → scrolling, hover of the lines (§9.8.3) |
| `sub_501900`, `sub_5019D0`, `sub_502120`, `sub_5021A0`, `sub_4FDDB0`, `sub_500350` | check box; slider: press, held, release, arrows of the keyboard (§9.8.4, §9.8.5) |
| `sub_509270`, `sub_4FF7A0`, `sub_4FF920`, `sub_4FF6B0`, `sub_4E8B00` | spinner: construction, press, release, repeat (0.85 s then 0.05 s), list of the profile with the step at the release (§9.8.6) |
| `sub_509CB0`, `sub_4FEF20`, `sub_502C10`, `sub_501D10`, `sub_5124E0`, `sub_4CEAD0` | tabs at the release, entry box (press, keys including Tab), bouncer, frame counter of Ctrl+F, only double click (§9.8) |
| `sub_4BFD60`, `sub_4BFD70`, `sub_4BFD80`, `sub_4E21F0`, `sub_4CD250`, `sub_4D5F70`, `sub_4BFC80`, `sub_4BFD20` | showroom: left and right drag, frame, rotation, camera, starting values (§9.8.10) |
| `sub_4F0170`, `off_73C5F0`, `sub_4EA3E0`, `sub_4EA730`, `sub_4C50A0`, `sub_4D3950`, `sub_503730`, `sub_503A40`, `sub_500FA0`, `sub_501120`, `sub_5011A0`, `sub_503D50`, `sub_5095A0` | factory of the widgets, trees (vehicles, upgrades: scroll boxes; circuits: list), scroll box (§9.8.11) |
| `sub_4FCD60`, `sub_4FCD90`, `sub_506130` | lists `Focus` / `LostFocus`: stored, released, never run (§9.8.12) |
| `sub_513ED0`, `sub_5125B0`, `sub_4FC8E0` | floating tooltip: creation (font of `UIfont.MAS`), drawing, style defaults (§9.8.13) |
| `sub_4A5920`, `sub_4A57F0`, `sub_4A6B70`, `sub_514260`, `sub_4B0C20`, `sub_4AE090`, `sub_4FEBF0`, `sub_513D00` | keyboard queue, modes (entry, page), routing, character and tables of the languages, filter of the boxes, `SystemFont` (§9.8.14) |
| `sub_4FD2C0`, `sub_4FD4C0`, `sub_515F80`, `sub_4FCEF0`, `sub_50DC20` | images and caption of a button per state, frames, sub-images (`AnimDelta`, `AnimRule`) (§9.8.15) |
| `sub_4BB8D0`, `sub_4BB770`, `sub_4BBBB0`, `sub_4BC010`, `sub_4BBF70` | Esc box in the car: choice with the mouse, line under the pointer, shape, drawing (§9.8.16) |
| `sub_48F070`, `sub_5E4EE0`, `sub_510580`, `sub_510610`, `sub_510E20` | the only presentation (after the limiter) and its callers outside the loop (§9.9) |
| `sub_48FC10` | loading bar: `Loading Bar Color`, picture, limiter, message loop (§9.9) |
| `sub_48E140`, `sub_510150`, `sub_510C10` | still pictures of the start (`LegalNotice.jpg` 0.1 s, `Gametitle.jpg`), fade (§9.9) |
| `sub_4968D0`, `sub_496890`, `sub_604420`, `sub_48F2E0` | fades of the gamma ramp, end of the videos (§9.9) |
| `sub_4379A0`, `sub_5CBE60`, `sub_5CB830`, `sub_5C8CF0` | `SubViews=2`: side views, their matrix, its recomputation (§9.10) |
| `sub_516600`, `sub_5F2A70`, `sub_5E39C0`, `sub_603570`, `sub_603030`, `sub_603330`, `dword_75510C` | `Low Detail UI`: DXT1/DXT5 pictures, A4R4G4B4 fonts, format codes (§9.11) |
| `sub_48DEA0`, `sub_608050`, `sub_5EFE50`, `dword_AAD7B8` | `ShaderLevel`: flags, cap of the card's capabilities (§9.12) |
| `sub_5EFFB0`, `sub_5E5090`, `sub_5EF0C0` | list of the modes, duplicates, identifier of the adapter (§9.13) |
| `sub_5E65F0`, `sub_5E5980`, `sub_5E64C0`, `sub_5E65B0`, `sub_5DE270` | Bink opening (Miles's DirectSound sound or none, sharing by name, search, memory), closing (§9.15) |
| `sub_5E5CE0`, `sub_5E6250`, `sub_5E5C20`, `sub_5E5C50` | one frame (`BinkWait`, 32-bit copy), given frame, back to the first, volume (§9.15) |
| `sub_48F2E0`, `sub_510640`, `sub_5105C0`, `sub_54A3D0`, `sub_54A3F0`, `sub_54A420` | full-screen playback: key, loop, texture and quad, music paused (§9.15) |
| `flt_753F7C`, `dword_755900`, `dword_7550E8`, `dword_AAD6E0`, `dword_AAD680`, `dword_AAD698` | `SoundFX Volume`, `Play Movies`, `UI Background Animation`, `MovieDir`, `GamesDir`, `OptionsAnim` (§9.15) |
| `sub_4BDA30`, `sub_4BCBC0`, `sub_4BCD20`, `sub_4BCDD0`, `sub_4BD900`, `sub_4BD8B0`, `sub_4BC3B0`, `sub_4C1900` | championship videos: race won, titles, track, `Championship.bik` (§9.15) |
| `sub_509450`, `sub_508020`, `sub_506810`, `sub_505640`, `sub_4DED90`, `sub_4C71F0`, `sub_4C7220`, `sub_4C7060`, `sub_4C7090`, `sub_4C5CD0`, `sub_4C7160` | animated backgrounds: classes, file, loading, animation, still frame (§9.15) |
| `sub_5E7FD0` | material texture in `.BIK` (§9.15) |
