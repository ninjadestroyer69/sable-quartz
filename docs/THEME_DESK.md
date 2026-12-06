# Desk: the menu theme of a computer desktop

**Desk** (`themes/desk`, design I) draws Open-rFactor's menus, monitor and loading screen as a computer desktop of its
own: a wallpaper with racing stripes, icons, windows with title bars that move, a taskbar with a Start menu, and the
theme's own programs beside the game's page (a notepad of records, a timing spreadsheet, a video player of the live
view, a race console, an image viewer of the track map). No real operating system's logo or look is copied: the icons,
the frames and the colours are the theme's (the mock-up's). It is one of the menu themes of
[the guide for theme authors](MODDING_THEMES.md), chosen in the launcher (Mods page, "Menu theme") or with
`~Menu Theme=1` and `MenuTheme=desk`; the game's menus stay the default. Its name in the launcher follows its language
(Desk, Bureau, Desktop, Scrivania, Escritorio, Área de trabalho, Plocha).

## The way to the track

The mock-up was found hard to read at first, so the theme keeps one obvious way to the track on every page:

- **The green button** of the taskbar (`ui.region("go", ...)`, the one `themeflow` presses) is always there and always
  says the next step: in the menus, "Take the track" opens the circuit page of the session's kind (the navigation bar's
  tab: testing, race weekend or championship) and presses its LOAD CIRCUIT, one press to the track; on a circuit's page
  it is LOAD CIRCUIT; at the monitor it is the monitor's DRIVE; on another page of a session (the garage, the settings)
  it opens the monitor and presses its DRIVE. Beside it, the steps "Menus, Monitor, Car" show where the player is.
- On the main menu a balloon points at it until it is pressed or closed, and the Paddock window repeats it as its
  default button.
- The desktop's icons open with **one** press (nothing hides behind a double click); every window opens at a readable
  place of the layout, and the Start menu lists every action too.

## What it draws

Every page of the game is drawn by the theme (`themetest`: 158 pages, none in the game's look, every widget drawn where
it takes a press, the 3D car on the five pages of `CarView`). The page shown is a window, its frame drawn by
`pagewin.lua`; its body is one of these layouts:

