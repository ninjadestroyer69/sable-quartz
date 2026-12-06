# Behaviour spec: the dashboard's LCD display (pages of the MFD in the LCD target)

Clean-room study of `rFactor.exe` (v1.255) for the Vita port, written on 13 November 2026. It completes
`spec_hud.md` §6–§8 (pages and commands of the HUD's MFD) and `spec_aiguilles.md` §1 and §4 (render targets of the cockpit,
recognition of the displays). The addresses `sub_XXXXXX` / `dword_XXXXXX` serve as search landmarks. No Hex-Rays
output is copied: everything is described in prose, in tables and in constants.

Sources:
- IDA copy `p1_pneu/rf.i64` (batches `l1.txt` … `l14.txt` of the same folder); October decompilations
  `gauges/dec/*.c` and `pits/all_dec.txt`, read as landmarks;
- the player's files, read only: the cockpitinfo files of `GameData/Vehicles`, the unencrypted GMTs of the MAS
  (materials and stage flags), `cmaps.mas` (font `FONTLCD.BMP`), the PLR `UserData/xfg/xfg.PLR`, the controller
  files;
- the port, read only: `game/cockpit.c`, `hud.c`, `race.c`.

Certainty: **H** high, **M** medium. "Pen" means a position passed to the text drawing before scaling;
"px" a pixel of the LCD texture (origin at the top left, y downwards).

---

## 0. Short answer

1. **A single page variable.** The LCD reads the same page as the HUD's MFD, `dword_AB8854` (field +4 of the MFD
   object `unk_AB8850`). No other copy exists. The LCD therefore follows any command that changes the page, **whether the
   HUD's MFD is shown, hidden, or the whole HUD is masked**. **H**
2. **The LCD has its own layout.** The texts come from the same functions as the HUD: same labels, same
   values, same formats. They are placed at fixed positions in pixels of the texture (labels aligned on the right
   on x 140, values at x 150, rows every 45 px from y 5). Everything is written in the font `LCDFont`, at the scale
   `LCDScale` and in the colour `LCDAlphaColor`, without the HUD's colours. Pages 1 (standings), 2 (pits),
   3 (status) and 4 (aids) have a layout of the LCD's own; page 4 has only the icons, without labels. **H**
3. **At each frame**, for the watched car only and whatever the camera, the LCD texture is reset to
   the file's picture, then the current page is drawn on it. Nothing is cached, except the colours of the aid
   icons, recomputed only when the state of the aids changes. **H**
4. **Power and special cases.**
   - Player, ignition off: empty display (the background alone).
   - AI or remote car, engine running: pages 0, 1 and 6 normal; pages 2 to 5 replaced by "Pit Menu
     N/A", "Vehicle Status N/A", "Driving Aids N/A" or "Extra Info N/A".
   - Replay, instant replay included: empty display. **H**
