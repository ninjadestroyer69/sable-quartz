# Clean-room specification — Each class and each page of `UI.OSC` compared to the game (rFactor 1.255)

16 November 2026. Behaviour note for rfvita (Vita and PC). It takes **all** the gizmo classes of
`UIData\UI.OSC` (596) and **all** its pages (158), says what each class does in `rFactor.exe` 1.255, what the
port does with it, the gap, and the action to take. It does not replace the content notes (values, texts, files): it
refers to them and details only what they did not have.

**Sources.**
- `rFactor.exe` 1.255, private copies `menus3_idaD\rf.i64` and `menus3_idaE\rf.i64` (queries
  without saving), read for the **behaviour** only. The `sub_XXXXXX`, `dword_XXXXXX`, offsets and method
  numbers (+0x…) are **landmarks**. No listing is reproduced.
- `UIData\UI.OSC` (extraction `menus3_tools\osc.json`, 12 layers, 158 pages, 3,247 gizmos) and the block
  `APP_NAVBAR_VERTICAL` read again by hand (lines 4252 and following: nested tabs that the extraction does not keep).
- Port, read only: worktree `agent-a524a12215707a227`, `game/main.c` (`draw_gizmo`, `pressable`, `hit_gizmo`,
  `class_click`, `run_code`, `run_actions_on`), `apps.c` (`list_kind`, `apps_owns`, `apps_draw`, `apps_click`,
  `apps_button`, `replay_button`, `profile_button`, `session_button`, `apps_widget_state`), `settings.c` (`k_defs`,
  `settings_find`), `garage.c` (`garage_owns`, `garage_text`, `garage_click`, `garage_button`, `garage_visible`),
  `nav.c` (`network_class`, `mark_network`), `movie.c`, `textinput.c`, `menu.c`.
- Related notes (not copied): `spec_menus_avant_piste.md`, `spec_menus_seance_options.md`, `spec_pc_video.md` §9.8,
  `spec_garage_moniteur.md`, `spec_replay.md`, `spec_championnat.md` §5, `spec_meteo.md` §7.3, `menu_audit.md`.