| Layout | File | Pages |
|---|---|---|
| Paddock | `pages/home.lua` | MAIN MENU: the three steps to the track in fieldsets (the series and its "Change…", the car and its "Change…", the session's kind as radio buttons, the circuit and its "Choose…", the next session as the profile keeps it: `game.next`), the car in 3D in a viewer (`car.view`, turned with the pointer, its livery's arrows) and the default button "Take the track" |
| Explorer | `pages/panes.lua` | the pages that choose from lists: the vehicle and its information, liveries and upgrades (VEHICLE_PAGE and its three sister pages, OWNED_VEHICLE_PAGE, the multiplayer client's four), the circuit (SELECTCIRCUITPAGE), the series, helmet, nationality and team, the championship's pages, the first start's lists: the game's tabs as a tab strip, a preview (the 3D car, else the page's largest picture: the circuit's, the series' logo), a side panel (the page's texts, the car's state and price, its properties from `car.sheet`: engine, power, torque, mass, tank, gears, and the engine's chart: its torque and power at full throttle over the revolutions, the rev limit), the page's lists side by side under their titles, its buttons in a row and its default one (LOAD CIRCUIT) at the right |
| Settings sheet | `pages/settings.lua`, `grid.lua` | every page of settings no other layout takes (the options' pages: display, sound, controls, force feedback, difficulty, rules, presets; the weather's; the session's; the championship's and the server's options): its tabs as a tab strip, its spinners, sliders and check boxes as a property grid (one or two panes; a preset's "advanced" button as its row's "Details…"), its other buttons at the foot, LOAD CIRCUIT the default one; a page with lists, edit boxes, a view or the game's pictures keeps the generic layout |
| Monitor | `pages/monitor.lua` and `apps/*.lua` | MONITORPAGE: four windows tiling the desktop as in the mock-up: the timing spreadsheet (the page's grid), the live view (the page's view, its "view of" button, the camera groups), the race console (the page's chat), and the page's own window "Your car": the session's line, four meters (fuel in litres, tyres' wear, engine temperature, damage: `game.hud`) and the session's buttons, DRIVE the default one |
| Garage | `pages/garage.lua`, `grid.lua` | BASIC GARAGE SETUPS and the four pages of the advanced garage: the mock-up's "Settings" window: the garage's pages as a tree, the setup as a property grid ("Property, Left, Right" from the page's own rows: a wide spinner without its caption is the right column; the page's titles make the sections and the columns' titles; the values the page writes on a row its "Reading"), the setups' files as an explorer (folders, files, load, default, factory, save), "Take the track" at the bottom right |
| Results | `pages/results.lua` | POST RACE MONITOR: the results as a spreadsheet (`results.tab`) where the game draws its grid, the page's view, chat and ACCEPT around it |
| Quit | `pages/exit.lua` | EXIT GAME: a "shut down" box (Quit is the game's EXIT, which ends it; Cancel goes back), the credits' button, the game's credits scrolled as a text file under it (the widget's `lines`) |
| Dialogs | `dialog.lua` | the POPUPS layer's pages: a message box over the page under it (an icon, the message, the edit box, the buttons at the bottom right, the default one the page's Enter); a dialog with more widgets keeps their places in its box |
| Generic | `generic.lua` | every other page: the page's content (its widgets but the layer's, and but the game's art) mapped into the window without being stretched, each widget drawn as a control of the desktop: tabs (the game's tab buttons, the current one raised), push buttons, list views with their columns, spin boxes (their "less" at the left end, their "more" at the right end; a spin box ends before the buttons the game puts over its right end, the player page's Create and Delete), track bars, check boxes, edit boxes, group boxes (the game's empty frames, large or holding other buttons) |

**The page's window** (`pagewin.lua`): a title bar (the page's title, from the button that opened it or the theme's
name of the page; minimise, maximise, close = the page's Escape), a menu bar (Game: the menus' actions and EXIT; View:
the theme's programs, "Tidy the windows"; Session: the green button's action and the session's own buttons; ?: getting
started, about), a tool bar (Back, Home, the layer's own buttons such as the garage's MONITOR, an address
`rF:\<series>\<folder>\<page>`), the main menu's navigation as a tree (its three branches, which are the page's branch
buttons, and all their tabs), and a status bar (the game's message line, the car, the profile and its credits, the
version). A window narrower than 900 units shows the branches as drop-down buttons of its tool bar instead of the tree.
The layer's widgets every page of a layer shares are drawn in that frame where they act: EXIT and LEAVE TRACK as the
taskbar's power button, DRIVE as the green button, the main layer's bottom bar as the status bar.

**The loading screen**: the track's loading picture behind a copy dialog ("Loading — circuit"), its thumbnail and a
progress bar of blue blocks.

## Its own functions

- **Windows** that move by their title bar, a double click maximising them; minimise to the taskbar, a press on its
  button brings them back; Start, "Tidy the windows", puts every window back at its place.