5. **In the port** (Corrected on 22 November 2026: the port of 12 November 2026; the LCD was ported on 13 November 2026, manual "LCD display of the dashboard": `cockpit.c` `cockpit_lcd` draws the seven pages, with "N/A" and the power rule, §11 and §12 speak of the port's LCD; kept as history), `cockpit.c` draws only a partial version of page 0, whatever the page. Missing are
   pages 1 to 6, the "N/A", the power rule, the rounding of the game's positions and the drawing at each frame
   without rounding of the stopwatch (§9).

---

## 1. Keys of the car, connection, target

### 1.1 Keys of the cockpitinfo (`sub_5641F0`, defaults `sub_563D10` / `sub_563B60`)

The file is that of `Cockpit=` in the VEH. The upgrade lines are merged before the reading
(`spec_aiguilles.md` §2.1). Neither the HDV nor the VEH has another key for the LCD. **H**

| Key | Reading | Default | Role |
|---|---|---|---|
| `LCDFont=` | string, put in capitals; `.BMP` added if there is no dot | `FTIM24HUD` | font of the LCD, looked for in `<VehiclesDir>CMAPS.MAS` then in the loaded MAS (those of the car) |
| `LCDBackground=` | string, put in capitals | `LCD00.BMP` | **material name** of the GMT whose texture of the 1st stage is the LCD target |
| `LCDScale=(sx, sy)` | two floats | (1, 1) | scale of the glyphs; the game also keeps 1/sx and 1/sy |
| `LCDAlphaColor=(a, r, g, b)` | four integers, stored in ARGB `a<<24 | r<<16 | g<<8 | b` | `0xFFFFFFFF` | vertex colour of all the LCD's text (modulates the font) |
| `AidsFont`, `AidsBackground`, `AidsScale`, `AidsAlphaColor` | read; the font is loaded then freed | `FONTAIDS`, `READOUT.BMP` | **no drawing uses them**: the aids page is drawn in the LCD with the HUD's atlas (§4.5). The comment of the ISI cockpitinfo files says so: "technically useless, since it uses the LCDBackground". **M** for "no drawing" (no reading found outside the constructor and destructor) |

- No installed file provides `FTIM24HUD` nor a material `LCD00.BMP`. The defaults are therefore inert: a car
  without `LCDBackground` has no LCD. **H**
- No installed cockpitinfo gives `LCDAlphaColor`: everywhere, the colour stays `0xFFFFFFFF`, that is the font's own
  colour. **H**
- The PLR keys `HUD MFD`, `LCD Display Modes`, `Automatic Pit Menu` and `Load Opponent Cockpits` also play a part (§2,
  §5). **H**

### 1.2 Connection at the loading of the car (`sub_590A50` → `sub_566E00`)

- The connection takes place only once per cockpit object, if the graphics engine is ready, and only for the
  player, or for all the cars if `Load Opponent Cockpits` = 1 (`spec_aiguilles.md` §4.1). **H**
- **Target**: the material `LCDBackground` is looked for by its exact name in capitals, without removing the extension
  (`sub_5D98B0`). The target is the texture of its 1st stage at the current shader level. For the drawing to have an
  effect, this texture must have been created as a render target, that is have the bit 0x2 of the GMT's stage flags
  (`spec_aiguilles.md` §1.1). **H** for the search, **M** for the null effect without the bit.
- **Font**: loaded from `LCDFont` (`sub_5E3FC0`) into a font object of the display's own, with its factors
  sx, sy, 1/sx, 1/sy and its colour. **H**
- **Polygon of the aids**: if the target exists, a polygon of 72 vertices is created once, in pixels of **this**
  target (§4.5). The last state of the aids is −1, so that the first frame recolours the icons. **H**
- **Size of the target**: that of the file's picture (no reduction by the texture detail, a single level).
  All the readable installed LCDs are **256 × 256** (§7). **H**

### 1.3 How the text is placed in the target

Two modes coexist. **H** for both, from `sub_5E2980` (glyph), `sub_5E2E70` (measurement), `sub_4B81E0` and
`sub_4B8250` (placing).

**"Pen" mode, pages 0, 2, 3, 5 and 6 and N/A texts** (`sub_4B81E0`, flag 0):
- A constant expressed in pixels of the target, for example 140, is converted to pen by **rounding to nearest,
  even on a tie**: pen = round(140 / sx) (x87 `fistp`, the function `sub_433340`). The same goes in y
  with sy. Each constant is rounded separately: for a row k, y_pen = round(5/sy) + k·round(45/sy). **H**
- Each glyph is a quad of the **whole cell** of the font × (sx, sy). Its top left corner is at
  ((x_pen + 0.5)·sx ; (y_pen + 0.5)·sy) in px. The pen advances by the **unscaled width of the glyph**.
  The UVs and the width of the glyphs follow the ISI format of `spec_hud.md` §1. **H**
- **Alignment on the right** (flag 1 of `sub_4B81E0`, `sub_4B74A0`): pen = x_pen − trunc(sx × Σ widths). A
  **scaled** width is therefore subtracted from an **unscaled** position. The text is exact at
  sx = 1. Otherwise, its right edge falls at sx·x_pen + sx·Σ·(1 − sx) + 0.5·sx instead of x: with sx = 1.2, it moves back
  to the left. This peculiarity is to be reproduced. **H** for the code, **M** for the look in the game.
- Centred alignment (flag 2, `sub_4B74D0`): not used by the LCD.

**"Raw" mode, page 1 only** (`sub_4B8250`, flag 0x40):
- The positions are **fractions of the size of the target**: x = Xz + integer part(fraction × width),
  y = Yz + integer part(fraction × height), where (Xz, Yz) is the origin of the **HUD area** (`dword_9D5C2C`,
  `dword_9D5C30`, `spec_hud.md` §2). The game also adds it in the LCD texture. It is (0, 0) with
  `WidescreenUI=1` (default); with `WidescreenUI=0` on a wide screen, the LCD's standings are shifted by Xz pixels.
  **H** for the code, **M** for the width used (the target does not carry the "screen" flag 0x2000).
- Glyph at (x + 0.5 ; y + 0.5), size cell × (sx, sy), advance per glyph = integer part(0.5 + width × sx).
  The alignment on the right subtracts trunc(sx × Σ widths) from a position in px, so it is exact. **H**, **M** for
  the rounding of the advance (depends on a font flag not checked on `FONTLCD`).

**Common**:
- Measurement height of a text: trunc(sy × (cell − 2)).
- Colour: `LCDAlphaColor` for any text of the LCD.
- Before each page, the scale and the colour of the LCD's font are set again (`sub_5685D0`, `sub_565A70`). **H**
- The text is a buffer of quads drawn in the target, alpha blending like the HUD (`spec_aiguilles.md` §1.2). The
  target stays the rendering surface until the next change. **M**

---

## 2. Link between the LCD's page and the HUD's

### 2.1 The variable

- `dword_AB8854` is the page of the MFD object `unk_AB8850`. The field +8 is the chosen row of the pit menu
  (`dword_AB8858`), +12 the start of the scrolling of the pit menu **of the LCD**, +16 the time of the last key of the
  menu, +20 the timer of the automatic scrolling of the standings. **H**
- A single function writes it: `sub_4B9510`. It sets the page and, if `HUD MFD` ≠ 0, the display bit of the page in
  the HUD's MFD element. **H**
- The LCD (`sub_5685D0`) and the HUD's MFD (`sub_51C600`) read the same variable at each frame. There is **no page
  of the LCD's own**. **H**

### 2.2 Who changes the page

| Source | Effect on the page (so on the LCD) | Condition |
|---|---|---|
| Entry into a session (`sub_519AE0`) | page ← `HUD MFD` − 1 if `HUD MFD` > 0; otherwise the page keeps its value (0 at the first launch, otherwise that of the previous session) | at each session |
| `Display Mode` (control 11, `sub_4B9B00`) | next page 0 → 1 → … → 6 → 0, skipping the pages excluded by `LCD Display Modes` (below); if the HUD's MFD is shown (bit 4 of `HUD`), `HUD MFD` ← page + 1 | read at **each frame**, HUD visible or not, except during the playback of a replay file (`dword_7508EC` = 2) |
| Direct keys (controls 126…132, `sub_51C090`) | 126 → 0, 127 → 2, 128 → 4, 129 → 3, 130 → 5, 131 → 6, 132 → 1. With the HUD's MFD shown: the same key a second time closes the MFD **without changing the page** (the LCD does not move); another key changes the page and `HUD MFD` (values 1, 2, 3, 4, 5, 6, 7). MFD hidden: only the page changes. | read only when the HUD is visible (`sub_51E260`, method of the MFD element) |
| `Automatic Pit Menu` (`sub_519540`) | page ← 2. With the values 2 and 4, the MFD is also shown. The PLR's comment says "1 = change cockpit menu but do not bring up HUD". | at the entry into the lane (1, 2) or at the stop request (3, 4) |
| Exit from the lane (`sub_5195F0`) | if the MFD had been forced (2, 4) and the page is 2: the MFD is hidden again; the page **stays 2** (the LCD keeps the pit menu) | |

- **`LCD Display Modes`** (`byte_7548FC`, default 31) serves only `Display Mode`: 16 standings (page 1), 1 status
  (page 3), 2 aids (page 4), 4 engine and brake temperatures (page 5), 8 race info (page 6). Pages 0 and 2 are
  never skipped. The direct keys and the automatic pit menu ignore it. The LCD always shows the
  current page, even excluded. **H**
- **Peculiarity**: the direct keys write into `HUD MFD` the value 3 for page 4, 4 for page 3 and 7
  for page 1. At the next loading, the page is `HUD MFD` − 1 (2, 3 or 6). The LCD therefore reopens on another
  page than the one left. The port already reproduces this behaviour (`page_value` of `hud.c`). **H**
- **Up / Down / Inc / Dec** (controls 13 to 16, `sub_4B9B00`, read at each frame outside the playback of a replay file):
  - page 2: pit menu;
  - pages 0 and 1: `Realtime Splits`;
  - page 1: scrolling and `Standings Func` (`spec_hud.md` §6).

  The LCD shows it directly: chosen row of the menu, window of the standings. **H**
- Order in the frame: the instruments, LCD included (`sub_497010`), are drawn before the scene, and the commands
  (`sub_4BAE20`) are read after. A change of page therefore appears in the LCD at the next frame. **M**

---

## 3. Update per frame and power

`sub_497010` calls `sub_5687C0` once per frame for the **watched car** (`dword_756A64`), if it exists and
its control type (+8116) is not −1. There is no camera test. **H**

### 3.1 Flags computed by `sub_5687C0` (**H**)

| Type of the watched car | "powered" (digits, LEDs) | "normal page" of the LCD |
|---|---|---|
| 0 local player | ignition `byte_B1D6BE` ≠ 0 | yes if ignition ≠ 0 |
| 1 AI, 2 remote | engine field +12668 (0x317C) > 0 | yes if powered **and** page ∈ {0, 1, 6} |
| 3 replay | rpm (+164) > 0 | **never** |

`byte_B1D6BE` is the field +0x278E of the player's physics object (base `dbl_B1AF30`), that is the **ignition** of
`spec_freins_moteur.md` §2.6:
- it is off at the loading;
- it goes to 1 when the starter is launched, which happens when getting into the car from the monitor;
- the command `Ignition` (control 42, `sub_461870`) inverts it;
- it **stays at 1 when the engine stalls**. The LCD therefore stays lit with the engine stalled, and goes out only when the
  ignition is switched off. **H**

### 3.2 Dispatch `sub_5685D0` (**H**)

- **Pages 0, 1, 2, 4, 5 and 6.** If the font or the target is missing, nothing happens: no reset, and the
  texture keeps its last state. Otherwise:
  1. the scale and the colour of the LCD's font are set, then the target is **reset to the file's picture**
     (`sub_5CDA10`, GPU copy from the system copy);
  2. with the normal page, the page is drawn (§4);
  3. otherwise, for a powered AI or remote car, the N/A text of page 2, 4 or 5 is written (§4.8);
  4. in all the other cases (pages 0, 1, 6 of an unpowered AI, player with the ignition off, replay), the target stays
     on its background.
- **Page 3** (`sub_565A70`): if the target exists, it is reset (the font is not needed). Then come
  either the state of the car (§4.4), or "Vehicle Status N/A" (powered AI or remote car), or nothing.
- **Page 4**: `sub_5684C0` resets the target a **second time** before drawing the icons in it. **H**

---

## 4. Content of the pages in the LCD target

The examples in px are those of a 256 × 256 target with `FONTLCD.BMP` (cell 20 × 23, `cmaps.mas`) at the scales
(1.0 ; 2.0) (rTrainer) and (1.0 ; 1.7) (Howston, Formula IS, Rhez, Venom, ZR, Rayzor). §7.3 gives the complete
values and the case (1.2 ; 1.7).

Layout constants (`dword_742724` = 140, `dword_B1AF2C` = 140 + 10 = 150 set at the initialisation by
`sub_671CA0`, `dword_74271C` = 5, `dword_742720` = 45):
- xl = round(140/sx): right edge of the labels;
- xv = round(150/sx): start of the values;
- x240 = round(240/sx): right edge of the name of row 5;
- y0 = round(5/sy);
- step = round(45/sy), and round(45 × 0.84 / sy) for page 5.

### 4.1 Page 0 "Standard" (`sub_566A30` in the race, `sub_566C20` otherwise) **H**

The choice is made on the session type (`*dword_9C814C`): 7 (race) takes the race variant, any other value the
variant outside the race.

| Row | pen y | Outside the race | In the race | Functions (shared with the HUD) |
|---|---|---|---|---|
| 1 | y0 | `CURRENT:` / time | same | `sub_565FC0` → `sub_4B62B0`, `sub_4B6310` |
| 2 | y0 + step | `SECTOR n:` / time | `<driver ahead>:` / gap | `sub_4B6C90`/`sub_4B6D00` ; `sub_4B6DA0`/`sub_4B8E00` |
| 3 | y0 + 2·step | `SELF SPLIT:` / gap | `<driver behind>:` / gap | `sub_4B6640`/`sub_4B66A0` ; `sub_4B6E20`/`sub_4B8F00` |
| 4 | y0 + 3·step | `BEST SPLIT:` / gap | `BEST LAP:` / time | `sub_4B6850`/`sub_4B68B0` ; `sub_4B6440`/`sub_4B64A0` |
| 5 | y0 + 4·step | name of the reference driver | name of the author of the best lap | last buffer of the functions of row 4 |

- Rows 1 to 4: label aligned on the right on xl, value aligned on the left on xv.
- Row 5: the name alone, **aligned on the right on x240** (the HUD aligns it on the left on its column of values).
- Texts and formats identical to the HUD (`spec_hud.md` §7.1):
  - `CURRENT:` shows the last lap for 15 s (`flt_737FEC`), otherwise the current lap if it is timed, otherwise
    ` --:--.---`; format ` %.2d:%06.3f`, **to the millisecond, redrawn at each frame**;
  - gaps `+`/`-mm:ss.sss`, ` -n LAP(S)`, ` --------`.
- The data are those of the **watched car**.
- Example rTrainer (1.0 ; 2.0): tops of the rows in px 5, 49, 93, 137, 181; glyphs 46 px high; `CURRENT:` from
  x 69.5 to 140.5; value from x 150.5 (` 01:23.456` goes up to 236.5).

### 4.2 Page 1 "Standings" (`sub_5654E0`): layout of the LCD's own **H**

- Rows: min(N, 5), N = number of classified cars (`sub_4B7160`).
- Window: the same as the HUD (`sub_4B9260` on `unk_737FF4`), with the same `Standings Func` and the same offset
  (`dword_738000`). Scrolling the HUD's standings also scrolls those of the LCD.
- Row k (0 to 4), y = Yz + integer part((0.03 + 0.172·k) × H) in raw mode (§1.3), that is 7, 51, 95, 139, 183 px for
  H = 256:
  - place "1", "2"… aligned on the right on Xz + integer part(0.136 × W) (34 px);
  - `name:` aligned on the right on integer part(0.572 × W) (146 px). The name is cut as long as its scaled width
    exceeds integer part(0.42 × W) (107 px), and the first cut removes **two** characters (same loop as the
    HUD), the following ones one. The colon is added after the cut;
  - value aligned on the left on integer part(0.592 × W) (151 px).
- Values, identical to the HUD (`spec_hud.md` §7.2):
  - watched car: its best lap ` %02.2d:%06.3f` or ` --:--.---`;
  - outside the race: gap of best lap (` 00:00.000` when equal, nothing if the car is disqualified or without a time);
  - in the race: gap in time or ` +n LAP`/` LAPS`.
- **Differences with the HUD**: the watched car is **not** in green, everything is in the LCD's colour, and the cut
  width is 0.42 × the width of the target (instead of 0.095 × the HUD area).

### 4.3 Page 2 "Pits" (`sub_565F90` → `sub_4B95D0`, pen origin (2, 2), frame colour 0) **H**

- The rows are those of the pit menu of the **player's car** (`dword_756A6C` + 8120, 28 entries, same
  texts as the HUD: `sub_55F620`, `sub_55DA90`). The chosen row (`dword_AB8858`) is shared with the HUD. If it
  has only one option, it moves to the next one (`sub_4B7430`).
