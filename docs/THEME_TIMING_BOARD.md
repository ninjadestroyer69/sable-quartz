# Timing Board: the menu theme of a race control's timing wall

**Timing Board** (`themes/timing`, design C) draws Open-rFactor's menus, monitor and loading screen as the timing wall
of a race control: black tiles with a hairline border, an amber accent (`#FFB000`), a cyan second colour for bars and
outlines, every figure and label in IBM Plex Mono, the titles and buttons in Chakra Petch, the drivers' names in IBM Plex
Sans. It is one of the menu themes of [the guide for theme authors](MODDING_THEMES.md), chosen in the launcher (Mods
page, "Menu theme") or with `~Menu Theme=1` and `MenuTheme=timing`; the game's menus stay the default.

## What it draws

Every page of the game is drawn by the theme (the test word `themetest`: 158 pages, none in the game's look, every
widget drawn where it takes a press). Its layouts:

| Layout | File | Pages |
|---|---|---|
| The main menu | `pages/main_menu.lua` | MAIN MENU: the design's grid of tiles: the amber TRACK tile (the next session as the profile keeps it: its circuit, mode, field, weather and start time, `game.next`; pressed, the chosen mode's circuit page, then its LOAD CIRCUIT: one press to the track), the car's tile with the 3D car (`car.view`, turned with the pointer, the livery's arrows), the modes' tiles (test day, race weekend, championship, multiplayer: the navigation bar's own tabs), circuit, replays, settings, profile |
| The monitor | `pages/monitor.lua` | MONITORPAGE, MONITORPAGEIRC and the multiplayer grids (MPCLIENTGRID, MPHOSTGRID and their IRC pages): the session's bar (session, circuit, clock in amber, conditions, the monitor's tabs), the standings as the timing board, the live view and its cameras, the track seen from above with the cars on it (`game.map`), your car's four cells (the tyres' wear, the fuel in litres, the tyres' temperatures, the damage: `game.hud`), the messages and the chat, the session's buttons, LEAVE TRACK and DRIVE |
| The results | `pages/results.lua` | POST RACE MONITOR: the podium's three tiles, the classification, the replay's view, the chat, ACCEPT |
| The end of the day | `pages/exit.lua` | EXIT GAME: the day's timing sheet, then QUIT (the game's EXIT, which ends it), BACK, MORE CREDITS, and the game's credits (their lines, the series' after MORE CREDITS) scrolled by the theme |
| The board | `pages/board.lua` | every other page that is not a dialog: the page's widgets taken out of the game's 800 x 600 places and set again on the board (below) |
| The dialogs | `dialog.lua` | the POPUPS layer's pages and the port's "Files to download" box: a card over the page under it |
| The generic layout | `generic.lua` | the fallback of a page no layout takes: its widgets at their places, in the board's style |
| The frame | `chrome.lua` | the header (OPEN rFACTOR, the series, the profile, the credits, the local time, the layer's buttons: EXIT, MONITOR, LEAVE TRACK), the main menus' index (the navigation bar's three branches and all their tabs on one dense line), the footer (your last lap of the day, your personal record on the chosen circuit (`game.records`), the message line, the keys, which can be pressed) |

**The board** (`pages/board.lua`) is the theme's own layout for the settings, the lists and the choices (profile,
series, vehicle and its liveries and upgrades, circuit, weather, session settings, championship, every option page,
the garage's pages, replays, multiplayer lobby and servers, server creation). It reads the page's model and sets:

- the page's title (its big text) beside its tabs: the rows of buttons that open the page's sister pages, the current
  one lit in amber (the game writes the current tab as a text; the board finds it in the row);
- its values as the board's tables: one line a setting, its name (its caption or the text beside it), its value
  (spinner, gauge, check box, text box) and the button that opens its detailed page; the cells of one line side by side
  under their headings (the garage's four corners, the session's check box and its weather); the tyres' temperatures
  and pressures the garage writes per corner as lines of their own; the settings' presets in a side column;
- its lists as timing tables, titled by the text over them;
- the controls pages' input test (the steering, throttle, brake and clutch the game reads) as the board's bars;
- its 3D car (on the vehicles' pages), its 3D view or its pictures of the game's data (a track's map, a flag) in a
  showcase;
- its other texts in an information panel, its other buttons in the action bar (LOAD CIRCUIT, CREATE SEASON... in
  amber), its back links ("‹ PLAYER").

## Its new functions

- **The timing wall** (the monitor's TIMING tab): the standings across the screen with every driver's laps, last lap,
  best lap, current sectors, best sectors, ideal lap (the sum of his best sectors), gap to the leader, interval to the
  car ahead and a trace of his last laps; the session's best sector or lap in purple, a personal best in green; the
  timing's events as they come (a new fastest lap, a personal best, a session's best sector). The game's own best
  sectors and laps (`game.standings`, `game.laps`) fill it; the theme adds the current sectors and the events as they
  come (`timing.lua`).
- **The gap on track**: the monitor's standings show each car's gap to the leader as a bar.
- **The day's timing sheet**: the EXIT GAME page lists every session timed this run (circuit, session, your laps, your
  best, the session's fastest lap and its driver); the footer shows your last lap and your personal record on the
  chosen circuit, as the design's footer.
- **One press to the track**: the main menu's TRACK tile opens the chosen mode's circuit page and presses its LOAD
  CIRCUIT. It is the theme's `"go"` (`ui.region`), which the test word `themeflow` presses.
- **The track map**: the monitor's panel draws the track from its AI path, where each sector starts, and every car on
  it, you in amber.
- **The car numbers and the race's end**: the timing wall shows each car's number; a car out of the race shows DNF or
  DQ in the gap's column.

## Every screen and every language

The six classes of `sys.screen()`: stacked (portrait: the tiles in one or two columns, the monitor's live view on top),
compact (4:3, 5:4: the monitor hides the class and last columns), standard (the design as it is), wide (the car's tile
and the standings' columns grow: S1, S2, S3 added), very wide and three screens (the interface in the safe zone, the
timing wall's grid continues over the sides). Every size is in `s`; no text is under 11 pixels (the lists scroll). The
game's texts come from its dictionary (`lang.tr`, the page's widgets); the theme's own (`lang/<dictionary>.txt`) are in
the game's eight languages; every button measures its words and fits the longest translation; capitals keep their
accents (`lang.upper`). The fonts cover the eight languages (Latin Extended-A for Czech).

## Its limits

- The main menu's circuit tile draws an outline icon, not the chosen track's map (the interface gives the map's picture,
  not its proportions; the monitor draws the real track from `game.map`).
- The timing's events and the current sectors are what the theme saw while it drew the session.
- The "day" is the run: nothing is written to disk.
- The menu of Escape in the car and the port's on-screen keyboard (PS Vita, pad) are not themable (the system's).
- The game's credits animation of EXIT GAME is the game's own drawing; the theme shows the day's sheet there instead.

## Files

`theme.ini` (its name and description in the launcher's languages, `CarView`), `FONTS.txt` (Chakra Petch from Google
Fonts' repository, IBM Plex Sans and Mono from IBM's release v6.4.0, each at a fixed commit with its SHA-256),
`LICENSE.md`, `preview.png` (drawn by the project), `main.lua`, `style.lua` (the colours, fonts and measures),
`widgets.lua` (every widget in the board's style, the input: pointer, wheel, pad focus), `chrome.lua`, `dialog.lua`,
`generic.lua`, `timing.lua`, `pages/*.lua`, `lang/*.txt`.