- **The taskbar**: Start (the Start menu: the menus' actions with their icons, the programs, EXIT), the green button and
  its steps, one button per window, the tray (the profile, the computer's clock: `sys.date`), the power button.
- **records.txt**: a notepad of the profile's records by circuit (`game.records`), the best laps of this run, and lines
  the player types while it is the active window.
- **What it keeps** (the theme's store, `sys.save` and `sys.load`, `persist.lua`; nothing is written during the tests): the
  places of the programs' windows the player moved (by class of screen, as shares of the desktop; Start, "Tidy the
  windows", forgets them), the notes' lines, the start balloon closed. A program without the store keeps them for the run.
- **The timing spreadsheet** (`standings.tab`): the session's order with its row numbers, its columns' letters, a formula
  bar and three sheets: the race (position, driver, last, best, gap, laps, stops; the sectors in the wide classes), the
  laps of every car (`game.laps`) and the sectors. The session's best in purple, the player's in green, the player's
  row outlined; a press on a row watches that car, as the game's grid does.
- **The live view** in a video player: the monitor's 3D view, its clock and progress, the camera groups
  (`game.cameras`), the car watched; a press on the picture enlarges it as the game's own press does.
- **The race console**: the session's events as a terminal (laps, the session's best, personal bests, pit entries,
  the green flag, the game's messages, the page's chat) and a command line (`help`, `drive`, `garage`, `monitor`,
  `next`, `finish`, `watch N`, `cam N`, `clear`), each command a press of the page's own widgets or of the theme's.
- **The track map** in an image viewer (`game.map`): the circuit from above, its pit lane, the cars with their positions;
  a press on a car watches it.
- **Getting started**: a sticky note of tips (the green button, the windows, the monitor's programs, the pad).

## Screens, languages, input

- **Every class of screen** (`layout.lua`): the icons in two columns (standard and wider), one (compact, or a narrow
  screen), a row on top (stacked), none on a short screen (the PS Vita's 960 x 544, 640 x 480: the page takes the
  desktop, the icons are the Start menu's); the notes' column at the right only when the page keeps 900 units; the monitor's four
  windows tile the desktop in every class (stacked: the live view, the spreadsheet, the car, the console in the taskbar;
  compact: the last lap hidden; wide and wider: the sectors added). The interface keeps to the safe zone: in the very
  wide and triple classes the wallpaper goes on over the sides. The unit is the screen's scale, at least 0.8, so that no
  text falls under 11 pixels; a list scrolls rather than shrinks.
- **The eight languages of the game**: the game's words come from its dictionary (the pages' captions, the tabs,
  "Back", "Cancel", "OK"; the game's capitals written as labels: "CHOIX DE LA CATÉGORIE" becomes "Choix de la
  catégorie"), the theme's own from `lang/<Language>.txt` (196 lines in each of English-UK, English-USA, French,
  Deutsch, Italian, Spanish, Portuguese-BR, Czech). Buttons are measured on their text, so the longest translation fits.
- **Fonts**: IBM Plex Sans (regular, medium, semibold, bold, bold italic) and IBM Plex Mono (regular, medium), the
  mock-up's, SIL Open Font License 1.1, fetched by the build (`FONTS.txt`); they cover the languages' letters.
- **Input**: the mouse (and the PS Vita's cursor, its cross, a finger on its screen); the wheel scrolls lists and steps
  spin boxes; the keyboard and the pad move a focus between the controls (the arrows or the d-pad, Tab), Enter or Cross
  presses it, left and right step a spin box or a track bar, up and down move in a list; Triangle (F1) opens the Start
  menu, Square is the green button, L1 and R1 go from window to window; Escape and Circle keep the game's meaning (the
  page's Escape). On the PS Vita, Cross presses the focused control after the d-pad moved it, else where the cursor is.

## Limits

- The port's on-screen keyboard (the Vita's and the pad's) and the menu of Escape in the car are drawn by the port, not
  by themes (`MODDING_THEMES.md`).
- The generic layout keeps the game's places of a page's widgets: a page the theme does not lay out itself looks like
  the game's page in the desktop's controls.
- The live view and the track map show during a session only; the map needs the track's AIW.

## Testing it

- `theme=desk themetest themeshots`: every page, its picture (`themetest/NNN.tga`).
- `theme=desk themeflow`: the whole way through the theme's own input (the green button `"go"`, the track, DRIVE, back to
  the monitor, LEAVE TRACK, EXIT, EXIT GAME's EXIT).
- `themesizes=...`: the theme in every class of screen from one window.
- A file `dev.txt` in the theme's folder (never shipped) makes the theme write its zones to `log.txt` every second
  (`DESKZ` lines: each zone's key, the widget's kind and target, its rectangle, a list's rows), and F11 takes a
  picture (`sys.shot`): a script can then press them where they are as a player would, through the port's test file
  `window.txt` (`click X Y`, `capture NAME`).