- Measurement: c = round(trunc(sx × width("WIJS")) / sx) / 4, in integer division, and row step
  lh = round(trunc(sy × (cell − 2)) / sy). With `FONTLCD`: c = 9 and lh = 21 at both scales.
- Label aligned on the right on the pen 2 + 11c − c/2 (97), value at 2 + 11c + c/2 (105). Row k at the pen
  y = 2 + k·lh.
- Visible rows: integer part(H/sy − 2) / lh, that is 6 at (1.0 ; 2.0) and 7 at 1.7.
- Scrolling: the start of the LCD's scrolling (+12 of `unk_AB8850`) is **distinct** from that of the HUD
  (`dword_AB9A0C`). It goes back to the chosen row if it is above, and advances until it is
  visible; only the visible rows of the menu count.
- **Frame of the chosen row**: six segments drawn in the target (`sub_5D75D0`, method of the target), in colour
  **0** (black; the HUD uses `0x00FFFF80`):
  - x0 = trunc(2·sx); x1 = W − 15 if W ≥ 300, otherwise x0 + 250 (252 for 256);
  - top = trunc(2·sy) + j·trunc(lh·sy), where j is the rank of the row among those shown;
  - two horizontal lines at the top (y and y − 1), two at the bottom (bottom and bottom + 1), a vertical one at x0 and one at x1.
  - **M** for the black: the alpha channel is ignored by the HUD's lines, which are visible with an alpha of 0.

