# Behaviour note: rFactor 1's driving HUD (12 November 2026)

Clean-room study of the HUD of `rFactor.exe` (v1.255) for the Vita port. The addresses serve as search landmarks. No
Hex-Rays output is copied here: everything is described in prose. Sources: decompilation `pits/all_dec.txt`,
IDA copies `hud/*`, the game's files (`GameData/Vehicles/rFHUD.mas`, `UIData/UIfont.mas`, PLR, HDV).
Degree of certainty: **H** high, **M** medium, **B** low.

## 0. Vocabulary

- "HUD area": rectangle `Wz × Hz` at the origin `(Xz, Yz)` in which the whole HUD is placed (§2). All the positions
  below are fractions of `Wz` (x) and `Hz` (y), to which the origin is added.
- Colours in ARGB. The HUD's labels are dark yellow `0xFFC0C000`, the values yellow `0xFFFFFF00`.
- The text "label + value" (landmark `sub_4B8250`): the label is **aligned on the right** on the abscissa `xl`, the value
  **aligned on the left** on `xv`, both on the ordinate `y` (top of the glyph, raw coordinates, flag 0x40). A call
  may set the font's scale (factor × base scale); otherwise the previous scale stays.

## 1. Resources and search of `RFHUD.MAS`

**H.** The HUD is loaded at each entry into a session from the menus (OnScreen::Init `sub_4BB340` → `sub_519AE0`,
`sub_4B5800`, `sub_4BCFA0`), never during the session; a change of car or of series made in the menu takes effect at
the next entry. The needle (`NEEDLE.TGA`) is loaded at the first drawing of the rev counter (`sub_51C120`).

**Opening of the MAS** (`sub_5CA540` adds a search folder, `sub_5D0470`/`sub_5CFB00` opens the archive):
1. `RFHUD.MAS` relative to the game's folder (root);
2. then each folder of the search list, in the order of insertion: at the entry into the first session of the
   process, the **track's folder** (added by the video initialisation just before) then **VehiclesDir**;
3. the first file that opens wins (header `GMOTOR_MAS_2.00`).