- Raw scripts and tables: `menus3_osc\` (§7).

**Confidence.** **H**: seen in the exe (code, strings, tables) or in the files. **M**: deduced (values, names,
neighbourhood), not followed to the end. **B**: not read; only the link between the button and the function is established.

**Method (H).** The factory of the `APP_*` classes (`sub_4F0170`, names at `off_73C5F0`, jump table `0x4FBBF4` read
entry by entry; the index of the name is the identifier of the class, passed to its constructor) and the factory of the
`Generic_*` (`sub_50E310`, 23 names at `off_73DA90`, called after the first, which keeps the lead) were walked by
script: for each of the 827 + 23 classes, the constructor, its chain of parent constructors and the **virtual
table** set. A "unique" class goes through a second factory (`sub_4EF550`, bytes `0x4F00D0`, table
`0x4F0024`), which creates the object only once. Each table was compared to that of its parent: the entries
replaced are the class's own methods. Classes with the same table differ only by their identifier;
the methods that switch on the identifier were read (§1.3). On the port's side, the path of `draw_gizmo`, `pressable`
and `class_click` was replayed by script on the lists of names extracted from the sources (`port_map.py`). The reach of the
pages follows the `Do_Page` of the OSC (gizmos of the page and of its layer), the `Run_Code` codes of the dispatcher
`sub_4BE390`, the tabs of the bar, and the pages that the exe's code opens by their name (34 names, §3).

---

## 0. To remember

1. **Inventory.** 596 classes, 3,247 gizmos, 158 pages. The 596 names exist in one of the two factories; a name
   unknown to both would give "undefined gizmo type %s" (`sub_50E980`). Of the 827 `APP_*` names, 13 build
   nothing (default case: nine `APP_SpinBox_GraphOpt_*`, `APP_Button_Mappable`, `APP_Unique_SelBox_ProfileInfoBox`,
   `APP_Unique_ScrollBox_MP_TrackSelect`); none is in `UI.OSC`. 240 distinct virtual tables serve the OSC.
2. **Reach of the classes in the game** (the best page of each class): **435 in single player** (2,986 gizmos), 117 on
   multiplayer pages **opened without a network**, 31 on pages that require a server, 12 on dead pages,
   1 on the demo's page.
3. **Port, for the 435 classes of single player**: 249 handled by code of their own, 128 by a generic family (settings of
   `settings.c`), 28 drawn as a picture or a text only, 4 picture + OSC actions, 11 drawn but **not pressable**
   on at least one page for lack of an OSC action (10 really dead in single player; `APP_BUTTON_EXITGAME` is dead only on the
   auto-join pages), 5 empty frames (in `apps_owns` without a drawing branch), 10 hidden (network, video export).
4. **Class gaps in single player: 49 classes, 121 gizmos**, all in the replay studio, the monitor, the garage
   (drag and drop), the championship and the quick messages page; the 386 other classes of single player have **no class gap** noted here (the
   content gaps of the related notes stay valid where the port has not corrected them). Works T1 to T9 (§5):
   - **T1** (the most worthwhile): `pressable()` lets press only the gizmos that have an OSC action; the buttons
     whose action is that of their class and that have no action in the OSC are **dead**: the eleven playback buttons
     of the studio (`APP_BUTTON_RF_PLAY` … `TOEND`, 27 gizmos) and "Viewing:" (`APP_BUTTON_REPLAYCHANGEVEHICLE`,
     18 gizmos). The code (`replay_button`, `race_watch_next`) already exists and is never reached.
   - **T2**: texts of the replay: five empty (lap, lap time, sector, sector time, improvement code),
     three malformed (speed "KPH" forced, gear without "Gear:", number of the driver = slot + 2 instead of the
     place).
   - **T3**: the drivers' standings of `CAREER_PAGE_ONE` and `CAREER NEXT RACE STANDINGS` are empty frames.
   - **T6, T7**: the timeline, the clips (Split, Copy, Delete, Move), the bookmarks and Save / Save As of the studio
     do not exist; T7 first requires a note on the studio's model (B here).
5. **Pages**: 85 pages reached in single player in the game, of which **81 opened by the port** (72 without a class gap,
   9 with one: §3) and **4 never opened**: `MULTIPLAYER_QUICKCHAT` (the game opens it offline from the button "Quick
   Chat" of the controls in the race; the port hides this button), `RF PROGRESS BAR` (AVI export), `MONITORPAGEIRC` and
   `MONITOR MAXIMIZED IRC` (IRC room). 22 multiplayer pages are opened **without a network** by the game, 14 require a
   server, 36 are dead, 1 is reserved for the demo.
6. **Multiplayer without a network (H)**: JOIN, CREATE and SETTINGS of the bar require only the full version: JOIN
   tries the Matchmaker ("Matchmaker Did Not Respond", switches to 127.0.0.1) then opens `MPLOBBY_MINI_CHAT` in mode
   5; CREATE opens `MULTIPLAYER_CREATEGAME` then, through the choice of the circuit and `MPRULESSETTINGS`, starts a host
   session (`sub_52B200`, no check of the connection to the Internet, M on the success of the opening of the ports) which
   loads the track and opens `MPHOSTGRID`. The port has no multiplayer: nothing to port (§4).
7. **Points settled on the way (H)**: a `GENERIC_STATIC_PICTURE` **never** executes its OSC actions (all its
   input methods are neutral): the port is right not to make it pressable (resolves the M of
   `spec_menus_seance_options` §5.4). `AutoSelectChild` and `Friend` of the tabs are **read then thrown away** by the reader of
   the bar (`sub_508530`): without effect, the port is right to ignore them. The headers of the weather of the monitor
   (`…WEATHERAMBIENTHEADER`, `…TRACKHEADER`) only display the OSC's English string, translated: nothing to port.

---

## 1. The families of classes in the exe

### 1.1 Roots (H)

| Root (table) | Generic class | Classes of the OSC | Common behaviour (reference) |
|---|---|---|---|
| `0x6CD938` | `Generic_Button_Normal` | 108 | button: images 0–4, `Click` at the press, class method +0x9C then `Release` at the release on the button (`spec_pc_video` §9.8.2, .15) |
| `0x6D0AE8` | `Generic_Text_Align_Left/Center/Right` | 73 | text; +0xA4 updates the text at each frame |
| `0x6D0C58` → `0x6D0D10` | `Generic_Text_InputBox` → spinner | 236 | entry box (§9.8.14); spinner: arrows, step at the press, repeat 0.85 s then 0.05 s (§9.8.6). Counts `APP_SPINBOX_GAMEOPT_BASICAUDIO`, whose constructor IDA did not define (`0x4E44F0`, spinner base `sub_509270`, table `off_6C0E30`) |
| `0x6D0B90` | `Generic_SelectBox` | 66 | list (§9.8.3) |
| `0x6C1498` | `Generic_ScrollBox` | 6 | scroll box, trees (§9.8.11) |
| `0x6BA710`, `0x6D16E0`, `0x6BCF10`, `0x6BA7D0` | (sliders) | 58 | setting slider (§9.8.5) |
| `0x6D1158` | `Generic_CheckBox` | 21 | check box (§9.8.4) |
| `0x6D1418` | `Generic_Static_Picture` | 20 | picture; neutral inputs |
| `0x6C2298` | `Generic_Tab_NavBar` | 1 | navigation bar (§9.8.7) |
| others | `Generic_3DObjectGizmo` (2), `Generic_BinkAnimation` (2), `Generic_Animation`, `Generic_ToolTipGizmo`, `Generic_Bouncer` | 7 | showroom, videos, credits, help, bounce |

### 1.2 Role of the table entries (H unless stated)

Base `off_6D0990` (42 entries) then the families' own entries. Established by the known classes (this document and
`spec_menus_seance_options` §1.1, `spec_pc_video` §9.8.1).

| Entry | Role |
|---|---|
| +0x14 | position test (`sub_4FD060`: flag +0x71 and rectangle); +0x71 is set by +0x28 (`sub_4FCE80`) |
| +0x18 | drawing of the content (pure in the base) |
| +0x24 / +0x28 | hide / enable |
| +0x30 | drawing of the picture of the attribute set (`sub_506D70`) |
| +0x34 / +0x38 | entry / exit of the hover |
| +0x3C, +0x94 | first frame held, held |
| +0x48 | double click |
| +0x4C / +0x50 | press / release of the right button |
| +0x5C | at the display of the page: filling of a list, reset (M: seen on the lists, the fading buttons, `ONLYSETUPPHASE`) |
| +0x64 / +0x68 | wheel |
| +0x6C / +0x70 | drag and drop: accept / receive a dropped object (M) |
| +0x74 | colours of the picture (fading buttons) |
| +0x8C / +0x90 | press / release (left) |
| +0x98 / +0x9C | class action at the press / at the release; a return of −1 skips the OSC actions |
| +0xA0 | refresh the value; +0xA4: update of the text (texts), filling (lists) |
| +0xA8 | "pressed" state (buttons) |
| +0xB0 | update of each frame: hide, grey, move (buttons); text of the value (sliders) |
| +0xB4 | apply the value (sliders) |
| +0xB8 / +0xBC | step ±1 / text of the value (spinners) |
| +0xC0 … +0xD4 | chosen line (lists), drop-down list, filling of the descriptions (`…DESCRIPTION`) |

### 1.3 Families with an identifier: switches read (H)

The classes of a same table follow the family by construction; their differences go through the identifier
(index of the name). Read in this research:
- `sub_4E06B0` (texts of the replay, ids 0x2D7–0x2E2), `sub_4C2F30` (buttons `Replay*`, 0xC1–0xCF), `sub_50A990`
  (playback buttons of the studio, 0x30A–0x314), `sub_50C850` (bookmarks, 0x32A–0x32E), `sub_4E9790` (standings, 59, 60,
  68 → drivers; otherwise constructors), `sub_4DDB30` (EXIT 0x73, LEAVE TRACK 0x74).
- Taken from the related notes without reading again: spinners of the garage (`0x6BA940`, 97 classes, `spec_garage_moniteur`),
  spinners and sliders of the PLR (`0x6BFA70`, `0x6BBBD8`, `0x6BD648`…, `menu_audit.md`), choice lists
  (`0x6BECE0`, `spec_menus_avant_piste`).
- No exception of family was found: each table serves only one family of behaviour; when the port
  handles members of a table differently, the table of §2 makes a separate row of them.

### 1.4 Where a widget's caption goes (H, 21 November 2026)

Read in the copy `p2_plpage` and checked on three captures of the real game (player, vehicle and garage GENERAL pages,
French). Every placement ends in one of three box placements of the menus' text (`sub_513320` left at the box's left
edge, `sub_5133C0` right: the right edge less the measured width, both vertically centred only in a box taller than the
line; `sub_513260` centred both ways; whole units, C divisions; measure `sub_511EC0`: the glyphs' widths times the
Scale, truncated, and the cell's height less 2). The rectangle's right edge is x + width (`sub_516290`).
- **Generic_Button_Normal and the classes built on it** (`sub_4FD4C0`, entry +0x18 through `sub_4FD850`): the caption at
  the first `Offset_Pair` when there is one, else centred on the button in both directions. `Caption2` is not read.
  The font follows the state (Font1 at rest, Font2 hovered, Font3 chosen and hovered, Font4 disabled).
- **Generic_Text_Align_Left / Center / Right** (factory `sub_50E310`, constructor `sub_508B10` with 1, 2, 3; draw
  `sub_4FE210` → `sub_4FDED0`), and the `APP_TextValue_*` classes (constructor `sub_508B10` with 1, same draw): the
  first letter of `Caption2`, upper-cased, C → centred, L → left, R → right, anything else keeps the class's. A box
  narrower or lower than the text is set again around it (left keeps its left edge, right its right edge, centred its
  middle; the top kept when the box is lower than the line, else moved down by half the difference), the widget keeping
  the new rectangle; the first `Offset_Pair` then moves the text.
- **Spinners** (`Generic_Text_InputBox` family: `sub_509170`, `sub_509270`; their draw at 0x4FFA20, not a function in
  the base, shared by the spin boxes, the drop-down spin boxes and the garage's spinners): the caption in the second
  font between `Offset_Pair` 2 and 3. Justification +0x354: 1 (right) from the constructor, "l" → 0, "r" → 1, "c" → 2
  when `Caption2` is exactly that letter without case (`sub_4FF620`, entry +0xA0). Mode +0x350 (the constructor's
  argument): 0 (the garage's `sub_4C0270`): the value centred between pairs 0 and 1, the caption cut at its end to the
  width from pair 2 to pair 3 (none left: no caption) and placed in the box of pairs 2 and 3; 1 and 2 (the profile's,
  the options'): the value left at pair 1, the caption whole with its top at pair 2, centred between the pairs' x for
  "c", right at pair 3 otherwise ("l" too, while pair 3 exists).
- **Generic_Slider** (`sub_506F90`, the draw entry +0x18 through `sub_5074D0`): Caption1 in Font1, right-justified
  ending at the x of pair 5 when the widget has a pair 5, its top at that pair's y, else left at pair 2 (its top at the
  pair's y); the value's text (the class's +0xB0, kept in the Caption2 field: the OSC's "0%" is only the first text) in
  Font2: centred in the box of pairs 3 and 4 when both exist, left at pair 3 in the box from pair 3 to the widget's
  bottom right corner without pair 4, at the widget's right edge without pair 3. The bar and the thumb: §1.5. With
  `slider_advanced` (six pairs) the caption ends at x 159 and the value is centred between x 169 and 210.
- **Generic_Text_Box** (constructor `sub_509100`; its lines `sub_4FE9B0` then `sub_5064E0`, its draw `sub_502950`, its
  drag `sub_502B60`): Caption1 names a text file of the menus' folder (the one the `.uit` files of the vehicle and team
  descriptions are read from), read at the page's display (+0xA0) and cut into lines in Font1 to the width from pair
  0's x to pair 1's: the text since the line's start is measured at each space or line feed (that character included)
  and, wider than the box, the line ends before the word, which starts the next line; a line feed ends its line after
  it; the last word, followed by no space, is never measured. Each line in its row, one measured line height apart from
  pair 0's y, between pair 0's x and pair 1's: `Caption2` exactly "c" (`strcmp`, case counts) centred, exactly "r"
  right-justified, else left; a row past pair 1's y is not drawn and marks the box as overflowing. Held by the mouse
  while it overflows, the box moves one line for each frame the cursor moves more than 10 units up (on) or down
  (back), its first line kept within 0 and the lines' count less half the rows. Classes: `Generic_Text_Box` and
  `APP_TextValue_TrackDescription` (class 769, its own lines `sub_4D5970`, not read); none of the installed OSC files
  has one.
- **The widget's own `Offset` keys** (`sub_50E980` reads `Offset=(x,y)` without case and adds each to the widget's
  list, +0x7C; the `AttributeSet`'s are its `Offset_Pair`s, `sub_50F1C0`, +0x6C of the set): a widget's pair k
  (`sub_4FD0C0` its x, `sub_4FD130` its y, `sub_4FD1A0` both, each from the widget's position) is its own k-th `Offset`
  while k is below their count, else its set's k-th `Offset_Pair`, else none (-1). Every family reads its pairs this
  way. In `UI.OSC` only the four basic sliders of `ADVANCED PAGE 7 GARAGE` have their own, four each, over the four of
  `slider_Med_3CISI`.
- **A select box's lines** (`sub_502340`): the chosen line (+0x1B0, `sub_504F80`) in the set's Font2, the line under
  the pointer (+0x1B4) in Font3, any other in the line's own font when its filler gave one (`sub_4FE4E0`), else Font1,
  and in the line's own colour when the filler gave one (the last argument of `sub_508C20`, -3 for none; never on the
  chosen line nor the one under the pointer). The fonts' fields of a set are Font1 to Font4 at +0x40, +0x48, +0x50,
  +0x58 (`sub_515D30`...). The single-player lists' fillers add their lines without a colour or a font of their own
  (`sub_4D2270` for the vehicle lists: -3; the per-line fonts are the multiplayer lists', the standings' `sub_4E6A60`
  and the chat's): an owned car, a car locked by the experience or a season the player cannot take is drawn like any
  other line. Real game, 21 November 2026: the chosen "Academy Racer #12" in orange (240, 50, 0), Font2 of
  `select box small`, the others black.
- **Navigation bar tabs** (`sub_504850`): drawn into the tab's own sprite (`+0x38`, TabWidth × TabHeight,
  `sub_5BEAC0`) at its middle with justification 8 (`sub_5BEF10`); the captures show the three names starting at the
  same x, which this reading does not explain (M).
- **APP_Picture_TeamThemeMainBackground** (class 265, `sub_4EEC30` on `Generic_Static_Picture`; draw `sub_506E90`):
  only the picture its entry +0xA0 loads (`sub_4D1500`: `<VEH folder>\<Manufacturer>MainBK.jpg`, else `DFMainBk.jpg`),
  at its own size; without one, a rectangle of `0x00010101` (alpha 0): nothing visible. Its `AttributeSet`'s picture is
  never drawn.

### 1.5 Sliders: the pixel of the track, the mouse, the classes (H, 22 November 2026)

Read in the copy `p2_widgets` (`Generic_Slider`, constructor `sub_509A20`: the range given at the creation, the value a
float unless the class sets +0x134; its methods `sub_500280` +0xA4, `sub_5001F0` +0xA8, `sub_4FDD00`, `sub_502120`
+0x8C, `sub_5021A0` +0x94, `sub_4FDDB0` +0x90, `sub_500350` +0x44, `sub_4FDCC0` +0xA0; the factory `sub_4F0170`, its
jump table read class by class).
- **The track** runs from the x of the widget's pair 0 to the x of its pair 1 (W units: 145 for `slider_advanced`), its
  rows from pair 0's y to pair 1's. The thumb stands on a whole unit p of it, 0 <= p <= W (+0x124).
- **Each frame** (+0xA4, the page's refresh of its widgets, `sub_514200`): the value's share of the range (a float)
  gives (int)(W x share + 0.5), in the x87's single precision as the game's display runs it (0.7 of 145: 101.5 + 0.5,
  pixel 102); when that is not the widget's p, p takes it, is bounded to 0 .. W (`sub_4FDD00`) and the value is written
  again from it, min + p / W x (max - min) (`sub_5001F0`, only when W > 5; an integer class: that + 0.5, cut): a value
  read from a file lands on its pixel at the page's first frame (0.35 becomes 51 / 145 = 0.35172). Then the class's
  text (+0xB0).
- **At the page's display** (+0xA0, run once when the widget's refresh flag is set, `sub_506D70`): p back to 0
  (`sub_4FDCC0`), except where the class's +0xA0 does not call it (AI strength and aggression `sub_4D1790`, damage
  multiplier `sub_4D17C0`, the garage's basic sliders `sub_4E22C0`).
- **The mouse**: a press anywhere in the widget's rectangle (`sub_502120`) takes the thumb when its y lies within the
  track's rows (+0x131), then p = the cursor's x - the track's left, bounded, and the value is written; held
  (`sub_5021A0`) the thumb follows the cursor's x, even out of the widget (the held widget keeps the mouse's events until
  the release, `sub_514260`); the release (`sub_4FDDB0`) lets it go. The OSC's actions of the press and the release
  follow, as for any widget.
- **The arrows** (+0x44, `sub_500350`, keys 203 and 205): p +- 1, bounded, the value written (an integer class: the value
  +- 1, then the frame's refresh). The menu gives its keys only to the widget holding the keyboard (+0x20 of the menu
  object, set by `sub_5119E0` for the text entry boxes; `sub_514260`): no slider receives them in the game. Classes
  whose +0x44 is the base's (`sub_5F6010`, no arrows): speed sensitivity, lookahead, head physics, exaggerate yaw and
  the four keyboard rates.
- **The drawing** (+0x18, `sub_506F90`), after the set's picture (+0x30, `sub_506D70`, the frame of the widget's
  state): frame 2's picture from its texel origin, at the widget's position, as wide as the thumb's middle from the
  widget's left edge (p + the track's left - the widget's left) and as high as the frame; then frame 3, the thumb, its
  left at the track's left + p - its width / 2 and its top at pair 0's y - (its height - the rows' height) / 2 (C
  divisions); then the caption and the value (§1.4). Frame 2 is transparent in both installed sets
  (`slider_advanced0200.tga`, `slider_sm0200.bmp` all key colour).
- **The classes of `UI.OSC`'s sliders** (the factory's constructor, its range and value, its text +0xB0):

| Class (ids) | Range, value | Text | Arrows | Page's display |
|---|---|---|---|---|
| AI driver strength (308 to 310, `sub_4C7740`) | 70 to 120, an integer | "%d%%" of the value, nothing at 0 (`sub_4C7780`) | yes | p kept |
| AI driver aggression (311, `sub_4C77F0`) | 0 to 1 | "%d%%" of v x 100 + 0.5, cut (`sub_4BFDF0`) | yes | p kept |
| Damage multiplier (312 to 314, `sub_4C7810`) | 0 to 100, an integer | "%d%%" of the value (`sub_4DF340`) | yes | p kept |
| Joystick sensitivity and dead zone (315 to 368, `sub_4C78B0`; the "All" axes' `sub_4C7850`) | 0 to 1 | v x 100 + 0.5 (`sub_4D1960`, which also copies the value to the controller's axes while the page's lock is ticked) | yes | 0 |
| Keyboard rates (369 to 372, `sub_4C7930`) | 0.1 to 1 | v x 100 + 0.5 (`sub_4C7960`, which also sets the widget's state from the command's binding, +0x24, not followed) | no | 0 |
| Speed sensitivity (283, `sub_4EEAA0`), head physics (285, `sub_4ED260`) | 0 to 1 | the share of the range x 100, cut (`sub_4C7360`) | no | 0 |
| Lookahead angle (284, `sub_4ED230`) | 0 to 0.2 | the share of the range x 100, cut | no | 0 |
| Exaggerate yaw (286, `sub_4ED280`) | -0.8 to 0.8 | 41 notches: q = (int)(share x 40) - 20, the value put on (q + 20) x 0.025 of the range from its minimum, "%d%%" of 5 q (`sub_4C73E0`, also after each write, `sub_4C7480`) | no | 0 |
| Volumes (381 to 386, `sub_4C87E0`) | 0 to 1 | v x 100, cut (`sub_4C8810`; the spotter's and the music's volumes applied at once) | yes | 0 |
| Force feedback strength (305, `sub_4C7700`) | -1 to 1 | v x 100, cut (`sub_4DF100`, spec_pc_entrees §18) | yes | 0 |
| Garage basic (376 to 379, `sub_4BFF20`) | 0 to 1, the widget's own value | nothing (`sub_4BFF80`) | yes, the value given at once | the value read again |

- **The garage's basic sliders** (`sub_4C0010` press, `sub_4C00D0` release +0x9C, `sub_4C0110` arrows, `sub_4BFF80`
  text, `sub_4E22C0` page's display): only while every setting is free (`dword_B237B8` = 0x7FFFFFFF: not a fixed setup
  nor parc ferme; otherwise +0x24 greys them). The press first gives the widget's value to the garage (`sub_5B8C10`:
  custom 0, modified 1, every basic setting computed again, `spec_garage_moniteur` §4); the drag then moves only the
  widget's own value; the release gives it to the garage and computes the estimates (`sub_5B85F0`); each arrow moves p
  by one and gives the value at once. Not held, the widget's value is the garage's, read each frame by its text (so the
  thumb shows the value of the frame before). Their track comes from their own `Offset` keys (§1.4): 108 units (107
  for RIDE) from x 330 or 331, rows 12 to 16 units high, so the thumb (9 x 14) stands 1 unit above, on or below its
  pair 0's y.
- **The garage's Custom flag** (read again on 27 November 2026, H; the user's pictures of the real game's BASIC page of
  the same day): `byte_B23880` is the garage object's byte +7120 (`byte_B21CB0` + 0x1BD0), its "custom" flag
  (`spec_garage_moniteur` §1.2: 1 for a setup that is not the sliders' own, cleared by `sub_5B8C10`). Each frame, while it
  is set, the class's text (`sub_4BFF80`) is its caption 0, the string "Custom" that the page's display adds
  (`sub_4E22C0` → `sub_5063A0`, drawn through the dictionary: "Perso" in French), the thumb's flag (+0x130,
  `sub_4FDCF0`) is cleared and the widget's value is 0.5, held or not; otherwise no text, the thumb shown and the value
  the garage's while not held. Without its thumb the slider's drawing (`sub_506F90`) skips frame 3 and gives frame 2 the
  value's share of the whole widget's width, less 2 (transparent in both sets). So at the page's opening every row
  shows "Custom" and no thumb; the first press (`sub_4C0010`) gives the garage the widget's 0.5 (`sub_5B8C10`: custom 0,
  modified 1, every basic setting computed again from the four stored values), shows that row's thumb and takes it;
  the other three rows, the flag now clear, show their thumbs at the garage's values (0.5 unless the setup's `[BASIC]`
  wrote others) from the next frame; the release gives the dragged value and computes the estimates (`sub_5B85F0`).

---

## 2. Table of the classes

One row per **virtual table** of the exe (same behaviour), split when the reach or the handling of the port
differs. Columns: classes (number of gizmos in the OSC); pages (the first four) and **reach** of the best
page in the game (`solo`, `mp-offline`: multiplayer opened without a network, `mp-network`: requires a server, `dead`,
`demo`); game; certainty; port (category: file and function); gap; action (T…: §5).

| Classes (number of gizmos) | Pages (reach) | Game (landmarks) | Cert. | Port | Gap | Action |
|---|---|---|---|---|---|---|
| `GENERIC_TOOLTIPGIZMO` (9) | MP_HOST, MULTIPLAYER ADD SERVER, [ADVANCED GARAGE LAYER], [CONTROLS_IN_GAME] (+5) — **solo** | Help line: `ToolTip` text of the hovered widget. | H | handled (own code): main.c hover_tooltip / tooltip_draw | none noted here | nothing: ported (related notes). |
| `APP_TEXTVALUE_GAMEMESSAGE` (2) | [MAIN], [MPCLIENT] — **solo** | Line of the game's messages (drawing +0x18, text +0xA4 `sub_4CCC70`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `GENERIC_STATIC_PICTURE` (637) | ADVANCED CONTROL 1, ADVANCED CONTROL 2, ADVANCED CONTROL1_DEADZONE, ADVANCED CONTROLS MAPPING AND KEYBOARD (+144) — **solo** | Picture of the attribute set. Press, release, held and class methods answer 0 (`sub_4BFA70`): **its OSC actions are never executed** (resolves the M of spec_menus_seance_options §5.4). | H | picture + OSC actions: main.c draw_gizmo (picture + caption) + run_actions | None: the port does not make it pressable, like the game (H here). | nothing: the port already does the same. |
| `APP_NAVBAR_VERTICAL` (1) | [MAIN] — **solo** | Navigation bar (spec_pc_video §9.8.7); the reader of the tabs (`sub_508530`) reads `AutoSelectChild` and `Friend` then throws them away, keeps `VisOnUnselected` (+0x7C) and `FriendPos`. | H | handled (own code): menu.c read_navbar + main.c draw_tabs | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_SMART` (3) | [MAIN] — **solo** | Buttons LVL1–3 of the navigation bar: animated images (0, 1, 2, 7, 8), press, release and hover of their own (codes 19–21). | H | handled (own code): main.c draw_smart / press_branch | none noted here | nothing: ported (related notes). |
| `APP_TEXTVALUE_GAMEVERSION` (1) | [MAIN] — **solo** | Version of the exe in "%.3f" ("1.255"). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `GENERIC_TEXT_ALIGN_RIGHT` (19) | BASICPROFILEPAGE, FIRST_PROFILE_HELMET, FIRST_PROFILE_NATIONALITY, FIRST_PROFILE_PAGE (+8) — **solo** | Fixed text `Caption1` (justification 3); no input. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | none | nothing: the port already does the same. |
| `APP_BUTTON_EXITGAME` (3) | AUTOJOIN FAILURE PAGE, AUTOJOIN WAIT PAGE, [MAIN] — **solo** | Release `sub_4DDB30` by identifier: EXIT (0x73) → `EXIT GAME`, or quit on this page; LEAVE TRACK (0x74) → leaving the track, `CAREER_PAGE_ONE` in a championship; +0xB0 `sub_4C4FB0` (spec_menus_seance_options §2.6, spec_menus_avant_piste §2.1). | H | picture + OSC actions, partly pressable: main.c class_click -> apps_button | None in single player: `class_click` does EXIT (page, then quitting on `EXIT GAME`); the two gizmos without an action are on the auto-join pages (network). | nothing: the port already does the same. |
| `APP_TEXTVALUE_PROFILENAME` (1) | [MAIN] — **solo** | Name of the profile (+0xA4); a right press has a method of its own (+0x4C `sub_4E0600`, role M). | H (text), M (right button) | handled (own code): apps.c apps_draw/apps_click | Right button on the name: not ported (role unknown, M). | nothing as long as the role is not read (M); research: T8. |
| `APP_TEXTVALUE_CAREERCREDITS` (1) | [MAIN] — **solo** | Credits with scrolling and "Credits earned / spent" (`sub_4D28F0`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_PICTURE_GAMEICONDISPLAY` (2), `APP_PICTURE_GAMEEXAMPLEDISPLAY` (3) | FIRST_PROFILE_RACING_SERIES_LISTBOX, PROFILE ADD PAGE 2, PROFILE_RACING_SERIES, [FIRST_TIME_PLAYER] (+1) — **solo** | `GamesDir\<rFm>.tga` / `<rFm>_logo.tga`, fallback `DFCarIcon.bmp` (`sub_4C6870`, `sub_4C69A0`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `GENERIC_BUTTON_NORMAL` (521) | ADVANCED CONTROL 1, ADVANCED CONTROL 2, ADVANCED CONTROL1_DEADZONE, ADVANCED CONTROLS MAPPING AND KEYBOARD (+125) — **solo** | Button: images 0 to 4 of the attribute set according to the state; actions `Click` at the press, `Release` at the release on the button; held and double click without effect (spec_pc_video §9.8.2, .15). | H | picture + OSC actions: main.c draw_gizmo (picture + caption) + run_actions | none | nothing: the port already does the same. |
| `APP_PICTURE_TEAMTHEMEMAINBINK` (54) | ADVANCED CONTROL 1, ADVANCED CONTROL 2, ADVANCED CONTROL1_DEADZONE, ADVANCED CONTROLS MAPPING AND KEYBOARD (+50) — **solo** | Video `GamesDir\<rFm without extension>.bik` on the frame (+0xA0 `sub_4C7220`); nothing without a file. | H | handled (own code): movie.c movie_widget_draw | none noted here | nothing: ported (related notes). |
| `APP_PICTURE_TESTSTEERING` (15), `APP_PICTURE_TESTCLUTCH` (14), `APP_PICTURE_TESTBRAKE` (14), `APP_PICTURE_TESTTHROTTLE` (14) | ADVANCED CONTROL 1, ADVANCED CONTROL 2, ADVANCED CONTROL1_DEADZONE, ADVANCED CONTROLS MAPPING AND KEYBOARD (+10) — **solo** | Test bars of the inputs (+0x18 `sub_4C5940`). | H | handled (own code): apps.c draw_input_test | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GAMEOPT_BASICAUDIO` (24) | ADVANCED CONTROL 1, ADVANCED CONTROL 2, ADVANCED CONTROL1_DEADZONE, ADVANCED CONTROLS MAPPING AND KEYBOARD (+20) — **solo** | AUDIO (preset): constructor `0x4E44F0` (table `off_6C0E30`, labels Custom, Low, Medium, High). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GAMEOPT_BASICDISPLAY` (24) | ADVANCED CONTROL 1, ADVANCED CONTROL 2, ADVANCED CONTROL1_DEADZONE, ADVANCED CONTROLS MAPPING AND KEYBOARD (+20) — **solo** | DISPLAY (preset). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GAMEOPT_BASICCONTROLS` (24) | ADVANCED CONTROL 1, ADVANCED CONTROL 2, ADVANCED CONTROL1_DEADZONE, ADVANCED CONTROLS MAPPING AND KEYBOARD (+20) — **solo** | CONTROLS ("Custom", "Keyboard", "Controller 1/2", G27 files). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GAMEOPT_BASICRULES` (24) | ADVANCED CONTROL 1, ADVANCED CONTROL 2, ADVANCED CONTROL1_DEADZONE, ADVANCED CONTROLS MAPPING AND KEYBOARD (+20) — **solo** | RULES (preset). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GAMEOPT_DIFFICULTY` (24) | ADVANCED CONTROL 1, ADVANCED CONTROL 2, ADVANCED CONTROL1_DEADZONE, ADVANCED CONTROLS MAPPING AND KEYBOARD (+20) — **solo** | DIFFICULTY (preset). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SLIDER_GAMEOPT_JOYSTICKSENSXAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICKSENSRXAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICKSENSYAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICKSENSRYAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICKSENSZAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICKSENSRZAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICKSENSS0AXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICKSENSS1AXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICK2SENSXAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICK2SENSRXAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICK2SENSYAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICK2SENSRYAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICK2SENSZAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICK2SENSRZAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICK2SENSS0AXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICK2SENSS1AXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICKDEADS1AXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICKDEADS0AXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICKDEADRZAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICKDEADZAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICKDEADRYAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICKDEADYAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICKDEADRXAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICKDEADXAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICK2DEADS1AXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICK2DEADS0AXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICK2DEADRZAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICK2DEADZAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICK2DEADRYAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICK2DEADYAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICK2DEADRXAXIS` (2), `APP_SLIDER_GAMEOPT_JOYSTICK2DEADXAXIS` (2) | ADVANCED CONTROL 1, ADVANCED CONTROL 2, ADVANCED CONTROL1_DEADZONE, CONTROL 2 DEADZONE (+4) — **solo** | Sensitivity / dead zone of an axis (identifier → controller and axis). | H | generic family: settings.c joy (slider) | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_ONLYSETUPPHASE` (28) | ADVANCED CONTROL 1, ADVANCED CONTROL 2, ADVANCED CONTROL1_DEADZONE, ADVANCED CONTROLS MAPPING AND KEYBOARD (+3) — **solo** | Tab of the controls pages, hidden with a session (+0x5C `sub_4C2A10`). | H | handled (own code): apps.c apps_widget_state | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_BASICCONTROLNAV` (13) | ADVANCED CONTROL 1, ADVANCED CONTROL 2, ADVANCED CONTROL1_DEADZONE, ADVANCED CONTROLS MAPPING AND KEYBOARD (+9) — **solo** | BasicControlNav (`sub_4D8540`): session loaded → `MONITORPAGE` (returns −1), otherwise `BASIC PAGE` of the OSC (spec_menus_seance_options §2.1). | H | handled (own code): main.c class_click (monitor_button) | none noted here | nothing: ported (related notes). |
| `GENERIC_TEXT_ALIGN_CENTER` (474) | ADVANCED CONTROL 1, ADVANCED CONTROL 2, ADVANCED CONTROL1_DEADZONE, ADVANCED CONTROLS MAPPING AND KEYBOARD (+132) — **solo** | Fixed text `Caption1` (justification 2 given by the factory), translated if the dictionary knows it (M); no input. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | none | nothing: the port already does the same. |
| `APP_CHECKBOX_CONTROL_JOYONESENLOCK` (2), `APP_CHECKBOX_CONTROL_JOYTWOSENLOCK` (2), `APP_CHECKBOX_CONTROL_JOYONEDEADLOCK` (2), `APP_CHECKBOX_CONTROL_JOYTWODEADLOCK` (2) | ADVANCED CONTROL 1, ADVANCED CONTROL 2, ADVANCED CONTROL1_DEADZONE, CONTROL 2 DEADZONE (+4) — **solo** | Lock of the controller's axes (identifiers 0xF3–0xF6): checked, moving one slider moves all those of the page (spec_menus_seance_options §6.3). | H | generic family: settings.c table (check box) | none noted here | nothing: ported (related notes). |
| `APP_UNIQUE_SELBOX_CONTROLCONFIGLIST` (1), `APP_UNIGUE_SELBOX_CONTROLCONFIGLISTRT` (1) | ADVANCED CONTROLS MAPPING AND KEYBOARD, CONTROLS_MAPPING — **solo** | List of the commands; press on a line → waiting for an input (`sub_4E33A0`, `POPUP_CONTROL_SET`) (spec_menus_seance_options §6.3). | H | handled (own code): apps.c list_kind=LIST_CONTROLS (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_DROPDOWNSPINBOX_CONTROLLERFILE` (2) | ADVANCED CONTROLS MAPPING AND KEYBOARD, CONTROLS_MAPPING — **solo** | Drop-down list of the controller files. | H | handled (own code): apps.c profile_spin_text/step | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_LOADCONTROLLER` (2) | ADVANCED CONTROLS MAPPING AND KEYBOARD, CONTROLS_MAPPING — **solo** | Load of the controllers (`sub_4C31D0`) (spec_menus_seance_options §6.3). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_DRIVINGAID_STEERINGHELP` (2), `APP_SPINBOX_DRIVINGAID_OPPOSITELOCK` (2), `APP_SPINBOX_DRIVINGAID_BRAKINGPOINT` (2), `APP_SPINBOX_DRIVINGAID_DRIVINGASSIST` (2), `APP_SPINBOX_DRIVINGAID_SPINRECOVERY` (6), `APP_SPINBOX_DRIVINGAID_INVULNERABILITY` (2), `APP_SPINBOX_DRIVINGAID_SHIFTMODE` (2), `APP_SPINBOX_DRIVINGAID_THROTTLECONTROL` (2), `APP_SPINBOX_DRIVINGAID_ANTILOCKBRAKES` (2), `APP_SPINBOX_DRIVINGAID_AUTOCLUTCH` (2), `APP_SPINBOX_DRIVINGAID_AUTOREVERSE` (2), `APP_SPINBOX_DRIVINGAID_AUTOPIT` (6), `APP_SPINBOX_VIDEO_TRACKDETAIL` (2), `APP_SPINBOX_GRAPHOPT_PLAYERDETAIL` (2), `APP_SPINBOX_GRAPHOPT_SHADOWS` (2), `APP_SPINBOX_GRAPHOPT_OPPONENTDETAIL` (2), `APP_SPINBOX_VIDEO_TEXTUREDETAIL` (2), `APP_SPINBOX_GAMEOPT_PLAYMOVIES` (1), `APP_SPINBOX_GRAPHOPT_STARTINGVIEW` (2), `APP_SPINBOX_GRAPHOPT_MOVINGSWHEEL` (2), `APP_SPINBOX_GAMEOPT_MESSAGECENTERDETAIL` (2), `APP_SPINBOX_RACECOND_CH_FLAGRULES` (1), `APP_TOGGLEBUTTON_REPLAY` (1) | ADVANCED DIFFICULTY, ADVDISPLAYWORLDPAGE, CAREER_OPTIONS_SELECT, CICUIT_WEATHER_RACE (+6) — **solo** | Spinner of a PLR key (aids, details, views, `Record Replays`…) (menu_audit). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SLIDER_GAMEOPT_DAMAGEMULTIPLIER` (6), `APP_SLIDER_GAMEOPT_CH_DAMAGEMULTIPLIER` (1) | ADVANCED DIFFICULTY, CAREER_OPTIONS_SELECT, CICUIT_WEATHER_RACE, CIRCUIT_WEATHER (+3) — **solo** | Damage multiplier ("%d%%"). | H | generic family: settings.c table (slider) | none noted here | nothing: ported (related notes). |
| `APP_SLIDER_GAMEOPT_AIDRIVERAGGRESSION` (18) | ADVANCED DIFFICULTY, CICUIT_WEATHER_RACE, CIRCUIT_WEATHER, CIRCUIT_WEATHER_QUAL (+2) — **solo** | AI aggression (`AI Realism`). | H | generic family: settings.c table (slider) | none noted here | nothing: ported (related notes). |
| `GENERIC_TEXT_ALIGN_LEFT` (19) | ADVANCED DIFFICULTY, ADVANCED PAGE 7 GARAGE, ADVDISPLAYWORLDPAGE, BASICPROFILEPAGE (+3) — **solo** | Fixed text `Caption1` (justification 1); no input. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | none | nothing: the port already does the same. |
| `APP_SLIDER_GAMEOPT_AIDRIVERSTRENGTH` (6), `APP_SLIDER_GAMEOPT_CH_AIDRIVERSTRENGTH` (1) | ADVANCED DIFFICULTY, CAREER_OPTIONS_SELECT, CICUIT_WEATHER_RACE, CIRCUIT_WEATHER (+3) — **solo** | AI strength ("%d%%"). | H | generic family: settings.c table (slider) | none noted here | nothing: ported (related notes). |
| `APP_SLIDER_GAMEOPT_KEYBOARDCLUTCH` (2), `APP_SLIDER_GAMEOPT_KEYBOARDBRAKE` (2), `APP_SLIDER_GAMEOPT_KEYBOARDTHROTTLE` (2), `APP_SLIDER_GAMEOPT_KEYBOARDSTEERING` (2) | ADVANCED KEYBOARD, RATES — **solo** | Keyboard rates. | H | generic family: settings.c table (slider) | none noted here | nothing: ported (related notes). |
| `APP_SLIDER_DRIVINGAID_SPEEDSENSITIVITY` (2) | ADVANCED KEYBOARD, RATES — **solo** | Speed sensitivity. | H | generic family: settings.c table (slider) | none noted here | nothing: ported (related notes). |
| `APP_SLIDER_GRAPHOPT_LOOKAHEADANGLE` (2) | ADVANCED KEYBOARD, RATES — **solo** | Lookahead angle. | H | generic family: settings.c table (slider) | none noted here | nothing: ported (related notes). |
| `APP_SLIDER_GRAPHOPT_HEADPHYSICS` (2) | ADVANCED KEYBOARD, RATES — **solo** | Head physics. | H | generic family: settings.c table (slider) | none noted here | nothing: ported (related notes). |
| `APP_SLIDER_GRAPHOPT_EXAGGERATEYAW` (2) | ADVANCED KEYBOARD, RATES — **solo** | Exaggerate yaw. | H | generic family: settings.c table (slider) | none noted here | nothing: ported (related notes). |
| `APP_SLIDER_SOUND_MUSICVOLUME` (2), `APP_SLIDER_SOUND_SOUNDFXVOLUME` (2), `APP_SLIDER_SOUND_ENGINEVOLUME` (2), `APP_SLIDER_SOUND_PLAYERVOLUME` (2), `APP_SLIDER_SOUND_OPPONENTVOLUME` (2), `APP_SLIDER_SOUND_SPOTTERVOLUME` (2) | ADVANCED SOUND, SOUND_IN_GAME — **solo** | Volumes ("%d%%"). | H | generic family: settings.c table (slider) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_SOUND_CHANNELS` (2) | ADVANCED SOUND, SOUND_IN_GAME — **solo** | Maximum Effects ("%d"). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GAMEOPT_SPOTTERDETAIL` (2), `APP_SPINBOX_GAMEOPT_SPOTTERLAPTIMES` (2) | ADVANCED SOUND, SOUND_IN_GAME — **solo** | Spotter. | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_RACECOND_FLAGRULES` (2) | ADVANCEDRULESPAGE, RULES_IN_GAME — **solo** | Flag Rules ("None", "Black Only", "Full"). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GAMEOPT_FUELUSAGE` (2), `APP_SPINBOX_GAMEOPT_TIREWEAR` (2), `APP_SPINBOX_GAMEOPT_STARTINGTIME` (2), `APP_SPINBOX_GAMEOPT_TIMESCALE` (2), `APP_SPINBOX_GAMEOPT_FORMATION` (2), `APP_SPINBOX_GAMEOPT_RACEFINISHCRITERIA` (2), `APP_SPINBOX_GAMEOPT_RACELAPS` (2), `APP_SPINBOX_GAMEOPT_RACETIME` (2), `APP_SPINBOX_GAMEOPT_CH_FUELUSAGE` (1), `APP_SPINBOX_GAMEOPT_CH_TIREWEAR` (1), `APP_SPINBOX_GAMEOPT_CH_RACEFINISHCRITERIA` (1), `APP_SPINBOX_GAMEOPT_CH_RACELAPS` (1), `APP_SPINBOX_GAMEOPT_CH_RACETIME` (1), `APP_SPINBOX_GAMEOPT_CH_STARTINGTIME` (1), `APP_SPINBOX_GAMEOPT_CH_TIMESCALE` (1) | ADVANCEDRULESPAGE, CAREER_OPTIONS_SELECT, RULES_IN_GAME — **solo** | Settings per mode (QUICK, championship `GAMEOPT_*`, MULTI); common text ("% Track Default", "%d", "%d%%", "%d:%02d %s") (menu_audit). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_MECHFAIL_MECHFAILURE` (2), `APP_SPINBOX_CH_MECHFAIL_MECHFAILURE` (1) | ADVANCEDRULESPAGE, CAREER_OPTIONS_SELECT, RULES_IN_GAME — **solo** | Failure Rate (QUICK, championship, MULTI). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GAMEOPT_PRIVATETESTDAY` (2) | ADVANCEDRULESPAGE, RULES_IN_GAME — **solo** | Private Test Day. | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GAMEOPT_OPPONENTS` (2) | ADVANCEDRULESPAGE, RULES_IN_GAME — **solo** | AI drivers (`Max Opponents`). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GAMEOPT_QRSTARTPOS` (2) | ADVANCEDRULESPAGE, RULES_IN_GAME — **solo** | Starting Pos ("%d"). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GRAPHOPT_TEXTUREFILTER` (2) | ADVDISPLAYWORLDPAGE, DISPLAY_IN_GAME — **solo** | Texture filtering according to the card (+0x5C `sub_4C4A30`). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GRAPHOPT_SPECIALFX` (2) | ADVDISPLAYWORLDPAGE, DISPLAY_IN_GAME — **solo** | Special FX. | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GRAPHOPT_SHADOWBLUR` (2) | ADVDISPLAYWORLDPAGE, DISPLAY_IN_GAME — **solo** | Shadow blur. | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GRAPHOPT_VISIBLEVEHICLES` (2) | ADVDISPLAYWORLDPAGE, DISPLAY_IN_GAME — **solo** | Visible vehicles. | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GAMEOPT_KPH_OR_MPH` (2) | ADVDISPLAYWORLDPAGE, DISPLAY_IN_GAME — **solo** | Yes / no (speed units, fixed setups and upgrades). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GAMEOPT_UNITS` (2) | ADVDISPLAYWORLDPAGE, DISPLAY_IN_GAME — **solo** | Units ("m", "cm", "mm"…). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GAMEOPT_HUD` (2) | ADVDISPLAYWORLDPAGE, DISPLAY_IN_GAME — **solo** | HUD. | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GRAPHOPT_REARVEIW` (2) | ADVDISPLAYWORLDPAGE, DISPLAY_IN_GAME — **solo** | Rearview. | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GRAPHOPT_FOV` (2) | ADVDISPLAYWORLDPAGE, DISPLAY_IN_GAME — **solo** | FOV ("Default", "%d"). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GRAPHOPT_MINFRAMERATE` (2) | ADVDISPLAYWORLDPAGE, DISPLAY_IN_GAME — **solo** | Auto detail framerate. | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_DROPDOWNSPINBOX_PLAYERPROFILE` (1) | BASICPROFILEPAGE — **solo** | Drop-down list of the profile (step at the release, in a loop). | H | handled (own code): apps.c profile_spin_text/step | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_PROFILE_SERIES` (6) | BASICPROFILEPAGE, FIRST_PROFILE_HELMET, FIRST_PROFILE_NATIONALITY, FIRST_PROFILE_PAGE (+2) — **solo** | Series (rFm) of the profile. | H | handled (own code): apps.c profile_spin_text/step | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_PROFILE_VEHICLE` (6) | BASICPROFILEPAGE, FIRST_PROFILE_HELMET, FIRST_PROFILE_NATIONALITY, FIRST_PROFILE_PAGE (+2) — **solo** | Car of the profile. | H | handled (own code): apps.c profile_spin_text/step | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_PROFILE_TEAM` (6) | BASICPROFILEPAGE, FIRST_PROFILE_HELMET, FIRST_PROFILE_NATIONALITY, FIRST_PROFILE_PAGE (+2) — **solo** | Team of the profile. | H | handled (own code): apps.c profile_spin_text/step | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_PROFILE_HELMET` (6) | BASICPROFILEPAGE, FIRST_PROFILE_HELMET, FIRST_PROFILE_NATIONALITY, FIRST_PROFILE_PAGE (+2) — **solo** | Helmet of the profile. | H | handled (own code): apps.c profile_spin_text/step | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_PROFILE_NATIONALITY` (6) | BASICPROFILEPAGE, FIRST_PROFILE_HELMET, FIRST_PROFILE_NATIONALITY, FIRST_PROFILE_PAGE (+2) — **solo** | Nationality of the profile. | H | handled (own code): apps.c profile_spin_text/step | none noted here | nothing: ported (related notes). |
| `APP_UNIQUE_DISPLAY_TRACKSTATS` (1) | BASICPROFILEPAGE — **solo** | Statistics of the career's circuits (`sub_4CDBF0`) (spec_menus_avant_piste §3.4). | H | handled (own code): apps.c list_kind=LIST_TRACKSTATS (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `TEXTINPUT_LOCATION` (3), `TEXTINPUT_BIRTHDATE` (3), `TEXTINPUT_NEWCONTROLLERNAME` (1), `TEXTINPUT_NEWPROFILENAME` (7), `TEXTINPUT_RENAMEREPLAY` (1) | BASICPROFILEPAGE, FIRST_PROFILE_HELMET, FIRST_PROFILE_NATIONALITY, FIRST_PROFILE_PAGE (+6) — **solo** | Entry box (spec_pc_video §9.8.14); update by identifier (+0xB0 `sub_4C3BB0`). | H | handled (own code): textinput.c + main.c draw_text_box | none noted here | nothing: ported (related notes). |
| `APP_PICTURE_TEAMTHEMEMAINBACKGROUND` (40) | BASICPROFILEPAGE, CAREER_VEHICLE_SELECT, CLIENT TEAM SELECT, FIRST_TIME_VEHICLE_PAGE_LISTBOX (+5) — **solo** | Team background (+0xA0 `sub_4D1500`): `<folder of the current VEH>\<field +632 of the car's record>MainBK.jpg`, otherwise `DFMainBk.jpg`; neither of the two exists in the installation (neither `UIData`, nor MAS, nor `GameData\Vehicles`) → the picture of the OSC stays. | H (rule), M (field +632: file name of the car) | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | The port draws the picture of the OSC; the game too with the installed files (no `*MainBK.jpg`, no `DFMainBk.jpg`). | nothing with this installation; T4 for a mod that provides the picture. |
| `APP_PICTURE_TRACKDEPENDENT` (15) | CAREER NEXT RACE STANDINGS, CAREER_NEXT_RACE, CIRCUIT INFORMATION, HOST_CIRCUIT_SELECT (+10) — **solo** | Picture of the current circuit (+0xB0 `sub_4C60F0`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_SELBOX_CH_DRIVERSTANDINGS` (1), `APP_UNIQUE_SELBOX_CH_PRERACEDRIVERSTANDINGS` (1) | CAREER NEXT RACE STANDINGS, CAREER_PAGE_ONE — **solo** | Drivers' standings (+0x5C `sub_4E9790` → `sub_4E6A60(1)` for the identifiers 59, 60, 68; `sub_4E6A60(0)` constructors otherwise); +0xA0 `sub_4C87A0` empties the list and chooses nothing in it (spec_championnat §5.1). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | Missing: neither `list_kind`, nor `apps_owns`; frame only. | T3 (apps.c). |
| `APP_TEXTVALUE_CURRENTTRACK` (16) | CAREER NEXT RACE STANDINGS, CAREER_NEXT_RACE, CICUIT_WEATHER_RACE, CIRCUIT INFORMATION (+12) — **solo** | `TrackName` of the current circuit in capitals (`sub_4C9430`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_CIRCUITSELECT` (12) | CAREER NEXT RACE STANDINGS, CAREER_NEXT_RACE, CICUIT_WEATHER_RACE, CIRCUIT INFORMATION (+8) — **solo** | LOAD CIRCUIT (`sub_4E3B50`); +0x5C `sub_4D85D0` prepares the filter of the opponents (M) (spec_menus_avant_piste §6.4, spec_championnat §2.3). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_SELBOX_TRACKDESCRIPTION` (4) | CAREER_NEXT_RACE, HOST_CIRCUIT_SELECT, HOST_CIRCUIT_SELECT_IRC, SELECTCIRCUITPAGE — **solo** | Description of the circuit (`track.uit`, `GrandPrixName`, `SeasonRaces`). | H | handled (own code): apps.c list_kind=LIST_DESC_TRACK (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_CH_NUMOPPONENTS` (1) | CAREER_OPTIONS_SELECT — **solo** | Opponents of the championship (`Max Opponents`, `Min Championship Opponents`). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_CH_NEWSEASON` (1) | CAREER_OPTIONS_SELECT — **solo** | CREATE SEASON (`sub_4CF5D0`: `EntryFee`, `Season`) (spec_reglages E.3). | H | handled (own code): main.c class_click -> apps_button | none noted here | nothing: ported (related notes). |
| `APP_TEXTVALUE_SEASONSTATUS` (1) | CAREER_PAGE_ONE — **solo** | "Not Started" / "n / N Races Completed" / "Finished" / "N/A" (`sub_4C8EB0`) (spec_championnat §5.4). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_CH_RESUMESEASON` (1) | CAREER_PAGE_ONE — **solo** | NEXT RACE (`sub_4C1890`, greyed `sub_4CF600`) (spec_championnat §2.1). | H | handled (own code): main.c class_click -> apps_button | none noted here | nothing: ported (related notes). |
| `APP_SELBOX_SEASONLIST` (1) | CAREER_SEASON_SELECT — **solo** | Seasons of the rFm, three columns (`sub_4EC820`) (spec_menus_avant_piste §5.2). | H | handled (own code): apps.c list_kind=LIST_SEASONS (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_CH_SELECTSEASONRESUME` (1), `APP_BUTTON_CH_SELECTSEASONCREATE` (1) | CAREER_SEASON_SELECT — **solo** | Resume / Create of a season (`sub_4EC550`), greyed (`sub_4CF510`) (spec_menus_avant_piste §5.2). | H | handled (own code): main.c class_click -> apps_button | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_CAREER_SELLVEHICLEFORCE` (1), `APP_BUTTON_CAREER_SELLVEHICLE` (2), `APP_BUTTON_CAREER_BUYVEHICLE` (2), `APP_BUTTON_CAREER_SELLUPGRADE` (1), `APP_BUTTON_CAREER_BUYUPGRADE` (1), `APP_BUTTON_CAREER_INSTALLUPGRADE` (1) | CAREER_VEHICLE_IN_ACTIVE_SEASON, OWNED_VEHICLE_PAGE, VEHICLE_PAGE, VEHICLE_PAGE_PARTS — **solo** | Buying / selling / installing (`sub_4CEF70`), greyed according to the tests (`sub_4CF2A0`) (spec_menus_avant_piste §4.3–4.5). | H | handled (own code): apps.c apps_draw/apps_click; main.c class_click -> apps_button | none noted here | nothing: ported (related notes). |
| `APP_PICTURE_VEHICLEDISPLAY` (14) | CAREER_VEHICLE_SELECT, CLIENT TEAM SELECT, CLIENT_TEAM-SELECT_INFO, CLIENT_TEAM-SELECT_PARTS (+10) — **solo** | 3D showroom: scene `tmpvehicle.scn` written from `Vview.scn` (`sub_4E8190`), instances `purchased` / `locked` / `not_purchased` and "Additional experience points needed:" (`sub_4D6980`); a left drag turns the car (spec_pc_video §9.8.10). | H | handled (own code): spin.c spin_draw / spin_showroom_turn | none noted here | nothing: ported (related notes). |
| `APP_SELBOX_SEASONVEHICLELIST` (1) | CAREER_VEHICLE_SELECT — **solo** | Owned cars admitted by the season's `Vehicle Filter` (`sub_4EC320`). | H | handled (own code): apps.c list_kind=LIST_SEASON_VEHICLES (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_CH_SELECTVEHICLE` (1) | CAREER_VEHICLE_SELECT — **solo** | CONTINUE, greyed as long as no car is chosen (`sub_4C1870`). | H | handled (own code): main.c class_click -> apps_button | none noted here | nothing: ported (related notes). |
| `APP_PICTURE_TEAMTHEMEDDISPLAY` (26) | CAREER_VEHICLE_SELECT, CLIENT TEAM SELECT, CLIENT_TEAM-SELECT_INFO, CLIENT_TEAM-SELECT_PARTS (+11) — **solo** | `<folder of the VEH>\<name of the VEH><caption>` (+0xB0 `sub_4DEE60`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_PICTURE_TEAMPARENTDIRECTORYDEPENDENT` (10) | CAREER_VEHICLE_SELECT, CLIENT TEAM SELECT, CLIENT_TEAM-SELECT_INFO, CLIENT_TEAM-SELECT_SKINS (+6) — **solo** | `<parent folder>\<folder>logo.tga` (+0xB0 `sub_4C5EA0`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_CHECKBOX_RUNWARMUP` (9), `APP_CHECKBOX_RUNQUALIFY` (5), `APP_CHECKBOX_RUNPRACTICE1` (5) | CICUIT_WEATHER_RACE, CIRCUIT INFORMATION, CIRCUIT_WEATHER, CIRCUIT_WEATHER_QUAL (+1) — **solo** | Check boxes `Run Practice1` / `Run Qualify` / `Run Warmup` of the PLR (drawing +0x18 `sub_4C35A0`, press +0x98, value +0xA0). | H | generic family: settings.c table (check box) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_RACECOND_WEATHER` (17) | CICUIT_WEATHER_RACE, CIRCUIT INFORMATION, CIRCUIT_WEATHER, CIRCUIT_WEATHER_QUAL (+1) — **solo** | Weather. | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_TRACKPAGEBACK` (7) | CICUIT_WEATHER_RACE, CIRCUIT INFORMATION, CIRCUIT_WEATHER, CIRCUIT_WEATHER_QUAL (+3) — **solo** | Button: images 0 to 4 of the attribute set according to the state; actions `Click` at the press, `Release` at the release on the button; held and double click without effect (spec_pc_video §9.8.2, .15). APP class without a method of its own (table of `Generic_Button_Normal`). | H | picture + OSC actions: main.c draw_gizmo (picture + caption) + run_actions | None: button without a method of its own. | nothing: the port already does the same. |
| `APP_UNIQUE_SELBOX_VEHICLEFILELIST_MP` (1) | CLIENT TEAM SELECT — **mp-network** | Cars of the team (two columns, +0x5C `sub_4D24D0`, press `sub_4C80E0`). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: requires a connection to a server (§4). |
| `APP_TEXTVALUE_CARCLASS` (9) | CLIENT TEAM SELECT, CLIENT_TEAM-SELECT_INFO, CLIENT_TEAM-SELECT_PARTS, CLIENT_TEAM-SELECT_SKINS (+5) — **solo** | "Class as configured:" / "Vehicle not owned" (`sub_4C9310`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_TEAMDRIVER` (4) | CLIENT TEAM SELECT, CLIENT_TEAM-SELECT_INFO, CLIENT_TEAM-SELECT_PARTS, CLIENT_TEAM-SELECT_SKINS — **mp-network** | (network client) release `sub_4D8710`: according to the mode, `SELECTCIRCUITPAGE`, `CH_RESUME`, `MPCLIENTGRID` or `MPRULESSETTINGS`; +0xB0 greyed according to the mode. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: requires a connection to a server (§4). |
| `APP_SELBOX_VEHICLETREELIST_MP` (1) | CLIENT TEAM SELECT — **mp-network** | Tree of the cars on a scroll box (spec_pc_video §9.8.11). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: requires a connection to a server (§4). |
| `APP_SELBOX_VEHICLEDESCRIPTION` (6) | CLIENT_TEAM-SELECT_INFO, FIRST_VEHICLE_PAGE_INFORMATION_LISTBOX, VEHICLE_PAGE_INFORMATION — **solo** | Description of the car (`vehicle.uit`, `team.uit`; `odometer`, `moneyspent`, `sellingprice`…). | H | handled (own code): apps.c list_kind=LIST_DESC_VEHICLE (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `GENERIC_SELECTBOX` (1) | CLIENT_TEAM-SELECT_PARTS — **dead** | Generic list, empty (no filling method) (spec_pc_video §9.8.3). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | none | nothing: unreachable (dead pages: §3). |
| `APP_SELBOX_DEVUPGRADELIST` (1) | CLIENT_TEAM-SELECT_PARTS — **dead** | Development upgrades (dead page). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | none | nothing: unreachable (dead pages: §3). |
| `APP_PICTURE_TEAMICONDISPLAY` (2) | CLIENT_TEAM-SELECT_PARTS, PROFILE_TEAM — **dead** | Team icon (dead / network pages). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | none | nothing: unreachable (dead pages: §3). |
| `APP_SELBOX_SKINDESCRIPTION` (3) | CLIENT_TEAM-SELECT_SKINS, FIRST_VEHICLE_SKINS_LISTBOX, VEHICLE_PAGE_SKINS — **solo** | Description of the skin ("Painted by:"). | H | handled (own code): apps.c list_kind=LIST_DESC_SKIN (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_SELBOX_SKINLIST` (3), `APP_SELBOX_HELMETLIST` (2), `APP_SELBOX_NATIONALITYLIST` (2), `APP_SELBOX_SERIESLIST` (3) | CLIENT_TEAM-SELECT_SKINS, FIRST_PROFILE_HELMET_LISTBOX, FIRST_PROFILE_NATIONALITY_LISTBOX, FIRST_PROFILE_RACING_SERIES_LISTBOX (+6) — **solo** | Choice lists filled by identifier (+0x5C `sub_4E19F0`: skins, helmets, nationalities, series, teams) (spec_menus_avant_piste §3.5–3.6, spec_modeles_voiture §6.4). | H | handled (own code): apps.c list_kind=LIST_HELMETS (draw_list/list_click); apps.c list_kind=LIST_NATIONS (draw_list/list_click); apps.c list_kind=LIST_SERIES (draw_list/list_click); apps.c list_kind=LIST_SKINS (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_DELETEPROFILE` (2) | DELETE PROFILE, R_FACTOR_DELETE_PROFILE — **solo** | Accept of the deletion of the profile (`sub_4EA230`): files of the profile removed, list read again, `FIRST_PROFILE_PAGE` if none is left. | H (strings and calls), M (order) | handled (own code): main.c class_click -> apps_button | none noted here | nothing: ported (related notes). |
| `APP_ANIMATION_CREDITS` (1) | EXIT GAME — **solo** | Scrolling credits of `credits.txt` (+0x18 `sub_4E2320`: `<GRAPHIK>` in `uilogo.mas`, `<TITEL>`, `<UNTERTITEL>`, `<your name here>` = a profile at random); "More Credits" switches to `<rFm>CREDITS.txt` (spec_menus_avant_piste §2.2). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_FORCEFB_CONTROLTYPE` (2) | FORCEFEEDBACK, FORCEFEEDBACK_IN_GAME — **solo** | Type of force feedback. | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_FORCEFB_DETAILLEVEL` (2) | FORCEFEEDBACK, FORCEFEEDBACK_IN_GAME — **solo** | Level of the force feedback effects. | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SLIDER_FORCEFEEDBACKSTRENGTH` (2) | FORCEFEEDBACK, FORCEFEEDBACK_IN_GAME — **solo** | Strength of the force feedback, −100 % to 100 % ("%d%%" cut towards zero): `FFB Gain` with the sign of `FFB steer force input max`; writes `FFB Gain` = the size of the value and the signs of input max and `FFB rumble strip pull factor` (`sub_4C7700`, `sub_4DF0C0`, `sub_4DF100`; spec_pc_entrees §18). | H | own rule: settings.c table + settings_ffb_strength_load / _apply | none (the pixel of the track ported on 22 November 2026, §1.5) | nothing: ported (spec_pc_entrees §18.4). |
| `APP_PICTURE_MAINPAGEVEHICLEDISPLAY` (1) | MAIN MENU — **solo** | Same showroom; in addition, at the return to the menus, messages "Reverted to owned / unlocked / previous vehicle" (`sub_4E88F0`) (spec_menus_avant_piste §4.2). | H | handled (own code): spin.c spin_draw / spin_showroom_turn | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_MULTIPLAYER_SETTINGSOKBUTTON` (2) | MP RULES SETTINGS 2, MPRULESSETTINGS — **mp-offline** | OK of the host's settings (`sub_4CF730`): "Starting Session...", creation of the session (`sub_52B200`), state 1, `MPHOSTGRID`. | H | picture + OSC actions: main.c draw_gizmo (picture + caption) + run_actions | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_MULTIPLAYER_JOIN` (6) | MPLOBBY, MPLOBBY_ADVANCED_TAB, MPLOBBY_EXPANDED, MPLOBBY_FR_AND_BK (+2) — **mp-offline** | Join the chosen game (+0xB0 `sub_4C1CD0`: password → `MULTI CLIENT PASSWORD ENTRY`, failure → `Join Failure Page`). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_TEXTVALUE_MP_ENUM_STATUS` (4) | MPLOBBY, MPLOBBY_ADVANCED_TAB, MPLOBBY_EXPANDED, MPLOBBY_MINI_CHAT — **mp-offline** | State of the enumeration of the games. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_MULTIPLAYER_REFRESHGAMELIST` (4) | MPLOBBY, MPLOBBY_ADVANCED_TAB, MPLOBBY_EXPANDED, MPLOBBY_MINI_CHAT — **mp-offline** | Start the enumeration of the games again (Internet or LAN). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_MULTIPLAYER_REFRESHGAMELISTSTOP` (4) | MPLOBBY, MPLOBBY_ADVANCED_TAB, MPLOBBY_EXPANDED, MPLOBBY_MINI_CHAT — **mp-offline** | Stop the enumeration. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_MULTIPLAYER_SORT_BY_NAME` (4) | MPLOBBY, MPLOBBY_ADVANCED_TAB, MPLOBBY_EXPANDED, MPLOBBY_MINI_CHAT — **mp-offline** | Sorting of the list of the games (name). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_MULTIPLAYER_SORT_BY_CIRCUIT` (4) | MPLOBBY, MPLOBBY_ADVANCED_TAB, MPLOBBY_EXPANDED, MPLOBBY_MINI_CHAT — **mp-offline** | Sorting (circuit). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_MULTIPLAYER_SORT_BY_PLAYERS` (4) | MPLOBBY, MPLOBBY_ADVANCED_TAB, MPLOBBY_EXPANDED, MPLOBBY_MINI_CHAT — **mp-offline** | Sorting (players). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_MULTIPLAYER_SORT_BY_PING` (4) | MPLOBBY, MPLOBBY_ADVANCED_TAB, MPLOBBY_EXPANDED, MPLOBBY_MINI_CHAT — **mp-offline** | Sorting (ping). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_TEXTVALUES_MPINFO_DAMAGEMUL` (1), `APP_TEXTVALUES_MPINFO_FLAGRULES` (1), `APP_TEXTVALUES_MPINFO_TIME` (1), `APP_TEXTVALUES_MPINFO_LAPS` (1), `APP_TEXTVALUES_MPINFO_SESSION` (1), `APP_TEXTVALUES_MPINFO_MODNAME` (2), `APP_TEXTVALUES_MPINFO_DATARATE` (1), `APP_TEXTVALUES_MPINFO_CREDITS` (1) | MPLOBBY, MPLOBBY_ADVANCED_TAB — **mp-offline** | (lobby) information of the chosen game (`sub_4C8AD0`). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_CHECKBOX_DRIVINGAID_SPINRECOVERY` (1), `APP_CHECKBOX_DRIVINGAID_BRAKINGPOINT` (1), `APP_CHECKBOX_DRIVINGAID_STABILITY` (1), `APP_CHECKBOX_DRIVINGAID_OPPOSITELOCK` (1), `APP_CHECKBOX_DRIVINGAID_STEERING` (1), `APP_CHECKBOX_DRIVINGAID_THROTTLECONTROL` (1), `APP_CHECKBOX_DRIVINGAID_ANTILOCKBRAKES` (1), `APP_CHECKBOX_DRIVINGAID_AUTOPIT` (1), `APP_CHECKBOX_DRIVINGAID_AUTOCLUTCH` (1), `APP_CHECKBOX_FREEDRIVINGVIEWS` (1), `APP_CHECKBOX_DRIVINGAID_AUTOSHIFT` (1), `APP_CHECKBOX_DRIVINGAID_INVULNERABILITY` (1) | MPLOBBY — **mp-offline** | (lobby) reflects the aid allowed by the chosen server (+0xA4 `sub_4C4B80`); press without effect (+0x8C neutral). | H | generic family, dummy value: settings.c generic (check box) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SELBOX_MULTIPLAYER_GAMELIST_SLAVE` (3), `APP_UNIQUE_SELBOX_MULTIPLAYER_GAMELIST` (1) | MPLOBBY, MPLOBBY_ADVANCED_TAB, MPLOBBY_EXPANDED, MPLOBBY_MINI_CHAT — **mp-offline** | List of the games (Matchmaker; "Internet Matchmaking for rFactor is no longer available." …). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_MULTIPLAYER_SORT_BY_RFM` (4) | MPLOBBY, MPLOBBY_ADVANCED_TAB, MPLOBBY_EXPANDED, MPLOBBY_MINI_CHAT — **mp-offline** | Sorting (series). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `GENERIC_CHECKBOX` (2) | MPLOBBY_ADVANCED_TAB — **mp-offline** | Generic check box without a variable (spec_pc_video §9.8.4). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_UNIQUE_SELBOX_MULTIPLAYER_LOBBYCHAT` (1), `APP_UNIQUE_SELBOX_MULTIPLAYER_MINICHAT` (1), `APP_UNIGUE_SELBOX_HOSTINGCIRCUIT_IRC_CHAT` (1), `APP_UNIGUE_SELBOX_HOSTINGGRID_IRC_CHAT` (1), `APP_UNIQUE_SELBOX_HOSTING_IRC_CHAT` (1) | HOST_CIRCUIT_SELECT_IRC, MP HOST GRID MONITOR IRC, MPHOSTGRIDIRC, MPLOBBY_CHAT (+1) — **mp-offline** | Window of the IRC room. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `TEXTINPUT_MULTI_LOBBYCHATINPUT` (10), `TEXTINPUT_MULTI_CHATINPUT` (9) | HOST_CIRCUIT_SELECT, HOST_CIRCUIT_SELECT_IRC, MONITOR MAXIMIZED, MONITOR MAXIMIZED IRC (+15) — **solo** | Entry box (spec_pc_video §9.8.14); update by identifier (+0xB0 `sub_4C3BB0`). | H | hidden: nav.c network_class | Hidden by the port (`nav.c`); in the game without a network: empty frames, input without a recipient. | nothing: network chat not applicable (documented choice, spec_menus_seance_options §2.2). |
| `APP_SELBOX_MULTIPLAYER_CHATUSERS` (2) | MPLOBBY_CHAT, MPLOBBY_MINI_CHAT — **mp-offline** | Users of the room. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_MULTIPLAYER_CONNECTLOBBYCHAT` (1) | MPLOBBY_CHAT — **mp-offline** | Connection to the IRC room. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_MULTIPLAYER_DISCONNECTLOBBYCHAT` (1) | MPLOBBY_CHAT — **mp-offline** | Disconnection from the IRC room. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SELBOX_SESSIONDESCRIPTION` (1) | MPLOBBY_EXPANDED — **mp-offline** | Description of the network session. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SELBOX_MULTIPLAYER_BOOKMARK` (1) | MPLOBBY_FR_AND_BK — **mp-offline** | Server bookmarks. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SELBOX_MULTIPLAYER_FRIENDS` (1) | MPLOBBY_FR_AND_BK — **mp-offline** | Friends. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_MULTIPLAYER_REFRESHFRIENDS` (1) | MPLOBBY_FR_AND_BK — **mp-offline** | Read the friends again. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_MULTIPLAYER_ADDFRIEND` (1) | MPLOBBY_FR_AND_BK — **mp-offline** | Add a friend. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `TEXTINPUT_MULTI_ADDFRIEND` (1), `TEXTINPUT_MULTI_IP_MATCHMAKER` (1), `TEXTINPUT_MULTI_RC_EMAIL` (1), `TEXTINPUT_MULTI_RC_PASSWORD` (1), `TEXTINPUT_MULTIGAMENAME` (1), `TEXTINPUT_SERVERMOTD` (1), `TEXTINPUT_MULTIGAMEPASSWORD` (2), `TEXTINPUT_MULTI_HOST_IP_ADDRESS` (2) | MPINTERNET, MPLOBBY_FR_AND_BK, MPSETTINGS, MULTI CLIENT PASSWORD ENTRY (+2) — **mp-offline** | Entry box (spec_pc_video §9.8.14); update by identifier (+0xB0 `sub_4C3BB0`). | H | handled (own code): textinput.c + main.c draw_text_box | none in single player | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SPINBOX_GAMEOPT_MP_RCRANKTYPE` (1) | MPRULESSETTINGS — **mp-offline** | RaceCast rank required (type). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SPINBOX_GAMEOPT_MP_RCRANKMIN` (1), `APP_SPINBOX_GAMEOPT_MP_RCRANKMAX` (1) | MPRULESSETTINGS — **mp-offline** | Minimum / maximum RaceCast rank. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SPINBOX_RACECOND_MP_FLAGRULES` (1) | MPRULESSETTINGS — **mp-offline** | Spinner of a PLR key (aids, details, views, `Record Replays`…) (menu_audit). | H | generic family: settings.c k_defs (spinner) | none in single player | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SPINBOX_GAMEOPT_MP_FUELUSAGE` (1), `APP_SPINBOX_GAMEOPT_MP_TIREWEAR` (1), `APP_SPINBOX_GAMEOPT_MP_STARTINGTIME` (1), `APP_SPINBOX_GAMEOPT_MP_TIMESCALE` (1), `APP_SPINBOX_GAMEOPT_MP_FORMATION` (1), `APP_SPINBOX_GAMEOPT_MP_RACEFINISHCRITERIA` (1), `APP_SPINBOX_GAMEOPT_MP_RACELAPS` (1), `APP_SPINBOX_GAMEOPT_MP_RACETIME` (1) | MPRULESSETTINGS — **mp-offline** | Settings per mode (QUICK, championship `GAMEOPT_*`, MULTI); common text ("% Track Default", "%d", "%d%%", "%d:%02d %s") (menu_audit). | H | generic family: settings.c k_defs (spinner) | none in single player | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SPINBOX_MP_MECHFAIL_MECHFAILURE` (1) | MPRULESSETTINGS — **mp-offline** | Failure Rate (QUICK, championship, MULTI). | H | generic family: settings.c k_defs (spinner) | none in single player | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SPINBOX_GAMEOPT_FIXEDSETUPS` (1), `APP_SPINBOX_GAMEOPT_FIXEDUPGRADES` (1) | MPRULESSETTINGS — **mp-offline** | Yes / no (speed units, fixed setups and upgrades). | H | generic family: settings.c k_defs (spinner) | none in single player | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SLIDER_GAMEOPT_MP_AIDRIVERSTRENGTH` (1) | MPRULESSETTINGS — **mp-offline** | AI strength ("%d%%"). | H | generic family: settings.c table (slider) | none in single player | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SLIDER_GAMEOPT_MP_DAMAGEMULTIPLIER` (1) | MPRULESSETTINGS — **mp-offline** | Damage multiplier ("%d%%"). | H | generic family: settings.c table (slider) | none in single player | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SPINBOX_MULTIALLOWEDAID_AUTOCLUTCH` (1), `APP_SPINBOX_MULTIALLOWEDAID_AUTOPIT` (1), `APP_SPINBOX_MULTIFORCEDRIVINGVIEW` (1), `APP_SPINBOX_MULTIALLOWEDAID_ANTILOCK` (1), `APP_SPINBOX_MULTIALLOWEDAID_THROTTLE` (1), `APP_SPINBOX_MULTIALLOWEDAID_AUTOSHIFT` (1), `APP_SPINBOX_MULTIALLOWEDAID_INVULNERABLE` (1), `APP_SPINBOX_MULTIALLOWEDAID_SPINRECOVERY` (1), `APP_SPINBOX_MULTIALLOWEDAID_STABILITY` (1), `APP_SPINBOX_MULTIALLOWEDAID_BRAKING` (1), `APP_SPINBOX_MULTIALLOWEDAID_OPPOSITE` (1), `APP_SPINBOX_MULTIALLOWEDAID_STEERING` (1) | MPRULESSETTINGS — **mp-offline** | (host) allowed aids ("Disallowed", "Allowed"…). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_UNIQUE_SELBOX_MULTIPLAYER_SETTINGS` (1) | MPSETTINGS — **mp-offline** | Network settings ("Perform Hosting Test to allow announce"). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SPINBOX_MULTIGAMERESULTS` (1) | MPSETTINGS — **mp-offline** | Results on RaceCast. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SPINBOX_MULTIGAMEANNOUNCE` (1) | MPSETTINGS — **mp-offline** | Announcement to the Matchmaker. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SPINBOX_MULTPLAY_CONNECTIONTYPE` (1) | MPSETTINGS — **mp-offline** | Type of connection. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SPINBOX_MULTPLAY_UPSTREAM` (1), `APP_SPINBOX_MULTPLAY_DOWNSTREAM` (1) | MPSETTINGS — **mp-offline** | Network upstream / downstream rates ("kbps"). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SPINBOX_MULTIGAMEENUMERATIONTYPE` (1) | MPSETTINGS — **mp-offline** | Type of enumeration. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_TESTFIREWALL` (1) | MPSETTINGS — **mp-offline** | Hosting test (Matchmaker, TCP/UDP ports) and message of the result. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SPINBOX_MULTIGAMESPECTATE` (1) | MPSETTINGS — **mp-offline** | Spectate. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_CHECKBOX_RACECAST_AUTHENTICATED` (1) | MPSETTINGS — **mp-offline** | (RaceCast) reflects the state of the connection; press without effect. | H | generic family, dummy value: settings.c generic (check box) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SPINBOX_MULTIFRIENDANNOUNCE` (1) | MPSETTINGS — **mp-offline** | Status of the friends list. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_RACECAST_AUTHENTICATE` (1) | MPSETTINGS — **mp-offline** | RaceCast login (web request). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_RACECAST_REGISTER` (1) | MPSETTINGS — **mp-offline** | RaceCast registration (web request). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_SELBOX_OPPONENTFILTER` (1) | OPPONENT INFORMATION — **solo** | Filter of the opponents' classes to tick (+0xA0 `sub_4E7B30`, `AI_ONLY`, `NO_AI`, `PaceCar`) (spec_menus_avant_piste §6.3). | H | handled (own code): apps.c list_kind=LIST_OPP_FILTER (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_SELBOX_OPPONENTLIST` (1) | OPPONENT INFORMATION — **solo** | Cars admitted by the opponents' filter (+0xA0 `sub_4E1EA0`). | H | handled (own code): apps.c list_kind=LIST_OPP_CARS (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_SELBOX_VEHICLETREELIST` (3) | FIRST_TIME_VEHICLE_PAGE_LISTBOX, OWNED_VEHICLE_PAGE, VEHICLE_PAGE — **solo** | Tree of the cars on a scroll box (spec_pc_video §9.8.11). | H | handled (own code): apps.c list_kind=LIST_VEHICLE_TREE (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_SELBOX_HELMETDESCRIPTION` (2) | FIRST_PROFILE_HELMET_LISTBOX, PROFILE_HELMET — **solo** | Description of the helmet (+0xC8 `sub_4D5B70` reads a file of the helmet; content M). | M | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_PICTURE_FLAGICONDISPLAY` (2) | FIRST_PROFILE_NATIONALITY_LISTBOX, PROFILE_NATIONALITY — **solo** | Flag of the nationality (`sub_4C6C80`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_SELBOX_RFMDESCRIPTION` (3) | FIRST_PROFILE_RACING_SERIES_LISTBOX, PROFILE ADD PAGE 2, PROFILE_RACING_SERIES — **solo** | Description of the rFm (`rfm.uit`). | H | handled (own code): apps.c list_kind=LIST_DESC_RFM (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_SELBOX_TEAMLIST` (2) | PROFILE ADD PAGE 3, PROFILE_TEAM — **dead** | Choice lists filled by identifier (+0x5C `sub_4E19F0`: skins, helmets, nationalities, series, teams) (spec_menus_avant_piste §3.5–3.6, spec_modeles_voiture §6.4). | H | handled (own code): apps.c list_kind=LIST_TEAMS (draw_list/list_click) | none | nothing: unreachable (dead pages: §3). |
| `APP_BUTTON_PLAYREPLAY` (1) | REPLAY MINIMIZED — **solo** | PLAY REPLAY (`sub_4C1A70`), hidden without a file (`sub_4D8880`). | H | handled (own code): main.c class_click -> apps_button | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_TODELETEREPLAY` (1) | REPLAY MINIMIZED — **solo** | Delete (to `DELETE REPLAY`), hidden without a file (`sub_4C1A80`). | H | handled (own code): apps.c apps_widget_state | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_REPLAYRENAMESELECT` (1), `APP_BUTTON_REPLAYRENAMECONFIRM` (2) | RENAME REPLAY, REPLAY MINIMIZED, REPLAY OVERWRITE CONFIRM — **solo** | Rename of the replay (`sub_4D0240`), hidden without a chosen file or without a name (`sub_4C3270`) (spec_menus_seance_options §5.3). | H | handled (own code): main.c class_click -> apps_button | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_REPLAY_INSTANTREPLAY_LENGTH` (1) | REPLAY MINIMIZED — **solo** | Instant replay ("%d Seconds"). | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_REPLAY_REPLAYFIDELITY` (1) | REPLAY MINIMIZED — **solo** | Replay fidelity. | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_REPLAY_RECORDHOTLAPS` (1) | REPLAY MINIMIZED — **solo** | Record hotlaps. | H | generic family: settings.c k_defs (spinner) | none noted here | nothing: ported (related notes). |
| `APP_UNIQUE_SELBOX_REPLAYFILELIST` (1) | REPLAY MINIMIZED — **solo** | Files `*.Vcr` (+0xA4); choice → description (+0x9C `sub_4DF860`). | H | handled (own code): apps.c list_kind=LIST_REPLAY_FILES (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_SELBOX_REPLAYDESCRIPTION` (1) | REPLAY MINIMIZED — **solo** | Description of the chosen replay. | H | handled (own code): apps.c list_kind=LIST_DESC_REPLAY (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_SELBOX_TRACKTREELIST` (1) | SELECTCIRCUITPAGE — **solo** | Tree of the circuits (list) (spec_pc_video §9.8.11). | H | handled (own code): apps.c list_kind=LIST_TRACK_TREE (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_PICTURE_LOCKED` (1) | VEHICLE DEV ONLY — **dead** | "Locked" picture (dead page). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | none | nothing: unreachable (dead pages: §3). |
| `APP_SELBOX_CHOICELIST` (1) | VEHICLE DEV ONLY — **dead** | Development choice list (dead page). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | none | nothing: unreachable (dead pages: §3). |
| `AGN_UNIQUE_SELBOX_FILTER_SCROLL_BOX` (1) | VEHICLE DEV ONLY — **dead** | Development filter (dead page). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | none | nothing: unreachable (dead pages: §3). |
| `APP_UNIQUE_SELBOX_VEHICLEFILELIST` (1), `APP_SELBOX_VEHICLELIST` (3) | FIRST_TIME_VEHICLE_PAGE_LISTBOX, PROFILE ADD PAGE 3, PROFILE ADD PAGE 4, VEHICLE_PAGE — **solo** | Cars of the team (two columns, +0x5C `sub_4D24D0`, press `sub_4C80E0`). | H | handled (own code): apps.c list_kind=LIST_VEHICLES (draw_list/list_click); apps.c list_kind=LIST_VEHICLE_FILES (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_TOGGLESHOWONLYOWNED` (2) | VEHICLE_PAGE — **solo** | Switch Show Owned / Show All (+0x9C `sub_4CCEC0`), captions `Caption2` on / `Caption3` off (+0xA4 `sub_4FD9D0`, shared by four toggle classes), translated when drawn (real game, 21 November 2026). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_SELBOX_UPGRADETREELIST` (1) | VEHICLE_PAGE_PARTS — **solo** | Tree of the upgrades ("CLASS PACKAGES" apart) (spec_menus_avant_piste §4.5). | H | handled (own code): apps.c list_kind=LIST_UPGRADES (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_SELBOX_UPGRADEDESCRIPTION` (1) | VEHICLE_PAGE_PARTS — **solo** | Description of the upgrade (`sub_4CC710`). | H | handled (own code): apps.c list_kind=LIST_DESC_UPGRADE (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_TOREALTIME` (8) | MPHOSTCHAT, MP_HOST_CHAT_EXPANDED, [ADVANCED GARAGE LAYER], [BASIC GARAGE LAYER] (+4) — **solo** | RACE / DRIVE (`sub_4C1860`, hidden by `sub_4D8370`) (spec_menus_seance_options §2.6). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_BACKTOMAIN` (6) | [ADVANCED GARAGE LAYER], [BASIC GARAGE LAYER], [CONTROLS_IN_GAME], [MPCLIENT] (+2) — **solo** | Release `sub_4DDB30` by identifier: EXIT (0x73) → `EXIT GAME`, or quit on this page; LEAVE TRACK (0x74) → leaving the track, `CAREER_PAGE_ONE` in a championship; +0xB0 `sub_4C4FB0` (spec_menus_seance_options §2.6, spec_menus_avant_piste §2.1). | H | handled (own code): main.c class_click -> apps_button | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GARAGE_FRSLOWBUMP` (1), `APP_SPINBOX_GARAGE_RRRIDEHEIGHT` (1), `APP_SPINBOX_GARAGE_RRCAMBER` (1), `APP_SPINBOX_GARAGE_RRPACKERS` (1), `APP_SPINBOX_GARAGE_RRPRESSURE` (1), `APP_SPINBOX_GARAGE_RRSPRING` (1), `APP_SPINBOX_GARAGE_RRSLOWBUMP` (1), `APP_SPINBOX_GARAGE_RRSLOWREBOUND` (1), `APP_SPINBOX_GARAGE_RRFASTBUMP` (1), `APP_SPINBOX_GARAGE_RRFASTREBOUND` (1), `APP_SPINBOX_GARAGE_FRSPRING` (1), `APP_SPINBOX_GARAGE_FRPACKERS` (1), `APP_SPINBOX_GARAGE_FRRIDEHEIGHT` (1), `APP_SPINBOX_GARAGE_FRPRESSURE` (1), `APP_SPINBOX_GARAGE_FRCAMBER` (1), `APP_SPINBOX_GARAGE_FRFASTBUMP` (1), `APP_SPINBOX_GARAGE_FRFASTREBOUND` (1), `APP_SPINBOX_GARAGE_FRSLOWREBOUND` (1), `APP_SPINBOX_GARAGE_RLSLOWBUMP` (1), `APP_SPINBOX_GARAGE_RLFASTBUMP` (1), `APP_SPINBOX_GARAGE_FLSLOWBUMP` (1), `APP_SPINBOX_GARAGE_FLFASTBUMP` (1), `APP_SPINBOX_GARAGE_RLSLOWREBOUND` (1), `APP_SPINBOX_GARAGE_FLSLOWREBOUND` (1), `APP_SPINBOX_GARAGE_RLFASTREBOUND` (1), `APP_SPINBOX_GARAGE_FLFASTREBOUND` (1), `APP_SPINBOX_GARAGE_RLCAMBER` (1), `APP_SPINBOX_GARAGE_RLPRESSURE` (1), `APP_SPINBOX_GARAGE_RLSPRING` (1), `APP_SPINBOX_GARAGE_RLPACKERS` (1), `APP_SPINBOX_GARAGE_RLRIDEHEIGHT` (1), `APP_SPINBOX_GARAGE_FLCAMBER` (1), `APP_SPINBOX_GARAGE_FLPRESSURE` (1), `APP_SPINBOX_GARAGE_FLRIDEHEIGHT` (1), `APP_SPINBOX_GARAGE_FLPACKERS` (1), `APP_SPINBOX_GARAGE_FLSPRING` (1), `APP_SPINBOX_GARAGE_FRONTANTISWAY` (1), `APP_SPINBOX_GARAGE_REARANTISWAY` (1), `APP_SPINBOX_GARAGE_FRBRAKEDISC` (1), `APP_SPINBOX_GARAGE_RIGHTTRACKBAR` (1), `APP_SPINBOX_GARAGE_RRBRAKEDISC` (1), `APP_SPINBOX_GARAGE_RIGHTCASTER` (1), `APP_SPINBOX_GARAGE_RIGHTFENDERFLARE` (1), `APP_SPINBOX_GARAGE_FRONT3RDSPRING` (1), `APP_SPINBOX_GARAGE_FRONT3RDSLOWBUMP` (1), `APP_SPINBOX_GARAGE_FRONT3RDSLOWREBOUND` (1), `APP_SPINBOX_GARAGE_FRONT3RDFASTBUMP` (1), `APP_SPINBOX_GARAGE_FRONT3RDFASTREBOUND` (1), `APP_SPINBOX_GARAGE_FRONT3RDPACKERS` (1), `APP_SPINBOX_GARAGE_LEFTCASTER` (1), `APP_SPINBOX_GARAGE_LEFTTRACKBAR` (1), `APP_SPINBOX_GARAGE_REAR3RDPACKERS` (1), `APP_SPINBOX_GARAGE_REAR3RDSPRING` (1), `APP_SPINBOX_GARAGE_REAR3RDSLOWBUMP` (1), `APP_SPINBOX_GARAGE_REAR3RDFASTBUMP` (1), `APP_SPINBOX_GARAGE_REAR3RDSLOWREBOUND` (1), `APP_SPINBOX_GARAGE_REAR3RDFASTREBOUND` (1), `APP_SPINBOX_GARAGE_FRONTTOEIN` (1), `APP_SPINBOX_GARAGE_REARTOEIN` (1), `APP_SPINBOX_GARAGE_TORQUESPLIT` (1), `APP_SPINBOX_GARAGE_FLBRAKEDISC` (1), `APP_SPINBOX_GARAGE_RLBRAKEDISC` (1), `APP_SPINBOX_GARAGE_LEFTFENDERFLARE` (1), `APP_SPINBOX_GARAGE_DIFFPUMP` (1), `APP_SPINBOX_GARAGE_WEIGHTDISTRIB` (1), `APP_SPINBOX_GARAGE_REARWING` (1), `APP_SPINBOX_GARAGE_STEERLOCK` (1), `APP_SPINBOX_GARAGE_BRAKEPRESSURE` (1), `APP_SPINBOX_GARAGE_BRAKEBALANCE` (1), `APP_SPINBOX_GARAGE_FRONTWING` (1), `APP_SPINBOX_GARAGE_GEARONE` (1), `APP_SPINBOX_GARAGE_GEARTWO` (1), `APP_SPINBOX_GARAGE_GEARTHREE` (1), `APP_SPINBOX_GARAGE_GEARFOUR` (1), `APP_SPINBOX_GARAGE_GEARFIVE` (1), `APP_SPINBOX_GARAGE_GEARSIX` (1), `APP_SPINBOX_GARAGE_GEARSEVEN` (1), `APP_SPINBOX_GARAGE_GEARFINAL` (1), `APP_SPINBOX_GARAGE_GEARREVERSE` (1), `APP_SPINBOX_GARAGE_DIFFPRELOAD` (1), `APP_SPINBOX_GARAGE_DIFFCOAST` (1), `APP_SPINBOX_GARAGE_DIFFPOWER` (1), `APP_SPINBOX_GARAGE_HANDBRAKEPRESSURE` (1), `APP_SPINBOX_GARAGE_WEIGHTLATERAL` (1), `APP_SPINBOX_GARAGE_WEIGHTWEDGE` (1), `APP_SPINBOX_GARAGE_ENGINEMAP` (1), `APP_SPINBOX_GARAGE_ENGINEBRAKEMAP` (1), `APP_SPINBOX_GARAGE_REVLIMITER` (1), `APP_SPINBOX_GARAGE_RADIATOR` (1), `APP_SPINBOX_GARAGE_BRAKEDUCTS` (1), `APP_SPINBOX_GARAGE_REARTIRECOMPOUND` (1), `APP_SPINBOX_GARAGE_FRONTTIRECOMPOUND` (1), `APP_SPINBOX_GARAGE_NUMPITSTOPS` (1), `APP_SPINBOX_GARAGE_FUELLEVEL` (1), `APP_SPINBOX_GARAGE_PITSTOPTHREE` (1), `APP_SPINBOX_GARAGE_PITSTOPTWO` (1), `APP_SPINBOX_GARAGE_PITSTOPONE` (1) | ADVANCED PAGE 6 (DAMPERS), ADVANCEDGARAGEPAGE1, ADVANCEDGARAGEPAGE5, BASIC GARAGE SETUPS — **solo** | Spinner of the garage (step `sub_4D6600`, text `sub_4D65E0` / `sub_4D6750`) (spec_garage_moniteur). | H | handled (own code): garage.c garage_spin_text/step | none noted here | nothing: ported (related notes). |
| `APP_SPINBOX_GARAGE_SYMMETRIC` (1) | ADVANCED PAGE 6 (DAMPERS) — **solo** | SYMMETRIC of the garage. | H | handled (own code): garage.c garage_spin_text/step | none noted here | nothing: ported (related notes). |
| `APP_TEXTVALUE_GARAGEFLTIRETEMPS` (1), `APP_TEXTVALUE_GARAGEFRTIRETEMPS` (1), `APP_TEXTVALUE_GARAGERLTIRETEMPS` (1), `APP_TEXTVALUE_GARAGERRTIRETEMPS` (1), `APP_TEXTVALUE_GARAGEFLTIREPRESSURE` (1), `APP_TEXTVALUE_GARAGEFRTIREPRESSURE` (1), `APP_TEXTVALUE_GARAGERLTIREPRESSURE` (1), `APP_TEXTVALUE_GARAGERRTIREPRESSURE` (1) | ADVANCED PAGE 6 (DAMPERS) — **solo** | Temperatures and pressures recorded (`sub_4D6770`) (spec_garage_moniteur §5.8). | H | handled (own code): garage.c garage_text | none noted here | nothing: ported (related notes). |
| `APP_SLIDER_GARAGE_BASICGEARING` (1), `APP_SLIDER_GARAGE_BASICRIDE` (1), `APP_SLIDER_GARAGE_BASICBALANCE` (1), `APP_SLIDER_GARAGE_BASICDOWNFORCE` (1) | ADVANCED PAGE 7 GARAGE — **solo** | BASIC sliders of the garage (spec_garage_moniteur §4). | H | handled (own code): garage.c garage_slider_* | none noted here | nothing: ported (related notes). |
| `APP_TEXTVALUE_GARAGETOPSPEEDHEADER` (1), `APP_TEXTVALUE_GARAGECORNERINGHEADER` (1), `APP_TEXTVALUE_GARAGEACCELHEADER` (1) | ADVANCED PAGE 7 GARAGE — **solo** | Headers of the estimates. | H | handled (own code): garage.c garage_text | none noted here | nothing: ported (related notes). |
| `APP_TEXTVALUE_GARAGETOPSPEED` (1), `APP_TEXTVALUE_GARAGECORNERING` (1), `APP_TEXTVALUE_GARAGEACCELERATION` (1) | ADVANCED PAGE 7 GARAGE — **solo** | Estimates of the garage (`sub_4C9280`) (spec_garage_moniteur §5.5). | H | handled (own code): garage.c garage_text | none noted here | nothing: ported (related notes). |
| `APP_PICTURE_GEARRATIOS` (1) | ADVANCEDGARAGEPAGE5 — **solo** | Graph of the ratios (`sub_4DE920`) (spec_garage_moniteur §5.7). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_GARAGE_TODELETESETUP` (1) | BASIC GARAGE SETUPS — **solo** | Delete of the setups, hidden without a choice (`sub_4C2EB0`); receives a drag-and-dropped setup (+0x70 `sub_4D0010`). | H (hiding), M (drop) | handled (own code): apps.c apps_widget_state | The drag and drop of a setup (the PC's mouse) does not exist in the port (the rest: ported). | T8 (research, then garage.c / main.c). |
| `APP_BUTTON_GARAGE_LOADSETUP` (1) | BASIC GARAGE SETUPS — **solo** | Load (`sub_4CF930`, greyed `sub_4C2A70`); also receives a **drag-and-dropped** setup (+0x6C `sub_4C2E60`, +0x70 `sub_4CF9B0`). | H (Load), M (drop) | handled (own code): apps.c apps_draw/apps_click | The drag and drop of a setup (the PC's mouse) does not exist in the port (the rest: ported). | T8 (research, then garage.c / main.c). |
| `APP_BUTTON_GARAGE_SETSETUPASDEFAULT` (1) | BASIC GARAGE SETUPS — **solo** | Assign (`sub_4D0180`); receives a drag-and-dropped setup (+0x70 `sub_4D01F0`). | H (Assign), M (drop) | handled (own code): apps.c apps_draw/apps_click | The drag and drop of a setup (the PC's mouse) does not exist in the port (the rest: ported). | T8 (research, then garage.c / main.c). |
| `APP_BUTTON_GARAGE_LOADFACTORYDEFAULTS` (1) | BASIC GARAGE SETUPS — **solo** | Defaults (`sub_4CF8B0`: "Factory Defaults Loaded"), greyed outside free setup (`sub_4C2A50`) (spec_garage_moniteur §6.6). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_UNIQUE_SELBOX_GARAGESETTINGSFOLDERLIST` (1) | BASIC GARAGE SETUPS — **solo** | Folders of setups (pictures `G_Folder0000/0100.bmp`); a setup dropped on a folder is **copied** into it (+0x70 `sub_4CFD90`). | H (list), M (drop) | handled (own code): apps.c list_kind=LIST_SETUP_FOLDERS (draw_list/list_click) | The drag and drop of a setup (the PC's mouse) does not exist in the port (the rest: ported). | T8 (research, then garage.c / main.c). |
| `APP_UNIQUE_SELBOX_GARAGESETTINGSFOLDERCONTENTDISPLAY` (1) | BASIC GARAGE SETUPS — **solo** | Setups of the chosen folder (`UpgradeSetting`, `VehicleClassSetting`, "[c]"); dragging a line (+0x3C, +0x60). | H (list), M (drag) | handled (own code): apps.c list_kind=LIST_SETUP_FILES (draw_list/list_click) | The drag and drop of a setup (the PC's mouse) does not exist in the port (the rest: ported). | T8 (research, then garage.c / main.c). |
| `APP_TOGGLERELEVANTSETUPS` (1) | BASIC GARAGE SETUPS — **solo** | Switch "Relevant Setups Only". | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_TEXTVALUE_CURRENTVEHICLESETUP` (7) | BASIC GARAGE SETUPS, MONITOR MAXIMIZED, MONITOR MAXIMIZED IRC, MP CLIENT GRID MONITOR (+3) — **solo** | "Current:" of the setup (`sub_4C9C80`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_TEXTVALUE_FAVORITEGARAGESETUP` (1) | BASIC GARAGE SETUPS — **solo** | "Default:" + assigned setup or `<Factory Defaults>`. | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_GARAGE_NAVIGATETOMONITOR` (1) | GARAGE_CONFIRM_LOSS CHANGES — **dead** | ACCEPT of `GARAGE_CONFIRM_LOSS CHANGES` (`sub_4C2EF0` → monitor). | H | handled (own code): main.c class_click (monitor_button) | none | nothing: unreachable (dead pages: §3). |
| `APP_PICTURE_REPLAYDISPLAY` (21) | CHAT_EXPANDED, HOST_CIRCUIT_SELECT, HOST_CIRCUIT_SELECT_IRC, MONITOR MAXIMIZED (+17) — **solo** | Picture of the view (`MAINVIEW`, +0x30 `sub_4C8510`); Enter → `REPLAY_FULLSCREEN` (+0xA4 `sub_4D26F0`) (spec_menus_seance_options §2.4). | H | handled (own code): main.c draw_gizmo -> race_draw | none noted here | nothing: ported (related notes). |
| `APP_TOGGLEAUTOSCROLLCHATBOX` (9) | HOST_CIRCUIT_SELECT, MONITOR MAXIMIZED, MONITORPAGE, MP CLIENT GRID MONITOR (+5) — **solo** | Switch of the automatic scrolling of the chat. | H | hidden: nav.c network_class | Hidden by the port (`nav.c`); in the game without a network: empty frames, input without a recipient. | nothing: network chat not applicable (documented choice, spec_menus_seance_options §2.2). |
| `APP_SELBOX_MULTIPLAYERCHAT` (9) | HOST_CIRCUIT_SELECT, MONITOR MAXIMIZED, MONITORPAGE, MP CLIENT GRID MONITOR (+5) — **solo** | Window of the chat of the network session. | H | hidden: nav.c network_class | Hidden by the port (`nav.c`); in the game without a network: empty frames, input without a recipient. | nothing: network chat not applicable (documented choice, spec_menus_seance_options §2.2). |
| `APP_TEXTVALUE_INSTANTREPLAYSTATUS` (17) | HOST_CIRCUIT_SELECT, HOST_CIRCUIT_SELECT_IRC, MONITOR MAXIMIZED, MONITOR MAXIMIZED IRC (+13) — **solo** | "*LIVE*" / "Tape Delay: n s" (`sub_4C96A0`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_REPLAYCHANGEVEHICLE` (18) | HOST_CIRCUIT_SELECT, HOST_CIRCUIT_SELECT_IRC, MONITOR MAXIMIZED, MONITOR MAXIMIZED IRC (+14) — **solo** | Release `sub_4C2F30` by identifier: 0xC1 (Minimize) toggles the byte `byte_AB9180` and returns 0 (the `Do_Page` follow); 0xC2 (ChangeVehicle) next car for the camera (`sub_43B870(1)`: next index, in a loop, in the list of the watchable cars, `sub_43B800`) and returns −1. Fade-in: +0x5C resets a timer to 0 at the display, +0xB0 advances it by the frame's time, +0x74 gives the colours (alpha 170 and 68, reached in 0.88 s according to (t ÷ 0.88)²). | H (fade: M on what is tinted) | picture + OSC actions, partly pressable: main.c class_click -> apps_button | **Not pressable** (same cause): "Viewing:" does not change the car. Fade-in missing. | T1 (main.c); fade: T5. |
| `APP_TEXTVALUE_REPLAYCURRENTDRIVER` (20) | HOST_CIRCUIT_SELECT, HOST_CIRCUIT_SELECT_IRC, MONITOR MAXIMIZED, MONITOR MAXIMIZED IRC (+16) — **solo** | Texts of the replay by identifier (`sub_4E06B0`), car = the one the camera follows (empty slot → empty text): CurrentDriver "(place) name" (place = rank in the race, the name alone if ≤ 0, "---" without a car); Speed "%d kph" if the unit is km/h, otherwise "%d mph" (× 2.236936); RPM "%d RPM" (rad/s × 9.549297); Gear "Gear: %c"; LapNumber "Lap %d" or "Lap N/A"; LapTime and SectorTime "m:ss / m:ss.mmm" (empty if a value < 0); SectorNumber "Sector %d" (0 → 3) or "Sector N/A"; UpgradeCode "%02x%02x%02x%02x %02x%02x%02x%02x". | H | handled (own code): apps.c apps_draw/apps_click | Number: the port writes "(ai + 2) name"; the game "(place in the race) name", the name alone if the place ≤ 0, "---" without a car. | T2 (apps.c). |
| `APP_TEXTVALUE_WEATHERAMBIENTHEADER` (6) | MONITOR MAXIMIZED, MONITOR MAXIMIZED IRC, MP CLIENT GRID MONITOR, MP CLIENT GRID MONITOR IRC (+2) — **solo** | "Ambient Temperature:" translated (`sub_4C9030`). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | None: the caption of the OSC is the game's English string. | nothing: the port already does the same (without translation, as everywhere). |
| `APP_TEXTVALUE_WEATHERTRACKHEADER` (6) | MONITOR MAXIMIZED, MONITOR MAXIMIZED IRC, MP CLIENT GRID MONITOR, MP CLIENT GRID MONITOR IRC (+2) — **solo** | "Track Temperature:" translated (`sub_4C91A0`). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | None: the caption of the OSC is the game's English string. | nothing: the port already does the same (without translation, as everywhere). |
| `APP_TEXTVALUE_WEATHERPROJECTED` (6), `APP_TEXTVALUE_WEATHERCURRENT` (6) | MONITOR MAXIMIZED, MONITOR MAXIMIZED IRC, MP CLIENT GRID MONITOR, MP CLIENT GRID MONITOR IRC (+2) — **solo** | Forecast / current weather ("Sunny", "Overcast", "Raining", "Monsoon") (spec_meteo §7.3). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_TEXTVALUE_WEATHERTRACKTEMP` (6) | MONITOR MAXIMIZED, MONITOR MAXIMIZED IRC, MP CLIENT GRID MONITOR, MP CLIENT GRID MONITOR IRC (+2) — **solo** | Temperature of the track (+ "Wet Compound" as the case may be). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_TEXTVALUE_WEATHERAMBIENTTEMP` (6) | MONITOR MAXIMIZED, MONITOR MAXIMIZED IRC, MP CLIENT GRID MONITOR, MP CLIENT GRID MONITOR IRC (+2) — **solo** | Temperature of the air "%d %s" (C. or F.). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_MULTIPLAYER_RESTART_RACE` (4), `APP_BUTTON_MULTIPLAYER_RESTART_EVENT` (4) | MONITOR MAXIMIZED, MONITOR MAXIMIZED IRC, MP HOST GRID MONITOR, MP HOST GRID MONITOR IRC — **solo** | Restart Race / Restart Weekend (`sub_4C21D0`, visibility `sub_4C2260`) (spec_menus_seance_options §2.6). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_UNIGUE_SELBOX_MONITORMAX_IRC_CHAT` (1) | MONITOR MAXIMIZED IRC — **solo** | Window of the IRC room. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | IRC page hidden by the port (its LOBBY CHAT button is hidden). | nothing: IRC room (network); see §4. |
| `APP_BUTTON_FINISHSESSION` (4) | MONITORPAGE, MONITORPAGEIRC, MPHOSTGRID, MPHOSTGRIDIRC — **solo** | FINISH SESSION (`sub_4C1AE0` simulation of the end, `sub_4D8A00` visibility) (spec_menus_seance_options §2.6). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_NEXTSESSION` (4) | MONITORPAGE, MONITORPAGEIRC, MPHOSTGRID, MPHOSTGRIDIRC — **solo** | NEXT SESSION (`sub_4E3D10`, `sub_4E3D20`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_TEXTVALUE_CURRENTSESSION` (8) | MONITORPAGE, MONITORPAGEIRC, MPCLIENT TRACK MAP, MPCLIENTGRID (+4) — **solo** | Name of the session (`sub_4C94A0`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_TEXTVALUE_CURRENTSESSIONTIME` (7) | MONITORPAGE, MONITORPAGEIRC, MPCLIENTGRID, MPCLIENTGRIDIRC (+3) — **solo** | Session time (`sub_4C9790`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_UNIQUE_SELBOX_RACEGRID` (1) | MONITORPAGE — **solo** | Standings (`sub_4E3AA0`, "Loading Grid..."); right button on a line: lap times of the driver (`sub_4C1130`) (spec_menus_seance_options §2.8). | H | handled (own code): apps.c list_kind=LIST_RACEGRID (draw_list/list_click) | none noted here | nothing: ported (related notes). |
| `APP_TEXTVALUE_GRIDHEADINGTEAM` (7) | MONITORPAGE, MONITORPAGEIRC, MPCLIENTGRID, MPCLIENTGRIDIRC (+3) — **solo** | "TEAM" / "SECTORS" (`sub_4CA710`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_MULTIPLAYER_KICK` (4) | MONITORPAGE, MONITORPAGEIRC, MPHOSTGRID, MPHOSTGRIDIRC — **solo** | Boot (`sub_4D8BF0`, `sub_4D8DB0`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_MULTIPLAYER_ADDAI` (4) | MONITORPAGE, MONITORPAGEIRC, MPHOSTGRID, MPHOSTGRIDIRC — **solo** | Add AI (`sub_4D8E70`, `sub_4D9110`; +0x5C reads `Max Opponents`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_UNIQUE_SELBOX_MULTIPLAYER_MONITORCHAT` (1) | MONITORPAGEIRC — **solo** | Window of the IRC room. | H | hidden: nav.c network_class | Hidden by the port (`nav.c`); in the game without a network: empty frames, input without a recipient. | nothing: network chat not applicable (documented choice, spec_menus_seance_options §2.2). |
| `APP_UNIQUE_SELBOX_RACEGRID_MONITOR_IRC` (1) | MONITORPAGEIRC — **solo** | Standings (`sub_4E3AA0`, "Loading Grid..."); right button on a line: lap times of the driver (`sub_4C1130`) (spec_menus_seance_options §2.8). | H | hidden: nav.c network_class | Hidden by the port (`nav.c`); in the game without a network: empty frames, input without a recipient. | nothing: network chat not applicable (documented choice, spec_menus_seance_options §2.2). |
| `APP_UNIQUE_SELBOX_POSTRACEGRID` (1) | POST RACE MONITOR — **dead** | Standings (`sub_4E3AA0`, "Loading Grid..."); right button on a line: lap times of the driver (`sub_4C1130`) (spec_menus_seance_options §2.8). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | none | nothing: unreachable (dead pages: §3). |
| `APP_BUTTON_POSTRACENAVIGATION` (1) | POST RACE MONITOR — **dead** | Post-race ACCEPT (`sub_4D91B0`): `CH_POSTRACEDRIVERSTANDINGS` in a championship, otherwise leaving to `MAIN MENU` (spec_menus_seance_options §2.5). | H | picture + OSC actions: main.c draw_gizmo (picture + caption) + run_actions | none | nothing: unreachable (dead pages: §3). |
| `APP_BUTTON_MULTIPLAYER_VOTE_NO` (13), `APP_BUTTON_MULTIPLAYER_VOTE_YES` (13), `APP_BUTTON_MULTIPLAYER_CALL_VOTE_SESSION` (2), `APP_BUTTON_MULTIPLAYER_CALL_VOTE_EVENT` (2), `APP_BUTTON_MULTIPLAYER_CALL_VOTE_ADDAI` (1), `APP_BUTTON_MULTIPLAYER_CALL_VOTE_ADD5AI` (1), `APP_BUTTON_MULTIPLAYER_CALL_VOTE_KICK` (1), `APP_BUTTON_MULTIPLAYER_CALL_VOTE_BAN` (1), `APP_BUTTON_MULTIPLAYER_CALL_VOTE_RESTART_EVENT` (1), `APP_BUTTON_MULTIPLAYER_CALL_VOTE_RESTART_RACE` (1) | HOST_CIRCUIT_SELECT, HOST_CIRCUIT_SELECT_IRC, MP CLIENT GRID MONITOR, MP CLIENT GRID MONITOR IRC (+10) — **mp-offline** | Votes of the server (`/callvote …`, yes / no), visible during a vote (`sub_4C2980`). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_UNIGUE_SELBOX_CLIENTMONITOR_IRC_CHAT` (1), `APP_UNIGUE_SELBOX_CLIENTSETTINGS_IRC_CHAT` (1), `APP_UNIGUE_SELBOX_CLIENTGRID_IRC_CHAT` (1) | MP CLIENT GRID MONITOR IRC, MP CLIENT SETTINGS VIEW IRC, MPCLIENTGRIDIRC — **mp-network** | Window of the IRC room. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: requires a connection to a server (§4). |
| `APP_TEXTVALUE_MPSETTING_MECHANICALFAILURES` (2), `APP_TEXTVALUE_MPSETTING_RACELENGTH` (2), `APP_TEXTVALUE_MPSETTING_RACESTARTTIME` (2), `APP_TEXTVALUE_MPSETTING_RACETIMESCALE` (2), `APP_TEXTVALUE_MPSETTING_RACESTARTTYPE` (2), `APP_TEXTVALUE_MPSETTING_DATARATE` (2), `APP_TEXTVALUE_MPSETTING_WEATHERCONDITION` (2), `APP_TEXTVALUE_MPSETTING_FLAGRULES` (2), `APP_TEXTVALUE_MPSETTING_TYREWEAR` (2), `APP_TEXTVALUE_MPSETTING_DAMAGEMULTIPLIER` (2), `APP_TEXTVALUE_MPSETTING_FUELUSAGE` (2), `APP_TEXTVALUE_MPSETTING_SPINASSIST` (2), `APP_TEXTVALUE_MPSETTING_SHIFTINGASSIST` (2), `APP_TEXTVALUE_MPSETTING_PITLANEASSIST` (2), `APP_TEXTVALUE_MPSETTING_OPPOSITELOCKASSIST` (2), `APP_TEXTVALUE_MPSETTING_THROTTLEASSIST` (2), `APP_TEXTVALUE_MPSETTING_CLUTCHASSIST` (2), `APP_TEXTVALUE_MPSETTING_ANTILOCKASSIST` (2), `APP_TEXTVALUE_MPSETTING_INVULNERABILITY` (2), `APP_TEXTVALUE_MPSETTING_STABILITYASSIST` (2), `APP_TEXTVALUE_MPSETTING_BRAKINGPOINTASSIST` (2), `APP_TEXTVALUE_MPSETTING_STEERINGASSIST` (2) | MP CLIENT SETTINGS VIEW, MP CLIENT SETTINGS VIEW IRC — **mp-network** | (client) settings of the server, one line per identifier (`sub_4E0DB0`: "Allowed", "Disallowed"…). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: requires a connection to a server (§4). |
| `APP_UNIQUE_SELBOX_CLIENTRACEGRID` (1), `APP_UNIQUE_SELBOX_CLIENTRACEGRID_IRC` (1) | MPCLIENTGRID, MPCLIENTGRIDIRC — **mp-network** | Standings (`sub_4E3AA0`, "Loading Grid..."); right button on a line: lap times of the driver (`sub_4C1130`) (spec_menus_seance_options §2.8). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: requires a connection to a server (§4). |
| `APP_TEXTVALUE_TRACKSTATS` (1) | HOST CIRCUIT SELECT TRACK INFO — **dead** | Statistics of the circuit (dead page). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | none | nothing: unreachable (dead pages: §3). |
| `APP_SELBOX_TRACKLIST` (2) | HOST_CIRCUIT_SELECT, HOST_CIRCUIT_SELECT_IRC — **mp-offline** | (host) filtered circuits (`Track Filter`). | H | handled (own code): apps.c list_kind=LIST_TRACKS (draw_list/list_click) | none in single player | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_GOTOMULTIPLAYERENACTQUALPOSITIONS` (2), `APP_BUTTON_MULTIPLAYERENACTQUALPOSITIONS` (1) | MP HOST GRID MONITOR, MP HOST GRID MONITOR IRC, MP HOST MODIFY QUALIFICATION ORDER — **mp-offline** | (host) open / apply the modified qualifying order (`sub_4C3480`, `sub_4C3430`). | H | picture + OSC actions: main.c draw_gizmo (picture + caption) + run_actions | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_UNIQUE_SELBOX_HOSTRACEGRID` (1), `APP_UNIQUE_SELBOX_HOSTRACEGRID_IRC` (1) | MPHOSTGRID, MPHOSTGRIDIRC — **mp-offline** | Standings (`sub_4E3AA0`, "Loading Grid..."); right button on a line: lap times of the driver (`sub_4C1130`) (spec_menus_seance_options §2.8). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_TEXTVALUE_MP_JOIN_FAILURE_MESSAGE` (2) | AUTOJOIN FAILURE PAGE, JOIN FAILURE PAGE — **mp-offline** | Message of the connection failure. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_TEXTVALUE_MP_JOIN_STATUS` (1) | AUTOJOIN WAIT PAGE — **mp-network** | State of the connection (auto-join). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: requires a connection to a server (§4). |
| `APP_BUTTON_MULTIPLAYER_ADDSERVER` (1) | MULTIPLAYER ADD SERVER — **mp-offline** | Add a server by address (`MatcherAddServer`). | H | picture + OSC actions: main.c draw_gizmo (picture + caption) + run_actions | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_GARAGE_DELETESETUP` (1) | DELETE GARAGE SETUP — **solo** | Accept of `DELETE GARAGE SETUP` (`sub_4D00A0`). | H | handled (own code): main.c class_click -> apps_button | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_DELETEREPLAY` (1) | DELETE REPLAY — **solo** | Accept of `DELETE REPLAY` (`sub_4CF660`). | H | handled (own code): main.c class_click -> apps_button | none noted here | nothing: ported (related notes). |
| `GENERIC_BOUNCER` (4) | DEMO_PAGE, NO_OPPONENTS, NO_PLAYER_CARS_PAGE, UNSUPPORTED_FEATURE — **solo** | Area: the press executes its `Click` actions (`Do_Last_Page`) (spec_pc_video §9.8.7). | H | handled (own code): main.c hit_box | none noted here | nothing: ported (related notes). |
| `GENERIC_BINKANIMATION` (1) | DEMO_PAGE — **demo** | Bink video of the caption (`demobink.bik`), demo's page only. | H | handled (own code): movie.c movie_widget_draw | none | nothing: trial version only. |
| `APP_BUTTON_GARAGE_SAVESETUPCONFIRMATION` (1) | GARAGE_SAVE_FILE_OVERWRITE_CONFIRMATION — **solo** | Accept of the overwrite (`sub_4CFFD0`). | H | handled (own code): main.c class_click -> apps_button | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_GARAGE_SAVESETUP` (1) | GARAGE_SAVE_FILE_TEXT_INPUT — **solo** | Accept of the save (`sub_4CFF50`), hidden without a name (`sub_4C2E20`) (spec_menus_seance_options §4.3). | H | handled (own code): main.c class_click -> apps_button | none noted here | nothing: ported (related notes). |
| `TEXTINPUT_GARAGE_SAVEFILE` (1) | GARAGE_SAVE_FILE_TEXT_INPUT — **solo** | Input of the setup's name (reference width: 19 "W"). | H | handled (own code): textinput.c + main.c draw_text_box | none noted here | nothing: ported (related notes). |
| `APP_SELBOX_MULTIPLAYER_QUALORDER_LEFTPANE` (1), `APP_SELBOX_MULTIPLAYER_QUALORDER_RIGHTPANE` (1) | MP HOST MODIFY QUALIFICATION ORDER — **mp-offline** | (host) two panes of the qualifying order, double click to move a driver from one pane to the other (`sub_4CEAD0`). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `TEXTINPUT_QUICKCHAT_02` (1), `TEXTINPUT_QUICKCHAT_03` (1), `TEXTINPUT_QUICKCHAT_04` (1), `TEXTINPUT_QUICKCHAT_05` (1), `TEXTINPUT_QUICKCHAT_06` (1), `TEXTINPUT_QUICKCHAT_01` (1) | MULTIPLAYER_QUICKCHAT — **solo** | Entry box (spec_pc_video §9.8.14); update by identifier (+0xB0 `sub_4C3BB0`). | H | handled (own code): textinput.c + main.c draw_text_box | Page `MULTIPLAYER_QUICKCHAT` hidden by the port (its button "Quick Chat" of `CONTROLS_MAPPING` is hidden); the game opens it offline. | T9 (optional). |
| `APP_BUTTON_ADDCONTROLLER` (1) | NAME CONTROLLER — **solo** | Ok of NAME CONTROLLER (`sub_4CEEB0`), hidden without a name (`sub_4C15A0`). | H | handled (own code): main.c class_click -> apps_button | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_ADDPROFILE` (2), `APP_UNIQUE_BUTTON_ADDPROFILE` (1) | FIRST_PROFILE_PAGE, POPUP_ADDPROFILE_FORCED, PROFILE ADD — **solo** | Accept of the profile (`sub_4EB2B0`), greyed as long as the name is empty (`sub_4C1810`) (spec_menus_avant_piste §3.2). | H | handled (own code): main.c class_click -> apps_button | none noted here | nothing: ported (related notes). |
| `APP_TEXTVALUE_CONTROLCONFIGQUERY` (1), `APP_TEXTVALUE_CONTROLCONFIGQUERYTWO` (1) | POPUP_CONTROL_SET — **solo** | Texts of `POPUP_CONTROL_SET` (`sub_4E0640`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_RF_SAVEAS_BUTTON` (1) | REPLAY_SAVE_OVERWRITE_CONFIRMATION — **solo** | Save of "Save As" (`sub_50C950`): name typed + `.Vcr` in the folder of the replays; file missing → block of the studio written into this file (`sub_44C470(name)`), "modified" flag (`byte_AEDFD4`) at 0, name emptied, `REPLAY STUDIO PAGE`; present → `REPLAY OVERWRITE CONFIRM`. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | Missing (the port writes no studio block). | T7 (studio). |
| `APP_RF_SAVEAS_TEXT` (1) | REPLAY_SAVE_OVERWRITE_CONFIRMATION — **solo** | Name of the "Save As": at the display (+0x5C `sub_50CB10`) the name of the loaded replay without `.Vcr`; +0xA0 empties the box (251 characters, reference width 30 "W"). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | Missing (the port writes no studio block). | T7 (studio). |
| `APP_RF_PROGRESSBAR_AUDIO` (1) | RF PROGRESS BAR — **solo** | Audio progress bar of the export. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | Hidden / never opened by the port. | nothing on the Vita (AVI export by the Windows plug-ins, spec_menus_seance_options §5.4); PC: outside this note. |
| `APP_RF_PROGRESSBAR_VIDEO` (1) | RF PROGRESS BAR — **solo** | Video progress bar of the export. | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | Hidden / never opened by the port. | nothing on the Vita (AVI export by the Windows plug-ins, spec_menus_seance_options §5.4); PC: outside this note. |
| `APP_BUTTON_MULTIPLAYER_BOOKMARK` (1) | VOTE_REMOTE_SERVER — **mp-offline** | Server bookmark. | H | picture + OSC actions: main.c draw_gizmo (picture + caption) + run_actions | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_BUTTON_MULTIPLAYER_SEND_SETUP` (1) | VOTE_REMOTE_SERVER — **mp-offline** | Send the setup to the server ("You sent a garage setup."). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | missing (multiplayer) | nothing: multiplayer page opened offline by the game, not by the port (§4). |
| `APP_RF_FULLDISPLAY` (1) | REPLAY STUDIO MAXIMIZED — **solo** | Full-frame replay of the enlarged studio (`MAINVIEW`). | H | handled (own code): main.c draw_gizmo -> race_draw | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_RF_NEXT` (2), `APP_BUTTON_RF_PREV` (2) | REPLAY STUDIO MAXIMIZED, REPLAY STUDIO PAGE — **solo** | Release `sub_50A990`: command of the studio by identifier (0x30A Play, 0x30B PlayBackward, 0x30C Pause, 0x30D FF, 0x30E RR, 0x30F next clip `sub_5459A0`, 0x310 previous clip `sub_545A60`, 0x311 SlowFwd, 0x312 SlowBack, 0x313 ToStart, 0x314 ToEnd), returns 0; +0xB0 `sub_50A900`: common offset `flt_AB9460` ±1 per frame according to the height of the pointer (threshold y = 400) and move of the button by as much (a sliding bar, M) (spec_replay §6.3). | H (sliding M) | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | Missing (frames only); no clip in the port. | T7 (studio). |
| `APP_BUTTON_REPLAYMINIMIZE` (3) | REPLAY STUDIO MAXIMIZED, REPLAY STUDIO PAGE, RPLAY STUDIO 2 — **solo** | Release `sub_4C2F30` by identifier: 0xC1 (Minimize) toggles the byte `byte_AB9180` and returns 0 (the `Do_Page` follow); 0xC2 (ChangeVehicle) next car for the camera (`sub_43B870(1)`: next index, in a loop, in the list of the watchable cars, `sub_43B800`) and returns −1. Fade-in: +0x5C resets a timer to 0 at the display, +0xB0 advances it by the frame's time, +0x74 gives the colours (alpha 170 and 68, reached in 0.88 s according to (t ÷ 0.88)²). | H (fade: M on what is tinted) | picture + OSC actions: main.c draw_gizmo (picture + caption) + run_actions | The toggled byte (`byte_AB9180`) is not followed (M: no visible effect noted). | nothing (M): the `Do_Page` does the switch of page. |
| `APP_BUTTON_RF_PLAYBACKWARD` (3), `APP_BUTTON_RF_TOEND` (3), `APP_BUTTON_RF_TOSTART` (3), `APP_BUTTON_RF_SLOWBACK` (3), `APP_BUTTON_RF_SLOWFWD` (3), `APP_BUTTON_RF_PAUSE` (3), `APP_BUTTON_RF_FF` (3), `APP_BUTTON_RF_PLAY` (3), `APP_BUTTON_RF_RR` (3) | REPLAY STUDIO MAXIMIZED, REPLAY STUDIO PAGE, RPLAY STUDIO 2 — **solo** | Release `sub_50A990`: command of the studio by identifier (0x30A Play, 0x30B PlayBackward, 0x30C Pause, 0x30D FF, 0x30E RR, 0x30F next clip `sub_5459A0`, 0x310 previous clip `sub_545A60`, 0x311 SlowFwd, 0x312 SlowBack, 0x313 ToStart, 0x314 ToEnd), returns 0; +0xB0 `sub_50A900`: common offset `flt_AB9460` ±1 per frame according to the height of the pointer (threshold y = 400) and move of the button by as much (a sliding bar, M) (spec_replay §6.3). | H (sliding M) | picture + OSC actions, partly pressable: main.c class_click -> apps_button | **Not pressable**: no OSC action, and `pressable()` (`main.c`) accepts only the gizmos with actions, `apps_owns` or entry boxes: `replay_button` is never called. Sliding of the bar missing (M). | T1 (main.c); sliding: T5. |
| `APP_TEXTVALUE_REPLAYSPEED` (3), `APP_TEXTVALUE_REPLAYRPM` (3), `APP_TEXTVALUE_REPLAYGEAR` (3) | REPLAY STUDIO MAXIMIZED, REPLAY STUDIO PAGE, RPLAY STUDIO 2 — **solo** | Texts of the replay by identifier (`sub_4E06B0`), car = the one the camera follows (empty slot → empty text): CurrentDriver "(place) name" (place = rank in the race, the name alone if ≤ 0, "---" without a car); Speed "%d kph" if the unit is km/h, otherwise "%d mph" (× 2.236936); RPM "%d RPM" (rad/s × 9.549297); Gear "Gear: %c"; LapNumber "Lap %d" or "Lap N/A"; LapTime and SectorTime "m:ss / m:ss.mmm" (empty if a value < 0); SectorNumber "Sector %d" (0 → 3) or "Sector N/A"; UpgradeCode "%02x%02x%02x%02x %02x%02x%02x%02x". | H | handled (own code): apps.c apps_draw/apps_click | Formats: the port always writes "%.0f KPH", "R/N/%d" without "Gear:"; the game follows `Speed Units` ("kph" / "mph", lower case) and prefixes "Gear:". | T2 (apps.c). |
| `APP_TEXTVALUE_REPLAYLAPNUMBER` (3), `APP_TEXTVALUE_REPLAYLAPTIME` (3), `APP_TEXTVALUE_REPLAYSECTORNUMBER` (2), `APP_TEXTVALUE_REPLAYSECTORTIME` (2), `APP_TEXTVALUE_REPLAYUPGRADECODE` (2) | REPLAY STUDIO MAXIMIZED, REPLAY STUDIO PAGE, RPLAY STUDIO 2 — **solo** | Texts of the replay by identifier (`sub_4E06B0`), car = the one the camera follows (empty slot → empty text): CurrentDriver "(place) name" (place = rank in the race, the name alone if ≤ 0, "---" without a car); Speed "%d kph" if the unit is km/h, otherwise "%d mph" (× 2.236936); RPM "%d RPM" (rad/s × 9.549297); Gear "Gear: %c"; LapNumber "Lap %d" or "Lap N/A"; LapTime and SectorTime "m:ss / m:ss.mmm" (empty if a value < 0); SectorNumber "Sector %d" (0 → 3) or "Sector N/A"; UpgradeCode "%02x%02x%02x%02x %02x%02x%02x%02x". | H | frame only: apps.c apps_owns (no branch of apps_draw) | In `apps_owns` but no branch of `apps_draw`: frame only, empty text. | T2 (apps.c). |
| `APP_PICTURE_RF_REPLAYDISPLAY_LOWQUALITY` (2) | REPLAY STUDIO PAGE, RPLAY STUDIO 2 — **solo** | View of the replay in the studio (+0x30 `sub_50C600`). | H | handled (own code): main.c draw_gizmo -> race_draw | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_RF_DELETE` (1) | REPLAY STUDIO PAGE — **solo** | Delete: same conditions and switch, deletion of the clip (`sub_545DE0`). | H (link), B | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | Missing (frames only). | T7 (studio). |
| `APP_BUTTON_RF_CUT` (1) | REPLAY STUDIO PAGE — **solo** | Split: without effect if the state of the studio (`sub_53F8C0`) is 2 or 3 (M: playback or export); otherwise the button's image switches (0↔1, 2↔3) and the current clip is cut at the playback position (`sub_545CF0`). | H (link), B (model of the clips) | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | Missing (frames only). | T7 (studio). |
| `APP_BUTTON_RF_COPY` (1) | REPLAY STUDIO PAGE — **solo** | Copy: same conditions and switch, copy of the clip (`sub_545D50`). | H (link), B | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | Missing (frames only). | T7 (studio). |
| `APP_BUTTON_RF_MOVEBACKWARD` (1) | REPLAY STUDIO PAGE — **solo** | Move Left: same conditions and switch (`sub_545FE0`). | H (link), B | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | Missing (frames only). | T7 (studio). |
| `APP_BUTTON_RF_MOVEFORWARD` (1) | REPLAY STUDIO PAGE — **solo** | Move Right: same conditions and switch (`sub_545EB0`). | H (link), B | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | Missing (frames only). | T7 (studio). |
| `APP_TEXT_RF_REPLAYTIME` (2) | REPLAY STUDIO PAGE, RPLAY STUDIO 2 — **solo** | "Current Time: %2d:%.2d" (`sub_50C480`). | H | handled (own code): apps.c apps_draw/apps_click | none noted here | nothing: ported (related notes). |
| `APP_BUTTON_RF_EXPORT` (2) | REPLAY STUDIO PAGE, RPLAY STUDIO 2 — **solo** | AVI video export (`sub_50ABE0` → `sub_545C80`, page `RF PROGRESS BAR`). | H | hidden: nav.c network_class | Hidden / never opened by the port. | nothing on the Vita (AVI export by the Windows plug-ins, spec_menus_seance_options §5.4); PC: outside this note. |
| `APP_RF_RESOULTION_SPINBOX` (2) | REPLAY STUDIO PAGE, RPLAY STUDIO 2 — **solo** | Resolution of the export. | H | hidden: nav.c network_class | Hidden / never opened by the port. | nothing on the Vita (AVI export by the Windows plug-ins, spec_menus_seance_options §5.4); PC: outside this note. |
| `APP_RF_QUALITY_SPINBOX` (2) | REPLAY STUDIO PAGE, RPLAY STUDIO 2 — **solo** | Quality of the export. | H | hidden: nav.c network_class | Hidden / never opened by the port. | nothing on the Vita (AVI export by the Windows plug-ins, spec_menus_seance_options §5.4); PC: outside this note. |
| `APP_RF_FPS_SPINBOX` (2) | REPLAY STUDIO PAGE, RPLAY STUDIO 2 — **solo** | Frames per second of the export. | H | hidden: nav.c network_class | Hidden / never opened by the port. | nothing on the Vita (AVI export by the Windows plug-ins, spec_menus_seance_options §5.4); PC: outside this note. |
| `APP_RF_SAVE_BUTTON` (2) | REPLAY STUDIO PAGE, RPLAY STUDIO 2 — **solo** | Save: "modified" flag at 0, block of the studio written into the loaded replay (`sub_44C470(0)`) (spec_replay §4.5). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | Missing (the port writes no studio block). | T7 (studio). |
| `APP_BUTTON_RF_TIMELINE` (2) | REPLAY STUDIO PAGE, RPLAY STUDIO 2 — **solo** | Timeline (+0x30 drawing `sub_50B0B0`); release: playback position = (end − start) × (x − left) ÷ width (`sub_541FE0`); right button: same placing then Split, returns 1. | H (computation), M (origin of the time), B (drawing) | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | Missing: neither drawing, nor placing of the playback. | T6 (placing), T7 (drawing, Split). |
| `APP_BUTTON_RF_TIMELINE_POINTER` (2) | REPLAY STUDIO PAGE, RPLAY STUDIO 2 — **solo** | Cursor of the timeline (`TIMELINE_SLIDER_KNOB.bmp`, `TIMELINE_SLIDER_LINE.bmp`); release: position = (end − start) × (x − left − 5) ÷ (width − 11), raises `byte_AEDFD5`; right button: release then Split. | H (computation), B (drawing) | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | Missing: neither drawing, nor placing of the playback. | T6 (placing), T7 (drawing, Split). |
| `APP_BUTTON_RF_PREVBOOKMARK` (1), `APP_BUTTON_RF_NEXTBOOKMARK` (1), `APP_BUTTON_RF_REMOVEALLBOOKMARKS` (1), `APP_BUTTON_RF_REMOVEBOOKMARK` (1), `APP_BUTTON_RF_ADDBOOKMARK` (1) | RPLAY STUDIO 2 — **solo** | Release `sub_50C850`: bookmarks of the studio (0x32A add `sub_546110`, 0x32B remove `sub_546180`, 0x32C remove all `sub_5461F0`, 0x32D next `sub_546290`, 0x32E previous `sub_5462E0`: the next / previous one places the playback on the bookmark). | H (link), B (model of the bookmarks) | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | Missing (frames only). | T7 (studio). |
| `GENERIC_TEXT_INPUTBOX` (8) | FIRST_PROFILE_HELMET, FIRST_PROFILE_NATIONALITY, FIRST_PROFILE_RACING_SERIES, FIRST_VEHICLE-PAGE — **dead** | Generic entry box: keyboard focus at the press, input (spec_pc_video §9.8.14). | H | picture / text only: main.c draw_gizmo (picture + caption if TEXT/BUTTON) | none | nothing: unreachable (dead pages: §3). |

---

## 3. Table of the pages

Reach in the game: walk from `MAIN MENU` and the pages that the code opens by their name (H: strings of the exe
equal to the name of a page, with the function that uses them), following the `Do_Page` of the gizmos of the page **and of
its layer**, the `Run_Code` codes (`sub_4BE390`) and the tabs of the bar (nested `Do page`, `Run Code`). The
path given is the first one found. Reach in the port: the same walk from the pages that the port opens by its
code (`nav_open`, `run_code`, `goto_mode`), without the gizmos that `nav.c` hides (network) nor the multiplayer codes (the
port answers "Multiplayer is not available on PS Vita"). "Missing behaviours": the classes of the page (or of
its layer) that have a gap with an action T… in §2.

Pages opened by the exe's code (34, H): single player `ADVANCED CONTROLS MAPPING AND KEYBOARD`, `CAREER_*` (5),
`CHAMPIONSHIP START NEW SEASON WANING`, `EXIT GAME`, `FIRST_PROFILE_PAGE`, `GARAGE_SAVE_FILE_OVERWRITE_CONFIRMATION`,
`MAIN MENU`, `MONITORPAGE`, `NO_OPPONENTS`, `POPUP_CONTROL_SET`, `PROFILE EXISTS PAGE`, `REPLAY MINIMIZED`,
`REPLAY OVERWRITE CONFIRM`, `REPLAY STUDIO PAGE`, `REPLAY_FULLSCREEN`, `SELECTCIRCUITPAGE`, `RF PROGRESS BAR` (export
only: its only caller is `APP_BUTTON_RF_EXPORT`, `sub_50ABE0` → `sub_545C80`); multiplayer
`MPLOBBY_MINI_CHAT`, `MULTIPLAYER_CREATEGAME`, `MPSETTINGS`, `MPRULESSETTINGS`, `MPHOSTGRID`, `MPINTERNET`,
`MPCLIENTGRID`, `CLIENT TEAM SELECT`, `JOIN FAILURE PAGE`, `MULTI CLIENT PASSWORD ENTRY`, `NO_PLAYER_CARS_PAGE`,
`AutoJoin Failure Page`, `AUTOJOIN WAIT PAGE` (the last: M, by the string only); demo `DEMO_PAGE`.

| Page (layer) | Gizmos | Game: reach (path) | Port | Missing behaviours in the port | Action |
|---|---|---|---|---|---|
| ADVANCED CONTROL 1 (MAIN) | 42 | **yes, solo** — ADVANCED CONTROLS MAPPING AND KEYBOARD via APP_BUTTON_ONLYSETUPPHASE | opened | — | nothing |
| ADVANCED CONTROL 2 (MAIN) | 42 | **yes, solo** — ADVANCED CONTROLS MAPPING AND KEYBOARD via APP_BUTTON_ONLYSETUPPHASE | opened | — | nothing |
| ADVANCED CONTROL1_DEADZONE (MAIN) | 42 | **yes, solo** — ADVANCED CONTROL 1 via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| ADVANCED CONTROLS MAPPING AND KEYBOARD (MAIN) | 38 | **yes, solo** — opened by the exe's code; exe: `sub_4BE390` | opened | — | nothing |
| ADVANCED DIFFICULTY (MAIN) | 34 | **yes, solo** — ADVANCED CONTROLS MAPPING AND KEYBOARD via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| ADVANCED KEYBOARD (MAIN) | 37 | **yes, solo** — ADVANCED CONTROLS MAPPING AND KEYBOARD via APP_BUTTON_ONLYSETUPPHASE | opened | — | nothing |
| ADVANCED SOUND (MAIN) | 28 | **yes, solo** — ADVANCED CONTROLS MAPPING AND KEYBOARD via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| ADVANCEDRULESPAGE (MAIN) | 32 | **yes, solo** — ADVANCED CONTROLS MAPPING AND KEYBOARD via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| ADVDISPLAYWORLDPAGE (MAIN) | 38 | **yes, solo** — ADVANCED CONTROLS MAPPING AND KEYBOARD via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| BASIC PAGE (MAIN) | 16 | **yes, solo** — MAIN MENU via APP_NAVBAR_VERTICAL | opened | — | nothing |
| BASICPROFILEPAGE (MAIN) | 31 | **yes, solo** — MAIN MENU via APP_NAVBAR_VERTICAL | opened | — | nothing |
| CAREER NEXT RACE STANDINGS (MAIN) | 12 | **yes, solo** — CAREER_NEXT_RACE via GENERIC_BUTTON_NORMAL | opened | `APP_SELBOX_CH_DRIVERSTANDINGS` | T3 |
| CAREER_NEXT_RACE (MAIN) | 12 | **yes, solo** — CAREER_PAGE_ONE via APP_BUTTON_CH_RESUMESEASON | opened | — | nothing |
| CAREER_NO_VEHICLE_FOR_SEASON (MAIN) | 5 | **yes, solo** — opened by the exe's code; exe: `sub_4EC550` | opened | — | nothing |
| CAREER_OPTIONS_SELECT (MAIN) | 17 | **yes, solo** — CAREER_VEHICLE_SELECT via APP_BUTTON_CH_SELECTVEHICLE | opened | — | nothing |
| CAREER_OVERWRITE_SEASON_WARNING (MAIN) | 6 | **yes, solo** — opened by the exe's code; exe: `sub_4EC550` | opened | — | nothing |
| CAREER_PAGE_ONE (MAIN) | 9 | **yes, solo** — opened by the exe's code; exe: `sub_4BE390`, `sub_4DDB30` | opened | `APP_UNIQUE_SELBOX_CH_PRERACEDRIVERSTANDINGS` | T3 |
| CAREER_SEASON_SELECT (MAIN) | 7 | **yes, solo** — opened by the exe's code; exe: `sub_4BE390` | opened | — | nothing |
| CAREER_VEHICLE_IN_ACTIVE_SEASON (MAIN) | 8 | **yes, solo** — opened by the exe's code; exe: `sub_4CEF70` | opened | — | nothing |
| CAREER_VEHICLE_SELECT (MAIN) | 16 | **yes, solo** — CAREER_OVERWRITE_SEASON_WARNING via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| CICUIT_WEATHER_RACE (MAIN) | 44 | **never (dead page)** | never opened | — | nothing: unreachable |
| CIRCUIT INFORMATION (MAIN) | 20 | **yes, solo** — SELECTCIRCUITPAGE via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| CIRCUIT INFORMATION STATISTICS (MAIN) | 0 | **never (dead page)** | never opened | — | nothing: unreachable |
| CIRCUIT_WEATHER (MAIN) | 42 | **never (dead page)** | never opened | — | nothing: unreachable |
| CIRCUIT_WEATHER_QUAL (MAIN) | 42 | **never (dead page)** | never opened | — | nothing: unreachable |
| CIRCUIT_WEATHER_WARMUP (MAIN) | 43 | **never (dead page)** | never opened | — | nothing: unreachable |
| CLIENT TEAM SELECT (MAIN) | 22 | **only connected to a server** — opened by the exe's code; exe: `sub_4C1CD0`, `sub_4E3B50` | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| CLIENT VEHICLE SELECT (MAIN) | 0 | **never (dead page)** | never opened | — | nothing: unreachable |
| CLIENT_TEAM-SELECT_INFO (MAIN) | 18 | **only connected to a server** — CLIENT TEAM SELECT via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| CLIENT_TEAM-SELECT_PARTS (MAIN) | 19 | **never (dead page)** | never opened | — | nothing: unreachable |
| CLIENT_TEAM-SELECT_SKINS (MAIN) | 18 | **only connected to a server** — CLIENT TEAM SELECT via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| CONTROL 2 DEADZONE (MAIN) | 42 | **yes, solo** — ADVANCED CONTROL 2 via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| DELETE PROFILE (MAIN) | 5 | **never (dead page)** | never opened | — | nothing: unreachable |
| EXIT GAME (MAIN) | 6 | **yes, solo** — opened by the exe's code; exe: `sub_4BE390`, `sub_4DDB30` | opened | — | nothing |
| FILTER VEHILES (MAIN) | 0 | **never (dead page)** | never opened | — | nothing: unreachable |
| FORCEFEEDBACK (MAIN) | 32 | **yes, solo** — ADVANCED CONTROLS MAPPING AND KEYBOARD via APP_BUTTON_ONLYSETUPPHASE | opened | — | nothing |
| MAIN MENU (MAIN) | 3 | **yes, solo** — opened by the exe's code; exe: `sub_463F90`, `sub_4BE390`, `sub_4D91B0`, `sub_4EBAB0`, `sub_533310`, `sub_5BCE00`, `sub_5BCF50` | opened | — | nothing |
| MP RULES SETTINGS 2 (MAIN) | 2 | **never (dead page)** | never opened | — | nothing: unreachable |
| MPLOBBY (MAIN) | 55 | **yes, multiplayer without a network** — MPLOBBY_MINI_CHAT via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MPLOBBY_ADVANCED_TAB (MAIN) | 36 | **yes, multiplayer without a network** — MPLOBBY_MINI_CHAT via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MPLOBBY_CHAT (MAIN) | 14 | **yes, multiplayer without a network** — MPLOBBY_MINI_CHAT via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MPLOBBY_EXPANDED (MAIN) | 26 | **yes, multiplayer without a network** — MPLOBBY_MINI_CHAT via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MPLOBBY_FR_AND_BK (MAIN) | 16 | **yes, multiplayer without a network** — MPLOBBY_MINI_CHAT via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MPLOBBY_MINI_CHAT (MAIN) | 28 | **yes, multiplayer without a network** — opened by the exe's code; exe: `sub_4BE390`, `sub_4D84F0`, `sub_4D9180`, `sub_526CB0` | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MPRULESSETTINGS (MAIN) | 36 | **yes, multiplayer without a network** — opened by the exe's code; exe: `sub_4D8710`, `sub_4E3B50` | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MPSETTINGS (MAIN) | 34 | **yes, multiplayer without a network** — opened by the exe's code; exe: `sub_4BE390` | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MULTIPLAYER_CREATEGAME (MAIN) | 14 | **yes, multiplayer without a network** — opened by the exe's code; exe: `sub_4BE390`, `sub_5299A0` | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| OPPONENT INFORMATION (MAIN) | 18 | **yes, solo** — SELECTCIRCUITPAGE via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| OWNED_VEHICLE_PAGE (MAIN) | 24 | **never (dead page)** | never opened | — | nothing: unreachable |
| PROFILE_HELMET (MAIN) | 9 | **yes, solo** — BASICPROFILEPAGE via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| PROFILE_NATIONALITY (MAIN) | 9 | **yes, solo** — BASICPROFILEPAGE via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| PROFILE_RACING_SERIES (MAIN) | 11 | **yes, solo** — BASICPROFILEPAGE via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| PROFILE_TEAM (MAIN) | 10 | **never (dead page)** | never opened | — | nothing: unreachable |
| PROFILE_VEHICLE (MAIN) | 4 | **never (dead page)** | never opened | — | nothing: unreachable |
| REPLAY MINIMIZED (MAIN) | 16 | **yes, solo** — opened by the exe's code; exe: `sub_4BE390` | opened | — | nothing |
| SELECTCIRCUITPAGE (MAIN) | 16 | **yes, solo** — opened by the exe's code; exe: `sub_4BE390`, `sub_4D84F0`, `sub_4D8710`, `sub_5299A0` | opened | — | nothing |
| TRACK INFORMATION (MAIN) | 10 | **never (dead page)** | never opened | — | nothing: unreachable |
| VEHICLE DEV ONLY (MAIN) | 20 | **never (dead page)** | never opened | — | nothing: unreachable |
| VEHICLE_PAGE (MAIN) | 27 | **yes, solo** — MAIN MENU via APP_NAVBAR_VERTICAL | opened | — | nothing |
| VEHICLE_PAGE_INFORMATION (MAIN) | 19 | **yes, solo** — VEHICLE_PAGE via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| VEHICLE_PAGE_PARTS (MAIN) | 22 | **yes, solo** — VEHICLE_PAGE via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| VEHICLE_PAGE_SKINS (MAIN) | 19 | **yes, solo** — VEHICLE_PAGE via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| ADVANCED PAGE 6 (DAMPERS) (ADVANCED GARAGE LAYER) | 62 | **yes, solo** — BASIC GARAGE SETUPS via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| ADVANCED PAGE 7 GARAGE (ADVANCED GARAGE LAYER) | 33 | **yes, solo** — BASIC GARAGE SETUPS via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| ADVANCEDGARAGEPAGE1 (ADVANCED GARAGE LAYER) | 42 | **yes, solo** — BASIC GARAGE SETUPS via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| ADVANCEDGARAGEPAGE5 (ADVANCED GARAGE LAYER) | 44 | **yes, solo** — BASIC GARAGE SETUPS via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| BASIC GARAGE SETUPS (ADVANCED GARAGE LAYER) | 31 | **yes, solo** — GARAGE_SAVE_FILE_OVERWRITE_CONFIRMATION via APP_BUTTON_GARAGE_SAVESETUPCONFIRMATION | opened | `APP_BUTTON_GARAGE_LOADSETUP`, `APP_BUTTON_GARAGE_SETSETUPASDEFAULT`, `APP_BUTTON_GARAGE_TODELETESETUP`, `APP_UNIQUE_SELBOX_GARAGESETTINGSFOLDERCONTENTDISPLAY`, `APP_UNIQUE_SELBOX_GARAGESETTINGSFOLDERLIST` | T8 |
| GARAGE FILE MANAGER (BASIC GARAGE LAYER) | 0 | **never (dead page)** | never opened | — | nothing: unreachable |
| GARAGE_CONFIRM_LOSS CHANGES (BASIC GARAGE LAYER) | 5 | **never (dead page)** | never opened | — | nothing: unreachable |
| GARAGEPAGE (BASIC GARAGE LAYER) | 0 | **never (dead page)** | never opened | — | nothing: unreachable |
| CHAT_EXPANDED (QUICKRACE LAYER) | 2 | **yes, solo** — MONITORPAGE via APP_PICTURE_REPLAYDISPLAY | opened | — | nothing |
| MONITOR MAXIMIZED (QUICKRACE LAYER) | 35 | **yes, solo** — MONITORPAGE via GENERIC_BUTTON_NORMAL | opened | `APP_BUTTON_REPLAYCHANGEVEHICLE`, `APP_TEXTVALUE_REPLAYCURRENTDRIVER` | T1, T2 |
| MONITOR MAXIMIZED IRC (QUICKRACE LAYER) | 34 | **yes, solo** — MONITOR MAXIMIZED via GENERIC_BUTTON_NORMAL | never opened | `APP_BUTTON_REPLAYCHANGEVEHICLE`, `APP_TEXTVALUE_REPLAYCURRENTDRIVER` | nothing: IRC room (network) |
| MONITORPAGE (QUICKRACE LAYER) | 33 | **yes, solo** — opened by the exe's code; exe: `sub_4BC330`, `sub_4BCA10`, `sub_4BE390`, `sub_4D8540` | opened | `APP_BUTTON_REPLAYCHANGEVEHICLE`, `APP_TEXTVALUE_REPLAYCURRENTDRIVER` | T1, T2 |
| MONITORPAGEIRC (QUICKRACE LAYER) | 31 | **yes, solo** — MONITORPAGE via GENERIC_BUTTON_NORMAL | never opened | `APP_BUTTON_REPLAYCHANGEVEHICLE`, `APP_TEXTVALUE_REPLAYCURRENTDRIVER` | nothing: IRC room (network) |
| POST RACE MONITOR (QUICKRACE LAYER) | 26 | **never (dead page)** | never opened | — | nothing: unreachable |
| TELEMETRY (QUICKRACE LAYER) | 5 | **never (dead page)** | never opened | — | nothing: unreachable |
| TRACK MAP (QUICKRACE LAYER) | 3 | **never (dead page)** | never opened | — | nothing: unreachable |
| MP CLIENT DEV (MPCLIENT) | 2 | **only connected to a server** — MPCLIENTGRID via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MP CLIENT GRID MONITOR (MPCLIENT) | 38 | **only connected to a server** — MPCLIENTGRID via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MP CLIENT GRID MONITOR IRC (MPCLIENT) | 37 | **only connected to a server** — MP CLIENT GRID MONITOR via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MP CLIENT SETTINGS VIEW (MPCLIENT) | 46 | **only connected to a server** — MPCLIENTGRID via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MP CLIENT SETTINGS VIEW IRC (MPCLIENT) | 45 | **only connected to a server** — MP CLIENT SETTINGS VIEW via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MP_CLIENT_CHAT_EXPANDED (MPCLIENT) | 0 | **never (dead page)** | never opened | — | nothing: unreachable |
| MPCLIENT TRACK MAP (MPCLIENT) | 3 | **never (dead page)** | never opened | — | nothing: unreachable |
| MPCLIENTCHAT (MPCLIENT) | 5 | **never (dead page)** | never opened | — | nothing: unreachable |
| MPCLIENTGRID (MPCLIENT) | 32 | **only connected to a server** — opened by the exe's code; exe: `sub_4BCA10`, `sub_4D8540`, `sub_4D8710`, `sub_4D91B0`, `sub_52C540` | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MPCLIENTGRIDIRC (MPCLIENT) | 31 | **only connected to a server** — MPCLIENTGRID via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| HOST CIRCUIT SELECT TRACK INFO (MPHOST) | 10 | **never (dead page)** | never opened | — | nothing: unreachable |
| HOST CIRCUIT SELECT WEATHER (MPHOST) | 0 | **never (dead page)** | never opened | — | nothing: unreachable |
| HOST_CIRCUIT_SELECT (MPHOST) | 29 | **yes, multiplayer without a network** — MPHOSTGRID via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| HOST_CIRCUIT_SELECT_IRC (MPHOST) | 28 | **yes, multiplayer without a network** — HOST_CIRCUIT_SELECT via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MP HOST GRID MONITOR (MPHOST) | 40 | **yes, multiplayer without a network** — MPHOSTGRID via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MP HOST GRID MONITOR IRC (MPHOST) | 39 | **yes, multiplayer without a network** — MP HOST GRID MONITOR via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MP_HOST (MPHOST) | 1 | **never (dead page)** | never opened | — | nothing: unreachable |
| MP_HOST_CHAT_EXPANDED (MPHOST) | 3 | **yes, multiplayer without a network** — MPHOSTGRID via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MPHOSTCHAT (MPHOST) | 6 | **never (dead page)** | never opened | — | nothing: unreachable |
| MPHOSTGRID (MPHOST) | 37 | **yes, multiplayer without a network** — opened by the exe's code; exe: `sub_4BCA10`, `sub_4CF730`, `sub_4D8540`, `sub_4D91B0` | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MPHOSTGRIDIRC (MPHOST) | 36 | **yes, multiplayer without a network** — MPHOSTGRID via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| AUTOJOIN FAILURE PAGE (MULTIPLAYER) | 4 | **only connected to a server** — opened by the exe's code; exe: `sub_526CB0` | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| AUTOJOIN WAIT PAGE (MULTIPLAYER) | 4 | **only connected to a server** — opened by the exe's code | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| JOIN FAILURE PAGE (MULTIPLAYER) | 4 | **yes, multiplayer without a network** — opened by the exe's code; exe: `sub_4C1CD0` | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MPCONNECTION (MULTIPLAYER) | 0 | **yes, multiplayer without a network** — MPINTERNET via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MPINTERNET (MULTIPLAYER) | 6 | **yes, multiplayer without a network** — opened by the exe's code; exe: `sub_4D9180` | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MULTI CLIENT PASSWORD ENTRY (MULTIPLAYER) | 5 | **only connected to a server** — opened by the exe's code; exe: `sub_4C1CD0` | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MULTIPLAYER ADD SERVER (MULTIPLAYER) | 8 | **yes, multiplayer without a network** — MPLOBBY_MINI_CHAT via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| CHAMPIONSHIP START NEW SEASON WANING (POPUPS) | 5 | **yes, solo** — opened by the exe's code; exe: `sub_4BE390` | opened | — | nothing |
| DELETE GARAGE SETUP (POPUPS) | 5 | **yes, solo** — BASIC GARAGE SETUPS via APP_BUTTON_GARAGE_TODELETESETUP | opened | — | nothing |
| DELETE REPLAY (POPUPS) | 5 | **yes, solo** — REPLAY MINIMIZED via APP_BUTTON_TODELETEREPLAY | opened | — | nothing |
| DEMO_PAGE (POPUPS) | 3 | **trial version only** — exe: `sub_5BCC50` | never opened | — | nothing: unreachable |
| GARAGE_SAVE_FILE_OVERWRITE_CONFIRMATION (POPUPS) | 6 | **yes, solo** — opened by the exe's code; exe: `sub_4CFF50` | opened | — | nothing |
| GARAGE_SAVE_FILE_TEXT_INPUT (POPUPS) | 7 | **yes, solo** — BASIC GARAGE SETUPS via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| MP HOST MODIFY QUALIFICATION ORDER (POPUPS) | 8 | **yes, multiplayer without a network** — MP HOST GRID MONITOR via APP_BUTTON_GOTOMULTIPLAYERENACTQUALPOSITIONS | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| MULTIPLAYER_QUICKCHAT (POPUPS) | 22 | **yes, solo** — CONTROLS_MAPPING via GENERIC_BUTTON_NORMAL | never opened | `TEXTINPUT_QUICKCHAT_01`, `TEXTINPUT_QUICKCHAT_02`, `TEXTINPUT_QUICKCHAT_03`, `TEXTINPUT_QUICKCHAT_04`, `TEXTINPUT_QUICKCHAT_05`, `TEXTINPUT_QUICKCHAT_06` | T9 (optional) |
| NAME CONTROLLER (POPUPS) | 6 | **yes, solo** — ADVANCED CONTROLS MAPPING AND KEYBOARD via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| NO_OPPONENTS (POPUPS) | 4 | **yes, solo** — opened by the exe's code; exe: `sub_4E3B50` | opened | — | nothing |
| NO_PLAYER_CARS_PAGE (POPUPS) | 5 | **only connected to a server** — opened by the exe's code; exe: `sub_4E3B50` | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| POPUP_ADDPROFILE_FORCED (POPUPS) | 6 | **never (dead page)** | never opened | — | nothing: unreachable |
| POPUP_CONTROL_SET (POPUPS) | 5 | **yes, solo** — opened by the exe's code; exe: `sub_4D7150` | opened | — | nothing |
| PROFILE ADD (POPUPS) | 15 | **yes, solo** — BASICPROFILEPAGE via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| PROFILE ADD PAGE 2 (POPUPS) | 12 | **yes, solo** — PROFILE ADD via APP_UNIQUE_BUTTON_ADDPROFILE | opened | — | nothing |
| PROFILE ADD PAGE 3 (POPUPS) | 11 | **never (dead page)** | never opened | — | nothing: unreachable |
| PROFILE ADD PAGE 4 (POPUPS) | 5 | **never (dead page)** | never opened | — | nothing: unreachable |
| PROFILE EXISTS PAGE (POPUPS) | 5 | **yes, solo** — opened by the exe's code; exe: `sub_4EB2B0` | opened | — | nothing |
| R_FACTOR_DELETE_PROFILE (POPUPS) | 5 | **yes, solo** — BASICPROFILEPAGE via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| RENAME REPLAY (POPUPS) | 6 | **yes, solo** — REPLAY MINIMIZED via APP_BUTTON_REPLAYRENAMESELECT | opened | — | nothing |
| REPLAY OVERWRITE CONFIRM (POPUPS) | 5 | **yes, solo** — opened by the exe's code; exe: `sub_4D0240`, `sub_50C950` | opened | — | nothing |
| REPLAY_SAVE_OVERWRITE_CONFIRMATION (POPUPS) | 7 | **yes, solo** — REPLAY STUDIO PAGE via GENERIC_BUTTON_NORMAL | opened | `APP_RF_SAVEAS_BUTTON`, `APP_RF_SAVEAS_TEXT` | T7 |
| RF PROGRESS BAR (POPUPS) | 7 | **yes, solo** — opened by the exe's code; exe: `sub_545C80` | never opened | — | nothing on the Vita (AVI export) |
| UNSUPPORTED_FEATURE (POPUPS) | 3 | **never (dead page)** | never opened | — | nothing: unreachable |
| VOTE_REMOTE_SERVER (POPUPS) | 35 | **yes, multiplayer without a network** — MPHOSTGRID via GENERIC_BUTTON_NORMAL | never opened | all the network behaviour | nothing: multiplayer missing from the port (§4) |
| REPLAY STUDIO MAXIMIZED (REPLAY STUDIO) | 23 | **yes, solo** — REPLAY STUDIO PAGE via APP_BUTTON_REPLAYMINIMIZE | opened | `APP_BUTTON_REPLAYCHANGEVEHICLE`, `APP_BUTTON_RF_FF`, `APP_BUTTON_RF_NEXT`, `APP_BUTTON_RF_PAUSE`, `APP_BUTTON_RF_PLAY`, `APP_BUTTON_RF_PLAYBACKWARD`, `APP_BUTTON_RF_PREV`, `APP_BUTTON_RF_RR`, `APP_BUTTON_RF_SLOWBACK`, `APP_BUTTON_RF_SLOWFWD`, `APP_BUTTON_RF_TOEND`, `APP_BUTTON_RF_TOSTART`, `APP_TEXTVALUE_REPLAYCURRENTDRIVER`, `APP_TEXTVALUE_REPLAYGEAR`, `APP_TEXTVALUE_REPLAYLAPNUMBER`, `APP_TEXTVALUE_REPLAYLAPTIME`, `APP_TEXTVALUE_REPLAYRPM`, `APP_TEXTVALUE_REPLAYSPEED` | T1, T2, T7 |
| REPLAY STUDIO PAGE (REPLAY STUDIO) | 46 | **yes, solo** — opened by the exe's code; exe: `sub_4BE390`, `sub_4D8880`, `sub_50C950`, `sub_53FB10` | opened | `APP_BUTTON_RF_COPY`, `APP_BUTTON_RF_CUT`, `APP_BUTTON_RF_DELETE`, `APP_BUTTON_RF_FF`, `APP_BUTTON_RF_MOVEBACKWARD`, `APP_BUTTON_RF_MOVEFORWARD`, `APP_BUTTON_RF_NEXT`, `APP_BUTTON_RF_PAUSE`, `APP_BUTTON_RF_PLAY`, `APP_BUTTON_RF_PLAYBACKWARD`, `APP_BUTTON_RF_PREV`, `APP_BUTTON_RF_RR`, `APP_BUTTON_RF_SLOWBACK`, `APP_BUTTON_RF_SLOWFWD`, `APP_BUTTON_RF_TIMELINE`, `APP_BUTTON_RF_TIMELINE_POINTER`, `APP_BUTTON_RF_TOEND`, `APP_BUTTON_RF_TOSTART`, `APP_RF_SAVE_BUTTON`, `APP_TEXTVALUE_REPLAYCURRENTDRIVER`, `APP_TEXTVALUE_REPLAYGEAR`, `APP_TEXTVALUE_REPLAYLAPNUMBER`, `APP_TEXTVALUE_REPLAYLAPTIME`, `APP_TEXTVALUE_REPLAYRPM`, `APP_TEXTVALUE_REPLAYSECTORNUMBER`, `APP_TEXTVALUE_REPLAYSECTORTIME`, `APP_TEXTVALUE_REPLAYSPEED`, `APP_TEXTVALUE_REPLAYUPGRADECODE` | T1, T2, T6, T7 |
| RPLAY STUDIO 2 (REPLAY STUDIO) | 44 | **yes, solo** — REPLAY STUDIO PAGE via GENERIC_BUTTON_NORMAL | opened | `APP_BUTTON_RF_ADDBOOKMARK`, `APP_BUTTON_RF_FF`, `APP_BUTTON_RF_NEXTBOOKMARK`, `APP_BUTTON_RF_PAUSE`, `APP_BUTTON_RF_PLAY`, `APP_BUTTON_RF_PLAYBACKWARD`, `APP_BUTTON_RF_PREVBOOKMARK`, `APP_BUTTON_RF_REMOVEALLBOOKMARKS`, `APP_BUTTON_RF_REMOVEBOOKMARK`, `APP_BUTTON_RF_RR`, `APP_BUTTON_RF_SLOWBACK`, `APP_BUTTON_RF_SLOWFWD`, `APP_BUTTON_RF_TIMELINE`, `APP_BUTTON_RF_TIMELINE_POINTER`, `APP_BUTTON_RF_TOEND`, `APP_BUTTON_RF_TOSTART`, `APP_RF_SAVE_BUTTON`, `APP_TEXTVALUE_REPLAYCURRENTDRIVER`, `APP_TEXTVALUE_REPLAYGEAR`, `APP_TEXTVALUE_REPLAYLAPNUMBER`, `APP_TEXTVALUE_REPLAYLAPTIME`, `APP_TEXTVALUE_REPLAYRPM`, `APP_TEXTVALUE_REPLAYSECTORNUMBER`, `APP_TEXTVALUE_REPLAYSECTORTIME`, `APP_TEXTVALUE_REPLAYSPEED`, `APP_TEXTVALUE_REPLAYUPGRADECODE` | T1, T2, T6, T7 |
| BASIC_IN_GAME (CONTROLS_IN_GAME) | 13 | **yes, solo** — MONITORPAGE via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| CONTROLLER_ONE (CONTROLS_IN_GAME) | 39 | **yes, solo** — CONTROLS_MAPPING via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| CONTROLLER_ONE_DEADZONE (CONTROLS_IN_GAME) | 39 | **yes, solo** — CONTROLLER_ONE via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| CONTROLLER_TWO (CONTROLS_IN_GAME) | 39 | **yes, solo** — CONTROLS_MAPPING via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| CONTROLLER_TWO_DEADZONE (CONTROLS_IN_GAME) | 39 | **yes, solo** — CONTROLLER_TWO via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| CONTROLS_MAPPING (CONTROLS_IN_GAME) | 34 | **yes, solo** — BASIC_IN_GAME via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| DIFFICULTY_IN_GAME (CONTROLS_IN_GAME) | 29 | **yes, solo** — BASIC_IN_GAME via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| DISPLAY_IN_GAME (CONTROLS_IN_GAME) | 32 | **yes, solo** — BASIC_IN_GAME via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| FORCEFEEDBACK_IN_GAME (CONTROLS_IN_GAME) | 29 | **yes, solo** — CONTROLS_MAPPING via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| RATES (CONTROLS_IN_GAME) | 35 | **yes, solo** — CONTROLS_MAPPING via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| RULES_IN_GAME (CONTROLS_IN_GAME) | 27 | **yes, solo** — BASIC_IN_GAME via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| SOUND_IN_GAME (CONTROLS_IN_GAME) | 23 | **yes, solo** — BASIC_IN_GAME via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| FIRST_PROFILE_HELMET (FIRST_TIME_PLAYER) | 30 | **never (dead page)** | never opened | — | nothing: unreachable |
| FIRST_PROFILE_HELMET_LISTBOX (FIRST_TIME_PLAYER) | 13 | **yes, solo** — FIRST_TIME_VEHICLE_PAGE_LISTBOX via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| FIRST_PROFILE_NATIONALITY (FIRST_TIME_PLAYER) | 30 | **never (dead page)** | never opened | — | nothing: unreachable |
| FIRST_PROFILE_NATIONALITY_LISTBOX (FIRST_TIME_PLAYER) | 12 | **yes, solo** — FIRST_PROFILE_HELMET_LISTBOX via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| FIRST_PROFILE_PAGE (FIRST_TIME_PLAYER) | 23 | **yes, solo** — opened by the exe's code; exe: `sub_4EA230`, `sub_4EF050` | opened | — | nothing |
| FIRST_PROFILE_RACING_SERIES (FIRST_TIME_PLAYER) | 31 | **never (dead page)** | never opened | — | nothing: unreachable |
| FIRST_PROFILE_RACING_SERIES_LISTBOX (FIRST_TIME_PLAYER) | 15 | **yes, solo** — FIRST_PROFILE_PAGE via APP_BUTTON_ADDPROFILE | opened | — | nothing |
| FIRST_TIME_VEHICLE_PAGE_LISTBOX (FIRST_TIME_PLAYER) | 24 | **yes, solo** — FIRST_PROFILE_RACING_SERIES_LISTBOX via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| FIRST_VEHICLE-PAGE (FIRST_TIME_PLAYER) | 32 | **never (dead page)** | never opened | — | nothing: unreachable |
| FIRST_VEHICLE_PAGE_INFORMATION_LISTBOX (FIRST_TIME_PLAYER) | 27 | **yes, solo** — FIRST_TIME_VEHICLE_PAGE_LISTBOX via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| FIRST_VEHICLE_SKINS_LISTBOX (FIRST_TIME_PLAYER) | 30 | **yes, solo** — FIRST_TIME_VEHICLE_PAGE_LISTBOX via GENERIC_BUTTON_NORMAL | opened | — | nothing |
| REPLAY_FULLSCREEN (BLANK) | 1 | **yes, solo** — opened by the exe's code; exe: `sub_4D26F0` | opened | — | nothing |

---

## 4. Multiplayer: what the game opens without a network

The port has no multiplayer (choice of the project) and must port nothing of it. This section establishes, for the record and
for the consistency of the messages, what the game does without a connection.

### 4.1 Entries (H, `sub_4BE390` codes 10, 11, 12, 36)

- The three tabs of the branch **Connect** require only the full version (`sub_546C70`; demo: "Not Available
  In Demo"). No test of the connection.
- **JOIN** (code 10): `sub_538AC0` reads `Matchmaker`, `MatchMaker TCP Port`, `MatchMaker UDP Port` and queries the
  Matchmaker; without an answer: message "Matchmaker Did Not Respond" in the line of the messages and address
  `127.0.0.1` (the game stays in enumeration of the local network); with a loaded session of another mode: confirmation
  (`CHAMPIONSHIP START NEW SEASON WANING`); otherwise mode 5 and page **`MPLOBBY_MINI_CHAT`**. The list of the games stays
  empty without a local server (M: the result of the enumeration was not followed).
- **CREATE** (code 11): mode 5, settings of the multiplayer mode (`sub_459AA0(5)`), page **`MULTIPLAYER_CREATEGAME`** (name,
  password, message of the server). What follows goes through `SELECTCIRCUITPAGE` (mode 5), LOAD CIRCUIT (`sub_4E3B50`:
  the host goes to `MPRULESSETTINGS`, a client to `CLIENT TEAM SELECT`), then the OK of the rules (`sub_4CF730`): "Starting
  Session...", creation of the session (`sub_52B200`: full version, settings, opening of the session on the
  network's ports, `sub_615E20`); success → state 1 (loading of the track) and **`MPHOSTGRID`**. No test of the
  connection to the Internet: a **lone host** drives offline as long as the local ports open (M on this last point).
- **SETTINGS** (code 12): page **`MPSETTINGS`**, without changing the mode.
- Code 36 ("Initiate multiplayer Join"): presses the JOIN button of the current page, otherwise joins the address of
  gizmo 39 and opens `MPLOBBY_MINI_CHAT`. The auto-join pages (`sub_526CB0`) come only from the command line.

### 4.2 Pages

- **Opened without a network (22)**: `MPLOBBY_MINI_CHAT`, `MPLOBBY`, `MPLOBBY_ADVANCED_TAB`, `MPLOBBY_EXPANDED`,
  `MPLOBBY_CHAT` (the IRC room does not connect, M), `MPLOBBY_FR_AND_BK`, `MULTIPLAYER ADD SERVER`, `MPINTERNET`,
  `MPCONNECTION`, `MULTIPLAYER_CREATEGAME`, `MPSETTINGS`, `MPRULESSETTINGS`, `MPHOSTGRID`, `MPHOSTGRIDIRC`,
  `HOST_CIRCUIT_SELECT`, `HOST_CIRCUIT_SELECT_IRC`, `MP HOST GRID MONITOR`, `MP HOST GRID MONITOR IRC`,
  `MP_HOST_CHAT_EXPANDED`, `VOTE_REMOTE_SERVER`, `MP HOST MODIFY QUALIFICATION ORDER`, `JOIN FAILURE PAGE` (after a
  JOIN to an address added by hand that does not answer, M).
- **Require a server (14)**: `CLIENT TEAM SELECT`, `CLIENT_TEAM-SELECT_INFO`, `CLIENT_TEAM-SELECT_SKINS`,
  `MPCLIENTGRID`, `MPCLIENTGRIDIRC`, `MP CLIENT GRID MONITOR(_IRC)`, `MP CLIENT SETTINGS VIEW(_IRC)`, `MP CLIENT DEV`,
  `MULTI CLIENT PASSWORD ENTRY`, `NO_PLAYER_CARS_PAGE`, `AUTOJOIN FAILURE PAGE`, `AUTOJOIN WAIT PAGE`.
- **Dead (no entry)**: `MP RULES SETTINGS 2`, `CLIENT VEHICLE SELECT`, `CLIENT_TEAM-SELECT_PARTS`,
  `MP_CLIENT_CHAT_EXPANDED`, `MPCLIENT TRACK MAP`, `MPCLIENTCHAT`, `HOST CIRCUIT SELECT TRACK INFO`,
  `HOST CIRCUIT SELECT WEATHER`, `MP_HOST`, `MPHOSTCHAT`.
- **Single-player pages that touch the network**: `MONITORPAGEIRC` and `MONITOR MAXIMIZED IRC` (button "LOBBY CHAT" of the
  monitor, single player included: the game opens them; they show the standings and the IRC window, empty without a network);
  `MULTIPLAYER_QUICKCHAT` (§5, T9). The port hides their buttons: consistent with the absence of a network.
- Classes of the multiplayer pages: 148 (117 + 31); all "nothing" in §2. The check boxes of the lobby
  (`APP_CHECKBOX_DRIVINGAID_*`, `APP_CHECKBOX_FREEDRIVINGVIEWS`, `APP_CHECKBOX_RACECAST_AUTHENTICATED`) become in the
  port generic check boxes with a dummy value (`settings_find` creates a key with the name of the class): without effect as long as
  these pages do not open.

### 4.3 Message of the port

The port answers "Multiplayer is not available on PS Vita" to the three tabs, on the Vita **and on the PC** (`main.c`
`run_code`). The game, for its part, opens the pages. Without multiplayer to port, keeping an answer without a page is right; the text
could avoid naming the Vita on the PC (port choice, table `port.h` if two texts are wanted).

---

## 5. Works to do (advised order, grouped by file)

Each work is described so as to be ported without reading the exe again. Coordinates in the OSC's units of 800 × 600.

### main.c

**T1 — The buttons without an OSC action can be pressed (H for the classes that act; M for the flag of the pure buttons).**
- Game: any widget of the button family (root `Generic_Button_Normal`: `GENERIC_BUTTON_NORMAL`, `APP_BUTTON_*`,
  `APP_UNIQUE_BUTTON_*`, `APP_TOGGLESHOWONLYOWNED`, `APP_TOGGLERELEVANTSETUPS`, `APP_TOGGLEAUTOSCROLLCHATBOX`,
  `APP_RF_SAVE_BUTTON`, `APP_RF_SAVEAS_BUTTON`) is found by the position test (flag +0x71 set by
  "enable") and receives press, release, hover: images 0–4, sounds, then at the release on it the action of its class
  (+0x9C) and its `Release` actions. The OSC actions are not a condition.
- Port: `pressable()` requires an OSC action, `apps_owns`, a button of the monitor or an entry box. Consequence:
  `APP_BUTTON_RF_PLAY`, `…PLAYBACKWARD`, `…PAUSE`, `…FF`, `…RR`, `…SLOWFWD`, `…SLOWBACK`, `…TOSTART`, `…TOEND`
  (27 gizmos) and `APP_BUTTON_REPLAYCHANGEVEHICLE` (18 gizmos) do nothing, although `replay_button` knows them.
  The 36 `GENERIC_BUTTON_NORMAL` without an action of the single-player pages do not change their image at the hover and let the
  press through to the widget below.
- To do: `pressable(g)` true also for any class of the button family (simple rule: the name contains
  "BUTTON" or starts with "APP_TOGGLE", except the classes of `apps_owns` which keep their path);
  `GENERIC_STATIC_PICTURE` stays not pressable (H, §0 point 7). `class_click` → `apps_button` already does the action
  (studio: `replay_command`, `replay_seek`; "Viewing:": `race_watch_next`). A button without a class action or an
  OSC action only changes its image and plays its sounds.
- Check: `REPLAY STUDIO PAGE`: Play, Pause, FF, RR, To Start, To End change the playback; `MONITORPAGE`:
  "Viewing:" goes to the next car (the list of the watchable cars in a loop, `sub_43B870`).

**T5 — Fade of the `Replay*` buttons and sliding of the studio's bar (M, low priority).**
- `APP_BUTTON_REPLAYCHANGEVEHICLE` and `APP_BUTTON_REPLAYMINIMIZE`: at the display of the page, a timer starts again from 0;
  it advances by the time of each frame; as long as it is below 0.88 s, the colours of the picture are white with an
  alpha of 170 × (t ÷ 0.88)² for two corners and 68 × (t ÷ 0.88)² for the other two (order of the four values: 170,
  68, 68, 170), then 170 and 68. What is tinted (corners of the picture or of the caption) is not established.
- Playback buttons of the studio (`APP_BUTTON_RF_*` of `0x6CAA68`): at each frame, according to the height of the pointer
  (y ≤ 400 or beyond) and a coordinate of the button (> 600), an offset common to all these buttons gains or loses 1 and the
  button moves by as much: the bar slides. The exact direction is not established (M); to be ported only after reading
  `sub_50A900` and `sub_4FCFF0` again.

### apps.c

**T2 — Texts of the replay (H).** Car: the one the camera follows (the same as `race_watched_ai`); an empty slot
gives an empty text. For each class (`apps_draw`):
- `APP_TEXTVALUE_REPLAYCURRENTDRIVER`: "(P) Name", P = the **place** of the car in the session (rank in the
  standings), name of the car's current driver; if P ≤ 0: the name alone; without a car: "---".
- `APP_TEXTVALUE_REPLAYSPEED`: norm of the velocity (m/s); if the speed unit is km/h (key `Speed Units`, M on
  the meaning of the flag): rounding of × 3.6 then "kph" ("%d kph"); otherwise rounding of × 2.236936 then "mph".
  Lower case.
- `APP_TEXTVALUE_REPLAYRPM`: rpm (rad/s × 9.549297), rounded, "%d RPM".
- `APP_TEXTVALUE_REPLAYGEAR`: "Gear: %c", the character of the gear (R, N, 1…9).
- `APP_TEXTVALUE_REPLAYLAPNUMBER`: "Lap %d", or "Lap N/A" if the number is negative.
- `APP_TEXTVALUE_REPLAYSECTORNUMBER`: "Sector %d" with the game's current sector, **0 displayed 3**; negative:
  "Sector N/A".
- `APP_TEXTVALUE_REPLAYLAPTIME` and `APP_TEXTVALUE_REPLAYSECTORTIME`: "a / b" with a in "m:ss" and b in
  "m:ss.mmm" (minutes = integer part of t × 0.016666668; seconds = integer part of t mod 60;
  thousandths = integer part of (t mod 1) × 1000); empty if one of the two values is negative. The two values
  (lap: time of the current lap and reference time; sector: likewise) come from the car's record
  (`sub_44A730`); which is the current time and which the reference is M (order of display: the first without
  thousandths).
- `APP_TEXTVALUE_REPLAYUPGRADECODE`: "%02x%02x%02x%02x %02x%02x%02x%02x", the eight bytes of the upgrade code
  of the car (the same as `UpgradeCode` of the results, `spec_menus_seance_options` §3.3).
- Data to expose for reading by `race.c` / `replay.c`: place, name of the current driver, lap, sector, the two pairs
  of times, upgrade code of the followed car (live and in replay playback).

**T3 — Drivers' standings of the championship (H).** `APP_UNIQUE_SELBOX_CH_PRERACEDRIVERSTANDINGS` (`CAREER_PAGE_ONE`)
and `APP_SELBOX_CH_DRIVERSTANDINGS` (`CAREER NEXT RACE STANDINGS`): a list (`list_kind`, same geometry as the
others) filled at the display of the page according to `spec_championnat` §5.1 (player then active opponents; "Name ⇥
team ⇥ points"; points `%.1f` without ".0", separator ","; duplicates ignoring case ruled out; sorting in decreasing order by
`atol` of the 3rd column, with its oddity of the thousands; not selectable; columns `Caption2` "1 175 425";
empty without a current season). The line icons are not displayed (files missing).

**T4 — Team background for a mod (M, low priority).** `APP_PICTURE_TEAMTHEMEMAINBACKGROUND`: look for
`<folder of the chosen VEH>\<file name of the VEH without extension>MainBK.jpg` (M on this name), otherwise `DFMainBk.jpg` by the
search of the interface's pictures; found: this picture in the gizmo's frame; otherwise the picture of the OSC (case of
the current installation). One line in `picture_file`.

**T6 — Timeline of the studio (H for the computation, M for the origin, B for the drawing).** On `REPLAY STUDIO PAGE` and
`RPLAY STUDIO 2` (`APP_BUTTON_RF_TIMELINE` and `…_POINTER`, (5, 488), 794 × 80):
- state of the studio "busy" (export playback, M): nothing;
- left release on the line: playback position = start + (end − start) × (x − 5) ÷ 794 (`replay_range`,
  `replay_seek`); on the cursor: (end − start) × (x − 5 − 5) ÷ (794 − 11); the exe passes (end − start) × fraction to
  its placing function: adding "start" is right if that one is relative (M);
- right button: same placing then Split (T7);
- drawing: cursor `TIMELINE_SLIDER_KNOB.bmp` on `TIMELINE_SLIDER_LINE.bmp` (B: placing not read; the inverse of the
  computation above is the natural choice).

**T7 — Editing in the studio (B: a note to write first).** Clips (Split `sub_545CF0`, Copy `sub_545D50`, Delete
`sub_545DE0`, Move Right `sub_545EB0`, Move Left `sub_545FE0`, next clip `sub_5459A0`, previous `sub_545A60`),
bookmarks (`sub_546110` add, `sub_546180` remove, `sub_5461F0` remove all, `sub_546290` next, `sub_5462E0`
previous: they place the playback on the bookmark), state of the studio `sub_53F8C0(&unk_ADDEF8)` (2 or 3: buttons without effect),
track of the clips `sub_53F4B0`, placing `sub_541FE0`, writing of the studio block into the `.Vcr` `sub_44C470` (`spec_replay`
§4.5), "modified" flag `byte_AEDFD4` (read by "Check, then goto Main" to ask for a confirmation: to be connected
in `run_code` as soon as the port edits). What is established here (H): each editing button switches its image (0↔1,
2↔3) and calls its operation; Save sets the flag back to 0 and writes into the loaded replay; Save As: name typed (box
`APP_RF_SAVEAS_TEXT`, 251 characters, proposed with the name of the loaded replay without `.Vcr`) + `.Vcr` in the folder of the
replays; file missing → written, flag at 0, name emptied, back to `REPLAY STUDIO PAGE`; present →
`REPLAY OVERWRITE CONFIRM`.

### garage.c, main.c (PC)

**T8 — Drag and drop (research first, M).** The game allows dragging a line of the list of the setups
(+0x3C, +0x60 of `APP_UNIQUE_SELBOX_GARAGESETTINGSFOLDERCONTENTDISPLAY`) and dropping it on a folder (copy of the
`.svm`, `sub_4CFD90`), on Load (`sub_4CF9B0`), Delete (`sub_4D0010`) or Assign (`sub_4D01F0`); the acceptance goes
through +0x6C (`sub_4C2E60`, `sub_4C2AC0`). The right button on the name of the profile also has a method of its own
(`sub_4E0600`). Read these functions before porting: the PC's mouse only (the Vita has no dragging).

### nav.c, textinput.c

**T9 — `MULTIPLAYER_QUICKCHAT` (optional, M).** The game opens this page offline (button "Quick Chat" of
`CONTROLS_MAPPING`): six boxes `TEXTINPUT_QUICKCHAT_01` … `06` that edit quick messages of the PLR (`Quick Chat #n`
of the chat's section; correspondence box → key M). Without a network these messages are of no use. If the page is wanted:
stop hiding these classes in `nav.c` and tie each box to its key (text kept in the PLR); otherwise nothing.

### Do nothing (reminder)

Dead pages (36), page of the demo, pages and classes of the multiplayer (§4), chat and IRC room, video export
(`APP_BUTTON_RF_EXPORT`, `APP_RF_*_SPINBOX`, `RF PROGRESS BAR`) on the Vita, headers of the weather,
`APP_BUTTON_REPLAYMINIMIZE` (the toggled byte has no effect noted, M), `AutoSelectChild` of the tabs.

---

## 6. Remaining uncertainties

1. **Flag +0x71 of the pure buttons** (M): set by "enable" (+0x28, `sub_4FCE80`); the value given by the
   base constructor (`sub_4FC8E0`) and the case of the static pictures are not followed. Without effect on T1 for the
   classes that act; for the 36 buttons without an action, only the hover and the masking of what is below depend on it.
2. **`byte_AB9180`** (toggle of `APP_BUTTON_REPLAYMINIMIZE`): readers not looked for.
3. **Sliding bar of the studio** (`sub_50A900`): which coordinate of the button is compared to 600 and the meaning of
   `sub_4FCFF0` are not read.
4. **Origin of the time** of `sub_541FE0` (relative to the start of the replay or absolute): not read (T6).
5. **Model of the studio** (clips, bookmarks, `.Vcr` block): not read (T7).
6. **Drag and drop** and right button on the name of the profile: not read (T8).
7. **`APP_PICTURE_TEAMTHEMEMAINBACKGROUND`**: the field +632 of the car's record is assumed to be the file
   name of the VEH (same rule as `…TEAMTHEMEDDISPLAY`); without an installed file, no consequence.
8. **Texts of the replay**: meaning of the unit flag (`byte_755CF0` = km/h assumed), rounding of `sub_481B70` (to the
   nearest assumed), role of each of the two values of the times (`sub_44A730`).
9. **Offline host session**: the success of the local opening (`sub_615E20`) without an active network card is not
   established; the code does not test the Internet (H).
10. **Enumeration of the local network after "Matchmaker Did Not Respond"** and messages of the lobby: not followed.
11. **Quick chat**: which box edits which key `Quick Chat #n` (the PLR has ten of them, the page six).
12. **Families taken from the related notes** without reading again here (garage, PLR, joysticks, choice lists): their values
    and texts are those of `menu_audit.md`, `spec_garage_moniteur.md`, `spec_menus_avant_piste.md`; this note
    checked only the distribution of the classes among the tables and the handling by the port.
13. **"Save As" on an existing name**: `REPLAY OVERWRITE CONFIRM` has as "Yes" `APP_BUTTON_REPLAYRENAMECONFIRM`
    (that of the renaming); the class `APP_RF_SaveAsAndOverWrite_Button` (0x336) exists but is not in `UI.OSC`:
    overwriting through Save As seems impossible with this OSC (M, to be checked with T7).
14. **Pages opened by string**: a page reached by a name built at run time (and not by a whole string)
    would escape the walk; none was seen (the 36 dead pages agree with `spec_menus_avant_piste` §1.5 and
    `spec_menus_seance_options` §2.5, §4.2).

---

## 7. Landmarks and files

- Factories: `sub_4F0170` (`off_73C5F0`, 827 names; jump table `0x4FBBF4`), unique classes `sub_4EF550`
  (bytes `0x4F00D0`, jumps `0x4F0024`, objects kept at +0x500), `Generic_*` `sub_50E310` (`off_73DA90`, 23 names),
  reading of a gizmo `sub_50E980` ("undefined gizmo type %s").
- Base tables: widget `off_6D0990`, button `off_6CD938`, text `off_6D0AE8`, entry box `off_6D0C58`, spinner
  `off_6D0D10`, list `off_6D0B90`, scroll box `off_6C1498`, check box `off_6D1158`, picture `off_6D1418`, bar
  `off_6C2298`.
- Dispatcher of the codes `sub_4BE390`; multiplayer entries `sub_538AC0` (Matchmaker), `sub_52B200` (host session),
  `sub_4CF730` (OK of the rules), `sub_4D9180`, `sub_526CB0` (auto-join), `sub_5299A0`; reader of the tabs
  `sub_508530` (writing `sub_504350`).
- Scripts (folder `menus3_osc\`):
  `fact.py` and `gen.py` (factories → `fact.json`, `generic.json`, run in IDA by the command `py` added to
  `q.py`), `meth.py` (methods → `meth.json`), `pages.py` (pages named by the exe → `exe_pages.json`), `an2.py`
  (roots, own methods → `classes_exe.tsv`), `osc_inv.py` (→ `osc_classes.json`, `osc_pages.json`),
  `port_map.py` (handling of the port → `port_classes.json`), `pagegraph.py` (reach → `pages_table.json`,
  `pages_report.txt`), `groups.py` (→ `groups.txt`), `solo_gaps.py`, `make_spec.py` and `make_pages.py` (tables
  `classes_table.md`, `pages_table.md`), `ida.sh` (launch of a query). Raw outputs of the readings:
  `menus3_idaD\o07.txt` to `o11.txt`, `menus3_idaE\e01.txt` to `e08.txt`.