### 4.4 Page 3 "Vehicle status" (`sub_565A70`): layout of the LCD's own **H**

1. **Damage picture.** If the HUD's composed texture `HUDDAMAGEBKGD` exists (`dword_AB98B0`), it is recomposed
   (`sub_4B92F0`, as for the HUD, `spec_hud.md` §7.4), then a white quad (`0xFFFFFFFF`, UV 0..1) places it in the
   target:
   - x 0.065·W, y 0.035·H, width 0.52·W, height 0.90·H, that is (16.64 ; 8.96)–(149.76 ; 239.36) for 256;
   - **peculiarity**: these four values are statics of the function, computed only once per process
     with the size of the **first** LCD met. The quad of each car is created once, with these values;
   - the HUD places the same picture at 75 % alpha.
2. **Texts**, in pen mode, in the LCD's colour (the HUD puts the tyres in grey `0xFFBABABA`):
   - `FUEL:` aligned on the right on round(178/sx), value on round(186/sx), y round(91/sy). The value (`sub_4B9110`)
     is "litres/laps" (`%d` rounded, `/n` or `/-`), or gallons `%.1f`, and **only if the watched car is
     the player's** (`sub_47FC20`); otherwise it is empty;
   - `PIT:` at the same x, y round(137/sy): next planned stop lap, or `-`;
   - tyre temperatures `%d` (average of the three measurements of the **player**, °C, or °F if imperial):
     - FL aligned on the right on round(55/sx), FR aligned on the left on round(110/sx), y round(15/sy);
     - RL and RR at the same x, y round(210/sy);
     - they overlap the damage picture, near the wheels.
   - Example (1.0 ; 2.0): tops in px 93 (FUEL), 137 (PIT), 17 and 211 (tyres).

### 4.5 Page 4 "Aids" (`sub_5684C0`, polygon of `sub_566E00`): icons only **H**

- Polygon of **72 vertices**: 12 icons × 2 triangles, as a list, placed at the creation in the px of the target:
  - 2 columns, x = 0.346·W and 0.346·W + 0.154·W (88.58 and 128.00);
  - 6 rows, y = 0.055·H + k·0.15·H (14.08 ; 52.48 ; 90.88 ; 129.28 ; 167.68 ; 206.08);
  - icon of 0.11·W × 0.145·H (28.16 × 37.12).
- UVs in the **HUD's atlas** (`HUDTEXTURE`, `dword_AB98A4`):
  - u 0.902–0.945 (left column) and 0.951–0.994 (right);
  - v 0.707 + 0.049·k to 0.750 + 0.049·k;
  - they are the same icons as the HUD (`spec_hud.md` §7.5).
- Order (row, column), with the number of levels of each aid:

  | Row | Left | Right |
  |---|---|---|
  | 1 | Invulnerability (2) | Stability (3) |
  | 2 | Steer (4) | ABS (3) |
  | 3 | Brake (3) | Traction (4) |
  | 4 | Opposite (2) | Shift (4) |
  | 5 | Spin (2) | Clutch (2) |
  | 6 | Pit (2) | Reverse (2) |

- Vertex colours (`sub_4BA470` → `sub_4B77D0`, same rules as the HUD):
  - aid off `0xFF343434`;
  - maximum level `0xFF00FF00`;
  - intermediate level `0xFF00A400`;
  - level 1 of an aid with 4 levels `0xFF007800`;
  - a value out of range keeps the previous colour.

  Creation colour: `0xFF202020`.
- **Only caching of the LCD**: the state of the 12 aids is packed on 2 bits each (`byte_B1AFC6..D0`,
  `dword_AAE4E0`) and compared with that of the previous frame. The colours are rewritten only if it changes. The polygon
  is **redrawn at each frame** if the atlas exists. **H**
- **No label** on the LCD. The HUD, for its part, writes Invulnerable | Stability, etc.

### 4.6 Page 5 "Extra info" (`sub_567BC0`) **H**

- Rows at the pen y0 + k·round(45 × 0.84 / sy): 5, 43, 81, 119, 157, 195 px at (1.0 ; 2.0); 5.95, 43.35, 80.75,
  118.15, 155.55, 192.95 at 1.7.
- Content, always with the label on the right on xl and the value on the left on xv:
  1. `RPM:` / rpm **of the player**, integer, with a comma as thousands separator (`sub_5BD6C0`: 8500 → `8,500`),
     then `%6s` → ` 8,500`;
  2. `WATER:` / "`%4d C.`" (or `F.`), the player's water;
  3. `OIL:` / same, oil;
  4. `BRAKES:`, label alone;
  5. temperature of the FL brake aligned on the right on xl, FR aligned on the left on xv;
  6. RL | RR likewise.
- The labels go through the translation table (`sub_51EA10`). The data are the globals of the player's
  physics. The page is shown only to the player (N/A otherwise).

### 4.7 Page 6 "Race info" (`sub_567FA0`) **H**