`VehiclesDir` (`dword_AAD6F8`, field of the global Config.ini): default `GameData\Vehicles\`, then `Config.ini
[COMPONENTS] VehiclesDir=`, then the `ConfigOverrides` block of the active rFm if it has one. It is **not** the car's
folder: an `rFHUD.mas` placed in the folder of a car is never read. The fonts go through the full path
`<VehiclesDir>rfhud.mas` (`sub_519810`) and `<UIData>UIfont.mas`.

**Textures** (`sub_5D2550`): a texture already loaded under this name is reused; otherwise the game looks first for a
**loose** file (root, then each search folder), then the open MAS. A loose `HUDTEXTURE.TGA` in
VehiclesDir thus replaces the MAS's one. No mipmaps, no colour key: the transparency is the alpha channel of the TGA.

**Consequence for a mod**: a mod changes the HUD by replacing `GameData\Vehicles\rFHUD.mas`, by placing a
`RFHUD.MAS` (or a `HUDTEXTURE.TGA`) at the game's root, or per series with `ConfigOverrides VehiclesDir=` in its rFm
and an `rFHUD.mas` at the root of that folder. Reservation (static deduction, **M**): the search folders
accumulate in a process; after a session made with another VehiclesDir, the old one stays first.

**Content of `rFHUD.mas`**: `HUDTEXTURE.TGA` (atlas 512×512), `RFACTORFTHUD.TGA` (font), `NEEDLE.TGA` (16×128),
`DAMAGE_00..13.TGA` (128×128), `REARVIEWMIRROR.TGA`, `RFACTOR_LOGO.TGA`.

**Fonts of the HUD** (`sub_519810`): 0 = `FTFU30WH` (UIfont.mas), **1 = `RFACTORFTHUD`** (rfhud.mas, the HUD's one),
3 = `FTINGAME01` (UIfont.mas, icons, scale × 1.5). ISI format: three marker colours on the last line but one
(columns W−1 grid, W−2 background, W−3 end of glyph); cell measured on line 1 and column 1 up to the grid
colour; glyphs from character 32, in rows; width = position of the end marker in the first inner line
of the cell, otherwise cell − 1; UV on the inside `(x+1, y+1)` of (cell − 1) texels; the three
marker colours become transparent. Measured: RFACTORFTHUD cell 21×21, 220 glyphs; FTINGAME01 33×39.
Drawing of a glyph: quad of the whole cell × scale, placed at the pen + 0.5; advance = round(width × scale).
Measured height of a text: (cell − 2) × vertical scale.

## 2. HUD area and screen format

**H.** `sub_48DFA0`: `Hz` = real height, `Yz` = 0. With r = W/H: r ≤ 1.34 full screen; 1.34 < r < 3.70: full
screen if `Config.ini WidescreenUI=1` (default 1), otherwise a centred 4:3 area of width truncate(W × 1.3333332538 / r);
r ≥ 3.75 (triple screen): the central third. For 960×544: `WidescreenUI=1` → area 960×544 at x 0; `0` → 725×544 at
x 117. **The PLR key "Widescreen Overlays" is read nowhere** in the exe (declared, default 1, without effect).

Base scale of the text: `sx = Wz/1024`, `sy = Hz/768` (anisotropic font on a wide full screen).

## 3. Visibility

**Key `HUD`** (mask, default 7): 1 stats bar, 2 rev counter, 4 MFD. The box of the Options menu is 0 or 7 and forces
`HUD Race Stats`, `HUD Tachometer` and `HUD MFD` to 0 or 1. The elements displayed follow these three keys; bit 4 changes the
behaviour of the page keys (§6).

**Per camera** (`sub_43C7B0`, `sub_43A4C0`, `sub_43B2B0`): the HUD is hidden at the start of each frame then the camera
turns it back on: nosecam, TV cockpit, swingman: always; cockpit: if `Allow HUD in cockpit`; onboard cameras of the `.cam`
and track cameras: if `Any Camera HUD`. In the monitor: no HUD. Letterbox (replay): HUD hidden.

**Drawing order** (`sub_4BAE20` → `sub_519BD0`): icons; TV overlays; then, if the HUD is visible: the
backgrounds (`sub_517760`), the HUD's keys (`sub_51E260`), the stats bar if `HUD Race Stats`, the rev counter if
`HUD Tachometer`, the MFD if `HUD MFD` ≠ 0. Then, outside replay: message centre, Automap.
The icons, the messages and the Automap do not depend on the visibility of the HUD.

## 4. Backgrounds (HUDTEXTURE atlas, `sub_517930`)

Each background is a quad of the atlas (UV in pixels / 512). Vertex colour `0xC0202020` (dark background at 75 %) unless
stated.
- Stats bar (0x10): x 0.002, y 0.89, w 0.618, h 0.107; UV (0, 146)–(494, 210).
- Rev counter (0x20): colour `0xC0FFFFFF`; height 0.232·Hz at y 0.77; width 0.164·Wz × (Hz/Wz × 4/3) (round
  dial whatever the format), centred on x 0.682; UV (0, 0)–(131, 135).
- MFD pages Standard, Standings, Extra info, Race info (0x40, 0x1000, 0x400, 0x800): x 0.767, y 0.845, w 0.23,
  h 0.153; UV (4, 216)–(149, 323).
- MFD pages Pits and Aids (0x80, 0x200): x 0.767, y 0.775, w 0.23, h 0.222; same UV.
- MFD page Vehicle status (0x100): the Pits background (0x80) then the damage picture: x 0.766, y 0.788, w 0.15,
  h 0.196, colour `0xC0FFFFFF`, composed texture `HUDDAMAGEBKGD` (§7.4).

## 5. Stats bar (`sub_51AFC0`) and rev counter (`sub_51C120`)

**Stats bar** (font 1, base scale):
- y 0.898: `POS:` / "p/n" (place / number of cars), label on the right of 0.51, value at 0.516.
- y 0.924: `LAPS:` (or `LAP:` if `Show Extra Lap`) / "n/total" or "n/--" without a lap limit; n = laps completed
  + `Show Extra Lap`, capped at the total.

**Rev counter**:
- Needle `NEEDLE.TGA`, size of the file × (Wz/800, Hz/600), pivot at the centre of the picture at (0.682; 0.888). Angle
  (degrees, anticlockwise, 0 = right) = 225 − f × 210, f = revs / full scale (clockwise from 225° to 15°).
  Full scale: value of the vehicle updated at each frame (**B** on its exact meaning; default 9500 rpm if the
  vehicle does not give one).
- Gear (`R`, `N`, digit) at (0.675; 0.828), scale × (1.32; 1.12), in red `0xFFFF0000` when the downshift threshold
  of gear 0 of the gearbox is below the limit revs (in practice always), otherwise yellow.
- Integer speed in the units of `Speed Units`, aligned on the right on 0.68, y 0.951, scale 1.25, yellow; unit "KPH" /
  "MPH" at (0.682; 0.959), scale 0.8.
- Fuel "litres/laps" (§7.3) at (0.68; 0.93), scale 0.75, green `0xFF00FF00`.

## 6. MFD: pages and commands

**Pages** (`dword_AB8854`): 0 Standard, 1 Standings, 2 Pits, 3 Vehicle status, 4 Aids, 5 Extra info,
6 Race info. The same page is rendered on the cockpit's LCD display.

**Key `HUD MFD`** (0..7, default 1): 0 = MFD hidden, v = page v − 1 at loading.

**Commands** (`sub_51E260`, `sub_51C090`, `sub_4B9B00`):
- Direct keys (controls 126..132): Standard Display → 0, Pit Display → 2, "Vehicle Status" → 4 (sic), "Driving
  Aids" → 3 (sic), Extra Info → 5, Race Info → 6, Standings Display → 1. The labels of 128/129 are swapped in the
  controller file with respect to the effect (**M**). If the HUD's MFD is displayed: the same value twice → the MFD
  closes; otherwise the page changes. If the MFD is hidden, only the display's page changes. These keys are read only
  while the HUD is visible.
- `Display Mode` (11): next page 0 → 1 → … → 6 → 0; pages 1, 3, 4, 5, 6 are skipped if their bit is missing in
  `LCD Display Modes` (default 31: 16 standings, 1 status, 2 aids, 4 temperatures, 8 race info). Does not display the
  MFD if it is hidden; if it is displayed, `HUD MFD` ← page + 1.
- `Cycle HUD MFDs` (58, "Toggle HUD MFD"): show / hide the MFD (not a cycle). `Toggle HUD Tachometer` (57),
  `Toggle HUD Stats Bar` (56): invert their key.
- Up / Down / Inc / Dec: page 2 → pit menu (§8); pages 0 and 1: Dec toggles `Realtime Splits` (messages
  "Realtime Splits" / "Sector Splits"); page 1: Up/Down scroll the standings, Inc turns
  `Standings Func` 0 → 1 → 2 ("Standings Wraparound Off" / "On" / "Standings Autoscroll On") and resets the offset to 0.
  A single key handled per frame (Up > Down > Inc > Dec).

## 7. Content of the pages

Common positions of pages 0, 5, 6: labels on the right of 0.885, values at 0.893, lines y = 0.856 / 0.882 / 0.908 /
0.934 / 0.960; the first line sets the base scale.

### 7.1 Page 0 "Standard"
Outside the race:
1. `CURRENT:`: for 15 s after the line, the last lap; otherwise the current lap (if timed); otherwise
   `--:--.---`. Format ` mm:ss.sss`.
2. `SECTOR n:` (n = sector where one drives): cumulated time, on the driver's **best lap**, at the end of that sector
   (the whole lap for sector 3), otherwise `--:--.---`.
3. `SELF SPLIT:`: signed gap between the last timing point crossed (S1, S2 or the line) and the same point of the
   best lap (`+`/`-mm:ss.sss`). At the line, if this lap has just been the best, the comparison is made with the
   previous best lap.
4. `BEST SPLIT:`: gap with the best lap of the car leading the session at the same point (at the line, if one
   is oneself the reference, with the second best time).
5. Without a label, at 0.893: the name of the reference driver of line 4.

In the race:
1. `CURRENT:` (same).
2. `<driver ahead>:` / gap `-mm:ss.sss` or ` -n LAP(S)`, otherwise ` --------` / ` -----`.
3. `<driver behind>:` / gap `+…`.
4. `BEST LAP:` / best lap of the race (all cars).
5. Name of its author.

Gap between two cars (`sub_4B8A60`): same number of laps → time gap at the last common timing point
(in real time if `Realtime Splits`); otherwise number of laps of gap.

### 7.2 Page 1 "Standings"
Five lines at most, y = 0.856 + k·0.026: place (aligned on the right on 0.794), `name:` aligned on the right on 0.900 (cut
to fit in 0.095·Wz), value at 0.904. The watched car is in green `0xFF00FF00` with its best lap; the
others: outside the race, gap of best lap (`+`/`-`, ` 00:00.000` on a tie); in the race, gap in time or in laps.
Window (`sub_4B9260`): `Standings Func` 0 → start = place − 3 + offset, bounded to [0; N − 5]; 1 → same start
modulo N; 2 → offset modulo N, advances by one line per second if N > 5.

### 7.3 Page 3 "Vehicle status"
- `FUEL:` at (0.936 / 0.941; 0.874), scale 0.87: integer litres `/` possible laps (litres × laps/litre estimate
  of the setup) or `/-`; in imperial gallons `%.1f`.
- `PIT:` (0.898): next planned stop lap or `-`.
- Tyre temperatures (average of the three measurements, °C or °F) in grey `0xFFBABABA`: FL on the right of 0.805 and FR at
  0.875 on y 0.80; RL/RR likewise on y 0.965.
- Damage picture (§7.4).

### 7.4 Damage picture (`HUDDAMAGEBKGD`, `sub_4B92F0`, `sub_4B8570`)
The 13 layers `DAMAGE_00..12` are tinted according to the state of each part: 0 intact `0xFF909090`, 1 hit
`0xFFFFE310`, 2 serious `0xFFFF0000`, 3 `0xFF000000` (blinking at 1 Hz between 2 and 3 for a lost part).
Parts: 0 front, 1 front left, 2 left side, 3 rear left, 4 rear, 6 rear right, 7 right side,
8 front right (bodywork zones), 9 front wing, 10 rear wing, 11 engine (2/3 blinking engine destroyed,
1 overheating), 5 and 12 always intact. `DAMAGE_13` receives the four tyres: wear bar (height 29 px × wear,
green > 0.8, yellow > 0.5, red otherwise) and three temperature bands inner / middle / outer coloured
blue (≤ 30 °C) → magenta (70) → red (110) → yellow (≥ 150); wheel torn off: blinking red/black.

### 7.5 Page 4 "Aids"
Icons of the atlas (left column u 462..484, right 487..509, v = 362 + 25.1·k, 22 px), grid 6 × 2 at x 0.852 / 0.884,
y = 0.781 + k·0.036, size 0.028 × 0.034. Labels (scale 0.8, `0xFFC0C000`) on the right of 0.85 and at 0.916:
Invulnerable | Stability, Steer | ABS, Brake | Traction, Opposite | Shift, Spin | Clutch, Pit | Reverse.
Each label goes through the game's dictionary (`sub_51C600`, `0051D54B` to `0051D80E`, two by two: the left one copied
before the right one is looked up; read on 27 November 2026): "Invulnérable:", "Stabilité", "Conduire"… with
`FRENCH.DIC`.
Tint: aid off `0xFF343434`, maximum `0xFF00FF00`, intermediate level `0xFF00A400`, level 1 of an aid with
4 levels `0xFF007800`.

### 7.6 Page 5 "Extra info"
`RPM:` (`%6s`), `WATER:`, `OIL:` ("%4d C" / "F"), `BRAKES:` (without a value) then two lines of brake
temperatures (FL/FR, RL/RR) in yellow.

### 7.7 Page 6 "Race info"
`CLOCK:` time of day "h:mm AM/PM"; `LEADER:` name of the first; `LDR LAPS:` (or `LDR LAP:`) "n/total";
`TEST TIME:` (test day) / `TIME LEFT:` / `RACE TIME:` (race over laps) "h:mm:ss" after the green.

### 7.8 Unavailable page
If the watched car is not ours: "Pit Menu Unavailable", "Vehicle Status Unavailable", "Driving Aids
Unavailable", "Extra Info Unavailable" centred around (0.882; 0.796). Ignition off: "Pit Menu Unavailable".

## 8. Pit page (`sub_51B690`, `sub_55DA90`, `sub_55F620`, `sub_4B7430`, `sub_55F570`)

28 possible lines in this order, visible according to `[PITMENU]` of the HDV: `STOP/GO:`, `FUEL:`, `TIRES:`, `F TIRES:`,
`R TIRES:`, `LF TIRES:`, `RT TIRES:`, `FL TIRE:`…`RR TIRE:`, `L/R FENDER:` (or `FLIP UP`), `F WING:` (variants according to
`GarageDisplayFlags`), `R WING:`, `DRIVER:`, `WEDGE:`, `GRILLE:`/`RADIATOR:`, `TRACK BAR:`, `FL..RR PRESS:`,
`FL..RR RUBBER:`, `DAMAGE:`. Values: stop/go `Yes (N Laps)` / `No (N Laps)` / `N/A`; fuel `%d` litres (gallons
`%4.1f`) + `/%d` laps, `+` with `Relative Fuel Strategy`; tyres: name of the compound or `No Change`; repairs
`Do Not Repair` / `Repair Body` / `Repair All` / `N/A`.

Drawing: origin (0.782; 0.806), measurement "WIJS" (c = width/4, h = height), label on the right of x0 + 10.5c, value
at x0 + 11.5c, one line per visible entry, scrolling to keep the chosen line, pale yellow frame `0x00FFFF80` around
the chosen line (up to the right edge − 15 px).

Navigation: Up/Down wrap around skipping the lines with a single option; Inc/Dec: ±1, wrap around for stop/go, tyres,
driver, damage, bounded for the fuel and the settings. The fuel offered starts from `Pitstop1Setting` then goes to
the next planned stop after each stop; the tyre choices stay; one may choose less than the fuel on board
(refused at the stop in qualifying / race: "Fuel cannot be removed during qualifying or race").

Request: `Pit Request` 0/4 → 1 "Pitstop Requested", 1 → 0 "Pitstop Unrequested", ignored in the lane; after
Preparation[1] "Crew Is Ready For Pitstop"; silent abandonment after Preparation[0]. Entry into the lane: state 2
even without a request (the entry time stands for a request); "Entered Closed Pitlane (Cannot Make Pitstop)" if closed;
"Pit Speed Limit: N kph" if the car has no limiter (`SpeedLimiter` 0, not the switch: `spec_commandes.md` §23.5). Service as soon as the car stops at the box (waiting if a key of the menu was
pressed less than 3 s ago on page 2). During the service: "<description>, Pit Timer: x.x" (elapsed time;
description of the jobs with `Pitstop Description`). `Automatic Pit Menu` (default 4): 1/2 at the entry of the lane,
3/4 at the request; page ← 2; 2 and 4 also display the MFD and hide it again at the exit if it had been forced.
`Smart Pitcrew`: damaged tyre changed even if not requested. `Race Stint Offset`: shifts only the stop plan (line
`PIT:`).

## 9. Icons (`sub_519290`)

Glyphs of the font FTINGAME01, white, side by side from left to right from (0.01; 0.015), scale 1.5 × base. They do not
depend on the visibility of the HUD; nothing in replay. `Display Icons` ≥ 1: blue (95), black/disqualified (93),
stop/go due (102), drive-through due (103), white (99, bit 2 of `One Lap To Go Warning`), chequered flag (96), pits closed
(100), yellow (92: local, blinking at 1 Hz under full-course yellow, steady in the queue); `= 2` in addition: overheating (130),
low fuel (98), stop request / pit (140).

## 10. Message centre (`sub_4B5960`, `sub_4B4BC0`)

Eight slots, four visible lines, from the oldest at the top; x 0.006, y 0.857 + k·0.022, font 1 at base
scale, left alignment centred vertically; cut at the spaces at 0.425·Wz; 5 s per message (counted down only
for the displayed lines); an identical text resets its counter to 5 s. Accepted if level ≤ `Message Center Detail`
(default 3). Colour: level 1 red, 2 yellow, otherwise white. Background (only if there is a message): x 0, y 0.84,
w 0.44, h 0.10, two layers of the atlas: UV (154, 216)–(506, 275) tint `0xC0202020`, then UV (154, 278)–(506, 337)
white (blue frame). An aid key empties the centre then displays "<Aid>: Off/Low/Medium/High/On".

## 11. Others

- **Automap** (`sub_4B9E70`): no 2D map; white progress bar from (0.018; 0.976) to (0.564; 0.976), a
  numbered circle of FTINGAME01 (glyph 33 + rank, absolute scale 0.7) per car in the race, centred at
  0.018 + (distance / length of the lap) × 0.546; colours: player red, watched car `0x6040FF`, leader `0x60C060`,
  safety car `0x909090` (glyph 91), others `0x60A0E0`. Conditions: session bit of `Automap` (1 race,
  2 others), `HUD Race Stats`, not in the monitor.
- **Display Vehicle Labels**: bit 1 single player, bit 2 multiplayer (default 2: never in single player).
- **Broadcast Overlay**: TV overlays; doubtful positions in this version (**B**).
- **One Lap To Go Warning**: bit 1 message "One Lap To Go", bit 2 white icon, bit 4 also in qualifying.

## 12. Uncertainties

Exact full scale of the rev counter; exact meaning of the gear's colour; threshold of the low fuel icon;
label of the 6th aid ("Pit") and meaning of "Reverse"; correspondence of the letters CC_ToggleMFDA..G ↔ controls 126..132;
positions of the TV overlays.

## 13. Pit page: values and locks (16 November 2026, `spec_stands` §8.9 to §8.11) [H]

**Values.** They are displayed in the game's units, according to `Measurement Units` and `GarageDisplayFlags`:
- fenders in cm or in inches;
- front wing as a notch;
- rear wing as a notch or as a value;
- wedge in "turns";
- radiator in (100 − value) %;
- Panhard bar in cm or in inches;
- pressures in kPa or in psi;
- rubbers as value × 0.001 (× 5.71 in imperial).

The differences are written "(−n)" / "(+n)".

**Locks.** They come from the mask of the free settings (fixed setup or parc fermé):
- the fuel is locked without bit 8;
- the front wing without bit 0x40;
- the other setting lines as soon as the mask is not full.

**Tyres.** The options follow the restriction of the compounds. The service fits the compound of each wheel. Smart Pitcrew itself sets the line of a damaged tyre to its compound.

**Driver.** The line `DRIVER` lists the drivers of the VEH.

## 14. Work item 5, from the exe (16 November 2026, copy `p2_5`)

Corrections and additions to §5, §7, §9, §11 and §12. Certainty per point.

### 14.1 Watched car and unavailable pages (`sub_51E260`, `sub_51C600`) [H]

- The whole HUD reads the **watched car** (`dword_756A64`): gear, revs, speed (`sub_4B5FB0`, `sub_4B5F80`, `sub_4B5FD0` / `sub_4B6000`), place and laps of the bar, pages 0, 1 and 6. The fuel "litres/laps" of the rev counter is written only if this car is the local player's (`sub_47FC20` in `sub_4B9110`); otherwise the text is empty.
- The "unavailable" flag of the HUD object (+16) is recomputed at each frame from the **control type** of the watched car (+0x1FB4): type 0 (player) → ignition off (`byte_B1D6BE` = 0); types 1 and 2 → page other than 0 and 6; any other type → always. The player's car under Toggle AI Control is of type 1.
- Pages 2 to 5 test this flag; page 1 does not test it. Text: "Pit Menu Unavailable", "Vehicle Status Unavailable", "Driving Aids Unavailable", "Extra Info Unavailable", translated (`sub_41A5E0`). It is measured at scale 1 (the one the rev counter has just set back); x = truncate(truncate(0.882·Wz) − (Wz/1024)·(width/2)), y = truncate(0.796·Hz) (page 5: 0.882 / 0.866); placed on the left at the base scale, in yellow `0xFFFFFF00`, above the page's backgrounds (the background 0x100 of page 3, silhouette included, is drawn all the same).

### 14.2 Rev counter (`sub_51C120`, `sub_5A1630`) [H]

- **Full scale**: at each frame, the inverse of the full scale is read on the watched car (+0x3CCC). `sub_5A1630` writes it: 1 / (limit revs at the **factory notch** of the RevLimit setting, `min + step × factory`, in rpm), 0 if these revs are not positive (the needle then stays at 225°). The value set at the creation (1/(+8072 − +8044) or 1/9500) is overwritten from the first frame. It is neither the current limit revs nor the default 9500.
- **Colour of the gear**: red `0xFFFF0000` if the car's **upshift point** (+0x3248 = physics object +0x3244: `UpshiftAlgorithm[0]` × current limit revs, or, with `UpshiftAlgorithm[1]` > 0, the notches of the limiter above the first + `UpshiftAlgorithm[1]`) is below the engine revs (+0x317C, rad/s), yellow `0xFFFFFF00` otherwise. It is an upshift light, not an "always true" test.
- The digit of the gear is `'0' + gear` without a cap (a tenth gear would show ':'; the game holds seven gears, `spec_transmission_joueur.md` §2.5); the speed is rounded to the nearest (even on a tie, `sub_433340`); the unit is the string "KPH" / "MPH" written as it is (no dictionary).

### 14.3 Icons (`sub_519290`) [H]

Order: blue 95 (+15929 of the watched car), black 93 (status 3), stop/go 102 (a penalty of type 0 pending), drive-through 103 (type 1), white 99, chequered flag 96, pits closed 100, yellow 92; with `Display Icons` = 2: **overheating 130**, low fuel 98, stop request 140. No icon in replay nor when `dword_7508EC` is 2.
- **Overheating** (`sub_4B8CC0`, also `LEDSL`): the **player's** oil temperature above the warning light's threshold H₀ + 3·H₁ (`LifetimeOilTemp`, engine +0x29EC, `spec_annexes_physique` §2.10), the player's car of a type neither −1 nor 2, watched car = the player's, `Failure Rate` ≠ 0.
- **Low fuel** (`sub_4B8D30`, also `LEDLF`): `Fuel Consumption Multiplier` (integer) > 0 and fraction of the watched car's tank < 0.05 × this multiplier. The threshold of 5 % is true only at multiplier 1 (10 % at 2, never at 0).
- **Stop request**: `sub_4B6030` returns a boolean (pit state 1 to 3); the test "= 2" that would give icon 141 is never true.
- **Yellow** (`sub_4B60D0`, also `LEDFY`): local yellow at the car's point; otherwise in phase 6 (caution): car out of the queue (status ≠ 10) → the **first** half of each second; in the queue → on if the yellow's state is 1 (waiting) or if the safety car is present, off otherwise.

### 14.4 Automap (`sub_4B9E70`) [H, unless stated]

- Correction of §11: the "5 s" rule does not concern the retirement. A car is drawn if its control type is not −1 and its **finish status is 0** (a car that has finished, retired or been disqualified is no longer there); a **remote** car (type 2) is drawn only if its last news (+23888) is less than 5 s old. Offline, the rule does not apply.
- Order: from places N−1 to 0, then the safety car if it is present (`byte_B21C94`), glyph 91. Glyph 33 + place, 90 from the 56th (index 55).
- Colours, in this order of priority: car of the local player red `0xFF0000`; watched car `0x6040FF`; car to follow `0xE0E060` (if the watched car is in the queue, status 10, or in a rolling start formation: the car in front of it in the queue, `sub_4822F0`, otherwise the safety car); leader `0x60C060`; safety car `0x909090`; others `0x60A0E0`. These colours have a zero alpha: `sub_5E2D00` then turns off the blending (opaque glyphs).
- Place: standings distance × 1/L bounded to [0; 1]; the measurement of the glyph at scale 0.7 (integer width, height (cell − 2) × 0.7), pen = round((centre − width/2)/0.7) and round((y − height × 0.57)/0.7), quad of the whole cell at (pen + 0.5) × 0.7.
- Car in the lane (+10152) whose current waypoint (+13140) is on a non-zero branch (`wp_branchID`, +0x1B8 of the point): shifted by 0.005·Hz upwards if the byte +0x68 of the point is set, downwards otherwise. This byte is not a key of the AIW (it is computed); its meaning is not established [B]. The port keeps the downward shift for the player's car.

### 14.5 Damage picture (`sub_4B92F0`, `sub_4B8570`, `sub_4B7170`, `sub_4B7780`, `sub_517930`, `sub_58FB40`) [H, unless stated]

- **Composition**: the target `HUDDAMAGEBKGD` (size of `DAMAGE_00`) is cleared, receives `DAMAGE_13` in which the tyres' polygon was drawn first (without blending: opaque colours), then the thirteen layers `DAMAGE_00..12` tinted (grey `0xFF909090`, yellow `0xFFFFE310`, red, black). The HUD then places it with `0xC0FFFFFF`; the LCD of page 3 places it in white. Blending in the target: SRC_ALPHA / INV_SRC_ALPHA on the colour and the alpha [M: render state deduced, not traced in the driver].
- **Tyres** (the **player's** globals): wear bar of 4 × 29 px at (17 | 106; 25 | 85), whose bottom goes down: height 29 × band remaining from the **top** (the side was unknown); green > 0.8, yellow > 0.5, red. Three bands of **5 × 19 px** (and not 29) from x = 22 (left wheels, step +5) or 105 (right wheels, step −5), at y 25 | 85; left wheels: zones 0, 1, 2 of the band; right wheels: 2, 1, 0. Wheel torn off: everything in red, black the second half of each second, empty bar.
- **Parts**: 0..4 and 6..8 take the **dent severity** of eight places of the body (+7012..+7040): 0 front, 1 front left, 2 left, 3 rear left, 4 rear, 5 rear right, 6 right, 7 front right (parts 6, 7, 8 of the HUD). `sub_58FB40` sets it at each deformation: place = (round(atan2(z, x) × 4/π) + 10) mod 8 in the body's frame (point of the deformation minus the origin of the graphics object); a deformation of length ≤ 0.35 m brings it at least to 1, a stronger one to 2. The repair in the pits brings it back to 1 at most (`sub_58FDC0`); the reset of the car to 0 (`sub_58FEB0`). 9, 10: wing missing → 2/3 blinking. 11 (the **player's** engine): broken and smoke (P₁, P₂ or P₃ ≠ 0) → 2; broken without smoke → 2/3 blinking; overheating (oil > H₀ + 3·H₁, without a condition on `Failure Rate`) → 1. 5 and 12: 0.

### 14.6 Gaps between cars (`sub_4B8A60`, `sub_595B50`) [H]

- Laps: those of the car, −1 for a car at 0 laps without an open lap (+15716).
- Same lap: difference of the AIW's **reference times** at the position of each (`sub_595B50`: time of the waypoint +0xD8, of its previous one and of its next one, adjusted by a reference lap `flt_74B658` = AIW +0x1B8 according to the timing sector, interpolated along the chord previous–next). With `Realtime Splits` ≠ 0, that is the value.
- With `Realtime Splits` = 0: difference of the **crossings** at the point the car behind crossed last on this lap (line, split 1 or 2), read in the lap records (+15760: start of the lap and split times); if one is missing, no gap; if the car behind has finished and this lap has no record, difference of the race times.
- One more lap for the car in front but behind on the track: reference lap − ref(behind) + ref(in front), same rules. Otherwise: laps of gap (one fewer if the car in front is behind on the track). No gap (returned 1) when the car "in front" has fewer laps.

### 14.7 TV overlays (`sub_519450`, `sub_519BD0`, `sub_51AA50`, `sub_517400`, `sub_517350`, `sub_517590`, `sub_517930`) [H]

- One channel of modules; each has a class (`sub_51AA50`) and exists according to the game mode (`Settings Type`, `sub_517400`): modules 0, 1, 2, 6, 7, 12, 16, 18; in mode 1 (test day) only 1 and 6, in mode 2 all except 2, in modes 3 to 5 all.
- Posting a module (`sub_519450`): `Broadcast Overlay` ≠ 0, existing module, not in replay, and the displayed module is not of higher or equal priority (16: 52; 6, 7, 18: 51; 2, 12: 49; 0: 100; others 50), unless it is the same one. The module starts 0.5 s later; at its end, 0.5 s before the next one. `Toggle Overlays` toggles `Broadcast Overlay`.
- Who posts: 12 at each lap n of the watched car with n mod 5 = 1; 18 at each lap n ≥ 2 of the first with n mod 5 = 2, and at the winner's flag; 16 at the end of a standings that hands the player's car to the AI; 0, 1, 2 by the cinematic scripts only; 6 and 7 ("JUMP START PENALTY") by nothing.
- **Drawing**: `sub_517590` receives positions in pixels of a 1024 × 768 screen (50 to 974, 256 to 898), divides them by the scale, adds the area's origin, then passes everything to `sub_5E4330`, which takes them for **fractions** of the target and multiplies them by its width and its height: all the texts land more than 50 screen widths away, out of the frame. The modules' background (background 1, `sub_517930`) has a zero height. **In this version, the overlays show nothing**; only background 2 of module 0 (black band at 50 %) would be visible, and only a cinematic script posts it. The port thus draws nothing, and keeps what the modules do: the post-race standings (§12 of `spec_controle_ia`) and the banner that takes the channel after it.
- Durations: 12 lasts 4 s (less if it has no gap); 16 as long as the watched car is the winner, 20 s at most; 18: `spec_controle_ia` §12.

### 14.8 Message of the speed limiter (`sub_577170`, `sub_461870`, `sub_57BE30`) [H]

- `byte_73476C` is 1 at the launch; any press of the Speed Limiter command sets it to 0 for the rest of the process.
- With Autopit, in the lane, the game **turns on** the limiter (`sub_56C000(1)`); ~~outside the lane it turns it off only on a car **without** a limiter. A car that has one thus leaves the lane with the limiter on.~~ Corrected on 23 November 2026: with Autopit, out of the lane, it turns it off on **any** car; without Autopit, only on a car without a limiter (`spec_commandes.md` §23.3).
- At each step, limiter on, gear engaged, car out of the lane (branch 0) and `byte_73476C` at 1: the flag goes to 0 and the message centre receives, level 3, "Turn off speed limiter:" followed by the (translated) name of the command's key, or, without a key (`-EMPTY-`), "Your speed limiter is on but you haven't assigned a control to turn it off".

### 14.9 Water pressure [H]

Computed by `sub_572E80` (engine +0x29B4) and read by **nothing**: neither HUD, nor dial, nor the plugins' telemetry. Nothing to display.

### 14.10 What remains [H]

- Message of the stop timer: the message centre replaces in place a text of the same key (`sub_4B5960`, key 16909060 → key per level, `sub_4B4880`); the port does the same.
- Small choice box: done (5f2aa56, HUDTEXTURE.TGA in two layers). The case of an installation without HUDTEXTURE.TGA was not reread (sub_4BBBB0) [B]: the port keeps its fallback.

## 15. What remained of work item 5, settled in the exe (16 November 2026, evening, copy `p2_5`)

### 15.1 Automap: shift in the lane, of all the cars [H]

- The byte +0x68 of a waypoint (§14.4) is set at the end of the reading of the AIW (`sub_41ACB0`), for each point
  of a branch of the pit lane (1 to the number of lanes): from this point, following the lane (next point), the first
  point whose third value of `WP_PTRS` names a point of the lap, or whose next one is on the lap, gives the point where
  the lane joins the lap; the byte is 1 when this last point of the lane is on the negative side of the `wp_perp` of the
  joined point ((place of the lane − place of the lap) · `wp_perp` < 0). After 1,000 steps, or a chain that stops, it stays 0.
- The test of `sub_4B9E70` is the same for **each** car drawn, the safety car included: in the lane
  (+10152) on a point of a branch, upwards (−0.005·Hz) if the byte is set, downwards otherwise.
- Blue flag and penalties: the Automap does not show them. The icons (§14.3) read the watched car; the blue
  is computed only by the player's steward (`spec_penalites` §3.4) and the AI is never penalised automatically
  (`spec_penalites` §0, point 10): for a watched AI, neither blue nor stop/go nor drive-through, like the port.

### 15.2 Damage picture: format of the target [H]

`HUDDAMAGEBKGD` is created by `sub_5D2400` (flags 0x40048: render target, format 0). Format 0 takes that of the back
buffer (`sub_5CCB60` → `sub_5F1DD0`: D3D of the field +0x2638 of the device, `BackBufferFormat`), A8R8G8B8 when the card
accepts it (`spec_pc_video` §1.8), which any Direct3D 9 card does: the target keeps the alpha. With the blending of §14.5
(same factors for the colour and the alpha, no separate state), the alpha of the composed picture is a·a + d·(1 − a), and the
empty zone keeps the alpha 0 of the clear: the HUD shows only the layers. The port composes in this way (`hud.c`
`dmg_compose`, alpha kept): conforming.

### 15.3 Small choice box without `HUDTEXTURE.TGA` [H]

- The box (`sub_4BCFA0`) takes the HUD's atlas (`dword_AB98A4`, loaded by `sub_517930`), otherwise `HUDTEXTURE.TGA` read
  only if `RFHUD.MAS` opens; without a texture, no polygon is created.
- The drawing (`sub_4BC010`) does nothing without a polygon: neither layers, nor lines, nor texts. The box's scale does not
  grow there: it stays at the 0 set at the opening (`sub_4BBF70`), so that the pointer's rectangles (`sub_4BB770`) have no
  width. The only input of the box is the mouse (`sub_4BB8D0`: the line under the pointer when the button is
  released; no key): nothing can be chosen in it. The logic (`sub_4BD440`) does not depend on the polygon: the box
  opens (session paused), invisible, and nothing in the box closes it again (M for the rest of the session: only the
  forced exits of multiplayer remain).
- Port (`hud.c`): without the atlas, nothing is drawn and the pointer returns no line (before: a box of the port).
  On the PC (`~Exit Box Keys` 0, the mouse alone like the game), it is the game's behaviour; on the Vita, `~Exit Box
  Keys` 1 keeps the keys (no mouse), which choose without showing anything.
