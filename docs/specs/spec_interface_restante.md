# Behaviour note: what remained open in the interface (rFactor 1, exe 1.255)

Clean-room research of 16 November 2026 for rfvita (PS Vita and PC). It takes up the points left open by
`spec_pc_video.md` §9.4, §9.8 (§9.8.10, §9.8.13, §9.8.16, §9.8.17), §9.9, §9.15 and by `docs/PORTING.md` ("Menu mouse
(PC) and touch screen (Vita)" point 10, "Menus: the widget of a press…" point 5). Behaviour only: the
`sub_XXXXXX`, `dword_XXXXXX` and offsets are **landmarks**; no decompiler output is copied.

## Sources and confidence

- **Exe**: private copy `menus3_idaA\rf.i64` (database not saved), outputs `r01.txt` to `r59.txt` of the same folder.
- **Player files** (read only): `UIData\UI.OSC` (and `RALLYWORLD4.0_UIData\UI.OSC`, identical on these points),
  `UIData\*.mas`, `UserData\xfg\xfg.PLR`, `rFm\*.rfm`, `GameData\Vehicles\Vview.scn`, `GameData\Locations\*\*\*_loading.jpg`,
  `GameData\Vehicles\rFHUD.mas` (atlas `HUDTEXTURE.TGA` read from a local extract of a previous session, to describe
  the two regions of the Esc box; nothing is embedded).
- **Keys of the PLR**: the registration table of the keys (offset → name) recorded in `work_degats\probe5.txt`.
- **Port** (read only): `game/main.c`, `apps.c`, `hud.c`, `race.c`, `textinput.c`, `spin.c`, `intro.c`, `docs/PORTING.md`.
- **Confidence**: **H** read in the code and cross-checked (disassembly, values, files); **M** deduced from a role or a name,
  or from a path not followed to the end; **B** hypothesis.
- **Numbering of the widget factory** (`sub_4F0170`, names `off_73C5F0`, jumps `jpt_4F01B3` at 0x4FBBF4): the index of a
  name is its place in the table of the names; IDA's labels "case N" are shifted there by **one** (IDA case = index − 1).
  Checked three times: the blocks pass the real index to their constructor (0x27 for the "case 38", 0x30A…0x314 for
  the buttons of the replay's video recorder, 0x32A…0x32E for the bookmarks).

---

## 0. To remember

1. **Esc box in the car**: two quads of `HUDTEXTURE.TGA` (`RFHUD.MAS`) stretched over the same box, with
   **standard alpha blending** (source × alpha + destination × (1 − alpha)), texture **modulated** by the colour of the
   vertices: a dark grey panel (32, 32, 32) at 75 % opacity (region (154, 216)–(506, 275), tint 0xC0202020) then a
   rounded blue frame (region (154, 278)–(506, 337), white). The "bands" of §9.8.16 are in fact **outlines**: a
   rectangle of **one-pixel lines**, **opaque** (without blending: the zero alpha byte does not count), around each line,
   0x606000 (olive) under the pointer, 0x3E4040 (slate grey) otherwise. Text `RFACTORFTHUD` centred in both directions,
   scale Hz × s / 600 in x **and** in y, yellow under the pointer, white otherwise. Opening: s = √(s² + 10 × dt) from 0
   (0.1 s); closing **without animation**. The width is **Wz² × s / (4 Hz)** pixels (literal reading checked in the
   disassembly: the box widens on a wide screen). Lines: Exit To Monitor, Restart Race (race, phase 3 or ≥ 5,
   offline), Instant Replay (offline, replay recording), Cancel. Resolves the M of the blending (H).
2. **Right button**: no class turns the right press into a click; a method that answers 0 only plays
   `Sound_Click` (corrects §9.4). The five classes that act: the **session's grid** (`APP_UNIQUE_SELBOX_RACEGRID`,
   `…_MONITOR_IRC`, `…CLIENTRACEGRID(_IRC)`, `…HOSTRACEGRID(_IRC)`): right press on a driver = **his lap by lap
   table** in place of the standings, second right press = back; **`APP_TEXTVALUE_PROFILENAME`** (the profile's name at the top
   of the layer `MAIN`): toggles the PLR key `Display Driver Stats` (the car of the menu's showrooms disappears);
   **`Generic_DropDownMenuSpinBox`**: opens or closes its list (missing from `UI.OSC`); **`APP_BUTTON_RF_TIMELINE`** and
   **`APP_BUTTON_RF_TIMELINE_POINTER`** (replay studio): sets the replay at the pointer's instant **then cuts the clip at
   that instant** (the same operation as the "Split" button).
3. **Entry boxes**: filter by mode (0: codes 32 to 252; 1: file names, neither `\` `/` `:` `.`, nor a leading space;
   2: digits, letters, `.` `:`), capacity in bytes (the text keeps one fewer), optional width limit =
   width of a string of `W` in the box's font; the text that is too wide scrolls (its end is seen); fixed cursor `_`;
   mask `*` for the single box `TEXTINPUT_MULTI_RC_PASSWORD`; three boxes keep the keyboard after Enter (chat,
   lobby chat, adding a friend). Full table in §3.4. A click in most boxes **sets back their initial text**
   (often: empties them).
4. **Tooltips**: keys `TOOLTIP`, `TOOLTIP2`, `TOOLTIP3`, `ToolTipBGColorARGB` (4 integers a, r, g, b), `ToolTipBGMap`
   (`none` = without a picture), `ToolTipTextJustification`, `ToolTipFont` (read, not used by the bubble, M),
   `ToolTipFontScale` (2 floats), `ToolTipFontColorARGB`. Condition: the PLR key **`Message Center Detail`** not zero
   (not `HUD`: corrects §9.8.13), and the measurement is made **at the scale `ToolTipFontScale`** (the box holds the text: corrects
   §9.8.13). The help line at the bottom of the menus is a widget of the OSC, `GENERIC_TOOLTIPGIZMO`, which displays the `TOOLTIP` of the
   hovered widget (§10.1).
5. **Showroom**: `dword_75599C` is the key **`Miscellaneous`** of `[ Game Options ]` of the PLR (0 in `xfg.PLR`, brought back to 0
   or 1 at loading). The game's framing: distance **5 m fixed**, rotation of the camera around a point 0.5 m
   above the car's origin (geometric reading, M), starting elevation asin(−0.2), field of view of the **first
   view of `vview.scn`** (`FOV=(77.75, 52.50)`, planes 0.05 and 150), car recentred on the average of its four wheels in
   x and z, window = rectangle of the widget.
6. **Thumb**: the lists (`Generic_SelectBox` and derived ones, the track tree included) draw **frame 3** of their
   `AttributeSet` at its size of the OSC, x = left + `Offset_Pair` 0.x; the scroll boxes (trees of the vehicles and
   of the upgrades) **frame 5**, x = left + `Offset_Pair` 6.x, travel between `Offset_Pair` 6.y and 7.y. Never stretched.
7. **Navigation bar** (`APP_NAVBAR_VERTICAL`): the position test is **that of the base** (rectangle of the widget); at
   the release, the tab is the one whose drawn rectangle contains the pointer (bounds included), **not during the
   sliding of the tabs** (0.25 s after a change of tab).
8. **`Gametitle.jpg`**: at each reading of the OSC, still picture of the start (§9.9), not interruptible, **0 s or 4.5 s** according to
   a check of the installation (not ported); no file installed: nothing.
9. **Loading bar**: picture `<Scene File of the PLR without extension>_LOADING.JPG` (otherwise `.BMP`, `.TGA`) stretched over the
   area, white outline of one pixel, full bar (clear of the rectangle, thus opaque) of the colour **`Loading Bar Color`
   of the current rFm** (default 16,750,848 = orange 255, 153, 0); 5 % / 92 % / 90 % / 2 % of the area; **no text**; without
   a picture, **nothing is drawn**. Progress: 0 → 0.8 during the scene (at most one frame per second), 0.8 → 1 car
   by car.

---

## 1. The Esc box in the car (H, unless stated)

Landmarks: global object `unk_AB8ABC` (texture +0, quads +4, byte "previous pause" +8, byte "armed" +9, five
bytes of lines +10 to +14, number of lines +16, scale s +20); construction `sub_4BCFA0`, geometry `sub_4BBBB0`,
opening `sub_4BBF70`, drawing `sub_4BC010` (called by the drawing of the HUD `sub_4BAE20` when the state of the exit is 1),
line under the pointer `sub_4BB770`, choice `sub_4BB8D0`, texts `sub_4BB6D0`, driving `sub_4BD440`.

### 1.1 Resources

- **Texture**: `HUDTEXTURE.TGA` of `RFHUD.MAS` (searched in the vehicles' folder, `GameData\Vehicles\rFHUD.mas`),
  loaded once; the atlas is 512 × 512. Without it, no box (Esc then exits directly, see §1.5).
- **Drawing object**: list of screen vertices (x, y, z = 0, rhw = 1, colour, u, v), technique `L0SCREENT0`, material
  flag 0x20 = **alpha blending (SrcAlpha, InvSrcAlpha)**, texture stage in **modulation** colour × texture and
  alpha × alpha of the texture (`sub_605F80`, `sub_5FBCA0(4)`, `sub_5FC090(2)`). H.

### 1.2 Geometry (fractions of the interface area Xz, Yz, Wz, Hz; s the opening scale; n the number of lines)

- Width as a fraction of Wz: **wf = Wz × s × 0.25 / Hz** (that is Wz² × s / (4 Hz) pixels: 266.7 px at 800 × 600, 853 px at
  1920 × 1080 with `WidescreenUI=1`). Checked in the disassembly (multiplication by Wz, then by 0.25, then division by
  Hz). Literal reading: the box does not have the 4:3 proportions on a wide screen.
- Height as a fraction of Hz: **hf = (n + 1) × 0.035 × s**.
- Top left corner: x0 = (0.5 − wf/2) × Wz + Xz, y0 = (0.5 − hf/2) × Hz + Yz; width wf × Wz, height hf × Hz (pixels,
  floats, without the offset of −0.5 of the menu pictures).
- **Layer 1** (two triangles, vertices 0 to 5): texture coordinates (154, 216) to (506, 275) divided by the size of
  the texture (width 352, height 59 pixels), colour **0xC0202020** → the opaque white of this region becomes a
  **grey (32, 32, 32) at 75.3 % opacity** (the region is almost entirely white and opaque, softened edges).
- **Layer 2** (vertices 6 to 11): (154, 278) to (506, 337), colour **0xFFFFFFFF**: the **blue frame with rounded corners** of
  the atlas, transparent inside. Both layers cover exactly the same box (stretched).
- The vertices are recomputed only if s or n change.

### 1.3 Lines and outlines

- Line k (0 ≤ k < n, only the present lines count): vertical centre **yk = 0.5 + (k + 1 − (n + 1)/2) × 0.035 × s**
  (fraction of Hz).
- **Rectangle of the line** (the same for the choice and for the drawing): in x, from (0.5 − 0.45 × wf) × Wz + Xz to
  (0.5 + 0.45 × wf) × Wz + Xz (90 % of the box's width); in y, from (yk − 0.45 × 0.035 × s) × Hz + Yz to
  (yk + 0.45 × 0.035 × s) × Hz + Yz.
- **Drawing**: four segments (top, right, bottom, left) of this rectangle, as **one-pixel lines** (line list of
  the device, `sub_5D75D0` → method +0x218 `sub_603ED0`), **without blending** (the material state 0x100 does not set
  `ALPHABLENDENABLE`), without a depth test, a single colour passed to the call: **0x606000** for the line under the
  pointer, **0x3E4040** for the others; the zero alpha byte has no effect: the lines are **opaque**. (H; resolves the M.)
- **Text**: font `RFACTORFTHUD`, at the point (0.5; yk) of the area, justification 8 (**centred in x and in y**, §9.1 of
  `spec_pc_video`), scale **Hz × s / 600 on both axes** (the letters do not widen with Wz), colour
  **0xFFFFFF00 (yellow)** under the pointer, **0xFFFFFFFF (white)** otherwise.
- **Order**: layer 1, layer 2, outlines, texts (these stored in the HUD's text list).

### 1.4 Opening, closing

- At the opening, s = 0 (and n recomputed). At each drawing frame, **before** drawing: if s < 1,
  s ← min(1; √(s² + 10 × |dt|)), dt the time of the frame (`dbl_9D5C70`). The first visible frame thus already has
  s = √(10 dt) (0.41 at 60 frames/s); s reaches 1 after 0.1 s cumulated.
- **Closing**: as soon as a choice is made, the state of the exit leaves 1 and the box is no longer drawn, **without
  animation**.

### 1.5 Content, opening and choice (`sub_4BBF70`, `sub_4BD440`)

- **Possible lines** (in this order, a line exists only if its byte is set):
  0 "Exit To Monitor" (always); 1 "Tow Unimplemented" (never); 2 "**Restart Race**" if the session phase is 3
  (formation) or 5 to 8, offline, in a **race** session (type 7); 3 "**Instant Replay**" offline when the replay
  is recording (`dword_7508EC` = 1); 4 "Cancel" (always). So **2 to 4 lines**.
- **Esc** (code 1 of the queue, only when the box is closed): on the network, car driving at more than 2.5 m/s
  (speed² > 6.25) and not falling (vy > −20): message "Vehicle must be stopped before exiting in multiplayer", nothing
  else. Otherwise: direct exit to the monitor by default, **the box** if `Exit Confirmation` is 2, or is 1 and
  one is in a race, race started and the player's car not finished (M on these two tests). The box opens with:
  pause of the game and of the sound if the game was not already paused (offline), cursor shown.
- **Choice** (§9.8.16): left button held = armed; released = the line whose rectangle contains the pointer (in pixels
  of the window, strict inequalities); none = the box stays. **The keyboard is not read** while it is open:
  neither Esc, nor arrows, nor Enter. On the network, a car at more than 4 m/s forces "Cancel".
- **Effects**: end of the pause (except Instant Replay, which keeps the pause for the replay), sound resumed for Cancel,
  cursor hidden; Exit To Monitor → exit to the monitor; Restart Race → restart of the session; Instant Replay →
  request of an instant replay; Cancel → back to driving.

**Port**: `hud.c` (`exit_menu_box`, `hud_exit_menu`, `hud_exit_menu_line`), `main.c` (`exit_menu_frame`, `exit_menu_mouse`),
`race.c` (`race_exit_menu`, `race_exit_key`, `race_exit_select`). The port draws its own box (dark rectangle, two rules,
light band, HUD font) and adds the pad (arrows, Enter, Esc that closes). To do: draw the game's box
(§1.2 to §1.4) with the HUD atlas already loaded by `hud.c`, its outlines and its text; choice rectangles of §1.3 in
`hud_exit_menu_line`; on the PC (`~Touch Gestures` 0) remove the keyboard driving of the box (the game does not read it)
or make it a line of `port.h` off on the PC. **Vita**: the game's box is drawn as it is; a finger press
on a line counts as the release; the pad driving (Start, d-pad) stays a port choice (no mouse).

---

## 2. The right button of the other classes (H, unless stated)

### 2.1 The common rule (corrects §9.4)

The handler (`sub_514260`) sends the right press to the method +0x4C of the target widget, the release to +0x50, the right held to
+0x3C then +0x94 (like the left held). When +0x4C (or +0x50) answers 0, it plays **only** the click (or
release) sound of the widget; it **never** triggers the action of the click nor the `Click` actions of the OSC. The base class answers
1 (nothing, no sound).

### 2.2 The session's grid (table `off_6BAE00`, constructor `sub_4C0E50`)

- **Classes of the OSC**: `APP_UNIQUE_SELBOX_RACEGRID` and `APP_UNIQUE_SELBOX_RACEGRID_MONITOR_IRC` (layer `QUICKRACE LAYER`,
  monitor), `APP_UNIQUE_SELBOX_CLIENTRACEGRID` and `…_IRC` (layer `MPCLIENT`), `APP_UNIQUE_SELBOX_HOSTRACEGRID` and `…_IRC`
  (layer `MPHOST`): the six go through the same case of the factory of the unique widgets (`sub_4EF550`). `APP_Selbox_MiniGrid`
  (same class, other setting) is not in `UI.OSC`. `APP_UNIQUE_SELBOX_POSTRACEGRID` is another class.
- **Left press** (`sub_4C10F0`): the list press (§9.8.3, the chosen line), then, if no driver is pinned, the
  number of the line (text of the line converted to a number, ≤ 103) becomes the **watched car** (`sub_43B800`).
- **Right press** (`sub_4C1130`, answers 0: click sound):
  - a driver is pinned → he is forgotten (back to the standings);
  - otherwise, if the pointer is in the zone of the lines (x below the bound that the method +4 gives, M: the start of the column
    of the scroll bar), the line under the pointer (`sub_4FE660`, bounded to the visible lines); if its slot has a
    car and at least one recorded lap, this driver is **pinned**.
- **Right release**: nothing (base).
- **Pinned driver** (update +0xA4, `sub_4E3AA0` → `sub_4D7C40`): the list shows, instead of the standings, the
  **lap by lap table** of this driver, in the columns of the standings. **Corrected on 16 November 2026**: per lap (his
  recorded laps, at most his laps done): his place at this lap ("-" beyond 104), his name, the three sector
  times "m:ss.sss" separated by two spaces ("" without them), his place in the class at this lap (1 + the cars of his
  class that did this lap ahead of him; "-" with the place), the class, the number of the lap, the lap time
  ("--:--.---" without it), the gap to his best lap "+m:ss.sss" ("--:--.---" without a time or without a best lap);
  the line with a zero gap is the chosen line. The average speed (`OfficialMeters` of the GDB, otherwise the length of the AIW,
  `sub_4C0EE0`, over the time, in kph or mph) is computed **but does not enter the line** (9th buffer, the loop stops
  at the 8th); likewise in the line of the standings (`sub_4E3400` → `sub_4D7830`). Reduced mode (+0x1C8 = 1, `APP_Selbox_MiniGrid`,
  missing from `UI.OSC`): a header line "⇥name⇥team⇥", then number, time, gap. Without a lap done or if the car
  disappears, the pinning drops. The entry of the page (+0x5C, `sub_4D7BF0`) resets it.

**Port**: `apps.c` (`LIST_RACEGRID`, `activate_row`, `g_lap_slot`, `apps_grid_press`): a first left press watches the
car, a **second left press** on the same driver opens his table, a press in the table goes back. To do on the PC
(the game's mouse): table at the **right press**, back at the second right press, the left press only watches the
car (and nothing when a driver is pinned); columns of the table like the game. **Vita**: no right button; the
second press stays the port's gesture (line of `port.h`, or tied to `~Touch Gestures`).

### 2.3 The profile's name: `APP_TEXTVALUE_PROFILENAME` (table `off_6CE9D0`, constructor `sub_4EE4B0`)

- **Place**: layer `MAIN`, (235, 3), 159 × 18 (top bar), `AttributeSet="15 pt Rfont scaled"`.
- **Right press** (`sub_4E0600`, answers 0: click sound): toggles the PLR key **`Display Driver Stats`**
  (`[ Game Options ]`, boolean, offset 0x2C18, `byte_755204`). Left press: nothing (answers 0: click sound).
- **Reset to 0**: at the first drawing of the widget (method +0xA0, `sub_4E05E0`): the key starts again from 0 at each creation of the
  layer, whatever the PLR says.
- **Effect**: the update of the showrooms `APP_PICTURE_MAINPAGEVEHICLEDISPLAY` and of the third page of the vehicle
  (method +0xA8 `sub_4D6980`, tables `off_6BF168`, `off_6CFBF0`) **hides the showroom** as long as the key is 1 (bytes
  +0x70 set, +0x71 removed: neither drawing nor position test, M on the drawing); the class `APP_TextValue_CareerStats`
  (`sub_4E2D00`, `sub_4D6D40`: "Experience (Laps):", "Starts:", "Avg. Starting Position:"…, "Best Lap:")
  is displayed in its place, but **it is not in `UI.OSC`**: with the game's files, a right click on the name of the
  profile makes the car of the menu disappear, a second one brings it back.

**Port**: not ported (`game_pointer` ignores the right button). To do on the PC: the toggle, the reset to 0 at the first
drawing of the layer, the hidden showroom. **Vita**: not applicable (no right button; no point in hiding the car).

### 2.4 `Generic_DropDownMenuSpinBox` (table `off_6D1570`)

Right press (`sub_5009A0`, answers 0): list closed (states 0, 6, 7) → **open** (state 3); open (3, 8, 9) → **closed**
(state 0) **without taking** the hovered element (the left press takes it before closing, `sub_500800`). The two
classes of the OSC that derive from it (`APP_DROPDOWNSPINBOX_PLAYERPROFILE`, `…_CONTROLLERFILE`, tables `off_6C18E0`,
`off_6C19B8`) **replace** the right press by "nothing"; the generic class is not in `UI.OSC`. **Port**: nothing to
do for the game's OSC.

### 2.5 The replay studio: the strip and the `APP_BUTTON_RF_*`

**Where**: layer `REPLAY STUDIO`, pages `REPLAY STUDIO PAGE`, `RPLAY STUDIO 2`, `REPLAY STUDIO MAXIMIZED`, and the
confirmation page `REPLAY_SAVE_OVERWRITE_CONFIRMATION` of the layer `POPUPS`. **Entry**: in game mode 6 (`dword_755B88`), through
the end of the input of a single box (table `off_6CC180`, `sub_4D8880`: a replay name read in widget 57, the file
opened for reading, mode 6, page `REPLAY STUDIO PAGE`), at the return to the menus in mode 6 (`sub_4BE390`) and after a
recording (`sub_50C950`). No `Do_Page` nor `Do_Layer` of `UI.OSC` leads to this layer from the rest of the menus, and
the entry box was not found in the OSC: **the studio seems inaccessible with the game's files** (B on
the entry). (Corrected on 22 November 2026: wrong; `sub_4D8880` is the frame method of `APP_BUTTON_PLAYREPLAY`, every playback of a file is done
in the studio and the studio is reachable with `UI.OSC`, `spec_replay.md` §9.1; the port has it, `studio.c`.) The studio's object (`unk_AEDFC0`, project `unk_ADDEF8`) has a state (`sub_53F8C0`): **2 and 3 block** the strip
and the editing buttons (M: export in progress / playback); a project has a start, an end, a current instant
(`sub_541FE0`: accepts only an instant in [start; end], then looks for the replay at this instant) and a track of clips.

**Classes** (index of the factory; all derive from the button: press = pressed picture + `Click` actions, release **on
the button** = method +0x9C + `Release` actions, §9.8.2; held: nothing; right press: nothing, except the strip):

| Class (index) | Pictures, geometry | Left release on the widget (+0x9C) | Right press |
|---|---|---|---|
| `APP_BUTTON_RF_PLAY`, `PLAYBACKWARD`, `PAUSE`, `FF`, `RR`, `NEXT`, `PREV`, `SLOWFWD`, `SLOWBACK`, `TOSTART`, `TOEND` (778 to 788, one class `off_6CAA68`, index kept) | `AttributeSet` of the OSC (`b_vcr_*`, `b_replay_export`) | the order of the studio's video recorder named by the button (Play: state 5 if the state is not 2 or 3) (M on the speeds) | nothing |
| `…_ADDBOOKMARK`, `REMOVEBOOKMARK`, `REMOVEALLBOOKMARKS`, `NEXTBOOKMARK`, `PREVBOOKMARK` (810 to 814, one class `off_6CAB20`) | same | adds a bookmark to the current clip at the current instant (`sub_546110`), removes, removes all, next bookmark, previous | nothing |
| `…_CUT` (793, "Split") | same | if the state is not 2 or 3: picture toggled (0 ↔ 1, 2 ↔ 3), then **cuts the current clip at the current instant** (`sub_545CF0` → `sub_543EB0`) | nothing |
| `…_COPY` (794), `…_DELETE` (795), `…_MOVEFORWARD` (796), `…_MOVEBACKWARD` (797) | same | the same toggle, then: duplicates the current clip; deletes the current clip (the instant brought back into the track); shifts the current clip to the right / to the left (the instant follows it) | nothing |
| `…_EXPORT` (790) | same | the same toggle, then video export from the start to the end, page `RF PROGRESS BAR` | nothing |
| `…_FXTOGGLE` (789, missing from the OSC) | `BTN_FX_On(_Over).bmp` / `BTN_FX_Off(_Over).bmp` according to bit 8 of the effects, on the rectangle (missing from the MAS) | toggles bit 8 | nothing |
| **`APP_BUTTON_RF_TIMELINE`** (801, `off_6D20B0`) | see below | if the state is not 2 or 3: instant = (end − start) × (x − left) / width | **the same thing, then cuts the clip at that instant** (answers 1: no sound) |
| **`APP_BUTTON_RF_TIMELINE_POINTER`** (802, `off_6D2168`) | see below | if the state is not 2 or 3: instant = (end − start) × (x − left − 5) / (width − 11), and a byte "instant requested" (`byte_AEDFD5`) | **its release, then cuts the clip** (answers 1) |

- **Drawing of the strip** (`sub_50B0B0`): each clip of the track is a rectangle from its start to its end, brought back to the
  width of the widget (rounded to the nearest), separated by one unit; the **current clip** takes the whole height (top to
  bottom + 1), the others are set in by 4 units at the top and at the bottom; the clip provides its own picture (method of the clip) placed
  as a textured quad in 800 × 600 units (`sub_53EA70`: texture coordinates bounded to 1, white colour, alpha blending
  of the material 0x10 M). Nothing when the project has no track.
- **Drawing of the pointer** (`sub_50B470`): `TIMELINE_SLIDER_KNOB.bmp` as **11 × 18** at x = left + round(instant ÷ (end −
  start) × (width − 11)), y = top; `TIMELINE_SLIDER_LINE.bmp` stretched as **1 × (height + 1 − 18)** at (x + 5, top + 18).
  Both pictures are in `uiFridge.mas`. (Literal reading: the start is not subtracted from the instant.)
- **Dragging**: none (the hold is the base's, empty); the instant changes only at the release on the widget.
- **Overlap**: in `UI.OSC` the pointer (5, 489, 794 × 80) is placed **after** the strip (5, 488, 794 × 80): it receives
  all the presses, except on the row y = 488.

**Port**: no replay studio (the port has its replays and the instant replay, `replay.c`). To do only if the studio
becomes accessible (entry to be established); otherwise, nothing. **Vita**: not applicable.

---

## 3. The entry boxes (H, unless stated)

### 3.1 The base (`Generic_Text_InputBox`, table `off_6D0C58`, constructor `sub_509170`)

- **Fields**: buffer (internal of 256 bytes or external), **capacity** in bytes (default 256; `sub_4FEDC0`, at most 255 if
  set; `sub_4FECD0` gives an external buffer and its capacity), **mode** of the filter (0, 1, 2), **width reference**
  (string, none by default), **mask** (byte), **keeps the keyboard** (byte), **reset to the initial text at the press**
  (byte, default 1), **initial text** (copy kept when the text is set by `sub_4FEDE0` or the constructor).
- **Filter** (`sub_4FEBF0`): only the codes **32 to 252**; mode **1** (file names): refuses `\` `/` `:` `.` and a
  space when the box is empty; mode **2**: digits, letters (classification of the C library, locale "C":
  ASCII), `.` and `:`; mode 0: all the rest. The text set by the program (`sub_4FED00`) is **truncated at the first
  refused character**.
- **Room**: a character enters only if the length is less than capacity − 1.
- **Width**: if there is a reference and a font, the measured text (font of the box, `sub_513470`) must not
  exceed the measured width of the reference; otherwise the typed character is removed. The limit is thus **in font
  width**, that of n times "W".
- **Drawing** (`sub_507A30`): picture 0 of the `AttributeSet` on the rectangle; the text (or as many `*` as
  characters if the mask is set, 255 at most) followed by **`_`** when the box has the keyboard (fixed cursor, without
  blinking); if the measured width exceeds that of the widget, the first characters are removed one by one: **one sees
  the end of the text**; font and colour of the `AttributeSet`, justification of the box (`Caption2`).
- **Press** (`sub_4FEF20`): the box takes the keyboard, then its press method: reset (`sub_4FEE60`): if the reset
  byte is set, the text becomes the **initial text** (empty if there is none); otherwise the cursor goes to the end of the text.
- **Keys** (`sub_502C10`, §9.8.14): Esc empties then follows Enter; **Enter**: gives the keyboard back to the page **unless
  "keeps the keyboard"**, calls the end of input (+0xB0) and, if the box has its own list of actions, runs it (M);
  Backspace; Tab; keypad `*` `-` `+` ignored.

### 3.2 The classes `TEXTINPUT_*` (one class `off_6BB8A8`, index kept; constructor `sub_4C36B0`)

Defaults of the constructor: **mode 1**, without mask, without keeping, reset at the press. Settings per index at the first drawing
(+0xA0, `sub_4C36F0`), at the entry of the page (+0x5C, `sub_4C3910`), at the exit (+0x60, `sub_4C3AA0`), at the end of input
(+0xB0, `sub_4C3BB0`).

### 3.3 `TEXTINPUT_GARAGE_SAVEFILE` (unique widget, table `off_6BB7E0`, `sub_4C3660`)

Mode 1, external buffer of 30 bytes, reference "W" × 19.

### 3.4 Table (capacity = bytes; the text keeps capacity − 1 characters)

| Class of the OSC | Mode | Capacity | Width reference | Mask | Keeps the keyboard | Reset at the press | Text and end |
|---|---|---|---|---|---|---|---|
| `TEXTINPUT_NEWCONTROLLERNAME` | 1 | 26 | W × 17 | no | no | yes | global buffer emptied at the first drawing |
| `TEXTINPUT_NEWPROFILENAME` (7) | 1 | 24 | W × 17 | no | no | yes | takes the keyboard at the entry of the page; a byte stops its actions at the first failure (M) |
| `TEXTINPUT_MULTIGAMENAME` | **0** | 26 | W × 15 | no | no | yes | text of the game name (or a default name); takes the keyboard at the entry of the page; Enter copies it (25 characters) |
| `TEXTINPUT_MULTIGAMEPASSWORD` (2) | **0** | 15 | none | **no** (in clear) | no | yes | — |
| `TEXTINPUT_MULTI_HOST_IP_ADDRESS` (2) | **2** | 32 | none | no | no | yes | read at the entry of the page, kept at the exit and at Enter (31 characters) |
| `TEXTINPUT_MULTI_IP_MATCHMAKER` | **2** | 32 | none | no | no | yes | same |
| `TEXTINPUT_MULTI_RC_EMAIL` | **0** | 256 | none | no | no | **no** | read at the entry, kept at the exit and at Enter |
| `TEXTINPUT_MULTI_RC_PASSWORD` | **0** | 256 | none | **yes** when a password is kept, and after Enter if the box is not empty; in clear while a first password is typed | no | **no** | same |
| `TEXTINPUT_MULTI_CHATINPUT` (9) | **0** | 126 | none | no | **yes** | yes | Enter sends the line if it is not empty (and recognises three coded words of the career, not detailed), then empties the box |
| `TEXTINPUT_MULTI_LOBBYCHATINPUT` (10) | **0** | 126, **191** from the entry of the page | none | no | **yes** | yes | Enter sends to the lobby if the box has the keyboard, then empties it |
| `TEXTINPUT_MULTI_ADDFRIEND` | **0** | 24 | none | no | **yes** | yes | global buffer |
| `TEXTINPUT_GARAGE_SAVEFILE` | 1 | 30 | W × 19 | no | no | yes | §3.3 |
| `TEXTINPUT_RENAMEREPLAY` | 1 | 32 | none | no | no | **no** (cursor at the end) | global buffer emptied at the first drawing |
| `TEXTINPUT_SERVERMOTD` | **0** | 96 | none | no | no | yes | read at the entry, kept at the exit and at Enter |
| `TEXTINPUT_BIRTHDATE` (3) | **1** | 256 | none | no | no | yes | PLR key read at the entry of the page, kept at the exit and at Enter |
| `TEXTINPUT_LOCATION` (3) | **1** | 256 | none | no | no | yes | same |
| `TEXTINPUT_QUICKCHAT_01` to `_06` | **0** | 126 | none | no | no | yes | quick phrase of the PLR, kept at the exit and at Enter |
| `GENERIC_TEXT_INPUTBOX` (8) | 0 | 256 | none | no | no | yes | no linked text (the page's code reads it) |

Literal consequences: the birth date and the city are in **file name mode** ("01/02/1980" cannot
contain `/`, nor "St. Louis" the dot); a click in the city, the date, a quick message or the server's message
**empties the box** (their text is set without an initial copy), and the exit of the page then keeps the empty text if nothing
was typed (H for the code, M for the absence of another initial copy); the game's password is displayed in clear.

**Port**: `textinput.c` (`keep_char`: ASCII 32 to 126, and for a file name none of `\ / : * ? " < > |`; buffer
`TEXTINPUT_LEN`), `uikeys.c`. To do: a setting per class (mode, capacity, width reference, mask, keeping,
reset) taken from the table; the game's filter (32 to 252; the port may keep its restriction to ASCII for its fonts and
the file system as a line of `port.h`); the width limit in "W" of the box's font; the scrolling
that shows the end; the fixed `_`; the mask of `RC_PASSWORD`; the keeping of the keyboard of the three chat boxes; the
reset of the initial text at the press. **Vita**: the system dialog or the port's keyboard replaces the typing; the filter,
the capacity and the width limit apply to the returned text; the reset at the press has no reason to be imitated with the finger
(it would erase the text before the keyboard opens), port choice.

---

## 4. The tooltips (H, unless stated)

### 4.1 The keys of the OSC (reader of the widgets `sub_50E980`, compared ignoring case)

| Key | Value | Field | Default (`sub_4FC8E0`) |
|---|---|---|---|
| `TOOLTIP` (`ToolTip=` in the OSC, 607 times) | text | line 1 | empty |
| `TOOLTIP2`, `TOOLTIP3` | text | lines 2 and 3 | empty |
| `ToolTipBGColorARGB` | four integers **a, r, g, b** (0 to 255), assembled as ARGB | colour of the background | opaque black |
| `ToolTipBGMap` | name of a picture searched in `<OptionsDir>uibttn.mas`; `none` (ignoring case) = no picture | picture of the background | `ToolTip_bg_01.tga` (missing) |
| `ToolTipTextJustification` | integer (codes of §9.1 of `spec_pc_video`: 0 left, 1 right, 2 centred…) | justification of the text and of the background | 0 |
| `ToolTipFont` | name of a font | kept; **not used** by the bubble, which has its own font (M) | `FTIM14BLKOUTLINED` |
| `ToolTipFontScale` | two floats (x, y) | scale | 1.2; 1.2 |
| `ToolTipFontColorARGB` | four integers a, r, g, b | colour of the text | white |

None of these keys, nor `TOOLTIP2` / `TOOLTIP3`, is in the two installed OSC: only the defaults serve.

### 4.2 The floating bubble (`sub_5125B0`, corrects and completes §9.8.13)

- **Condition**: the PLR key **`Message Center Detail`** (`dword_755870`, offset 0x3284, value 3 in `xfg.PLR`)
  not zero — **not `HUD`**; the same widget hovered for 0.75 s; at least one line; and the bubble's object, created
  only if `FTIM14BLKOUTLINED` is in `UIfont.MAS` (missing: never with the game's files).
- **Number of lines**: that of the **last** non-empty line (a `TOOLTIP3` alone gives three lines, the first two
  empty).
- **Measurement** (at the first display for this widget): the font's scale is set to **`ToolTipFontScale` of the widget**
  before measuring each line; width w = the largest, height h = the largest, in 800 × 600 units brought back to
  fractions (÷ 800, ÷ 600). The box **holds** the text (the "overflows by 20 %" of §9.8.13 is withdrawn).
- **Box** (f the growth factor of §9.8.13): width (w + 2 × 0.25 × h) × f — literal reading: a fraction of
  800 plus a fraction of 600 —, height n × h × f; place and fallback as in §9.8.13; background: the colour and the picture of
  the key, justification of the key.
- **Text**: line k (0, 1, 2) at the relative point (0.25 × h × f ÷ width of the box; k ÷ n) of the box, colour and
  justification of the keys, scale Wz × scale x × f / 800 and Hz × scale y × f / 600.

**Port**: `main.c` (`tooltip_draw`, `hover_tooltip`), `menu.c` (reads only `ToolTip`). To do: condition
`Message Center Detail` instead of `HUD`; reading of the seven keys and of lines 2 and 3 (`menu.c`, `Gizmo`); measurement at
the key's scale; text and background according to the keys. Nothing changes on the screen with the game's files (font missing).
**Vita**: the hover exists only under the finger; the bubble makes no sense with touch (the port may keep it off).

---

## 5. The showroom: `Miscellaneous` and the framing (H, unless stated)

### 5.1 The flag `dword_75599C`

- It is the key **`Miscellaneous`** of `[ Game Options ]` of the PLR (offset 0x33B0, integer without a comment,
  `Miscellaneous="0"` in `xfg.PLR`), brought back to 0 or 1 at the loading of the PLR (`sub_45C070`, `spec_reglages` uncertainty 4,
  which believed it had no key). No widget or command writes it: only the PLR sets it (H). (A second key
  `Miscellaneous`, offset 0x4238, is a string of another section.)
- **At 1**, dragging in the showroom (`sub_4D5F70`, Δx, Δy in 800 × 600 units since the previous frame):
  - **right alone**: distance d ← d − 0.025 × Δy (upwards: further away), then bounded by `sub_425A90` between
    0.1 × 5 = 0.5 (`flt_73C25C` = 5) and 2 × 10 = 20 (`flt_73C258` = 10) (M on the order of the bounds: call "at least, at
    most");
  - **left and right together**: the car (not the camera) is moved by (0.0075 × Δx; 0; −0.0075 × Δy) (M: object
    moved = the current instance of `sub_5D2D50`);
  - **left alone**: elevation − 0.0055 × Δy, brought back into ]−2π; 2π] instead of being bounded: **full turn** possible;
  - the labels of the cars in the race take the format "number name (place)" (`spec_commandes` §12.1) and the looks
    are allowed outside the driving cameras (`spec_reglages`).
- **At 0** (the game as it is set): §9.8.10 unchanged.

### 5.2 The framing

- **Scene**: `<VehiclesDir>vview.scn` (here `GameData\Vehicles\Vview.scn`; RallyWorld has its own) copied in front of the GEN
  of the showroom into `tmpvehicle.scn` (`sub_4E8190`), loaded by `sub_505820`; the **view** is the **first view** of the
  scene (`View=mainview`: `FOV=(77.75, 52.50)`, `ClipPlanes=(0.05, 150.00)`, `Size=(1.00, 1.00)`, `Center=(0.5, 0.5)`);
  the name `SPINNERVIEW` is looked for only if the scene has no view. Anisotropic filtering of the scene according to `Texture Filter`
  (1, 2, 4, 8, 16, bounded by the card).
- **Drawing**: the engine's own drawing of a view (`spec_ciel` §2.3, §2.5): the view's clear (`Clear=False` in every showroom a
  series uses: depth only, the menu's picture stays where the scene draws nothing), then the eight buckets, the sky's
  (materials with 0x100) first without the depth test between planes of 1 m and 10,000 m whatever the view's
  `ClipPlanes`. **H** (28 November 2026)
- **Window**: the rectangle of the widget, in fractions of the area bounded to [0; 1], then in pixels of the area (`sub_500C90`).
  The field of view follows the rule of the game's views (vertical 52.5°, horizontal deduced from the ratio of the window, `spec_pc_video` §3.1,
  M for this view).
- **Car**: recentred on the **average of the positions of its four wheels in x and z** (y unchanged: its origin); the
  front tyres shifted by ±0.041 and the rear ones by ±0.016 on the local axis passed (M on the axis).
- **Camera** (at each frame, `sub_4D5F70`): reset to the origin at the loading; distance **d = 5 m fixed** (`flt_73C254`);
  position (0; d × sin e − 0.5; d × cos e), pitch e, yaw and roll unchanged (0); starting e = asin(−1 / 5).
  Geometric reading (M, convention of the engine not read up to the view matrix): the eye turns on a circle of 5 m
  around a point **0.5 m above the car's origin**, at 1.5 m of height and 4.9 m of distance at the start,
  looking towards this point, 11.5° downwards.

**Port**: `spin.c` (`spin_draw`: d = radius of the car ÷ sin(vertical field / 2), car centred on the middle of its
box and set on the ground, angle of 12° with the finger; `spin_showroom_turn`). To do: d = 5 m fixed, aimed point at +0.5 m from
the origin, x/z centring on the wheels, field and planes of the first view of `vview.scn` (the port already reads its `FOV`),
window of the widget; the key `Miscellaneous` (the game's mouse, PC): distance with the right button, move with both buttons, full
turn with the left. **Vita**: the game's framing applies as it is; `Miscellaneous` (right button) not applicable with the finger.

---

## 6. The picture of the lists' thumb (H)

| Family | Thumb | Place | Other frames |
|---|---|---|---|
| Lists (`Generic_SelectBox` and its 45 classes, among them `APP_SELBOX_TRACKTREELIST`) — drawing `sub_5027F0` | **frame 3** of the `AttributeSet` | x = left + `Offset_Pair` 0.x; y = top + `Offset_Pair` 0.y + position (§9.8.3), bounded to the rectangle of the widget [top; bottom − height]; only if the list scrolls | frame 0: background; 1 and 2: background with the top or bottom arrow pressed; **frame 4**: highlight placed under the chosen line and under the hovered line (x = left + `Offset_Pair` 2.x, centred vertically on the line) if it exists; fonts `Font2` hovered, `Font3` chosen |
| Scroll boxes (`APP_SELBOX_VEHICLETREELIST`, `APP_SELBOX_UPGRADETREELIST` and `_MP`) — drawing `sub_5096D0`, setting `sub_503510` | **frame 5** | x = `Offset_Pair` 6.x; y = `Offset_Pair` 6.y + place ÷ maximum × (`Offset_Pair` 7.y − 6.y − height); not in mode 4 | frames 6 and 7: pictures of the chosen and hovered element (M on which is which) |

The thumb is drawn at the **rectangle of its frame in the OSC** (`Pos-w-h`: 11 × 26 for `select box small`): never
stretched to the length of the track.

**Port**: `apps.c` (`list_geom`: frame 5 if the `AttributeSet` has at least eight `Offset_Pair`, otherwise frame 3; `list_thumb`,
`draw_list`). To do: choose by **class** (the two families above) rather than by the number of `Offset_Pair`; bound
of the thumb to the rectangle of the widget; frame 4 under the chosen and hovered lines. The installed OSC give the same
result as the current rule (M). **Vita**: identical.

---

## 7. The position test of the navigation bar (H)

- `APP_NAVBAR_VERTICAL` (index 768, table `off_6C2350`, constructor `sub_4EC0E0` on the base `Generic_Tab_NavBar`
  `sub_50A180`) keeps **the position test of the base** (`sub_4FD060`): the widget visible (byte +0x71) and the point in
  its rectangle, bounds included. A press on the part of a tab that overflows on the right (17 units in the main menu)
  **does not touch the bar**: it goes to the next widget of the search (the showroom of the main menu).
- **Release** (`sub_4EBBF0`, of the class's own): only when the sliding of the tabs is over (fraction +408 = 0;
  a change of tab starts 0.25 s of sliding, `sub_4CAC10`); the tab retained is the first whose **drawn**
  rectangle contains the pointer (pointer converted into pixels of the area by truncation, bounds included,
  `sub_501C10`), even in the part that overflows: a press in the bar and a release on the overflow choose
  the tab.

**Port**: `main.c` (`navbar_at`, `game_pointer`): the rectangle of the bar for the press (like the game), the tab under the
pointer at the release. To do: ignore the release during the sliding (0.25 s + one frame), test the tab on its
drawn rectangle. **Vita**: without change (the finger acts at the press, port choice).

---

## 8. `Gametitle.jpg` (H, unless stated)

- **Who**: `sub_510C10`, called by the reading of the OSC `sub_510150` **at each reading** (after the introduction of the
  first).
- **What**: the still picture of the start `sub_48E140` (§9.9): file of the game's folder, otherwise `OptionsDir`; ramp to black,
  picture **stretched over the whole interface area**, presented twice, fade from black in 0.25 s (full screen only),
  then a **non-interruptible** wait of the duration, without presenting.
- **Duration**: **0 s** or **4.5 s** according to a check of the installation made once (object `sub_546D90`, test
  `sub_546C70`); true → 0 s. Its meaning is not taken up here (B).
- **Here**: no `Gametitle.jpg` installed: nothing.

**Port**: `intro.c` (`intro_start`: `intro_still("Gametitle.jpg", 0 s)`), conforming for the installed files; a mod
that provides the picture will have it for 0 s (the game: 0 or 4.5 s). Nothing to do. **Vita**: same.

---

## 9. The loading bar (`sub_48FC10`, H unless stated)

- **Colour**: key **`Loading Bar Color`** of the **current rFm** (list of the rFm's keys `unk_B244E4`, that of the
  `ConfigOverrides`, `sub_4654D0`), read as an integer; missing → 16,750,848 (0x00FF9900). The game's rFm give it
  (same value); `RALLYWORLD4.rfm` does not have it: default. Read at the first frame of the bar of a loading.
- **Picture**: at the first frame of a loading, `Scene File` of the PLR (path of the track's scene) in **upper case**,
  **without its extension**, followed by `_LOADING` then `.JPG`, otherwise `.BMP`, otherwise `.TGA`, searched by the engine (37 files
  `<track>_loading.jpg` of 800 × 600 under `GameData\Locations`). Copied into a texture of 1024 × 1024 (at most
  1024 × 1024 of the picture, at the top left) and **stretched over the area**: quad from (Xz − 0.5; Yz − 0.5) to
  (Xz + Wz − 0.5; Yz + Hz − 0.5), texture from (0; 0) to ((width − 0.5)/1024; (height − 0.5)/1024), white. Released when
  the fraction reaches 1.
- **Without a picture: nothing** is drawn or presented (neither outline, nor bar); only the turn of the message loop and the
  sound take place.
- **Geometry** (pixels, integers truncated towards zero): x0 = Xz + tr(0.05 × Wz), y0 = Yz + tr(0.92 × Hz),
  w = tr(0.9 × Wz), h = tr(0.02 × Hz). At 800 × 600: (40, 552), 720 × 12.
- **Outline**: four one-pixel lines, **opaque white** (line list, without blending), rectangle from (x0 − 3; y0 − 3)
  to (x0 + w + 2; y0 + h + 2).
- **Bar**: rectangle (x0; y0) of width tr(w × fraction) and of height h, filled by a **clear of the target** to
  the colour of the key (`sub_5CD7C0` → `sub_5F35D0`, clear of the rectangle): opaque, alpha without effect; orange
  (255, 153, 0) by default.
- **Text**: none.
- **Order**: picture, outline, bar, presentation by the limiter (§9.9), then, as long as the fraction is below 1, one turn
  of the message loop and of the sound.
- **Progress**: the track's scene calls the bar at each counted step of its loading (`sub_5C95F0`) with
  steps ÷ expected steps, capped (M: at 0.8), **at most one frame per second** except the first (callback registered
  with 1.0 by `sub_5E8B00`, M on the meaning "per second"); then 0.8 at the end of the scene (`sub_4900B0`); then
  `sub_4612F0`: 0.8, and for each loaded car k = 1…N, 0.8 + 0.2 × k / N; finally 1.

**Port**: `main.c` (`load_progress`: black screen, "Loading …" in `r_font_header`, bar of 500 × 14 at (150, 300) in
(255, 170, 40)). To do: the track's picture, the white outline, the bar at the game's places and in the rFm's colour, no
text, nothing without a picture, the progress scene then cars. **Vita**: identical (the Vita's area).

---

## 10. Other points of the interface open in `docs/PORTING.md`

### 10.1 The help line at the bottom: `GENERIC_TOOLTIPGIZMO` (H)

- Nine in `UI.OSC` (layers `MAIN` (178, 579, 306 × 18, `Caption2="L"`), `ADVANCED GARAGE LAYER`, `BASIC GARAGE LAYER`,
  `QUICKRACE LAYER`, `MPCLIENT`, `MPHOST`, `MULTIPLAYER`, `REPLAY STUDIO`…), font `12font_test_black` (black).
- Class `off_6D0E90` (`sub_509370`): at each frame (+0xA4, `sub_500400`), the handler's hovered widget
  (`sub_510A30`); its **`TOOLTIP`** (line 1 only) becomes the caption; drawing (+0x18, `sub_500430`) **only
  if there is a hovered widget**, in the rectangle and the font of the `AttributeSet`, justification of `Caption2`. No
  background band; `Caption1` ("Exit game", "Nothing") is only the starting value, never seen.
- **Port**: `main.c` (around line 4846) draws its own translucent black band of 800 × 23 at y = 577 with the text of the
  hovered widget (or a message). To do: draw each `GENERIC_TOOLTIPGIZMO` of the layer like the game; the port's
  messages (status, `apps_message`) stay additions of the port. **Vita**: without hover, the line shows only the widget
  under the finger (or nothing); keep the port's band as a choice of `port.h`.

### 10.2 Corrections of the previous notes

- §9.4 of `spec_pc_video`: "three classes answer not handled… the action of the click" is wrong (§2.1).
- §9.8.13: condition `Message Center Detail`, not `HUD`; measurement at `ToolTipFontScale` (§4.2).
- §9.8.16: bands = opaque one-pixel outlines; colour of layer 1 = **0xC0202020** (and not 0xC0204060); text at
  the scale Hz × s / 600 on both axes; justification 8 (§1).
- `spec_reglages` uncertainty 4: `dword_75599C` is the key `Miscellaneous` (§5.1).
- §9.9 "source of the key `Loading Bar Color` not followed": the rFm (§9).

---

## Porting plan (advised order)

1. **Loading bar** (§9): `main.c` `load_progress`; the rFm's key through `settings`/the rFm reader; the picture through
   the path of the scene; common to the Vita and the PC.
2. **Esc box** (§1): the game's drawing in `hud.c` (atlas, two layers, outlines, text, opening); choice
   rectangles; on the PC the keyboard driving removed or put in `port.h`.
3. **Entry boxes** (§3): table per class in `textinput.c`; filter, capacity, width in "W", scrolling, `_`,
   mask, keeping, reset; Vita: applied to the returned text.
4. **Session's grid** (§2.2): table at the right click on the PC, the port's gesture on the Vita (`port.h`).
5. **Showroom** (§5): the game's framing in `spin.c`; `Miscellaneous` on the PC.
6. **Help line** (§10.1) and **tooltips** (§4): `GENERIC_TOOLTIPGIZMO` drawn; keys `ToolTip*` read; condition.
7. **Navigation bar** (§7) and **thumb** (§6): touch-ups of `main.c` and `apps.c`.
8. **Profile's name** (§2.3): toggle `Display Driver Stats` on the PC.
9. Replay studio (§2.5): only if its entry is established.

## Remaining uncertainties (and why the exe does not resolve them here)

1. **Entry of the replay studio** (B): the single box that calls `sub_4D8880` was not tied to a name of
   the OSC; the table of the unique widgets goes through an indirection byte per identifier, and no name `APP_UNIQUE_*`
   of this box was found in `UI.OSC`. Reading it would require unrolling all the cases of `sub_4EF550`. (Resolved,
   note of 22 November 2026: `sub_4D8880` is the frame method of `APP_BUTTON_PLAYREPLAY`, `spec_replay.md` §9.1.)
2. **The orders of the video recorder and of the bookmarks of the studio** (M): their functions (`sub_545910`…`sub_5462E0`) act on
   the studio's object, whose model (clips, speeds, AVI export) was not read; with no known entry, not applicable.
3. **Convention of the camera** (M, §5.2): the direction of the look for a given pitch and yaw and the sign of the position
   in the view matrix are not read (`sub_5CB9F0`, `sub_5CBA50`, `sub_5C8CF0`); the reading "eye above" rests
   on the consistency of the scene (ground, car) and on `spec_ombres`.
4. **Cap and rate of the bar during the scene** (M, §9): the value set in the cap (`flt_B24D38`) and the unit
   of the rate (`flt_742FE0` = 1.0) come from calls one argument of which was not followed in the disassembly.
5. **Bounds of `sub_425A90`** (M, §5.1): the order "at least, at most" of the two bounds of the distance is deduced from the
   function, not checked in the game.
6. **Showroom hidden by `Display Driver Stats`** (M, §2.3): the effect of the bytes +0x70 / +0x71 on the drawing was not
   followed in the drawing of the showroom.
7. **The 4.5 s check of `Gametitle.jpg`** (B, §8): deliberately not taken up.
8. **`ToolTipFont` per widget** (M, §4.1): no reader found in the drawing of the bubble; another reader elsewhere
   is not excluded (field +0xF0, an offset too common for a sure search).
9. **Frames 6 and 7 of the scroll boxes** (M, §6): their role (chosen, hovered) is deduced from their use in the
   drawing of the elements, not followed to the end.

## Appendix: landmarks

| Landmark | Role |
|---|---|
| `unk_AB8ABC`, `sub_4BCFA0`, `sub_4BBBB0`, `sub_4BBF70`, `sub_4BC010`, `sub_4BB770`, `sub_4BB8D0`, `sub_4BB6D0`, `sub_4BD440`, `sub_4BAE20` | Esc box: object, construction, geometry, opening, drawing, line under the pointer, choice, texts, driving, drawing of the HUD (§1) |
| `sub_5D75D0`, `sub_603ED0`, `sub_5FEC20`, `sub_605F80`, `sub_5FBCA0`, `sub_5FC090`, `sub_5CB720`, `sub_5CB110` | screen lines, blending states, textured screen quads, texture stages, screen vertex object (§1, §9) |
| `sub_514260` | dispatch of the mouse events (right press and release, sounds) (§2.1) |
| `off_6BAE00`, `sub_4C0E50`, `sub_4C10F0`, `sub_4C1130`, `sub_4E3AA0`, `sub_4D7C40`, `sub_4D7BF0`, `sub_43B800` | session's grid: class, left press, right press, update, lap by lap table, entry of the page, watched car (§2.2) |
| `off_6CE9D0`, `sub_4EE4B0`, `sub_4E0600`, `sub_4E05E0`, `byte_755204`, `sub_4D6980`, `sub_4E2D00`, `sub_4D6D40` | profile's name, `Display Driver Stats`, showrooms, career statistics (§2.3) |
| `off_6D1570`, `sub_5009A0`, `sub_500800` | generic drop-down list (§2.4) |
| `off_6D20B0`, `off_6D2168`, `sub_50B0B0`, `sub_50B2D0`, `sub_50B380`, `sub_50B470`, `sub_50B5A0`, `sub_50B670`, `sub_541FE0`, `sub_545CF0`, `sub_53F8C0`, `sub_50A990`, `sub_50C850`, `sub_4D8880` | replay studio: strip, pointer, instant, cut, state, video recorder, bookmarks, entry (§2.5) |
| `sub_509170`, `sub_4FEB50`, `sub_4FEBF0`, `sub_502C10`, `sub_507A30`, `sub_4FEE60`, `sub_4FEDC0`, `sub_4FECD0`, `sub_4FEDE0`, `sub_4FED00` | entry box: construction, defaults, filter, keys, drawing, reset, capacity, buffer, text set (§3.1) |
| `off_6BB8A8`, `sub_4C36B0`, `sub_4C36F0`, `sub_4C3910`, `sub_4C3AA0`, `sub_4C3BB0`, `off_6BB7E0`, `sub_4C3660`, `sub_4C3680` | `TEXTINPUT_*` and save box of the garage (§3.2, §3.3) |
| `sub_50E980`, `sub_5125B0`, `dword_755870` | reading of the keys `ToolTip*`, bubble, `Message Center Detail` (§4) |
| `dword_75599C`, `sub_4D5F70`, `sub_4BFC80`, `sub_4BFD20`, `sub_4E8190`, `sub_505820`, `sub_500C90`, `sub_425A90` | `Miscellaneous`, camera of the showroom, scene `vview.scn`, window (§5) |
| `sub_5027F0`, `sub_502340`, `sub_5096D0`, `sub_503510`, `sub_501F70` | thumb and lines of the lists and of the scroll boxes (§6) |
| `off_6C2350`, `sub_4EC0E0`, `sub_4FD060`, `sub_4EBBF0`, `sub_4CAC10`, `sub_501C10` | vertical navigation bar: position test, release, sliding, test of a tab (§7) |
| `sub_510C10`, `sub_48E140`, `sub_546D90`, `sub_546C70` | `Gametitle.jpg` (§8) |
| `sub_48FC10`, `unk_B244E4`, `dword_752734`, `sub_510830`, `sub_5CD7C0`, `sub_5F35D0`, `sub_5C95F0`, `sub_5E8B00`, `sub_4900B0`, `sub_4612F0` | loading bar: colour of the rFm, `Scene File`, picture, bar, callback of the scene, calls (§9) |
| `off_6D0E90`, `sub_509370`, `sub_500400`, `sub_500430`, `sub_510A30` | help line `GENERIC_TOOLTIPGIZMO` (§10.1) |

## 11. Points closed on 16 November 2026 (H, unless stated)

- **`.gal`, `Find Default Setup`, `Fixed Setups`**: `spec_garage_moniteur` §6.1 and §6.7 (format, reading, search with
  session preference, Assign, forgetting, writing with the PLR, `Settings` folders of all the tracks of the mod, copies
  `SettingsCopy`). `Fixed AI Setups` serves only with the AIs' setup (`sub_5B91C0`), which does not exist in the port.
- **`Settings Type`** (`dword_755B88`, PLR, 0 to 6, registry `sub_4540C0`): it is the **game mode** itself, kept from one
  launch to the next; read everywhere as the current mode. `APP_SpinBox_GameOpt_GameModeSelect` (`sub_4E53D0`, labels
  "CURRENT", "TEST DAY", "QUICKRACE", "RACE", "CHAMPIONSHIP", "MULTIPLAYER", "DRIVING SCHOOL", "REPLAY
  PLAYBACK"; 0, 2 and 6 brought back to 3 at the entry) is in no installed OSC.
- **`OfficialMeters`** (`sub_4C0EE0`): serves only the average speeds of `sub_4D7830` and `sub_4D7C40`, never
  displayed (§2.2). **`GrandPrixName`** (`sub_4CC130`): method +0xCC of the description class at the table
  `off_6CB178`, whose constructor (`sub_4ED900`) is called nowhere: never read.
- **`APP_TEXTVALUE_TRACKSTATS`** (`sub_4CA120`, `sub_4CA1C0`), **`APP_Button_RF_PrintResults`** (`sub_4D5E70`): on the
  only dead page "HOST CIRCUIT SELECT TRACK INFO" for the first, in no installed OSC for the second.
- **Key blocked "until a date"**: never set (`spec_pc_entrees` §4.1).
- **`PAGE_POINTER`** of the pages: `spec_pc_video` §9.8.17.
- **Restart Weekend** (`sub_4647E0(1)`): practice 1; in a Grand Prix an unticked session is skipped at the next frame
  (`spec_seances` §6), so the weekend starts again from the first ticked session, like the port.