- Rows at the pen y0 + k·step, label on the right on xl, value on the left on xv:
  1. `CLOCK:` / "h:mm AM/PM", time of day (`flt_B2458C`);
  2. `LEADER:` / name of the first, only in the race or if he has a best lap;
  3. `LDR LAP:` (if `Show Extra Lap`) or `LDR LAPS:` / "n/total" or "n", same condition;
  4. `TEST TIME:` (test day), `RACE TIME:` (race without a time limit) or `TIME LEFT:` / "h:mm:ss", after the
     green only (phase ≥ 5).
- Same rules as the HUD (`spec_hud.md` §7.7). The LCD omits the text of an empty value, which gives the same picture.

### 4.8 "N/A" texts **H**

For a **powered** AI or remote car, instead of pages 2, 3, 4 and 5: "Pit Menu N/A",
"Vehicle Status N/A", "Driving Aids N/A" or "Extra Info N/A".
- Position: aligned on the left at the pen (round(20/sx) ; round(5/sy)), that is (20.5 ; 5) px at (1.0 ; 2.0).
- LCD's colour, translated string (`sub_41A5E0`).
- The HUD writes instead "… Unavailable", centred, and does so also for the player with the ignition off; the LCD stays
  empty then.

### 4.9 Summary of the differences with the HUD's MFD

| Page | Same text as the HUD | Differences on the LCD |
|---|---|---|
| 0 | yes | fixed positions in px of the target; name of row 5 aligned on the right on 240; a single colour |
| 1 | yes | own fractions (0.136 / 0.572 / 0.592 ; 0.03 + 0.172k); no green; cut at 0.42·W |
| 2 | yes | pen origin (2, 2); black frame; distinct scrolling, chosen row shared |
| 3 | yes | picture at (0.065 ; 0.035 ; 0.52 ; 0.90), opaque; texts at 178/186, 91/137, 55/110, 15/210; tyres in the LCD's colour |
| 4 | — | icons only, columns at 0.346 and 0.500, rows of 0.15·H |
| 5 | yes | step of 37.8 px; brake temperatures in the LCD's colour |
| 6 | yes | step of 45 px |
| N/A | no | "… N/A" instead of "… Unavailable", on the left at (20, 5), for the AIs only |

---

## 5. Special cases

| Case | Behaviour | Certainty |
|---|---|---|
| Car without `LCDBackground`, or material absent from the GMTs | no target: the LCD does not exist, nothing is done | H |
| Material present, texture without the stage bit 0x2 | reset and drawing without effect: the mesh shows the file's picture | M |
| Font not found | pages 0, 1, 2, 4, 5, 6: neither reset nor drawing (the texture keeps its last state); page 3: reset and damage picture, without text | H |
| HUD's atlas absent | page 4: the target reset, without icons; page 3 without picture if `HUDDAMAGEBKGD` is missing | H |
| Player, ignition off | empty (background alone); LEDs at picture 0 | H |
| Player, engine stalled, ignition on | normal pages | H |
| AI or remote car watched, `Load Opponent Cockpits` = 1 | pages 0, 1, 6 with **its** data (stopwatch, gaps, standings centred on it); "… N/A" for 2 to 5; empty if its engine is not running | H |
| AI, `Load Opponent Cockpits` = 0 | its LCD is not connected | H |
| Outside view, TV cockpit, track cameras | no camera test: the LCD of the watched car is updated as in the cockpit | H |
| Mirror | the target is up to date before the scene, the mirror sees it as it is (no handling of its own) | M |
| Replay (file, or instant replay; all the cars in type 3) | empty LCD; `Display Mode` ignored during the playback of a file; gear and speed shown if the rpm > 0, place and laps not (`spec_aiguilles.md` §4.2) | H |
| Change of watched car | the new watched car is drawn with the current page; the old one keeps its last picture | H |
| HUD masked, MFD hidden, `Allow HUD in cockpit` = 0 | the LCD shows the current page anyway; `Display Mode` works, the direct keys do not (HUD invisible) | H |
| `WidescreenUI=0` on a wide screen | the LCD's standings are shifted by Xz (§1.3); the other pages do not move | H code / M look |
| Second view "MAINVIEW" (`sub_53F0F0`) | also calls `sub_5687C0`: second update in the frame | M |

---

## 6. Cost

**In the game**, at each frame and for the watched car alone:
- one reset of the target: system → video copy of the whole picture, 256 KiB for 256²; twice on page 4;
- one drawing per string. Each call creates then frees a vertex buffer of 6 vertices per glyph and changes the
  rendering surface if needed. Number of strings:
  - page 0: 9;
  - page 1: up to 10;
  - page 2: 2 per visible row (≤ 14), plus the frame;
  - page 3: 8, plus the recomposition of `HUDDAMAGEBKGD` (14 layers) and a quad;
  - page 4: 1 polygon;
  - page 5: 11;
  - page 6: 8.

**Only on a change:**
- the colours of the 12 aid icons (packed state);
- the geometry of the icons, once at the connection;
- the geometry of the damage picture, once per process.

The rest has no change test. Page 0 and page 6 change anyway at each frame as soon as a stopwatch runs
(milliseconds of the `CURRENT:`, seconds of the time left).

**For the port** (implementation choice, without a difference in the picture):
- draw on the GPU into a single-level FBO target, as `spec_aiguilles.md` §7.2 plans: background, then the
  glyph quads and the polygons;
- skip the pass if nothing of what draws it has changed: page, mode (normal, N/A, empty), strings, positions,
  scale, colour, state of the aids, state of the damage. This test is exact.

While driving, page 0, this makes one pass per frame: a hundred quads at most.

---

## 7. Check values (the player's files, read only)

### 7.1 Installed cars whose LCD works (material found in a readable GMT, stage with the bit 0x2)

All use the font `FONTLCD.BMP` (201 × 507, 24 bits, cell 20 × 23, 10 columns; copy in `cmaps.mas`,
`rayzor.mas` and `Venom.mas`). The target is 256 × 256 and `LCDAlphaColor` is not given.

| Folder | `LCDBackground` | GMT | Texture of the target | `LCDScale` |
|---|---|---|---|---|
| rTrainer | `ft_LCD` | `RT_DASHBOARD_LCD.GMT` | `FT_LCD.TGA` 256² 32 bits | (1.0, 2.0) |
| FormulaIS (2006) | `Form_LCDBK` | `FORM_WHEEL.GMT` (steering wheel) | `FORM_LCDBK.BMP` 256² | (1.0, 1.7) |
| Hammer | `ham_LCD` | `HAM_CPIT_RACE`, `_S_RACE`, `_S_STOCK`, `_STOCK` | `HAM_LCD.TGA` 256² | (1.0, 2.0) |
| Howston | `HW_LCDBK` | `HW_COCKPIT`, `HW_COCKPIT_LVL3` | `HW_LCDBK.BMP` 256² | (1.0, 1.7) |
| Rayzor | `RC_LCDBK` | `RC_COCKPIT_LVL1/2` | `RC_LCDBK.BMP` 256² (stage 0x1A) | (1.0, 1.7) |
| Rhez 2005 | `Rhez_LCDBK` | `RHEZ_COCKPIT`, `RHEZ_LVL3_COCKPIT` | `RHEZ_LCDBK.BMP` 256² | (1.0, 1.7) |
| Rhez 2006 | `DC_LCDBK` | `RHEZ06_COCKPIT_LVL1/2` | `DC_LCDBK.BMP` 256² | (1.0, 1.7) |
| Venom | `DC_LCDBK` | `DC_COCKPIT`, `_LVL1`, `_LVL2` | `DC_LCDBK.BMP` 256² | (1.0, 1.7) |
| ZR | `ZR_LCDBK` | `ZR_COCKPIT`, `ZRZ_COCKPIT` | `ZR_LCDBK.TGA` 256² | (1.0, 1.7) |

