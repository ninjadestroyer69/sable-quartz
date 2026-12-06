# Clean-room specification — Inputs of the PC (pads, steering wheels, pedal sets, keyboard, mouse) and DirectInput force feedback (rFactor 1)

14 November 2026. Behaviour note for step D of the PC version (`rfpc`) and for the common code (`game`). Read in the exe 1.255 (working copy `p1_frmot/rf.i64`, never the master; outputs `p1_frmot/e1.txt` to `e61.txt`), in the shipped files read-only (`UserData/Controller/*.ini`, `UserData/xfg/Controller.ini`, `UserData/xfg/xfg.PLR`, the TDF and HDV files of `GameData`) and in the port read-only (`platforms/pc/src/platform/plat_pc_input.c`, `game/controls.c`, `plat.h`, `docs/PORTING_PC.md`). The `sub_XXXXXX`, `dword_/byte_/flt_XXXXXX` and displacements are **search landmarks**; no code of the exe is reproduced.

Confidence: **H** = read in the exe or a file; **M** = deduced (use, cross-check); the rest is in §9.

Neighbouring notes, read first and **not repeated** (they are referred to):
- `spec_commandes.md`: §1 (lists, bindings, read modes, fixed keys, readers of the commands), §16 (Reset Force Feedback), §17 (keys of the controller file that are not commands, defaults and bounds);
- `spec_reglages.md` part B: axis curve `Center` / `Dead Zone` / `Sensitivity` (B.2), sampling thread and analogue filter (B.3), ramps `Keyboard …` (B.4), steering lock L(v), φ(v), aids, rack (B.5);
- `spec_pneu_joueur.md` (g = grip fraction in wheel+0x15C, final lateral force in wheel+0x16C), `spec_multicorps.md` §9.2 (rack) and §9.3 (rack force; §9.2 alone before 22 November 2026), `spec_collisions_joueur.md` (hit force F = 40·J·e), `spec_cameras.md` §3.8 and `spec_commandes.md` §10.4 (free view with the mouse);
- `spec_steer.md` concerns only the AI's steering: nothing here depends on it.

Landmarks: object of the inputs (`unk_AB1A40`, journal "HWInput::…", source `hwinput.cpp`); its keyboard at +8 (`unk_AB1A48`); its three pads at +0xD88, +0x1198, +0x15A8 (`unk_AB27C8`, `unk_AB2BD8`, `unk_AB2FE8`); the binding table at +0x1FB4 (`unk_AB39F4`); the force feedback object at +0x19B8 (`unk_AB33F8`); the mouse `unk_AB2700`; the controller file `unk_AAE2D8` (value of a key at +20 of its object).

---

## 0. What to remember