- **Encrypted GMTs, not checked** (a likely LCD):
  - FBMW07: `BMW_LCDBK`, `BMW_FONTLCD.BMP` 201 × 507, (1.0, 1.7);
  - Panoz ALMS: `ALMS_LCDBKG`, `ALMSFONT.BMP` 201 × 145, (1.0, 1.7);
  - Panoz GTR1: `ALMS_LCDBKG`, `GTR1GEARFONT.BMP`, (2.0, 1.7);
  - Panoz GTS: `ALMS_LCDBKG`, `F3_LCDFONT.BMP`, (1.0, 1.7);
  - Panoz Esp and Esp_JRD: `HW_LCDBK`, `FONTLCD`, (1.0, 1.7);
  - rF3: `F3_LCDBKG`, `F3_LCDFONT.BMP`, (1.0, 1.7).
- **Without an LCD despite the keys**:
  - **AE86_N2** declares `LCDBackground=LCDBK`, but none of its GMTs has this material;
  - **NationalStockCar** has neither key nor material.
  - **The port's two test cars (NSCRS and AE86CLUB) therefore have no LCD.** To test, take rTrainer or
    Formula IS (series `OWChallenge06`), for example on Brianza_JR, the test track.
- **RallyWorld 4.0**: 401 cockpitinfo files have LCD keys, often copied.
  - Only **72** have the material in the MAS of the car's folder, all in 256²: for example `MAN_LCDBK`
    (1.2, 1.7), `F3_LCDBKG` (1.0, 1.7), `m3gtrLCD` (1.1, 1.9).
  - The others are inert, like the AE86.
  - A few materials found have stages without the bit 0x2 (flags 0x8, 0x18, 0x20018): their LCD stays inert.

### 7.2 What rTrainer's display, `FT_LCD` (1.0 ; 2.0), must show, in px of the target

Glyphs of 20 × 46 px, top of the glyph given.

| Page | Expected content |
|---|---|
| 0 | y 5: `CURRENT:` from x 69.5 to 140.5, then ` mm:ss.sss` from 150.5; y 49: `SECTOR n:` (or `<ahead>:` in the race); y 93: `SELF SPLIT:` (or `<behind>:`); y 137: `BEST SPLIT:` (or `BEST LAP:`); y 181: name aligned on the right on 240.5 |
| 1 | y 7, 51, 95, 139, 183: place aligned on the right on 34, `name:` aligned on the right on 146 (name ≤ 107 px), value from 151 |
| 2 | 6 visible rows, y 5 + 42k; labels aligned on the right on 97.5, values from 105.5; black frame from x 2 to 252 around the chosen row (top 4 + 42j) |
| 3 | damage picture (16.64 ; 8.96)–(149.76 ; 239.36); `FUEL:` on the right of 178.5 and value from 186.5 at y 93; `PIT:` at y 137; tyres FL on the right of 55.5 and FR from 110.5 at y 17, RL / RR at y 211 |
| 4 | 12 icons of 28.16 × 37.12 at x 88.58 and 128.00, y 14.08 + 38.4k, tinted according to the aids |
| 5 | y 5 `RPM:` ` 8,500`; 43 `WATER:`; 81 `OIL:`; 119 `BRAKES:`; 157 FL | FR; 195 RL | RR (right edge 140.5 / start 150.5) |
| 6 | y 5 `CLOCK:`; 49 `LEADER:`; 93 `LDR LAPS:`; 137 `TEST TIME:`, `TIME LEFT:` or `RACE TIME:` |
| N/A | (AI watched) "Pit Menu N/A", etc. at (20.5 ; 5) |

### 7.3 Other scales (computation according to §1.3)

- **(1.0 ; 1.7)**: y0 = 3, step = 26, page 5: 22.
  - Tops of the rows: 5.95, 50.15, 94.35, 138.55, 182.75 px; glyphs of 39.1 px.
  - Page 3: y 92.65 / 138.55, tyres 16.15 / 211.65.
  - Page 2: 7 rows, step of 35.7 px.
- **(1.2 ; 1.7)** (RallyWorld `MAN_LCDBK`): xl = 117, xv = 125, x240 = 200.
  - The alignment on the right shifts the labels to the left: `CURRENT:` from 39.0 to 124.2 and `BEST SPLIT:` from 4.2 to 118.2
    (instead of 140); values from 150.6.
  - Page 3: pens 148 / 155 and tyres 46 / 92.

---

## 8. State of the port (read only)

Corrected on 22 November 2026: this is the state of 12 November 2026, before the porting of 13 November 2026 (manual "LCD display of the dashboard (13 November 2026, `spec_lcd_tableau.md`; `spec_hud.md` §6–§8; `spec_aiguilles.md` §4)"); today `cockpit_lcd` (`cockpit.c`) draws the page the HUD chooses (`hud.c`, `LCD Display Modes`), pages 0 to 6 (`lcd_standings`, `lcd_pit`, `lcd_status`, `lcd_aids`). Kept as history.

- `cockpit.c`:
  - `D_LCD` recognises `LCDBackground` by material name;
  - `lcd_row` places rows at 140/150 and y = (5 + 45·k)/sy **without the separate rounding** of the game (§1.3), which gives
    up to about 1.5 px of difference on row 5 at sy = 1.7;
  - `readout_text` fills only `CURRENT:` and, outside the race, a home-made `SECTOR k:`: the time of the sector of the current
    lap, whereas the game shows the cumulated time of the best lap at the end of the sector being driven. The page does not
    depend on `hud_page()`;
  - the stopwatch is rounded to the tenth (port choice), and the picture is recomposed on the processor then sent again
    with mipmaps at each change (10 to 12 ms on the Vita according to `spec_aiguilles.md` §7.1);
  - the alignment on the right (`paint_text`) subtracts an unscaled width: exact at sx = 1, but it does not
    reproduce the game's moving back for sx ≠ 1.
- `hud.c`: the page (`g_page`) and its commands already follow the game:
  - `Display Mode` with `LCD Display Modes`, read even with the HUD hidden;
  - direct keys read with the HUD visible, with the table `page_value`;
  - `Automatic Pit Menu`, exit from the lane.

  The texts of the pages are built **inside** the HUD's drawing functions (`page_standard`, `page_standings`,
  …), which prevents the LCD from reusing them. Differences noted in passing:
  - `page_extra` writes the rpm without a thousands separator (`8500` instead of `8,500`);
  - the cut of the names of the standings removes one character at the first iteration instead of two.
- `race.c` (`race_offscreen`):
  - the instruments are updated only in the cockpit camera;
  - "powered" = rpm > 1;
  - in replay (`rp_view`), the display stays powered;
  - no car type (player / AI / replay) is passed on.

---

## 9. Changes (for the porting agent)

### `hud.c` / `hud.h`
1. **Separate the building of the texts from the drawing.** Export, for each page, functions that fill
   labels and values without drawing anything. The HUD and the LCD thus show identical strings:
   - page 0, both variants (5 rows, plus the name of row 5);
   - page 1: rows of the current window (place, **uncut** name, value); the cut depends on the font and on the
     width, each display does it itself;
   - page 3: FUEL (empty if the watched car is not the player's), PIT, 4 tyre temperatures;
   - page 5: RPM with the **thousands comma** then `%6s`, water, oil, 4 brakes ("`%4d C.`");
   - page 6: 4 rows, empty values according to the conditions of §4.7;
   - page 4: level and tint of the 12 aids, in the order of §4.5;
   - page 2: `race_pit_lines` already exists.

   Fix in passing the HUD's rpm (`8,500`) and the first cut of a name (two characters).
2. **Share the state**: the window of the standings (`Standings Func`, `g_stand_off`, automatic scrolling) is
   common to the HUD and the LCD. The chosen row of the pit menu too. The **start of the scrolling** of the pit menu
   must be the LCD's own.
3. Expose the composition of the damage picture in a form that the LCD can place in its target. The simplest:
   compose it once per frame in a small 128² target (equivalent of `HUDDAMAGEBKGD`), which the HUD and the LCD
   both sample.

### `cockpit.c` / `cockpit.h`
4. **GPU target** for the LCD (and the other displays), according to `spec_aiguilles.md` §7.2:
   - single-level FBO, without depth, at the size of the file's picture;
   - background redrawn at each pass, then glyph quads;
   - remove the processor recomposition, `replace_face` and the mipmaps for these textures;
   - remove the rounding of the stopwatch to the tenth.
5. **An "LCD page" input** received at each frame: page (`hud_page()`), mode (normal / N/A / empty), strings of the
   page, tints of the aids, presence of the damage picture. Then draw according to §4:
   - pen mode for pages 0, 2, 3, 5, 6 and N/A: rounding to nearest even of each constant / s (`lrintf`),
     glyph at ((p + 0.5)·s), unscaled advance, alignment on the right by **subtracting trunc(sx × width)**
     to keep the game's moving back when sx ≠ 1;
   - raw mode for page 1: fractions × size of the target + (Xz, Yz) of the HUD area;
   - page 2: c, lh, number of visible rows, own scrolling, black frame of six segments;
   - page 3: white quad of the damage picture. Its positions are computed **once per process** with the size
     of the first LCD (peculiarity of the game);
   - page 4: 12 quads of the atlas `HUDTEXTURE` at the positions of §4.5. Tints recomputed on a change of state,
     quads redrawn at each pass;
   - all the text in `LCDAlphaColor` (default white).
6. **Exact change test** (port choice, to be labelled as such): key = page, mode, strings, positions, scale,
   colour, state of the aids, state of the damage, chosen row and scrolling. If nothing changes, the pass is skipped.
7. Replace `lcd_row` and the home-made `SECTOR k` with the strings of `hud.c`.
8. Connection: link the LCD only if the material exists **and** if the stage carries the bit 0x2 (read by `gmt.c`). The
   default `LCD00.BMP` is compared with the material name **with** its extension (`same_name` today removes
   the extension on both sides).

### `race.c` (`race_offscreen`)
9. **The game's power**:
   - player: the **ignition**. It goes to 1 when getting into the car (starter), is inverted with the command `Ignition`
     and stays at 1 if the engine stalls. An access to the ignition in the physics is needed, for example `phys_ignition()`
     (`spec_freins_moteur.md` §2.6);
   - watched AI: engine running;
   - replay: empty display.
10. Pass on the **type** of the watched car:
    - player: normal pages;
    - AI: pages 0, 1 and 6 with **its** data, "… N/A" for 2 to 5;
    - replay: empty, whereas today the display stays powered by `rp_view`.
11. Update the LCD **at each frame where a mesh carrying the LCD material is drawn**, whatever the
    camera: the game has no camera test. If the port draws this mesh only in the cockpit camera, keep the
    current restriction and label it "port choice, without a visible difference".
12. Group the LCD pass with those of the other instruments, **before** the 3D scene (like the mirror), so as not to
    cut the GXM scene.

### `gmt.c`, `glview.c`
13. `gmt.c`: keep the bit 0x2 of the stage flags (render target), which serves the connection of the displays.
14. `glview.c`: reuse `glview_target_create(…, with_depth = 0)` (case of the mirror). A drawing of
    coloured textured quads and of segments in the target is also needed, ortho shifted by half a pixel.

### Tests
15. Test with rTrainer or Formula IS (`rfm=OWChallenge06`) on Brianza_JR:
    - the 7 pages by `Display Mode`, with the MFD shown then hidden;
    - the direct keys with the HUD visible;
    - `Automatic Pit Menu` 1 (LCD on page 2 without HUD);
    - AI watched at the monitor (N/A);
    - replay (empty);
    - compare with the positions of §7.2.

    NSCRS and AE86CLUB have no LCD. Give the profile back its original series after the tests.

---

## 10. Uncertainties

1. **Frame of the pit menu**: it goes into the target if the latter carries the "target" flag (0x40) tested by
   `sub_5D75D0`; its colour 0 would give black if the alpha is ignored, as on the HUD. **M**
2. **Roundings of the fractions**: in the raw mode (page 1), for the frame and for the polygons, I did not check
   whether the conversion to an integer truncates or rounds (`_ftol` or `fistp`). The spec keeps the truncation. The pen
   mode, for its part, rounds to nearest even (`fistp`, checked). **M**
3. **Blending of the polygons** of the LCD (icons, damage picture): primitive type and blending deduced from flag 1 of the
   polygon, not traced down to Direct3D. **M**
4. **Advance of the glyphs in raw mode**: it depends on a font flag (2) not checked for `FONTLCD`. **M**
5. **Engine field of the AIs** (+0x317C): its exact meaning ("engine running") is not confirmed. **M**
6. **Delay of one frame** of the LCD after a change of page, deduced from the order of the calls. **M**
7. **Second update by "MAINVIEW"** (`sub_53F0F0`): I do not know in which view mode it serves. **M**
8. **Encrypted GMTs** (FBMW07, Panoz, rF3) not read again: their LCD is not checked.
9. **Look in the game not observed**: everything comes from the static reading of the exe and of the files. It should be checked
   in the real game, in particular the moving back of the labels at sx = 1.2 and the black frame.

---

## 11. Binary landmarks (verification only)

- Page and MFD object: `unk_AB8850` (+4 page `dword_AB8854`, +8 row `dword_AB8858`, +12 LCD scrolling, +16 time of the
  key, +20 timer); writing `sub_4B9510`; commands `sub_4B9B00` (called by `sub_4BAE20` outside the playback of a
  replay file), `sub_51C090` (direct keys), `sub_51E260` (HUD's MFD); loading `sub_519AE0`, `sub_519650`;
  automatic menu `sub_519540`, exit from the lane `sub_5195F0`.
- PLR keys: `HUD` `dword_754854`, `HUD MFD` `dword_7548C0`, `LCD Display Modes` `byte_7548FC`, `Standings Func`
  `dword_755C48`, imperial units `dword_755CCC`.
- Connection: `sub_590A50` → `sub_566E00`. Cockpitinfo: `sub_5641F0`, `sub_563D10`, `sub_563B60`. Material:
  `sub_5D98B0`. Font: `sub_5E3FC0`.
- Per frame: `sub_497010` → `sub_5687C0` → `sub_5685D0`.
  - Page 0: `sub_566A30` / `sub_566C20` (+ `sub_565FC0`).
  - Page 1: `sub_5654E0` (window `sub_4B9260`, rows `sub_4B7160`).
  - Page 2: `sub_565F90` → `sub_4B95D0` (frame `sub_5D75D0`).
  - Page 3: `sub_565A70` (+ `sub_4B92F0`, `sub_4B6F70`, `sub_4B9110`, `sub_4B6FD0`, `sub_4B7030`, `sub_4B91E0`).
  - Page 4: `sub_5684C0` (+ `sub_4BA470`, `sub_4B77D0`).
  - Page 5: `sub_567BC0` (+ `sub_5BD6C0`, `sub_4B89F0`).
  - Page 6: `sub_567FA0`.
- Text: `sub_4B81E0` (pen mode), `sub_4B8250` (raw mode), `sub_4B74A0` / `sub_4B74D0` (alignments),
  `sub_5E3FF0` (string in a target), `sub_5E2980` (glyph), `sub_5E2E70` (measurement), `sub_5E2D00` (colour),
  `sub_433340` (rounding `fistp`).
- Constants: `dword_742724` = 140, `dword_B1AF2C` = 150 (`sub_671CA0`), `dword_74271C` = 5, `dword_742720` = 45;
  tints of the aids `dword_738004..738010` = `0xFF343434`, `0xFF007800`, `0xFF00A400`, `0xFF00FF00`; format of the
  rpm at 0x6D85A0 = `%6s`.
- Ignition of the player: `byte_B1D6BE` = physics object `dbl_B1AF30` + 0x278E, inverted by control 42 in
  `sub_461870`.

## 11. Work item 5 (16 November 2026, copy `p2_5`)

(Note of 22 November 2026: a second §11, after "11. Binary landmarks"; by its place it would be §12, and the next one §13. The numbers are kept as they are: the code and the manual cite `spec_lcd_tableau` §11 and §12 for work item 5.)

- **Page 3, damage picture**: the game places in the LCD the composed target `HUDDAMAGEBKGD` (`spec_hud` §14.5), as a single white quad on (0.065·W ; 0.035·H ; 0.52·W ; 0.90·H). The port composes this picture once (`hud_damage_picture`) for the HUD and the LCD, and places it as a single element (before: layer by layer) [H].
- **Font not found**: `sub_5E3FF0` finds no font and draws no text; the rest of the page (damage picture, aid icons) is drawn. The port connects the display without a font (before: it did not connect it) [H for the absence of text, M for the rest].
- **Frame of page 2**: the colour 0 is passed to lines (`sub_5D75D0`) that do not set the blending state themselves; it stays that of the previous drawing. The port's opaque black remains a deduction [M]; only a screenshot of the real game settles it (INVENTAIRE §17).
- **Watched car**: the instruments follow the car that the cameras follow (`dword_756A64`), at the monitor as when driving (car watched from one's own); the player's car under Toggle AI Control is of type 1 (pages 2 to 5 "N/A", powered by its engine).
- **Animated LCD of an AI of another model**: the game connects the instruments of each loaded car with `Load Opponent Cockpits` = 1 (§5.3 of `spec_cameras`). The port has only one instrument set, that of the player's cockpitinfo (`cockpit.c`: global state, material handles); an AI of another model shows the file's picture. Porting it requires an instrument set per loaded cockpit model, and material handles per set in `spin.c`.

## 12. What remained of work item 5 (16 November 2026, evening, copy `p2_5`)

- **Format of the target** [H]: a texture marked as a render target (bit 0x2 of the stage, flag 0x40 of the loader
  `sub_5D0FD0`) takes the format of the device's 32-bit targets (method +324 with the kind 3 → +320), chosen at its
  creation (`sub_5F0830`): A8R8G8B8 if the card accepts it as a render target texture, otherwise X8R8G8B8. Any
  Direct3D 9 card accepts A8R8G8B8: the face of the LCD has an alpha channel, whatever the file (a 24-bit picture is loaded into it
  with the alpha 255).
- **Frame of page 2** [H] (uncertainty 1 of §10 resolved): the lines of `sub_5D75D0` are drawn under the state word
  0x100 (`sub_5FEC20`: neither blending nor alpha test), in colour 0. The pixels of the frame become (0, 0, 0, 0) in the face.
  The cockpit's material then reads this face like any texture: black if it ignores the alpha, transparent or cut out if it
  takes it. Port (`cockpit.c` `frame_line`): colour 0, alpha written as it is on both paths (processor and GPU);
  before, alpha 255.
- **Animated LCD of an AI of another model** [H] (point of §11 done): one instrument set per loaded cockpit model
  (`cockpit.c`: `CockpitSet`, cockpitinfo, faces, fonts, pictures and handles per set; material handles per set in
  `spin.c`). Set 0 is the player's; an AI model of the same GEN as the player shares it. Named difference on the Vita:
  `~Shared Opponent Cockpits` (1 on the Vita, 0 on the PC) keeps the player's set for all (memory of the faces).