1. **The pair `(a, b)` of the controller file is not `(device, code)`**: `a` is the **type** (0 = keyboard, 1 = pad) and **the code b alone designates the pad and the element**. The game's three pads have interleaved code ranges (§2.3): for example 1 to 12 = half-axes of pad 1, 30 to 41 = those of pad 2, 110 to 121 = those of pad 3; 58 to 69 = buttons 18 to 29 of pad 1; 102 to 105 = its sliders. §6.7 of `PORTING_PC.md` ("1… = device number") is to be corrected.
2. **Codes to establish, established**: sliders (102–105, 106–109, 154–157), codes 58 to 63 of the G27 (= buttons 18 to 23 of pad 1), 102 / 103 / 105 (slider 0 + / −, slider 1 −), hats (4 per pad, 16 codes each), buttons beyond 17 (codes 58–69 then 158–160 for pad 1). **At most 3 pads, 32 buttons, 4 hats, 8 axes** each (simple DirectInput "joystick" format).
3. **The pads are identified by their rank in the DirectInput enumeration** (game controllers plugged in), nothing else: neither name nor GUID in the file. A missing pad reads 0; a pad lost in the game keeps its last values and the game tries to take it back every 3 s. **No hot plugging**: the devices are enumerated again at the start, at the entry into a session after a change of the force feedback settings, and at the start button if a G27 is present (§6).
4. **Keyboard**: DirectInput, DIK position codes; modes 0 / 1 / 2 (one press, repeat **0.5 s then every 0.1 s**, hold) established **H** (resolves uncertainty 1 of `spec_commandes.md`). **Mouse**: Windows messages only, for the interface and the free view; **no driving with the mouse**.
5. **Capture of a command** (commands page): an axis is taken when it moves by more than **0.35 of its travel**; the capture **alone sets `Center`** (0, 0.5 or 1): it is the calibration of the separate pedals (resolves uncertainty 6 of `spec_reglages.md`). Esc **unbinds** the command; overwriting a binding already taken **unbinds the other command**.
6. **Force feedback**: 10 DirectInput effects at most (steering in a periodic effect whose **offset** carries the force, friction, damper, springs per pad, engine and brake vibrations, hit, kerb). The steering force comes from the **mean over 4 physics steps of the lateral forces of the two front tyres**, multiplied by `SteeringFFBMult` of the HDV and shaped by the grip (§5.5); the rack force (`spec_multicorps.md` §9.3; corrected on 22 November 2026, this cited §9.2) is **not** used. Update **once per frame**, on the main thread.
7. **`FFB Device Type` cuts nothing**: only `FFB Effects Level` = 0 prevents the creation of the effects (and leaves the driver's automatic centring in place). With `FFB steer force exponent` = 0 or `input max` = 0, the steering effect is not created at all.
8. **SDL3** reproduces all the effects (periodic, constant, friction, damper, spring, gain, centring, pause) with small losses (periods in ms, gain in %). It **does not allow** knowing which DirectInput axis (X, Y, Z, RX, RY, RZ, sliders) is an SDL axis, nor the DirectInput enumeration order, nor the LEDs of the G27: these three points need a direct DirectInput call (§7.4).

---

## 1. The input subsystem

### 1.1 Creation (H, `sub_4B3FB0` "HWInput::Setup", `sub_4A8140`, `sub_4B3D70`, `sub_4A7900`)

- **DirectInput 8** (version 0x800); no DirectInput mouse device (the enumeration of the mouse class is ignored).
- **Keyboard**: "system keyboard" device, standard keyboard format (256 keys). Cooperative level taken from `Keyboard Flags` (§4.1). On failure, the game tries again by swapping foreground and background.
- **Pads**: enumeration of the **game controllers plugged in** ("game controller" class, attached devices only), in the order DirectInput gives. The first three become **pads 1, 2, 3**; the following ones are ignored. For each:
  - simple DirectInput "joystick" format: X, Y, Z, RX, RY, RZ, two sliders, **4 hats, 32 buttons** (not the extended format with 128 buttons);
  - cooperation **exclusive, in the background** (needed by the force feedback);
  - DirectInput dead zone set to **0 for the whole device**; the saturation and the range are not touched;
  - capabilities read: number of buttons, of hats, "force feedback" flag; axis constants computed (§3.1) if the device says it is attached;
  - if the product name contains "Logitech G27", an "LEDs" object is created (§5.10).
- Exact order at the start: opening of the three pads, **closing of the three, reopening of the three**, then bindings. The double pass has no visible effect (M: a workaround for a driver).
- The values of the axis constants before the reading of the file (dead zone 0.05, sensitivity 1) are replaced at once (`spec_reglages.md` B.2.1).

### 1.2 Reading (H)

| Reading | What | When, where |
|---|---|---|
| `sub_4A80B0` | keyboard (with the real time of the frame, for the repeat) then pads 1, 2, 3: Poll + state, then element tables (§2) | once per frame, main thread: loop of the menus (`sub_48F2E0`) and session in real time (`sub_4B3BB0` called by `sub_463F90`) |
| `sub_4B0DA0` | the 133 bindings (value and "pressed"), filter, plugins | just after, same frame (`spec_commandes.md` §1.4) |
| thread `StartAddress` (if `Fixed Rate Inputs` = 1) | pads alone, then **19 bindings** sampled in the ring of 16 cells | every ~9 ms (never less than 6.75 ms after the previous sample); `spec_reglages.md` B.3.1 |

The 19 bindings of the thread are the internal numbers **0 to 7** (pedals, steering, paddles, Neutral, Clutch), **17, 18** (TC Override, Launch Control), **32 to 39** (direct gears) and **46** (handbrake): exactly those that the physics step reads (`spec_commandes.md` §1.4). A single mutex protects the devices, the tables and the effects between this thread and the main thread.

### 1.3 Lost device, missing device (H, `sub_4A5F70`, `sub_4A5920`, `sub_4A7CE0`)

- **Pad**: if the reading answers "input lost" or "not acquired", the game tries a new acquisition **at most every 3 s** (one timer common to the three pads, on the game clock), then reads again. As long as the reading fails, **the values stay those of the last successful reading**: a steering wheel unplugged while steering stays turned, a button held stays held.
- **Keyboard**: new acquisition at once at each failure. The keyboard is read only when the window has the **focus** (flag set and removed by the messages "focus received / lost"); without the focus, no key is seen.
- **Missing pad** (fewer than three plugged in): its slot stays empty; its elements read **0** (not pressed, half-axes zero). A binding to it is kept in the file.

### 1.4 Identity of a device (H)

- The controller file keeps **no identity** of a device: a pair designates "the pad of rank n in the enumeration". Plugging the devices in another order changes the meaning of the bindings.
- The **product name** of each pad serves only:
  - in the list `Basic Controls` of the options: "Custom", "Keyboard", then the name of pad 1 (or "Controller 1") and that of pad 2 (or "Controller 2") (`sub_4E4630`); choosing a name loads the file `<ControllerDir><name>.ini` if it exists, otherwise applies the generic preset 2 or 3 (§2.7); a name that starts with "Logitech G27 Racing Wheel" loads `LogitechG27.ini` and sets `Basic Controls` to 2 (`sub_4E4690`);
  - at the **creation of a profile**: if pad 1 is called "Logitech G25 Racing Wheel…" or "Logitech G27 Racing Wheel…", the new profile receives `LogitechG25.ini` or `LogitechG27.ini` (`sub_45C600`).
- `ControllerDir` (of `Config.ini`, default `UserData\Controller\`) is the folder of the presets; the player's file is the one that `Current Control File` of the PLR names, in the player's folder (`spec_reglages.md` B.7).

---

## 2. Complete coding of the pairs

### 2.1 The first number is a type (H, `sub_4A6680`, `sub_4A6500`, `sub_4A6450`)

- **0**: key of the keyboard; b = DIK code of the key's position (names of a QWERTY keyboard). **89** = no key ("unbound" value).
- **1**: element of a pad; **b chooses the pad and the element** (§2.3).
- Any other value: the command is bound to nothing.
- Resolution of a pair of type 1: the game looks for b first in the **button** tables of pads 1, 2, 3, then in their **hat** tables, then in their **axis** tables. A code not found leaves the binding on key 89 (nothing).

### 2.2 Keyboard (H)

- Codes 1 to 255 = DIK. The names displayed come from two tables of the game (codes 0 to 89, and 128 to 215); a code outside these tables has no name (and cannot be captured).
- Keys **refused at the capture** ("Reserved Key"): Caps Lock (58), Num Lock (69), Scroll Lock (70), Print Screen (183), Pause (197). **Esc (1)** is not a bindable key: it ends the capture by unbinding (§2.9).

### 2.3 Pads: table of the codes (H, `sub_4A4CD0`; names displayed by `sub_4A6EB0`)

| Element | Pad 1 | Pad 2 | Pad 3 |
|---|---|---|---|
| X+ / X− | 1 / 2 | 30 / 31 | 110 / 111 |
| Y+ / Y− | 3 / 4 | 32 / 33 | 112 / 113 |
| Z+ / Z− | 5 / 6 | 34 / 35 | 114 / 115 |
| RX+ / RX− | 7 / 8 | 36 / 37 | 116 / 117 |
| RY+ / RY− | 9 / 10 | 38 / 39 | 118 / 119 |
| RZ+ / RZ− | 11 / 12 | 40 / 41 | 120 / 121 |
| slider 0 + / − | 102 / 103 | 106 / 107 | 154 / 155 |
| slider 1 + / − | 104 / 105 | 108 / 109 | 156 / 157 |
| buttons 1 to 16 (rank 0 to 15) | 13 to 28 | 42 to 57 | 122 to 137 |
| button 17 (rank 16) | 29 | 161 | 177 |
| buttons 18 to 29 (rank 17 to 28) | 58 to 69 | 162 to 173 | 178 to 189 |
| buttons 30 to 32 (rank 29 to 31) | 158 to 160 | 174 to 176 | 190 to 192 |
| hat 0 up / right / down / left | 70 / 71 / 72 / 73 | 86 / 87 / 88 / 89 | 138 / 139 / 140 / 141 |
| hat 1 | 74 to 77 | 90 to 93 | 142 to 145 |
| hat 2 | 78 to 81 | 94 to 97 | 146 to 149 |
| hat 3 | 82 to 85 | 98 to 101 | 150 to 153 |

- Rules: the **+** of an axis is the side of the increasing raw values; odd code = +, even = − for the axes and sliders. The buttons are numbered from 1 in the names ("JOY1 B1" = rank 0).
- Names displayed (9 characters): "JOY1 X+", "JOY1 RZ-", "JOY1 S0+", "JOY1 B18", "JOY1 P0U" / "P0R" / "P0D" / "P0L", etc.; code 0 = "-EMPTY-". Two typos of the game: the codes 182 and 188 are displayed "JOY2 B22" and "JOY2 B28" whereas they are the buttons 22 and 28 of pad 3.
- Code 89 of type 1 (hat 0 left of pad 2) has nothing to do with the key 89 "unbound" of type 0.
- Reading of the shipped files with this table:
  - G27: Accelerate Y− (`Center` of the Y axis at 1.0), Brake RZ− (`Center` 1.0), Clutch In **S1−** (105, `Center` of slider 1 at 1.0); paddles 17 / 18 (buttons 5, 6); H-pattern gate 21 to 26 and reverse 27 (buttons 9 to 15); Pause 15, Starter 13, Headlights 16, Restart Race 28 (button 16), Standings Display 29 (button 17); **Pit Display 58, Handbrake 59, Horn 60, Rear Look 61, Push To change camera view 63 = buttons 18, 19, 20, 21, 23**; looks on hat 0;
  - G25: Accelerate **S0−** (103), Brake **S0+** (102) with `Center` 0.5 on slider 0 (pedals combined on one slider), Clutch In S1− (105, `Center` 1.0);
  - profile `xfg`: Xbox pad seen through DirectInput, Accelerate Z− (6), Brake Z+ (5): the two triggers combined on Z; Shift Up / Down 14 / 15 (buttons 2, 3).

### 2.4 Hats (H, `sub_4A7CE0`)

- A hat direction is "pressed" when the hat's value is **exactly** 0 (up), 9,000 (right), 18,000 (down) or 27,000 (left) hundredths of a degree. **The diagonals press nothing**, nor does the centre.
- Hats 1 to 3 are read only if the device declares that many hats.

### 2.5 Buttons (H, `sub_4A82D0`, `sub_4A5F70`)

- A button is pressed when its state byte has the high bit.
- Number of buttons read = min(32; max(buttons declared; `Minimum Controller Buttons`)). The key serves to read buttons that a driver forgets to declare. **Beyond 32 buttons, nothing can be read.**

### 2.6 Reading of a binding (H)

- Type 0: "pressed" according to the key's state and its mode (§4.1); value 1 or 0.
- Type 1, button or hat: "pressed" according to the state and the mode (`spec_commandes.md` §1.3); value 1 or 0.
- Type 1, half-axis: value = |half-axis| (curve of `spec_reglages.md` B.2), "pressed" beyond 0.5 at each reading.

### 2.7 Basic Controls 2 and 3 (H, `sub_4A1FD0`; resolves uncertainty 13 of `spec_commandes.md`)

| Command | 2 ("Controller 1" / name of pad 1) | 3 (pad 2) |
|---|---|---|
| Steer Right / Steer Left | (1, 1) / (1, 2): X+ / X− | (1, 30) / (1, 31) |
| Accelerate / Brake | (1, 4) / (1, 3): Y− / Y+ | (1, 33) / (1, 32) |
| Shift Up / Shift Down | (1, 23) / (1, 24): buttons 11 / 12 | (1, 52) / (1, 53) |

The rest receives the keyboard preset (`spec_commandes.md` §1.5).

### 2.8 Capture in the commands page (H, `sub_4D7150`, `sub_4ACFD0`, `sub_4ABE50`, `sub_4D6E00`)

1. Opening: message "Press key or controller (ESC to skip) - <name displayed>"; **all the keys go to mode 0** for the time of the capture; the normalised position of each axis of the three pads is stored (p = (raw − min)/range).
2. At each frame: the **keyboard first** (the first key of the event queue, §4.1); otherwise the pads. For the pads, all the elements are walked in the order of the table (axes and sliders of pad 1, its buttons, its hats, then pad 2, then pad 3) and **the last active element wins**. An axis is active when p has moved by **more than 0.35** since the opening: upwards → code +, downwards → code −.
3. **Automatic calibration**: when an axis is captured, its `Axis [d, a] Center` is rewritten:
   - side +: **0.0** if the axis started below 0.075 of its travel, otherwise **0.5**;
   - side −: **1.0** if the axis started above 0.925, otherwise **0.5**.
   A separate pedal resting against its stop therefore receives by itself the `Center` that spreads its whole travel (`spec_reglages.md` B.2.4).
4. **Esc**: the command becomes **unbound** `(0, 89)`. Reserved key: "Reserved Key", the waiting goes on.
5. **Duplicate**: if another command already has the pair: "<element> is currently used for <command>." and "Press <name of the Enter key> to overwrite or ESC to retry."; Enter confirms, any other input restarts the waiting.
6. **Application**: any command that had the same pair is **unbound** `(0, 89)`; the command receives the pair; if it is a half-axis of pads 1 or 2 (X to RZ, sliders; **not pad 3**) and another command holds the other half of the same axis, the `Center` of this axis goes back to **0.5** (combined axis).

---

## 3. Axes (additions to `spec_reglages.md` B.2 to B.5)

### 3.1 Range, constants (H, `sub_4A82D0`, `sub_4A5DF0`, `sub_4A8470`, `sub_4AB100`)

- The range [r_min; r_max] is **read axis by axis** on the device (range property, by offset in the pad's state); the game never imposes it. Most drivers give 0–65,535.
- The constants (centre, half dead zone, slopes, 2·S) are recomputed at the opening, at each new reading of the controller file and at each change of an `Axis` key by the interface; only if the device says it is attached. Bounds applied: `Center` and `Dead Zone` in [0; 1], `Sensitivity` ≥ 0.
- **Missing axis** of a present device: the DirectInput state gives it as 0, and the rule "raw = 0 → x = −1" (B.2.2) reads it at the **low stop**: its half-axis − is 1 ("pressed"), its half-axis + is 0. This is the meaning of uncertainty 5 of `spec_reglages.md` (M for the intention, H for the effect).

### 3.2 Direction, combined and separate axes

Rules of `spec_reglages.md` B.2.3–B.2.4; the capture sets `Center` as in §2.8. The steering is analogue only if **both** steering commands are half-axes (B.2.3).

### 3.3 Dead zones, sensitivity, speed

- Curve: B.2.2. Only dead zone: the game's, centred on `Center`.
- **There is no key `Steering Rate` in the exe 1.255.** The steering speed with the keyboard or the buttons is `Keyboard Steering` (B.4); with a steering wheel, no speed limit. `Steer Ratio Speed` and `Speed Sensitive Steering` act on the car's side (B.5.2, B.5.3).

### 3.4 Filtering and smoothing

Only the filter `Analog Control Filter` / `Filter Samples` and the interpolation of the thread (B.3). No other smoothing between the axis and the rack (B.5.6).

### 3.5 Rotation of the steering wheel and steering lock (H)

- `Steering Wheel Range` serves only the 3D steering wheel and the options page (`sub_58F040`, `sub_4DA560`). The game **never sets the physical rotation** of the steering wheel (no DirectInput property, no Logitech command): it comes from the driver (Logitech profiler).
- **The whole travel of the axis** gives the command −1 → +1; the angle of the wheels is ≈ u₁·L(v) (B.5.6), with L(v) between `SteerLockSetting` and the maximum of `SteerLockRange` (B.5.2). There is therefore **no 1:1 ratio** between the rotation of the steering wheel and that of the wheels; for a real ratio, the player sets the driver's rotation and `Steering Wheel Range` to the same value, and the 3D steering wheel follows.

### 3.6 Frequency and thread

One reading per frame on the main thread; with `Fixed Rate Inputs` = 1, the 19 bindings of the physics step are in addition sampled every ~9 ms by a dedicated thread and interpolated (B.3.1).

---

## 4. Keyboard and mouse

### 4.1 Keyboard (H, `sub_4A8140`, `sub_4A5920`, `sub_4A6CD0`, `sub_4B0C20`)

- **Cooperation** (`Keyboard Flags`, bits: 1 foreground, 2 exclusive, 4 Windows key allowed): exclusive if bit 2 is set, otherwise non-exclusive; foreground if bit 1 differs from a display flag of the game (`byte_AAD7A8`, also read at the creation of the window: windowed / full screen, M), background otherwise; without bit 4, the Windows key is blocked.
- **State per key** (read each frame with the real time of the frame Δt):
  - key pressed down for the first time: "pressed"; timer set to −0.5 s;
  - still down, **mode 0**: no longer "pressed"; **mode 1**: the timer advances by Δt, and when it reaches 0 the key is "pressed" for this frame and the timer restarts at −0.1 s (**repeat after 0.5 s, then every 0.1 s**); **mode 2**: stays "pressed";
  - released: nothing.
  The modes come from the table per key (`spec_commandes.md` §1.3: fixed keys then modes of the bindings). The reading also holds, per key, a date before which the key counts as released (floats at +0x880 of the keyboard object `unk_AB1A48`, compared with the clock `dbl_9D5C88`); **no instruction of the exe writes them** (searches of 16 November 2026: displacements 0x880 / 0x888, absolute addresses `AB22C8`…, immediates) and the object is in `.bss`: the dates stay at 0, **no key is ever blocked** (H). Nothing to port.
- **Event queue**: each "pressed" key of the frame is added to a queue, with modifier flags: Ctrl (left or right), Alt (left or right), Shift (left or right), Num Lock held. If Caps Lock is **held** (not toggled), the Shift of the letters is inverted. The queue serves the interface (entry, shortcuts like Ctrl+F in the pages) and the capture (§2.8). A routing flag decides whether the keyboard counts for the commands and / or for the active interface element (M: cut for the commands during an entry).
- **Characters**: `Keyboard Layout Override` = 0 takes the language of the Windows keyboard; another value forces the language (Windows language number, for example 1036, 3082) of a table built into the game; without a table for that language (including the value 1), conversion by Windows (virtual key then character). Space always gives a space. Serves the chat and the text fields.
- **Focus**: without the focus, the keyboard is not read (§1.3).

### 4.2 Mouse (H, `sub_4664B0`, `sub_4A7AE0`, `sub_4A5D50`, `sub_511250`, `sub_43B8E0`)

- Read through the **messages of the window**, not through DirectInput: movement, left / middle / right buttons (down, up), wheel (**one notch = ±1**, only the sign counts, accumulated until the reading by the interface).
- **Interface**: position normalised to the window, then brought to a virtual screen of **800 × 600** whose 4:3 area is centred in width; buttons and wheel read once per interface frame.
- **Free view**: only the accumulated movements (Δx, Δy) serve, for the free camera (`spec_commandes.md` §10.4).
- **Capture** (free view during the playback of a replay, `sub_4A5D50`): the cursor is confined to the window; if it is hidden, it is **recentred at each movement** (endless movement); visible, it is bounded by the edges.
- Cursors `cursor0.cur` to `cursor3.cur` (the game's resources as a fallback); cursor hidden in a session, shown in the menus.
- **No driving with the mouse**: no binding type "mouse", and Δx / Δy are read only by the free view.

### 4.3 Keys of the game in the interface and in a session

- Fixed keys and their modes: `spec_commandes.md` §1.3; Ctrl+T, Ctrl+G, Ctrl+F: §11.3; left Shift for the mirror: §8.
- Capture: Esc unbinds, Enter confirms a duplicate (§2.8). Formation: "Press SPACE To Skip Formation Lap".
- No navigation of the menus with the pad was found: the pages read the mouse and the keyboard queue (M).

### 4.4 Active window (H, `sub_4664B0`)

- **Loss of the focus** during a session (state 5), outside multiplayer and if the session is not already paused: **automatic pause** of the session and of the sound.
- **Return of the focus** in a session: **reset of the force feedback** (§5.3) then end of the automatic pause.

---

## 5. Force feedback

### 5.1 The effects (H, `sub_4A84F0`, `sub_4AA060`)

| No. | DirectInput effect | Role | Minimum level (`FFB Effects Level`) | Device / axis | Created if |
|---|---|---|---|---|---|
| 0 | periodic (shape `FFB steer vibe wave type`: 0 sine, 1 square, 2 triangle, 3 rising sawtooth, 4 falling sawtooth) | **steering force in the offset** + steering vibration in the magnitude | 1 (vibration: 4) | steering | `exponent` ≠ 0 and `input max` ≠ 0 |
| 1 | friction (condition) | friction of the steering wheel | 2 | steering | coefficient ≠ 0 and saturation ≠ 0 |
| 2 | damper (condition) | damping of the steering wheel | 2 | steering | same |
| 3, 4, 5 | spring (condition, one per actuator axis) | springs of pads 1, 2, 3 | 3 | each force feedback pad, not ignored, with at least one actuator | — |
| 6 | periodic (`FFB throttle vibe wave type`) | engine vibration | 4 | throttle | `freq mult` ≠ 0 and (`zero magnitude` or `slope` ≠ 0) |
| 7 | periodic (`FFB brake vibe wave type`) | brake vibration | 3 | brake | same with the brake's keys |
| 8 | constant force, 0.15 s (0.3 s in "rumble pad"), envelope: full attack, fall to 0 over 0.1 s | **hit** | 2 | steering (or brake if no steering) | `jolt magnitude` ≠ 0 |
| 9 | periodic (`FFB rumble strip wave type`: 0 to 4 as above, 5 = sine) | **kerb** and lateral pull | 2 | steering | `rumble strip magnitude` ≠ 0 |

Level 5 ("Custom") is the same as level 4. The game's table has eleven slots; the eleventh (No. 10) is never filled.

### 5.2 Choice of the devices and the axes (H)

- **Steering**: the axis of the binding **Steer Left** (Steer Right is not looked at). It must be a half-axis **X to RZ** (the sliders never carry an effect), of a force feedback pad, not ignored (`FFB Ignore Controllers`: 1 = pad 1, 2 = pad 2, 4 = pad 3, cumulative), and DirectInput must declare this axis an **actuator**. The **direction** of the effect is +1 if the binding is the half-axis +, −1 if it is the half-axis − (the usual case X−).
- **Throttle** and **brake**: same rule with the bindings Accelerate and Brake.
- If the throttle has no actuator axis, or if `FFB Throttle FX on steer axis` = 1, its effects go on the axis and the direction of the steering; likewise for the brake with `FFB Brake FX on steer axis`. In practice (pedals without a motor), engine and brake vibrations are **on the steering wheel**.
- **`FFB Device Type` = 3 ("rumble pad")**: if the steering device has a Y actuator, steering, throttle and brake all go on **Y** (direction +1); if it also has an X actuator, the throttle (if `Throttle FX on steer axis` = 0) and the brake (if `Brake FX…` = 0) go on **X**. The types 0, 1 and 2 change nothing in the game's engine (only the options page shows them): **0 "none" does not cut the force feedback** (M on the intention, H on the effect).
- Steering binding on keys or buttons: no steering, friction, damper or kerb effect, and (except pedals with a motor) neither vibrations nor hit; the springs are created all the same on the force feedback pads.
- **Springs**: for each force feedback pad, the actuator axes are enumerated (8 at most); the actuator of rank k receives the keys `FFB Joy[j] Axis[k] Spring …` (k is the rank in this enumeration, not the DirectInput axis number). Condition: offset 0, dead band 0, coefficients + and − = 10,000 × `Coefficient Pos / Neg`, saturations = 10,000 × `Saturation Pos / Neg`.

### 5.3 Creation and reset (H, `sub_4B3C90`, `sub_4A62E0`, `sub_4A84F0`)

- **Reset** = stop and release all the effects, then, **if `FFB Effects Level` ≠ 0 and `FFB Gain` ≠ 0**, create everything again. With level 0 or gain 0, no effect exists, and the driver's gain and centring are not touched (gain 0: corrected on 21 November 2026, §18.2).
- Common fields: infinite duration (except the hit), no trigger button, effect gain 10,000, Cartesian coordinates, one axis (two for the hit in some cases).
- **First effect created on a device**: unacquisition, device gain = 10,000 × `FFB Gain`, **automatic centring cut**, reacquisition. If the centring cannot be cut, the effects of that device are neither downloaded nor started (M on the frequency of the case).
- Each effect is downloaded then started (infinite iterations), **except the hit**, only downloaded. At the creation, offsets and magnitudes are 0; friction, damper and springs already have their values.
- Constants kept: for each vibration, 2π·10⁶ / `freq mult` (for the steering, the engine, the brake, the kerb).
- **When**: creation of the inputs (`HWInput::Restart`); entry into a session after a change of the force feedback settings (§6); return of the focus in a session (§4.4); command Reset Force Feedback and timer `Reset FFB Time` (`spec_commandes.md` §16; the timer counts down the duration of the game's frame, restarts at `Reset FFB Time` when it goes below 0 and is reset at the start of the session); the player's car going **under the AI** (`sub_47F710`; not at the return); leaving the session for the menus (`sub_4BC7C0`, which also shows the cursor again; M on the exact moment).

### 5.4 Update, once per frame (H, `sub_4B3CD0` → `sub_4AA060`)

Called at the end of the session's world loop (`sub_4625A0`, after the physics steps of the frame) and just after each reset of `sub_461870`; only if effects exist. Main thread, under the inputs' mutex. In the menus, **no** update.

**Pause**: if the session is paused, the steering, throttle and brake devices receive once the DirectInput command **"actuators off"** (not the command "pause": the effects keep running, no force comes out, conditions included), and each updated effect goes to magnitude 0, offset 0; at the resumption, command **"actuators on"**.

**Quantities of the frame** (**watched** car):
- ω_f = |rotation speed| of the front right wheel if it is marked "in contact" (vehicle flag, M), otherwise of the front left, otherwise 0;
- ω_r = max of the |rotation speeds| of the two rear wheels;
- ω_e = engine speed (rad/s; ×9.549 gives rpm);
- b = brake command of the vehicle (vehicle +0x2940);
- for each wheel, the **sound class of the terrain** under the wheel, taken from `Sound=` of the `[FEEDBACK]` of the TDF: dry 17, wet 18, grass 19, dirt 20, gravel 21, **rumble 22** (`sub_49A1E0`).

**Flag "not driving" N**: true if the watched car is not the local player's, or if the latter is not in control 0 (AI, remote, replay), or if it is in the pit lane while an aid flag is raised (M: Auto Pit Lane). With N and without `Mimic Steering`, the steering receives no force, the vibrations and the hit are cut, the kerb stops.

**Kerb and pull**: kerb active if at least one wheel is on "rumble"; pull T = +1 (front left) −1 (front right) +0.25 (rear left) −0.25 (rear right), summed over the wheels on "rumble".

**Base grip weight**: W₀ = (0.2 + n_road·`grip factor`)·`grip weight`, where n_road = number of **front** wheels on a dry or wet surface.

Then effect by effect:

**Effect 0, steering force** (the player drives):
1. ḡ = ½·(g_FL·c_FL + g_FR·c_FR), g = grip fraction of the tyre (wheel+0x15C, `spec_pneu_joueur.md`), c = 1 if the front wheel is marked in contact; then ḡ ← ḡ^`grip function` if this key ≠ 1.
2. W = W₀·(1 + `front grip fract`·(0.2 − ḡ)); m = 1 − W·(1 − ḡ).
3. x = m·`SteeringFFBMult`·F̄ / `input max`, where F̄ = mean of the last 4 physics steps of (front left lateral force + front right lateral force) (§5.5).
4. y = −sign(x)·|x|^E, E = `exponent` (E = 0.5 and E = 2 computed exactly by square root and square).
5. f = `output max`·m·y (m enters **twice**: in x and here).
6. **Prediction**: f_p = f + `prediction`·(f − f_prev)/Δt, with Δt = max(real duration of the frame; 0.001 s) and f_prev the f of the frame before; f_p bounded to [−1; 1].
7. **Limit of change**: a = f_p bounded to a_prev ± (2 + `max change`·|f_p − a_prev|)·Δt (a_prev = value of the frame before at this stage). With 100 (default), the limit almost never bites.
8. **Neutral zone**: n = |position of the steering wheel that would align the front tyres with their velocity − current position|, as a fraction of the axis's travel (`sub_57EB80`, only if Steer Left is a half-axis of a pad, otherwise n = 0: mean of the front slip angles weighted by the load, L(v) and φ(v) of B.5, axis curve inverted by bisection to within 0.02; M on the exact direction of the angles). At the neutral point (n = 0) the force is zero. With R = `neutral range`: α = ½(1 − cos(π·n/R)) if n < R, otherwise 1; β = sin(π·n/(4R)) if n < 2R, otherwise 1; factor = α + `neutral function`·(β − α); a ← factor·a. R = 0 disables.
9. The **plugins** can replace the value (in units of `input max`); then bound [−1; 1] and **offset of the effect = 10,000·a** (integer), in the direction of §5.2.

**Mimic Steering** (N true and key = 1): target t = ½(1 + sign(s)·√|s|), s = steering command of the vehicle (AI or aid, vehicle +0x293C); position of the steering wheel p = ½(1 + value of Steer Right) if Steer Left is zero, otherwise ½(1 − value of Steer Left); offset = 20,000·(p − t) bounded to ±5,000, with the sign inverted if `input max` < 0; without prediction, limit or neutral zone.

**Steering vibration** (in the same effect 0): period = 2π·10⁶ / (`steer vibe freq mult`·ω_f) µs, i.e. a frequency of `freq mult` × front wheel turns per second; magnitude = 10,000·`zero magnitude` + `slope`·ω_f, bounded to [0; 10,000]. Cut (magnitude 0, period 10⁶ µs) if ω_f = 0, `freq mult` = 0, level < 4, N without Mimic, or period outside ]0; 2·10⁶].

**Sending of effect 0**: the parameters of the effect itself are sent (without restarting the effect) if the offset changed by more than 10,000·⌊`update threshold`⌋, if the period changed by more than this threshold, if the magnitude fell to 0, or if `update threshold` = 0. The threshold is **truncated to the integer**: any value between 0 (excluded) and 1 comes down to "send at each change", 0 to "send at each frame" (H for the truncation, M for the intention). Same threshold rule for the effects 6, 7 and 9 with their keys `update thresh` (on the period).

**Effect 6, engine**: period = 2π·10⁶ / (`throttle vibe freq mult`·ω_e) µs (frequency = `freq mult` × engine turns per second), magnitude = 10,000·`zero magnitude` + `slope`·ω_e in [0; 10,000]. Cut if ω_e ≤ 0, in pause, with N without Mimic, period outside ]0; 10⁶], or **during braking** (b ≠ 0, ω_r ≠ 0) when the brake effect exists on the same device and the same axis. Rumble pad: offset = `zero magnitude`·max(0; (ω_e − 400)·10,000/1,450) bounded to ±10,000, magnitude 0 (M).

**Effect 7, brake**: active if b > 0, ω_r ≠ 0, outside pause, and not N (or Mimic); period = 2π·10⁶ / (`brake vibe freq mult`·ω_r) µs (at most 2·10⁶); magnitude = 10,000·(`zero magnitude` + `slope`·b) in [0; 10,000]. Otherwise magnitude 0.

**Effect 8, hit**: during the frame, each hit of the player's car adds its force F = 40·J·e (`spec_collisions_joueur.md`, `sub_568B40`) to a sum. At the end of the frame, if the sum is non-zero, outside pause and without N: magnitude = 0.1·`jolt magnitude`·|ΣF| bounded to ±10,000; direction: on the steering axis alone, always +1; if steering and brake are two axes of the same device and `Brake FX on steer axis` = 0, the direction is (x, −z) of ΣF in the car's frame; rumble pad: (1, 1). The effect is restarted once (0.15 s, fall over 0.1 s). The sum is reset to zero at each frame. Rumble pad: a change of the surfaces under the wheels also adds a jolt proportional to ω_f (M).

**Effect 9, kerb**: at the entry onto a kerb, the effect is (re)started; while it lasts: period = 2π·10⁶ / (`rumble strip freq mult`·ω_f) µs (at most 2·10⁶; `freq mult` 1 = one bump per wheel turn), magnitude = 10,000·`rumble strip magnitude` in [0; 10,000], **offset = T·(magnitude sent at the frame before)·`pull factor`** bounded to ±10,000 (the steering wheel pulls towards the side of the kerb). At the exit from the kerb, the effect is stopped. Rumble pad: kerb and dirt or gravel (classes 20, 21) give a vibration proportional to ω_f (M).

**Effects 1 to 5**: never updated; they stay as created.

### 5.5 Where the steering force comes from (H)

- Each physics step of the player (1/360 s, `sub_581500`) stores (final lateral force of the front left tyre + that of the front right) (wheel+0x16C, `spec_pneu_joueur.md`) in a ring of 4 cells; the mean of the 4 is F̄ (car+0x1EC0). It is **the only physical quantity** of the steering force; the self-aligning moment (pneumatic trail) enters only through its effect on the lateral force and on g.
- `SteeringFFBMult` (HDV `[CONTROLS]`, values seen from 1.1 to 4.5, most often 2 to 2.8) is copied into the car at the preparation of the physics (`sub_57F6F0`).
- `SteeringFFBMult` at 0 (the mods made for the RealFeel plugin: 75 HDVs of the installation; the base game's from 0.6 to 3.6) gives x = 0: no steering force, unless a plugin replaces it (point 9 of §5.4, §5.11); without the key, 1 (`spec_physique_inventaire.md`). It is the car's only key of the force feedback: its rotation comes from `SteerLockSetting` and `SteerLockRange` through the controller file's `Steering Wheel Range` (`spec_cameras.md` 5.1.3). Re-read on 29 November 2026 for the port's model, which multiplies the car's torque by it since (PORTING "Force feedback: the same force from one car to another"; 0 taken as 1: the port has no plugin).
- The **rack force** (car+0x1E94, `spec_multicorps.md` §9.3, "Force feedback"; corrected on 22 November 2026, this cited §9.2) is not read by the force feedback (M: it serves the telemetry of the plugins, `sub_459B20`).
- g (wheel+0x15C) is ≈ 1 as long as the tyre grips and drops beyond the peak: the force lightens when the front slides, the more so as `grip weight`, `grip factor` and the number of front wheels on the road are large.
- Example (G27 file: `SteeringFFBMult` 2.5, `input max` 11,500, `exponent` 0.8, `output max` 1.8, `grip function` 0.55, `grip weight` 0.9, `grip factor` 0.4, `front grip fract` 0; two front wheels on the road, W = 0.9): F̄ = 1,000 N and ḡ = 1 → m = 1, x = 0.217, f = −0.531; with ḡ = 0.8 → ḡ^0.55 = 0.885, m = 0.896, f = −0.436; F̄ = 4,000 N → f = −1.61, saturated at −1. Neutral zone 0.045, n = 0.02 → factor 0.413.

### 5.6 Sign, saturation, frequency

- Final sign on the axis = (direction of the binding Steer Left)·(−sign(x)); for Steer Left on X−, the force on X has the sign of F̄·`input max`. The game's comment says it: **a negative `input max` inverts the direction** if the steering wheel pulls to the wrong side. The options' strength slider below 0 % is the menus' way of setting that sign (§18).
- Saturations: x is not bounded, f_p and a are bounded to ±1, the offset to ±10,000; magnitudes to [0; 10,000]; the driver adds offset and magnitude of effect 0.
- Frequency: one update per frame displayed (the force reflects the last 4 steps of 1/360 s); the prediction and the limit of change use the real duration of the frame.

### 5.7 Behaviour per situation

| Situation | Behaviour | Confidence |
|---|---|---|
| Menus | no update; after leaving the session, effects created again at zero: **friction, damper and springs stay active**, the driver's centring cut | H |
| Loading of a session | reset if the force feedback settings have changed (otherwise the effects from before stay) | H |
| Driving | §5.4 | H |
| Pause, exit menu, instant replay in single player (same pause, `spec_commandes.md` §11.2) | actuators off (no force, friction and springs included), parameters at zero; put back at the resumption | H (pause) / M (instant replay) |
| Inactive window in a session | automatic pause; at the return, reset | H |
| Playback of a replay, watched car ≠ one's own | N true: nothing, except Mimic (the steering wheel follows the recorded steering of the watched car) | H / M (replay) |
| Car entrusted to the AI (Toggle AI Control) | reset at the switch, then N true: nothing, except Mimic (steering wheel driven at ±5,000 towards the AI's steering) | H |
| Pit lane with the aid (M) | N true, like the AI | M |
| Monitor, garage | update as in a session on the watched car; if it is the player's car stopped, F̄ ≈ 0 | M |
| Reset FFB (command, timer) | `spec_commandes.md` §16; §5.3 | H |

### 5.8 Keys `[ Force Feedback ]`: defaults and bounds of the exe (H, `sub_4A0310`)

| Key | Default | Bounds | Role (§) |
|---|---|---|---|
| `FFB Device Type` | 0 | 0–3 | only 3 counts (5.2) |
| `FFB Effects Level` | 0 | 0–5 | 0 = no effect; thresholds of 5.1 |
| `FFB Gain` | 1.0 | 0–1 | device gain ×10,000 (5.3); 0: no effect (18.2); the options' slider shows it signed (18) |
| `FFB Ignore Controllers` | 0 | 0–7 | mask of the pads (5.2) |
| `FFB Throttle FX on steer axis` / `FFB Brake FX on steer axis` | 0 / 0 | 0–1 | 5.2 |
| `FFB steer vibe freq mult` | 0.0 | ≥ 0 | 5.4 (0 cuts) |
| `FFB steer vibe zero magnitude` / `slope` | 0.12 / 0 | free | 5.4 |
| `FFB steer vibe wave type` | 0 | 0–4 | shape of effect 0 |
| `FFB steer force prediction` | 0.001 | 0–0.1 | 5.4 point 6 |
| `FFB steer force max change` | 100 | 0–100 | point 7 |
| `FFB steer force neutral range` / `neutral function` | 0.045 / 0 | 0–1 | point 8 |
| `FFB steer force exponent` | 1.0 | ≥ 0 | point 4 (0: no effect 0) |
| `FFB steer force input max` | 11,500 | free | point 3 and sign; sign set by the strength slider (18) |
| `FFB steer force output max` | 1.0 | free | point 5 |
| `FFB steer force grip function` / `grip weight` / `grip factor` | 0.55 / 0.8 / 0.4 | 0–1 | points 1–2 |
| `FFB steer front grip fract` | 0 | 0–1 | point 2 |
| `FFB steer update threshold` | 0 | 0–1 | sending (truncated) |
| `FFB steer friction coefficient` / `saturation` | 0.1 / 1.0 | −1–1 / 0–1 | effect 1 |
| `FFB steer damper coefficient` / `saturation` | 0.1 / 1.0 | −1–1 / 0–1 | effect 2 |
| `FFB throttle vibe freq mult` / `zero magnitude` / `slope` / `wave type` / `update thresh` | 0.1 / 0.175 / 0 / 0 / 0.08 | ≥ 0 / free / 0–4 / 0–1 | effect 6 |
| `FFB brake vibe freq mult` / `zero magnitude` / `slope` / `wave type` / `update thresh` | 0 / 0.175 / 0 / 0 / 0.05 | ≥ 0 / 0–1 / free / 0–4 / 0–1 | effect 7 |
| `FFB rumble strip magnitude` / `freq mult` / `wave type` / `pull factor` / `update thresh` | 0.35 / 0.65 / 0 / 1.5 / 0.05 | 0–1 / ≥ 0 / 0–5 / free / 0–1 | effect 9; sign of `pull factor` set by the strength slider (18) |
| `FFB jolt magnitude` | 1.5 | free | effect 8 |
| `FFB Joy[j] Axis[k] Spring Saturation Pos / Neg` | 1.0 | 0–1 | springs |
| `FFB Joy[j] Axis[k] Spring Coefficient Pos / Neg` | **0.5** | 0–1 | springs (the shipped files set 0) |
| `Mimic Steering` (`[ General Controls ]`) | 0 | 0–1 | 5.4 |
| `Reset FFB Time` | 0 | 0–100 | 5.3 |

"Free" = bounds ±10⁸. A key missing from the file takes the exe's default (for example springs at 0.5 if the keys `FFB Joy` are missing).

The bounds 0–1 of `FFB Gain` are those of the key (its reading from the file clamps it there; the help text of the key says "Range 0.0 to 1.0"). They are not the slider's: the strength slider of the options goes from −100 % to 100 %, its sign stored in `input max` and `pull factor`, never in `FFB Gain` (§18, 21 November 2026; before, this table was read as the slider's range).

### 5.9 Profile `xfg` and shipped files

- `xfg`: `FFB Device Type` 0, `FFB Effects Level` 0, `exponent` 0: no effect, the driver's centring left as it is.
- G27: level 4, gain 1, steering with `exponent` 0.8, `output max` 1.8, `input max` 11,500; steering vibration 0.2; friction and damper 0.175; engine 0.17 / 0.09; brake 0.9 / 0.1; kerb 0.35 / 0.6 / pull 1.5; hit 1.0; springs with coefficient 0.

### 5.10 LEDs of the G27 (H, `sub_4B3BB0`, `sub_4A4B90`)

If the pad whose name contains "Logitech G27" has been found, each session frame: engine speed r and maximum engine speed R of the watched car (rpm); if r ≥ 0.8·R, the game sends the Logitech driver a manufacturer's own command (DirectInput "escape") with (r; 0.8·R; 0.98·R): the LEDs light up from 80 % to 98 % of the maximum engine speed; when r goes back below 0.8·R, a last command turns them off.

### 5.11 Plugins

The hardware plugins can replace the steering force (point 9 of §5.4) and the values of the commands (`spec_reglages.md` B.3.1). Not applicable to the port as long as it has no plugins.

---

## 6. Several devices and hot change (H)

- **Three pads at most**, in the DirectInput enumeration order; the keyboard in addition. The effects can be spread over three devices (steering, throttle, brake); springs on each force feedback pad.
- **No handling of plugging**: the game reacts to no device change message. The devices are **enumerated again** (DirectInput created again, pads reopened, bindings redone, effects created again):
  - at the start of the program;
  - at the switch to real time (`sub_4BC3B0`; M on the exact moment), **if** a flag was set by the force feedback pages of the options (sliders and lists touched during the game's states 3 to 5, so from a loaded session; not from the menus of state 2; the strength slider sets it each frame it is shown in a session and clears it in the menus, §18.1); otherwise only the axis constants, the bindings and the fixed keys are redone;
  - at the start button of the menus (`sub_4E3B50`), if a G27 was found.
- **Unplugging** in the game: values frozen, new acquisition every 3 s; if DirectInput finds the same device again, it comes back at the same rank (M: depends on the driver). The effects of a device that came back are created again only at the next Reset FFB.
- **New device** in the game: invisible until the next enumeration.

---

## 7. For the PC port

### 7.1 Corrections of the documentation

- `PORTING_PC.md` §6.7: replace "(1…, n) of a pad: device 1…" with §2 of this note (type 0 / 1, table of the codes of §2.3). "13 and more = buttons, b = 13 + b" holds only for the buttons 1 to 17 of pad 1; "70 to 73 = hat 0" holds for pad 1.
- `PORTING_PC.md` §10.4 point 5 and §12: the codes 58–63, 102–105 and the sliders are established.

### 7.2 `plat_pc_input.c` (platform layer)

What the common code must be able to read, for each **pad slot 1 to 3** (not for each SDL device):
- 8 axes **per DirectInput slot** (X, Y, Z, RX, RY, RZ, S0, S1), raw 0–65,535; a missing axis reads **0** (§3.1); an empty slot reads everything at 0;
- 4 hats in hundredths of a degree (0, 4,500 … 31,500) or "centred"; the common code makes the exact comparison of §2.4 (the diagonals press nothing);
- 32 buttons; the number of buttons read follows the rule of §2.5;
- capabilities: force feedback, actuator axes, product name, "attached".
Keyboard (device 0): the current SDL → DIK table is suitable. Add: state per key at each frame (for the modes of §4.1), event queue with modifiers (Ctrl, Alt, Shift, Num Lock held, Caps Lock held), reading only with the focus. Mouse: position, three buttons, wheel notches (sign), accumulated movements; capture through SDL's relative mode (`SDL_SetWindowRelativeMouseMode`) for the free view of the replay. Focus: `SDL_EVENT_WINDOW_FOCUS_LOST` / `GAINED` must go up to the common code (automatic pause, Reset FFB, §4.4).

What SDL3 gives and does not give:
- **Axes**: SDL stores the DirectInput axes present in the order of the slots (X, Y, Z, RX, RY, RZ, sliders) and imposes the range −32,768…32,767; the port's addition of 32,768 gives back 0–65,535 (equivalent to the game's usual range, and the rule "raw 0 → −1" falls at the same place). But SDL does **not say which slot** is the axis of index i: for the G27 (X, Y, RZ, S1), index 2 is RZ, not Z. **A direct DirectInput query** (enumeration of the device's objects: axis type and instance) is needed to put each SDL axis on its slot; a table per USB identifier (G25, G27, DFP, WingMan) would be a fragile fallback.
- **Order of the pads**: SDL's is not guaranteed identical to the DirectInput enumeration of the game controllers (the XInput pads go through another path). For faithful slots, enumerate with DirectInput and attach each SDL pad by vendor, product and name (M).
- **XInput pads** (Xbox): DirectInput presents them with the triggers **combined on Z** (Z− = right trigger, Z+ = left in the profile `xfg`), the d-pad as hat 0 and 10 buttons (A, B, X, Y, LB, RB, Back, Start, LS, RS → codes 13 to 22). With SDL (gamepad API), this presentation must be **rebuilt** to read the existing files (exact scale of Z: M).
- Hats, buttons: SDL is enough (`SDL_GetJoystickHat` gives eight directions; keep only the four exact ones).

### 7.3 `controls.c` (common)

- Keep the Vita's path as it is (`PS Vita.ini`, the port's codes). On the PC (`plat_id` = PC), read the **profile's controller file** (`Current Control File` of the PLR) with the game's pairs, and write them back unchanged.
- Resolve a pair as in §2.1: type 0 → DIK; type 1 → table of §2.3 (slot, kind of element, index), in the order buttons, hats, axes; other → nothing.
- Reading: §2.6 and `spec_commandes.md` §1.3; keyboard with the repeat 0.5 s / 0.1 s in real frame time; half-axis "pressed" beyond 0.5 at each reading.
- Axis constants per slot and per axis (`Axis [d, a] …`, d = 0 to 2, a = 0 to 7), recomputed as in §3.1.
- Commands page: capture of §2.8 (keyboard first, last active element, threshold 0.35, automatic `Center`, Esc unbinds, duplicate: Enter overwrites and unbinds the other, `Center` put back to 0.5 for a combined axis of pads 1 and 2). The current port (Esc = "unchanged", duplicate without unbinding) differs on the PC.
- `Basic Controls` 2 / 3: §2.7; list with the product names of pads 1 and 2; file `<name>.ini`; G27 case.
- New profile: G25 / G27 as pad 1 → `LogitechG25.ini` / `LogitechG27.ini`.
- Thread at 9 ms (`Fixed Rate Inputs`): difference already accepted on the Vita (reading per frame); on the PC the thread can be reproduced (the 19 bindings of §1.2), which does not change the picture, only the precision: to be decided (option or default, according to the rule "what does not change the behaviour is active").

### 7.4 Force feedback on SDL3

Computation: a common module (for example `ffb.c` in `game`) produces, each frame after the physics, the parameters of the 10 effects of §5; a platform interface (`plat_ffb_*` in `plat.h`: create the set, update an effect, restart the hit, actuators off / on, gain, centring, reset) applies them; on the Vita, do nothing. The common physics must provide: g and the final lateral force of the front wheels at each step of 1/360 s (ring of 4), the contact flag of the front wheels, the rotation speeds of the wheels, the engine speed, the brake command, the class `Sound=` of the TDF under each wheel, the sum of the hit forces of the frame, `SteeringFFBMult`, the steering command of the vehicle (Mimic), and the front slip angles weighted by the load (neutral zone).

| Game (DirectInput) | SDL3 (`plat_pc_ffb.c` to be created) | Difference |
|---|---|---|
| periodic with offset, magnitude, period µs, direction ±1 | `SDL_HAPTIC_SINE` / `SQUARE` / `TRIANGLE` / `SAWTOOTHUP` / `SAWTOOTHDOWN`, `offset`, `magnitude`, `period`, `length` = `SDL_HAPTIC_INFINITY`, direction `SDL_HAPTIC_CARTESIAN` ±1 | **period in ms** (the game in µs): rounded to the ms; magnitudes ±32,767 brought down to ±10,000 by SDL (rounding of one unit) |
| update without a restart ("no restart") | `SDL_UpdateHapticEffect` (sends only the changed fields, without "no restart") | the driver may restart the wave when the period changes (phase reset to 0): M, to be measured |
| friction, damper (1 axis); spring (up to 8 actuators) | `SDL_HAPTIC_FRICTION`, `SDL_HAPTIC_DAMPER`, `SDL_HAPTIC_SPRING`, coefficients and saturations per axis | **3 axes at most** in SDL (no known steering wheel has more) |
| constant force 0.15 s, envelope, 1 or 2 axes, restarted once | `SDL_HAPTIC_CONSTANT`, `length` 150, `attack_level` 32,767, `fade_length` 100, `SDL_RunHapticEffect(…, 1)` | none |
| device gain ×10,000 | `SDL_SetHapticGain` in % | rounded to 1 %; the environment variable `SDL_HAPTIC_GAIN_MAX` would change it |
| centring cut at the creation | `SDL_SetHapticAutocenter(0)` | **SDL cuts the centring from the opening**: open the haptic device only with a level > 0, otherwise the steering wheel loses the driver's centring that the game leaves |
| actuators off / on (pause of the session) | no direct equivalent: `SDL_SetHapticGain(0)` then the gain from before (the effects run, no force) is the closest; `SDL_PauseHaptic` / `SDL_ResumeHaptic` freezes the effects instead of letting them run | the hit started just before the pause would end after it with `SDL_PauseHaptic`; no noticeable difference with the gain at 0 |
| choice of the actuator axis by the steering binding | SDL takes the first 3 actuators in DirectInput's order; the Cartesian direction chooses the axis | equivalent if the rank of the axis among the actuators is known (DirectInput query, §7.2) |
| LEDs of the G27 (Logitech "escape") | nothing under Windows: the HIDAPI driver `lg4ff` of SDL 3.4 (monochrome LED, range) is **disabled by default under Windows** (reports of 7 bytes refused by hid.dll) | needs a direct DirectInput call (escape) or the Logitech SDK |
| XInput pads | the game has **no** force feedback on them (DirectInput exposes none) | SDL's vibration (`SDL_RumbleGamepad`, `SDL_HAPTIC_LEFTRIGHT`) would be an addition: option off by default |
| `FFB Device Type` 3 on an old DirectInput force feedback pad | effects on the actuators X / Y | identical if SDL sees these actuators |

What stays faithful whatever happens: all the computations of §5.4 (common), the split into effects, the levels, the thresholds, the directions, the pause, the moments of reset.

### 7.5 Hot plugging

Faithful by default: slots fixed at the start and at the enumerations of §6; a device removed keeps its last values (SDL event `SDL_EVENT_JOYSTICK_REMOVED`); the same device plugged back (same vendor, product, path) takes back its slot; a new device waits for the next enumeration. As an option off by default (lifts a limit of 2006): accept a new device on an empty slot at once. The current `plat_pc_input.c` (16 devices, numbered in SDL's order, immediate plugging) is to be reviewed in this direction.

### 7.6 Advised tests (PC harness)

- `padcodes`: journal at each change: `pad: <code> <name JOYn …> type 1 value v` and DIK keys; check the G27 (S1− = 105, button 18 = 58), hat on a diagonal (nothing), missing axis (half-axis − at 1).
- `capturetest`: capture of a pedal resting against its stop (expected: `Center` 0 or 1), of a centred axis (0.5), Esc (`(0, 89)`), duplicate overwritten (the other command unbound).
- `ffblog`: per frame, F̄, ḡ, m, x, f, f_p, a, neutral factor, offset, period and magnitude of each effect, flag N, pause; check of the formulas of §5.4 on `track=Brianza_JR` with the file `LogitechG27.ini` (compare with the example of §5.5).
- Measurements on a real steering wheel: direction of the force (sign of `input max`), rounding losses of the periods, restart of the wave by `SDL_UpdateHapticEffect`.

---

## 8. Corrections for the other notes

1. **`PORTING_PC.md` §6.7**: the first number is a type, not a device (§2.1, §7.1).
2. **`spec_reglages.md` uncertainty 9** (coding of the bindings): resolved (§2). **Uncertainty 6** (`Center` without automatic calibration): the capture sets `Center` (§2.8). **Uncertainty 5** (raw 0 → −1): it is the reading of a missing axis (§3.1). **§6, `Mimic Steering`**: `sub_57EB80` serves the **neutral zone** of the steering force for every player; Mimic uses another formula (§5.4).
3. **`spec_commandes.md` uncertainty 1** (keyboard handler): established (§4.1). **Uncertainty 13** (`Basic Controls` 2 and 3): established (§2.7). **§17, `Mimic Steering`**: meaning made precise in §5.4. **§17, `[ Force Feedback ]`**: defaults of §5.8 (springs 0.5, not 0).
4. **`spec_collisions_joueur.md`** ("`sub_568B40`, not followed"): it is the sum of the hit forces for the hit effect (§5.4).
5. **`spec_integrateur.md` uncertainty 7** and **`spec_physique_inventaire.md`** ("rack force and mean over 4 steps … force feedback"): only the mean over 4 steps of the front lateral forces serves the force feedback; the rack force does not serve it (§5.5).

---

## 9. Uncertainties

1. **DirectInput enumeration order**: depends on the system and the drivers; the game takes the order as it is. The exact means of reproducing it under SDL3 is not established (§7.2).
2. **`byte_AAD7A8`** (display flag in the cooperation rule of the keyboard): read as windowed / full screen (M).
3. **Flags of the vehicle**: "front wheel in contact" (vehicle +0xC70 and +0xDD4), engine speed (+0x317C, rad/s: consistent with the conversion ×9.549 of the LEDs), rotation speeds of the wheels (+0x2978 + 488·i), terrain (+0x2ACC + 488·i): meanings deduced from the uses. **Established on 18 November 2026** (`spec_finitions_pc` §5): the effect reads the vehicle, its methods take vehicle + 4; +0x2ACC + 488·i is the triangle kept under each wheel (player: copy of the triangle of the multibody's wheel; AI: its ground probe), and +0x2978 + 488·i its rotation speed.
4. **Third term of the flag N** (pit lane and `dword_752CEC`): assumed to be the aid Auto Pit Lane (M).
5. **Rumble pad** (`FFB Device Type` 3): formulas read but not cross-checked on a device (M); of no interest for the XInput pads.
6. **Thresholds `update thresh`**: the truncation to the integer is read in the disassembly; the game's intention (a scale 0–1) is not kept. To be checked on a steering wheel if a behaviour is visible.
7. **Instant replay, monitor, garage**: behaviour deduced from the pause and the flag N (M).
8. ~~**Key blocked "until a date"**~~: resolved on 16 November 2026 — no writer in the exe, dates always zero, never a block (§4.1).
9. **Return of an unplugged device**: the resumption at the same rank depends on DirectInput and the driver (M); its effects come back only at the next Reset FFB.
10. **Scale of Z** of the XInput pads seen through DirectInput (for the rebuilding of §7.2): not read in the exe (behaviour of Windows).
11. **Effect of a change of period under SDL3** (restart of the wave): to be measured.
12. **Navigation of the menus with the pad**: nothing found; not excluded in the pages not read.

---

## 10. Additions of step D1 (14 November 2026): details read and uncertainties of the port

Read during the writing of the common code (`game/controls.c`, `ffb.c`), in the working copy `p1_frmot/rf.i64` (outputs `p1_frmot/f1.txt` to `f9.txt`). Behaviour only; no code of the exe is reproduced.

### 10.1 Details read (H)

1. **Neutral zone** (`sub_57EB80`, point 8 of §5.4):
   - only if Steer Left is of type 1 on a half-axis of a pad (X to RZ **and sliders**, of the three pads); otherwise 0;
   - sign: −1 for the half-axis + (odd code), +1 for the half-axis −;
   - for each front wheel whose Fmax (wheel+0x154) is > 0: angle = atan2(−u_T, −u_L), u_T and u_L being the velocities of the hub on the axes T and L of the tyre (wheel+0x174, +0x17C, `spec_pneu_joueur.md` §3.4); **if |u_L·u_T| < `MinSpeed`** (the product, not the norm), u_T is multiplied by |u_L·u_T|/`MinSpeed`; mean of the angles **weighted by Fmax**;
   - L(v) (`Steer Ratio Speed`, `SteerLockSetting`, top of `SteerLockRange`) and φ(v) (0.95 × `Speed Sensitive Steering`, 64 m/s) of B.5; v = norm of the body's velocity;
   - search for the position p (0 to 1 over the axis's travel) whose angle "axis curve at p × sign × L·φ" equals the mean: bisection from 0.5 while the interval is 0.02 or more (6 rounds), then one secant step between the last two points; the curve is that of B.2 applied to the raw value p·R + r_min, **without** the rule "raw 0 → −1" (`sub_4A61D0`);
   - n = |p* − (current raw − r_min)/R|.
2. **Sum of the hits** (`sub_568B40`): adds two vectors (force and moment) to the force feedback object; its only caller is `sub_572390` (addition of an external force to the body), whose only caller is `sub_5A7780` (application of the records of the player's collision pass). Only the forces 40·J·e of the player's passes enter the hit.
3. **Names of the keys** (`sub_4A6EB0`): two tables of 16 characters (DIK 0 to 89, 128 to 215; code 0 is called "PAUSE"); several entries are "-EMPTY-"; in the second, the codes 185 to 198 take up the names of the first (DIK 197, Pause, is displayed "NUM_LK") and the Windows keys are at 212 to 214 ("LF WIN", "RT_WIN", "APPS"). Type 1 has a table of 193 names of 9 characters (codes 0 to 192), in line with §2.3, typos 182 and 188 included.

### 10.2 Uncertainties of the port (M, to be checked on the real game or a real steering wheel)

1. **Direction of the angles of the neutral zone**: u_T and u_L are taken in the frame of the steered tyre (L = a × n, T = n × L), so that the mean angle is the slip relative to the wheel, compared with an absolute steering angle. The port does it as it is (`ffb.c` `neutral_core`); if the velocities stored in wheel+0x174 / +0x17C were in the car's axes, the angle would be the absolute direction of the hub (same result when stopped and in a straight line, not in a curve).
2. **Pushes given by another car**: the port applies them through `phys_apply_impulse` (`spec_contact.md` §8.4); they do not go through `sub_5A7780` in the port and do not count in the hit (point 2 above: only the player's passes enter it).
3. **Modes of the keys not named by `sub_4A6B70`**: put back to mode 0 at each setting of the bindings (the game might keep the mode of an old binding).
4. **`Basic Controls` 1**: Shift Up and Shift Down taken from the keyboard defaults (56 and 184) like the pedals and the steering.
5. **Question "… is currently used for …"**: an input of a pad answers it only at its start (a button already held does not restart the waiting); the game's exact reading during the question is not traced.
6. **Thresholds `update thresh`**: the period is compared with the same threshold 10,000·⌊threshold⌋ as the offset.
7. **ω_f**: front right wheel if it touches, otherwise front left if it touches, otherwise 0 ("otherwise of the front left" read as "if it touches").
8. **Direction of the hit on two axes**: the components (x, −z) of ΣF converted to integers by truncation.
9. ~~**Mimic Steering on another car**: the port has neither the rotation of the wheels nor the surfaces of the AI's cars~~: done on 18 November 2026 (`spec_finitions_pc` §5): rotation, front contact and terrain of each wheel of the watched AI, taken at its tick. For a replay, the recorded rotations serve (no contact or terrain recorded).
10. **Rumble pad** (`FFB Device Type` 3): axes Y and X, offset of the engine, hit (1, 1) in 0.3 s ported; the jolt at the change of surface and the dirt / gravel vibration: read and ported on 15 November 2026 (§14.3).
11. **Automatic pause at the loss of the focus** (§4.4): not ported at step D1 (the Reset FFB at the return of the focus is); to be connected with the focus of `plat_pc_input.c`.
12. **Enumeration again at the start button of the menus if a G27 is present** (§6) and **creation of a profile with a G25 / G27** (§7.3): ported (§14.5 point 2, §13.5).

---

## 11. Additions of step D1, PC side (14 November 2026)

Read during the writing of `platforms/pc/src/platform/plat_pc_dinput.c`, in the working copy `p1_frmot/rf.i64` (outputs `p1_frmot/g1.txt` to `g5.txt`; `cmd.txt` put back as it was), in the sources of SDL 3.4.18 and on the development machine. Behaviour only; no code of the exe is reproduced.

### 11.1 Details read in the exe (H)

1. **Opening of a pad** (`sub_4B3D70`, after the test of the name "Logitech G27"): unacquisition, simple DirectInput joystick format, exclusive cooperation in the background (on the game's window); if the cooperation or the reading of the capabilities fails, the game stops there for this device (no dead zone, no acquisition); otherwise dead zone 0 on the whole device (property per device), acquisition, then the reading of the capabilities and the ranges (`sub_4A82D0`).
2. **"LEDs" object of the G27** (`sub_4A4C80`): it keeps a command number (0), a version number (1) and the pad's device. **Sending** (`sub_4A4B90`): a driver's own command (DirectInput "escape", the device's Escape method) with command 0 and an input block of 20 bytes: the size of the block (20), the version (1), then three floats: the engine speed, the engine speed at which the first LED lights up, the engine speed at which all are lit; no output block. Without a device, the sending returns "invalid pointer" without doing anything.
3. **Creation of an effect** (`sub_4A84F0`): DirectInput 6 effect structure (size 56 bytes in 32 bits, with the start delay), Cartesian coordinates and axes given by their offset in the format, infinite duration, no sample period of its own, effect gain 10,000, no trigger button, delay 0, no envelope (except the hit), shape of the wave chosen by the type of the key (`wave type`). The actuator axes are recognised by the description of the object at its offset ("actuator" flag) and, for the springs, by the enumeration of the device's axes.
4. **Update** (`sub_4AA060`): the parameters of the effect itself are sent with "no restart" (DirectInput: type-specific parameters + do not restart); for the hit, the direction too, then the effect is started (`Start`) without a flag. **Pause**: device commands "actuators off" then "actuators on". Exit from the kerb: stop of the effect.

### 11.2 What the PC port does

- **Everything through DirectInput 8**, like the game: enumeration, opening (1 above, with the double pass of §1.1), reading, effects (3, 4), LEDs (2). SDL3 keeps only the window, the focus, the keyboard, the mouse and the pad of the menus; it is kept out of DirectInput. The uncertainties 1 (order of DirectInput) and 10 (scale of Z of the XInput pads) no longer apply: the order is DirectInput's and the XInput pads are read through DirectInput, as the game reads them.
- **Remaining differences** (named in `docs/PORTING_PC.md` §6.7): keyboard read by SDL (no `Keyboard Flags`), the port's cooperation window, timer of 3 s on the real clock, thread at 9 ms not ported.

### 11.3 SDL 3.4.18 compared with DirectInput (read in its sources; why the port does not use it for the pads)

1. SDL's DirectInput pads: axes present stored one after the other (by offset, without saying which is which), range imposed at −32,768…32,767, dead zone 0 per axis; at the opening of a force feedback device: reset of the force feedback and **the driver's centring put back** (which the game never does).
2. SDL's DirectInput haptics: infinite duration converted to 0xFFFFFFFF × 1,000 µs on 32 bits, i.e. an effect that stops after **71.6 minutes**; periods, durations and envelopes in milliseconds; gain in per cent; each effect on all the actuators (3 at most); update without "do not restart" (the driver may restart the effect); pause through "pause" (the effects freeze) and not "actuators off"; no escape.
3. SDL's other drivers (XInput, HIDAPI) present the pads in the layout of a console pad, not in DirectInput's.

### 11.4 Observed on the development machine (Windows 11)

1. An Xbox Series X|S pad on Bluetooth LE is seen by DirectInput as "Périphérique d'entrée compatible Bluetooth LE XINPUT" (045E:0B13) with X, Y, Z, RX, RY, **16 buttons** (not 10 like the wired Xbox 360 pad of §7.2), 1 hat; at rest X, Y, Z, RX, RY are 32,767 (on 0…65,535), RZ and the sliders 0 (missing), **the four hats −1** (centred, the missing ones included): a device without a hat therefore does not read "up".
2. Two programs acquired the same pad exclusively at the same time, without loss of reading: DirectInput's exclusivity is not enforced between programs for this HID device (M on the generality: force feedback steering wheels not tried).

---

## 12. Additions of 14 November 2026: the null input and the port's tests

Taken from the rules already established (§1.3, §3.1, §3.3, `spec_reglages.md` B.2) and checked on the port (journals of the game's path on the PC); the exe was not read again for this point. No code of the exe is reproduced.

1. **Only an empty slot gives an exact null input.** A device plugged in and left at rest generally gives a small value: the curve has the centre r_min + `Center`·R, i.e. 32,767.5 on 0…65,535 with `Center` 0.5, and a pad at rest read 32,767 (Xbox pad seen through DirectInput, §11.4) gives 0.5 / 32,767.5 ≈ 1.5·10⁻⁵ of the half-axis −. With `Dead Zone` 0 (the profile `xfg`, the shipped files), nothing removes it: the only dead zone is the file's (§3.3), the analogue filter (§3.4) does not erase a constant value. The car therefore receives, with the profile `xfg` (steering on X± of pad 1, Accelerate on Z−, Brake on Z+), 1.5·10⁻⁵ of steering to the left and 1.5·10⁻⁵ of throttle; and the pad's missing axes (RZ, sliders) read their half-axis − at 1 (§3.1) for any command that would be bound to them. These values are enough to change a car's path by a tenth of a metre a few seconds after the start (port, `walldrive`).
2. **Port, test word `nopad`**: during the driving, the three slots read empty and no key is pressed (in addition to the pad of the menus); a test no longer depends on what is plugged in. It is not a behaviour of the game, only a test tool.
3. **Port, the Vita's path** (`~Vita Pad Bindings` 1): the same curve on the range 0…255 of the Vita's sticks, centre 127.5; a stick at 128 (the rest that `nopad` gives) reads 1/255. This path and the game's therefore do not receive the same input "at rest": to compare two simulations, take the same path.

---

## 13. Additions of 15 November 2026: XInput pads of the PC, list of the presets, new profile

Read during the work on the XInput pads of the PC (branch `xinput` of `rfvita`, `rfpc`), in the working copy `p1_frmot/rf.i64` (outputs `p1_frmot/xi1.txt` to `xi7.txt`; `cmd.txt` put back as it was), on the development machine and in the files of the interface (`UIData/UI.OSC`, read-only). Behaviour only; no code of the exe is reproduced.

### 13.1 The PRESETS list of the commands page (H, `sub_4E8BB0`, `sub_4E8B00`, `sub_4E5700`, `sub_4D09F0`, `sub_4DE7C0`, `sub_4C5650`, `sub_60E1C0`, `sub_60DCA0`)

1. `APP_DROPDOWNSPINBOX_CONTROLLERFILE` is a generic file list of the game set on the pattern `*.ini` (the constructor writes the pattern from the extension), without search in the subfolders, with sort 0.
2. Filling: the folder is the string `ControllerDir` (read from `Config.ini`, `UserData\Controller\` by default); the files of the folder that follow the pattern (the folders left out) are collected by the Windows file search, then **sorted by file name, extension included, in increasing order of the bytes** (case-sensitive comparison: the capitals before the lower case; the other sorts of this generic list, decreasing and by date, serve other pages). **No file is opened**: any `*.ini` of the folder is offered, controller file or not.
3. Text of each entry: the name without the folder and without the extension (cut at the last dot), **put in capitals** ("LOGITECHG27"). The text is a string allocated to its size; the full path is formed in a buffer of 256 bytes: no other length limit.
4. Entry chosen: the one whose text equals the current name kept by the game (a string written by `sub_4C5650`: the name without folder or extension, **25 characters at most**), or, when it is empty, the first; the arrows go round (before the first: the last; after the last: the first). The callers of `sub_4C5650` were not followed (M: the choice made in the page, or the file loaded).

### 13.2 What the port does with it (`controls.c` `controls_presets_scan`)

- The game's path (the PC): all the `*.ini`, sorted and shown as in §13.1; two folders: the port's own copy then the installation's, read only (a file added to the installation after the first launch is offered); for an equal name, the copy wins; a preset of the installation is read there and only the profile's file is written; "Save" refuses a name taken in either and writes into the copy. `PS Vita` (the port's file for the Vita's pad) is not offered. No bound on the number or the length.
- ~~Named difference: the current name of 25 characters at most is not ported~~: ported on 15 November 2026 (§14.2 point 1).
- Before this work, the port offered only the files where it read `Control - `: the four oldest shipped files (null bytes in the header line: `AZ Keyboard`, `LogitechDFP360Degrees`, `LogitechWingManFF`, `LogitechWingManFFThorsten`) were missing.

### 13.3 The XInput pads seen through DirectInput (development machine, Windows 11)

1. An XInput device is recognised in DirectInput's list by "IG_" in the device's HID path (Microsoft's rule, "XInput and DirectInput"): Xbox Series X|S pad on Bluetooth LE, `HID\{00001812-…}&DEV&VID_045E&PID_0B13&REV_0509&…&IG_00`.
2. A Bluetooth LE pad in standby is seen neither by DirectInput nor by XInput (the HID device is "not present"); switched on again, it takes back the first slot.
3. SDL 3.4.18's XInput driver (the one that serves when SDL is kept out of DirectInput) names it "Xbox Series X Controller", path `XInput#0`, same vendor and same product as DirectInput (045E:0B13). At rest through XInput: sticks at the centre (to within a few units), triggers at 0.
4. The game reads these pads only through DirectInput (triggers combined on Z, no force feedback: §7.2, §11.4). The port choice `~XInput Pads` (PC 1) reads it through XInput at the same place, with DirectInput's layout (X, Y, combined Z, RX, RY, buttons 1 to 10, hat 0) and, in addition, each trigger on its slider (S0 LT, S1 RT: 0 released, 65,535 pressed) and its two motors as actuators X and Y; 0: DirectInput's view, like the game (`docs/PORTING_PC.md` §6.9).

### 13.4 The rumble pad on an XInput pad (deduced from §5; nothing more to read in the exe)

1. The game addresses its effects to actuator axes of the device (§5.2); with `FFB Device Type` 3, the steering, its hit and the kerb go on Y, the engine and the brake on X, the hit on X and Y. It has no means of addressing the motors of the triggers: the vibration of the triggers is not "what the game does".
2. Which motor is X or Y and how a force becomes a motor speed belongs to the device's driver, not to the game: port choice (X the left motor, heavy; Y the right, light; the value of each running effect at the instant, offset plus magnitude times the wave, or the level of the constant force under its envelope, its size summed per motor; the conditions give nothing to a motor).
3. The two terms of the rumble pad marked M in §5.4: read and ported on 15 November 2026 (§14.3).

### 13.5 New profile

The rule of §1.4 (G25 / G27 as pad 1 → `LogitechG25.ini` / `LogitechG27.ini` as controller file of the new profile) is ported (`controls_new_profile`), with `Basic Controls` 2 / 3 / 1 otherwise (§14.1 point 5). The driving preset "Xbox Controller (XInput)" that the port added there is removed (the user's choice, 15 November 2026).

---

## 14. Additions of 15 November 2026: controller file of the profile, presets, rumble pad, input thread, keyboard

Read in the working copy `p1_frmot/rf.i64` (outputs `p1_frmot/c2a1.txt` to `c2e2.txt`; `cmd.txt` put back as it was). Behaviour only; no code of the exe is reproduced.

### 14.1 The controller file: when the game reads and writes it (H)

1. **The register** of the controller file (`unk_AAE2D8`) keeps a **current path** (the file where it is written) and the last path read.
2. **Reading at the loading of a profile** (`PlayerFile`: `sub_45C070` → `sub_4A35B0` → `sub_4A3350`): the current path becomes the profile's folder plus `Current Control File` plus ".ini". If it is not the last one read, the game first applies the preset `Basic Controls` **2** (that of pad 1) if a pad 1 is plugged in ("present" flag of its object, set at the opening), otherwise **1** (keyboard), then reads the file on top (only the keys it contains change). A missing file therefore leaves the bindings of this preset; a command missing from a file keeps the preset's value (not the registration default). The key `Basic Controls` read in the file is only a value (nothing is applied again).
3. **The preset `Basic Controls`** (`sub_4A1FD0`) sets the value of the key `Basic Controls`, then, for 1, 2 and 3, the six driving commands (pedals, steering, paddles: keyboard for 1, axes X and Y and buttons 11 and 12 of pad 1 or 2 for 2 and 3) and 86 other bindings: 56 keys (the keyboard preset of `spec_commandes.md` §1.5) and **30 unbound commands** (0, 89): the 15 of the free camera (Camera Slow Move to Camera Zoom Out), the three of the boost, Zero Free Move, Restart Race, Push To Talk, Push To change camera view, Reset Force Feedback and the seven displays (Standard Display to Standings Display). **The 41 others are not touched** (direct gears, Neutral, seat, looks up / down / tilted, Handbrake, Ignition, Starter, Horn, Quick Chat 1 to 9, External Signal, Toggle AI Control, Driver Hot Swap, Passenger Select, Display Vehicle Labels, Time Acceleration): they keep their binding (at the first profile, the registration default). With 0 (Custom), nothing is set.
4. **Writing**: `sub_4A0270` writes the whole register (section `[CONTROLS]`, each key with the game's comment, the bindings without a comment) **at the current path**. It is called only by the saving of the profile (`sub_45C3B0`, "Attempting to save to", which writes the PLR first) and by `sub_4A34B0` (creation of a profile, Save of a preset). The saving of the profile comes from `PlayerFile::Setup` (`sub_45C780`: saving then reading: change of profile), `PlayerFile::Post` (`sub_45C7E0`), `PlayerFile::Enter` (`sub_45F470`) and from two handlers of the interface (`sub_4C55C0`, `sub_4ED5E0`). **The capture writes nothing itself** (`sub_4D7150`, `sub_4ACFD0`, `sub_4D6E00`: the register in memory, the `Center` through the key); it is written at the next saving of the profile. The keys set by the options pages likewise.
5. **New profile** (`sub_45C600`): current path = profile's folder + "Controller.ini"; register put back to its defaults, `Basic Controls` 2 if a pad 1 is plugged in, otherwise 3 if a pad 2, otherwise 1 (`sub_4A3430`, with the force feedback preset of the level, `sub_4A2620`), file written; then, if pad 1 is called "Logitech G25 Racing Wheel…" or "Logitech G27 Racing Wheel…", `LogitechG25.ini` or `LogitechG27.ini` read on top (§14.2), then profile saved.
6. Comments: in the files written by the game, no `Control -` line carries one; the `Dead Zone` of each axis carries "Controller n X" and only `Axis [00, 00] Center` carries that of `Center` (LogitechG27.ini).

### 14.2 PRESETS, Load, Save (H unless stated)

1. **Current name** (`dword_73C28C`): written by `sub_4C5650` (called by the file list through a function pointer when an entry is chosen, M on the exact moment): the name of the file without folder or extension, **cut at 25 characters**. The initial selection of the list (`sub_4D0C00`) is this name, or the first entry when it is empty. The capture does not touch it.
2. **Load** (`sub_4C31D0`): reads `<ControllerDir><current name>.ini` (`sub_4A0130`: path formed, ".ini" added if it is missing) into a separate object and applies it **on top of** the register (`sub_453790`: only the keys of the preset change), then redoes axis constants, modes and fixed keys. A file not found (empty name, cut name) loads nothing and **displays nothing**. Nothing is written at the moment; the register goes to the current path at the next saving of the profile. The preset read is never written.
3. **Basic Controls** on the name of a pad (`sub_4E4690`): the same `sub_4A0130` with this name (G27: "LogitechG27").
4. **Save** (`sub_4CEEB0`, "Controller file already exists" if the name is taken): `sub_4A34B0` on the register itself with the typed name and `ControllerDir`, without a reset: **the register's current path becomes this preset** and the register is written there. Until the next loading of a profile (§14.1 point 2, which puts back the profile's path), each saving of the profile therefore writes the register (captures and settings included) **into this preset**, in addition to the profile's file. Without a Save during the game, the presets are never written; at the restart, the profile reads its own file again.

### 14.3 Rumble pad (`FFB Device Type` 3), the two terms of §5.4 (H; resolves §10.2 point 10 and §13.4 point 3)

In the update per frame (`sub_4AA060`), the loop over the four wheels collects, for each wheel that has a terrain: the sum of the terrain sound classes (dry 17 … rumble 22), a "dirt or gravel" flag (20, 21) and the "kerb" flag (22) with the pull T. Under N (not driving) the pull is set to 0, and without `Mimic Steering` the two flags too.

1. **Hit** (effect 8), only outside pause and without N, the effect existing: if the type is 3 and the sum of the classes differs from the one kept, the new one is kept and, if the old one was not zero, **(ω_f / 300) × 40,000** is added to the first component of the sum of the hits of the frame; the rest is that of §5.4 (magnitude = 0.1 × `jolt magnitude` × |ΣF|, direction (1, 1) on the pad).
2. **Kerb** (effect 9): active on a kerb, or, with type 3, on dirt or gravel; nothing is sent when ω_f = 0. Type 3: on a kerb, magnitude 0, **offset = (ω_f / 300) × `rumble strip magnitude` × 10,000**, period sent (ω_f / 300) × 10,000; on dirt or gravel, **offset = (ω_f / 300) × magnitude × 8,000**, **magnitude = 0.75 × this offset** (not bounded), **period = 2 × (2π·10⁶ / `freq mult`) / ω_f** (half the frequency of the kerb); offset bounded to ±10,000. Other types: §5.4 (period at most 2·10⁶, otherwise 10⁶ and nothing).
3. **Sending** of effect 9: at the arrival (neither of the two flags at the frame before), the effect is restarted with the parameters it had (the new ones at the next frame); afterwards, in pause, zero (period 10⁶); otherwise sent if `update thresh` is 0, if the **period** moved by more than 10,000·⌊threshold⌋ (the offset is not compared) or if the magnitude falls to 0. At the exit (no more kerb, nor dirt on the pad, whereas there was), the effect is stopped and the flags reset to zero.

Port: the terrain of each wheel is that of the triangle that the game keeps for it, **in the air included** (established on 18 November 2026, `spec_finitions_pc` §5: triangle of the multibody's wheel for the player, last probe for an AI); −1 only for a torn-off wheel or one without a triangle. Before: −1 as soon as the wheel left the ground.

### 14.4 The fixed-rate input thread (H; completes §1.2, §3.6 and `spec_reglages.md` B.3.1)

The thread (`StartAddress`) initialises the ring of 16 **intervals** at 0.009 s, then, under the inputs' mutex: if the time elapsed since the previous sample does not exceed 6.75 ms, it gives back the mutex and sleeps (9 ms − elapsed); otherwise it takes a sample (`sub_4AB950`: the next cell receives the elapsed interval, the stopwatch restarts, the element tables of the **three pads** are read — not the keyboard —, then the 19 bindings of the physics step) and sleeps 9 ms. It also handles the messages of its window. The alignment of the interpolation in `sub_4AD200` (targeted instant) remains uncertainty 3 of `spec_reglages.md`. **Port: not ported** (reading per frame, like `Fixed Rate Inputs` 0): it would need the instant of each physics step and commands per step in the physics, and a reading of the pads outside the main thread (impossible for the XInput pads, read by SDL on the main thread).

### 14.5 Keyboard, timer, start with a G27 (H unless stated)

1. **Timer of 3 s** of a lost device (`sub_4A5F70`): compared with `dbl_9D5C88`, the game's global elapsed time in seconds (the one that also dates a blocked key, `sub_4A58B0`, and serves as the divisor of the counter "Ovr"); M: real time. The port counts on the real clock: equivalent.
2. **Button LOAD CIRCUIT** (`sub_4E3B50`): vehicle allowed, then, if the object of the G27's LEDs exists, the inputs are redone (`sub_4A77C0`, `HWInput::Setup` `sub_4B3FB0`, `sub_4B3B60`, `sub_4B3D00`) before the loading of the session.
3. **Keyboard Flags** (§4.1): the PC port opens DirectInput's system keyboard on the game's window, foreground if bit 1 (the game's `byte_AAD7A8` is not followed, M), Windows key blocked without bit 4, foreground and background swapped once if refused; never exclusive (named difference: it would cut the keyboard messages that the port's text boxes read).

### 14.6 Analog Control Filter (port)

Ported as `spec_reglages.md` B.3.2 without the thread (one value per frame): history of 10 values per command, truncated mean of the last `Filter Samples` for the bits of the mask, the steering on (right − left), only for a command bound to an axis. The port has no clutch yet (bit 16 without effect).

## 15. Additions of 15 November 2026: the paddles at one press out of five, the commands of a frame without a step

The user's finding (PC, Xbox pad, Shift Up on B and Shift Down on X captured in the commands page): one
gear shift out of about five. Nothing new to read in the exe: the rule is in §1.2 and in `spec_commandes.md`
§1.3, §1.4 and §4.2 to §4.4; what follows gathers it (H) and gives the cause in the port.

1. **The game** reads its devices once per frame (and, with `Fixed Rate Inputs`, every ~9 ms in the thread of §14.4);
   its world loop runs at each frame, and its commands read once per frame (aids, Pit Request, Speed Limiter,
   Ignition, Starter, cameras, Display Mode…) act at the frame of the press. The player's step (1/360 s) takes the bytes
   read last: Shift Up, Shift Down and Neutral are **holds** (mode 2), whose edge the step makes itself (the
   sequential direction that changes from one step to the next). A press held during a frame followed by a step therefore always gets through,
   whatever the frame rate.
2. **The cause in the port** (measured on `rfpc` 2c252e9, window of 1280 × 720 at 165 frames/s, 0.36 steps of 1/60 s per
   frame, like the user's journal): the port took the edge of the press at the frame (`edge`) and gave it only
   at the first step of the frame; a frame without a step (two out of three at 165 Hz) lost it. Same loss for all the
   commands read once per frame (Speed Limiter, headlights, Pit Request, cameras…). Neither SDL, nor the double opening of the
   pad (the pad of the menus and JOY1 read its state without consuming it), nor B and X of the pad of the menus (without effect in the car
   outside the Esc box) have anything to do with it. Simulated pad (`window.txt`, `xpad press B` / `X` held 7 to 20 frames,
   40 to 120 ms): 50 presses seen, **16** gears shifted; after the fix, 50 out of 50 (30 out of 30 at 2,500 frames/s, without
   vertical synchronisation; 40 out of 40 for presses of a single frame).
3. **The fixed port** (`main.c`, `step_commands`): Shift Up, Shift Down and Neutral (and the port's reverse) give
   their held bytes; the direction is made like the game (both together: nothing, or neutral and direction 2 with
   `Alternate Neutral Activation`) at each frame where the game would have a step (its own is 1/360 s: at least one per frame
   up to 360 frames per second), and the request goes at the first step of 1/60 s of the next frame that has one; the commands read once per frame of a frame without a step wait for the next frame that has one (the
   simulation has not moved between the two). Details: `docs/PORTING.md`, "Commands of a frame without a step".

## 16. Additions of 16 November 2026: the targeted instant of each step, the thread at 9 ms, its reading

Read in the working copy `p1_frmot/rf.i64` (outputs `p1_frmot/k1.txt`, `k2.txt`, `k3.txt`, `k5.txt`; `cmd.txt` put back as it was): `sub_4AD200`, `sub_4AB950`, `StartAddress` (`004ABB50`), `sub_4B3A70`, `sub_4A6760`, `sub_4A7CE0`, `sub_4A7C80`, `sub_4AD180`, the end of `sub_4625A0`, the call of `sub_57BE30`. Behaviour only; no code of the exe is reproduced. Resolves uncertainty 3 of `spec_reglages.md`.

### 16.1 What the step receives (H)

`sub_57BE30` calls the input layer **at each step of 1/360 s** of the player's car with the duration of the step and the **game time of the end of the step** (time of the step + duration). It returns: steering, throttle, handbrake, brake, clutch (floats), the direct gear request (integer, −2 none), then five bytes: Shift Up, Shift Down, Neutral, TC Override, Launch Control.

- **Digital ramps** (§4 of `spec_reglages.md`): made **in this layer, at each step, with the duration of the step**, on the current "pressed" byte of the binding (the one of the reading per frame, even with the thread). A command whose binding is a half-axis takes its value (interpolated with the thread, filtered), and the state of the ramp receives it too. The digital clutch: pressed, 1 at once; released, −10·K·dt; weighted: the rule of the others with K = `Keyboard Clutch`.
- **Direct gear**: only if one of the eight bindings 32 to 39 is not `(0, 89)` (flag computed with the bindings): the highest pressed from 7 to 1, then reverse; none pressed: 0 (neutral) with `Gear Select Button Hold`, otherwise −2.

### 16.2 The thread and its ring (H)

- Created with the inputs (`sub_4B3A70`, "HWInput::Enter") if `Fixed Rate Inputs` is 1, with a mutex. It starts the ring of **16 intervals at 9 ms**, the most recent cell at the last place, the count of the samples at 0, its stopwatch reset to zero.
- Loop: under the mutex, if less than 6.75 ms have elapsed since the previous sample, it gives back the mutex and sleeps (9 ms − elapsed); otherwise it takes a sample then sleeps 9 ms. It also handles the messages of its window.
- **A sample** (`sub_4AB950`): the next cell receives the **elapsed interval** since the sample before, the stopwatch restarts, the count increases; the three pads are read (Poll and state, `sub_4A5F70`) in "thread" mode: each button and each hat direction keeps its **raw state** (down or not), without the mode of the command or an edge (`sub_4A7CE0` with its flag at 1); then the **19 bindings of the step** (0 to 7, 17, 18, 32 to 39, 46) store their value and their byte in their ring (16 values and 16 bytes per binding): a key, the state of the keyboard as the last reading of the main thread left it (the thread does not read the keyboard); a button, its raw state; a half-axis, |value| and the byte if it exceeds 0.5.

### 16.3 The targeted instant (H)

- **The lead L** (`dbl_756C68`), at the end of the world loop of each frame: v = (continuous game clock − time of the last step played) + Δt of the frame / 4, bounded to [0; 0.036 s]; L = the sum of the last four v divided by **8** (half their mean). The continuous clock is the game clock of the frame (`dbl_9D5C80`) plus the real stopwatch started with it (`sub_48E390`).
- **At each step**: the target, counted from the last sample, is d = (real time since the last sample + L) − (continuous clock − end of the step). In other words, the real instant targeted is the one where the clock of the frame was set, plus (end of the step − clock of the frame), plus L.
- **Forced reading**: if d exceeds 6.75 ms and the last sample is older than 2.25 ms, a sample is taken on the spot and d recomputed.
- **Search**: one starts from the last sample k; while d + interval[k] < 0, one goes back by one cell (d becomes d + interval[k]), at most down to the cell (last + 2); if one still hits the end, d = −interval[k] (the start of the interval).
- **Never backwards**: the absolute number of the sample and d kept from one step to the next; a target older than the previous one takes the previous one again.
- **Phase** = (d + interval[k]) / max(interval[k], 10⁻⁶), bounded to [−1; 2] (an extrapolation of one interval at most). Each half-axis is interpolated between the cells k − 1 and k then bounded to [0; 1] (`sub_4A7C80`); the steering is right − left of the two interpolated values. The **bytes** are those of the nearest cell: k if the phase reaches 0.5, k − 1 otherwise.
- **Analogue filter with the thread**: the `Filter Samples` values are taken on the previous pairs of cells, each at the same phase (the last pair is that of the target), then the truncated mean of §3.2 of `spec_reglages.md`.
- Without the thread (`Fixed Rate Inputs` 0): the values and bytes of the reading per frame, the filter on the history per frame.

### 16.4 Consequences

- With the thread, a button held for less than one interval (≈ 9 ms) can fall between two samples: the step does not see it (paddle, direct gear). A key of the keyboard is seen by the samples taken between two readings of the main thread.
- The commands read once per frame (`sub_461870`, cameras, HUD) do not go through the thread.

### 16.5 What the port does (`stepin.c`, `controls.c` `controls_sample`, `plat_joy_sample`)

- Each driving frame keeps its reading with its game clock (physics time reached + remainder to simulate) and the real instant at which it was taken; the port's steps of 1/60 s make six passes of 1/360 s, and **each pass takes the reading of the frame whose game time contains the end of the pass**: what the game's step would have read, a frame without a step included. Ramps, bytes, direct gear, clutch: per pass, like `sub_4AD200`. The lead L is made at the end of the steps of each frame.
- The thread: `stepin_thread_update`, when `Fixed Rate Inputs` is 1, on the game's path, with a platform that reads its pads outside the main thread (`plat_joy_sample`: the PC; DirectInput under a lock, an XInput pad through `XInputGetState`); ring, forced reading, search, guard and phase as above.
- **Named difference** `~Frame Inputs` (Vita 1, PC 0): on the console, the reading per frame (like `Fixed Rate Inputs` 0); the Vita's pad is sampled by the system only once per refresh (60 Hz): a thread at 9 ms would read the same sample again.
- Test word: the line `cmd steps:` every 5 s (passes, taken from an older frame, read in the samples, samples per second, frames kept at most, L).

---

## 17. Additions of 21 November 2026: a fourth controller (a separate shifter), the actuators of a wheel whose axes the device orders its own way, the zero bytes of a controller file

Read in the working copy `p2_input/rf.i64` (outputs `a1.txt` to `a3.txt`) and observed on the user's machine (Windows 11: a Cammus direct-drive wheel base, Cammus LC100 pedals, an Oddor handbrake and a Fanatec ClubSport shifter, each on its own USB port). Behaviour only; no code of the exe is reproduced.

### 17.1 What DirectInput lists on that machine (observed, a local diagnostic outside the repository)

Game controllers attached (`DI8DEVCLASS_GAMECTRL`), in DirectInput's order:

| Rank | Device | Type | Format axes | Buttons, hats | Force feedback |
|---|---|---|---|---|---|
| 1 | CAMMUS LC100 Pedals (3416:1019) | supplemental | Y, Z, RX | 0, 0 | no |
| 2 | ODDOR-HANDBRAKE (1021:8888) | supplemental | S0 | 1, 0 | no |
| 3 | CAMMUS DDWB Wheel Base (3416:1001) | driving | X, Y, RX, RY, RZ, S0, S1 | 96, 0 | yes: constant, ramp, the five periodic waves, spring, damper, inertia, friction, custom; actuator X |
| 4 | FANATEC ClubSport USB Adapter (shifter mode) (0EB7:1A92) | supplemental | none | 10, 0 | no |

- **The shifter is the fourth game controller.** The game takes the first three (§1.1) and ignores the next ones: the real game never sees it, whatever its buttons. Nothing about its usage or its lack of axes excludes it: DirectInput lists it in the game controller class like the others.
- **The wheel base's objects come in its own order.** Its axis objects, as `EnumObjects` gives them, carry the device's own offsets (`dwOfs` of `DIDEVICEOBJECTINSTANCE`, "offset in the native data format"), not those of the joystick format the game sets: the steering axis (HID usage X, the only actuator) is listed at offset 0x1C, which in `c_dfDIJoystick` is slider 1's; in the format it is X (`GetObjectInfo` by the offset of X gives that object, with the actuator flag). On the pedals, Y is listed at 0x08, RX at 0x00. A device whose native order is the format's (most Logitech wheels) hides the difference.
- With the device not acquired, `CreateEffect` accepts on X (by its offset in the format) a periodic, a constant force with its envelope, a friction and a damper, and a spring named by the object of X (`DIEFF_OBJECTIDS`); a spring on slider 1's offset in the format is refused (`E_INVALIDARG`). None was started.

### 17.2 How the game names the actuators (H, `sub_4A84F0`, `sub_4A5580`)

- **Steering, throttle, brake** (effects 0, 1, 2, 6 to 9): the axis of the binding's half-axis is an actuator when `GetObjectInfo` **by its offset in the format** (`DIPH_BYOFFSET`) answers an object with the actuator flag; the effect's axes are given **by offset** (flags cartesian + object offsets).
- **Springs** (effects 3 to 5): each pad with force feedback is walked by `EnumObjects` on its axes (absolute and relative); the callback `sub_4A5580` keeps, for each object with the actuator flag, **its object identifier** (`dwType`), 8 at most, in the device's order; the spring's axes are given **by identifier** (flags cartesian + object identifiers), the first with direction 1, the others 0. The rank k of this list is the key `FFB Joy[j] Axis[k] Spring …`.
- The game therefore never uses an enumerated offset: on the wheel base above, its steering force goes on X and its spring on the X object, both accepted.

### 17.3 A pair of another type (H, `sub_4A6680`, `sub_4A6EB0`)

- Resolution of a pair: type 0 a key, type 1 the tables of §2.3; **any other type leaves the binding on nothing** (key 89), without an error.
- Name of a pair: type 0 the key tables, type 1 the 193 names; **another type has no name** (empty).
- So a pair `(2, n)` in the controller file is read by the game as an unbound command, and shown empty in its controls page.

### 17.4 The zero bytes of a controller file (H, files)

- The game's first controller files (gMa1.000f, 2004 and 2005: `AZ Keyboard.ini`, `LogitechDFP360Degrees.ini`, `LogitechWingManFF.ini`, `LogitechWingManFFThorsten.ini`) hold 12 zero bytes in their first line (`//[[gMa1.000f (c)2005    ]] [[` then the zeros then `]]`). The game reads its files line by line: the keys after the first line are read (its presets with that header work in the game).
- A profile's controller file made from such a preset keeps that first line.

### 17.5 What the port does

1. **Port choice `~All Game Controllers`** (`port.h` `PORT_ALL_CONTROLLERS`; Vita 0, PC 1, the user's request): the game controllers past the first three take the slots JOY4, JOY5… (up to `PLAT_JOY_SLOTS_MAX`, 16), in DirectInput's order; the first three stay the game's JOY1 to JOY3, with the game's codes. An element of JOYn (n ≥ 4) is bound with the port's pair **`(2, 1000·n + c)`**, c the game's code of the same element on JOY1 (§2.3): JOY4 B1 = (2, 4013), JOY4 X− = (2, 4002), JOY4 P0U = (2, 4070). By 17.3 the real game reads such a pair as unbound and shows it empty: a file written by the port stays readable by the game (the other commands as they are). Reading, names ("JOY4 B1"), capture (walked after JOY3, the last active element winning), duplicates, the 9 ms thread: as for the game's three. The `Axis [d, a]` keys of JOYn use d = n − 1 (written only when the capture sets one). Force feedback: the steering, throttle and brake effects play on the controller of their binding, JOY4 onwards included; springs and `FFB Ignore Controllers` stay those of JOY1 to JOY3 (the file has no keys for the others). The combined axis of §2.8 point 6 stays that of JOY1 and JOY2. With the choice at 0: the game's three, the next ones ignored (journal), a type-2 pair bound to nothing.
2. **Actuators** (`plat_pc_dinput.c`): the list of 17.2 by object identifiers in the device's order (`PlatJoyInfo.actuator[k]` = the format's axis whose object it is, `PLAT_AXIS_NONE` for none); an axis is an actuator when its object is in the list (the game's test by offset); springs by `DIEFF_OBJECTIDS`, the other effects by the format's offsets. Before: the enumerated offsets were read as the format's, so on the wheel base of 17.1 the actuator was slider 1, the steering had no actuator (no steering, friction, damper, kerb, jolt or vibration effect) and the spring on slider 1 was refused.
3. **Zero bytes** (`settings.c` `load_into`): read as blanks, as `controls.c` already read the bindings. Before: the settings' parser read the file as a string, which ended at the first zero: none of the file's keys (`FFB Effects Level`, `FFB Gain`, the axes' `Center`, `Dead Zone`, `Sensitivity`, `Keyboard Flags`, `Steering Wheel Range`…) was read from a profile's file made from such a preset; the force feedback read `FFB Effects Level` 0 (its default) at every start, so no effect, until the force feedback options were touched in a session.

---

## 18. Additions of 21 November 2026: the force feedback strength slider goes from −100 % to 100 %

Seen by the user in the real game (21 November 2026): the strength slider of the force feedback pages (`APP_SLIDER_FORCEFEEDBACKSTRENGTH`, pages FORCEFEEDBACK and FORCEFEEDBACK_IN_GAME, "%d%%") goes from −100 % to 100 %; a negative value is how a player reverses the wheel's force from the menus. The port's slider went from 0 to 100 % and wrote `FFB Gain`, read in §5.8 as the slider's range. Read in the exe 1.255 (a working copy of the database) to find what the slider reads and writes.

### 18.1 The widget (H, `sub_4C7700`, `sub_4DF0C0`, `sub_4DF100`, `sub_4C7730`, `sub_4BBA50`)

- A slider class of its own (vtable `off_6BD2B0`), range **−1 to 1** given at its creation; its value is the widget's own number (0 at the creation), **not a key of a file**.
- Step: as for every slider of the game, the thumb stands on a whole pixel p of its track, 0 ≤ p ≤ W, W = x of the attribute's second `Offset_Pair` − x of its first (`sub_4FD0C0`); the value is min + (p ÷ W)·(max − min); an arrow key moves p by one, the mouse drags it (`sub_500280`, `sub_4FDD00`, `sub_5001F0`, `sub_500350`). Both pages use the attribute `slider_advanced` (`Offset_Pair` (218, 2) and (363, 18)): W = 145, one pixel = 2/145 ≈ 0.0138 (1.38 %).
- The refresh below first puts the value on its pixel: p = ⌊W·(v − min)/(max − min) + 0.5⌋; if p differs from the widget's last pixel, p is kept and the value becomes the pixel's (`sub_500280` → `sub_4FDD00` → `sub_5001F0`), so a value read from the file lands on the nearest pixel at the first frame of the page.
- **At the page's entry** (the pass of the page's widgets at +0x5C, `sub_513D80` → `sub_4DF0C0`): value = `FFB Gain` if `FFB steer force input max` > 0, −`FFB Gain` if it is < 0, **0 if it is 0** (`FFB Gain` as read from the file: within 0–1).
- **Each frame the page is shown** (the page's refresh of its widgets, `sub_514200` → +0xA4 → the class's +0xB0, `sub_4DF100`), with the value v:
  1. the text: "%d%%" of v × 100 **cut towards zero** (no + 0.5, unlike most sliders of the game);
  2. `FFB Gain` ← |v|, within the key's bounds 0–1;
  3. `FFB steer force input max`: if v < 0 and input max > 0, or v > 0 and input max < 0, input max ← −input max (its size untouched); unchanged at v = 0 or when input max is 0;
  4. `FFB rumble strip pull factor` ← −|pull| if v < 0, +|pull| otherwise (v = 0 included);
  5. the flag "force feedback options changed" of §6 ← whether the game is in state 3, 4 or 5: set in a session, **cleared** in the main menus (state 2).
  Nothing else changes: `output max`, the jolt, the vibrations, friction, damper and springs keep their values and their signs.
- The three keys are the controller file's: saved into it with the profile like every key of its registry (§14.1), with five decimals: `FFB Gain="0.70000"`, `FFB steer force input max="-11500.00000"`, `FFB rumble strip pull factor="-0.75000"`.

### 18.2 Use by the force feedback (H, `sub_4A84F0`, `sub_4AA060`)

- `FFB Gain` stays a number 0–1: the device's gain is 10,000 × `FFB Gain` (`DIPROP_FFGAIN`, at the first effect of each device, §5.3), the same for every effect; DirectInput's 0..10,000 never sees a sign.
- The sign is only in `input max` (effect 0, the steering force: §5.4 point 3, §5.6; and the sign of the Mimic Steering offset) and in `pull factor` (effect 9, the kerb's pull). The vibrations of effects 0, 6 and 7, friction, damper, springs and the hit are **not** reversed.
- **No effect when `FFB Gain` = 0**: `sub_4A84F0` skips each of its eleven slots when `FFB Effects Level` is 0 **or** `FFB Gain` is 0, so at 0 % the driver's gain and centring are left as they are (correction of §5.3).

### 18.3 Examples

- File `FFB Gain` 0.7, `input max` −11,500, `pull factor` −0.75: the page reads −0.7; at its first frame the pixel is ⌊145 × 0.15 + 0.5⌋ = 22, the value becomes 22/145 × 2 − 1 = −0.69655, the slider shows **"−69%"** and `FFB Gain` becomes 0.69655 (the file gets `FFB Gain="0.69655"` at the next save); the steering force and the kerb's pull are reversed, at a device gain of 6,966 (7,000 as long as the page was not shown). A file of 1.0 stays 1.0 (pixel 145) and shows "100%" or "−100%". Dragged to the pixel 109: 0.50345, "50%", `input max` 11,500, `pull factor` 0.75.
- File `FFB Gain` 0.7, `input max` 11,500, `pull factor` −0.75 (signs that disagree): "70%", and `pull factor` becomes 0.75 from the first frame the page is shown.
- File `input max` 0: the slider shows 0 % and `FFB Gain` becomes 0 as soon as the page is shown (no effect any more; with `input max` 0 the steering force did not exist anyway, §5.1).
- M: the text's product v × 100 is done by the x87 unit; under Direct3D's default single precision −0.7 × 100 gives exactly −70 (in double precision it would give −69). The port computes it in single precision.

### 18.4 What the port does

- `settings.c`: the slider's value is the page's own (key `~FFB Strength Slider`, never saved), range −1 to 1; read at the page's entry (`settings_ffb_strength_load`, from `apps.c` `apps_page_shown`); written to the three keys each frame the slider is drawn and at each move (`settings_ffb_strength_apply`, only the keys that change, then saved into the profile's controller file); text "%d%%" cut towards zero.
- `apps.c`: the slider's drawing sets or clears the flag of §6 as the game (`ffb_settings_mark`).
- `ffb.c`: no effect when `FFB Gain` is 0; the signs of `input max` and `pull factor` were already used as the game does.
- The pixel of the track, for every slider of the port (22 November 2026, `spec_pages_osc` §1.5): a file of 0.7 with a negative `input max` shows "−69%" and gets `FFB Gain` 0.69655 at the page's first frame, as 18.3; the bar and the pad's arrows move by one unit of the track (1.38 %).

---

## 19. Additions of 27 November 2026: the controllers kept in their slots (the port's choice)

The user's request (27 November 2026): a pad plugged in before the wheel takes JOY1, and every binding of the wheel then reads the pad. Nothing more to read in the exe: §1.4 holds (the controller file keeps no identity of a device; a pair names the rank of a device in DirectInput's enumeration, which follows the order the devices were plugged in), and so does §6 (the enumerations).

### 19.1 What the port does (port choice `~Controllers Keep Their Slots`, `port.h` `PORT_KEEP_CONTROLLER_SLOTS`; Vita 0, PC 1)

- **The memory**: beside the profile's controller file, in the port's own copy of `UserData` (`Controller.ini`: `Controller.slots`), the device of each slot: its DirectInput instance (`guidInstance`), its product (`guidProduct`: a HID device's vendor and product) and its product name. The controller file keeps the game's pairs: the real game still reads it, in its own order.
- **At each enumeration** (the start, the re-enumerations of §6, the profile's load, the port's `ControllerHotPlug`): each remembered slot takes the same device (its instance), then the slots still waiting take the same model (product and name), the first one left in DirectInput's order (identical models in their remembered order; a device plugged into another USB port, which DirectInput gives another instance); the new devices then take the free slots in DirectInput's order. A slot whose remembered device is away stays empty (its bindings read nothing, §1.3), unless the new devices have no free slot left (the game's three slots, or the port's sixteen, all remembered or taken). XInput pads take their DirectInput place the same way.
- **Recorded** at each write of the profile's controller file (its saves, a capture, a preset loaded into it) and at a profile's first load with the choice (the slots as they are): each slot holding a device takes it; an empty slot keeps the device it remembers.
- The force feedback follows the bindings' slots (§5.2), so it follows the devices. The names shown ("JOY1 B18") are unchanged.
- With the choice at 0: §1.1 exactly. PC manual, "Controllers kept in their slots (port choice `~Controllers Keep Their Slots`)".
