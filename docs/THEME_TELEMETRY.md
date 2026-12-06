# Telemetry, the menu theme of machined metal and data screens

**Telemetry** (`themes/telemetry`, design E) draws every page of Open-rFactor's menus, its monitor and its loading
screen as a pit garage's data screens: dark machined panels with a big rounded corner, red accents, yellow labels,
figures in a monospaced face, a dashboard in the footer and a round red button at the thumb. It is one of the menu
themes of the port's choice `~Menu Theme` (the guide for theme authors: [MODDING_THEMES.md](MODDING_THEMES.md)); the
game's menus stay the default and are not changed by it.

## The frame of every page

- **The header**: OPEN rFACTOR and its rF1 badge, the red lines across the screen, the page's title (the game's own
  words: the caption that opened the page, the page's current tab or heading; the theme's for the few pages without
  one), the series and the circuit (in the menus) or the circuit and the session (in a session), the driver.
- **The tabs**: in the menus, the main menu and the navigation bar's three branches (the open branch's tabs a row of
  keys under the header's tabs, from under their branch's tab, the panel under them: the game's navbar hangs them under
  their branch's button and pushes the rest down; a press on the open branch folds it, on another opens it on the main
  menu); in a session, MONITOR, GARAGE, TIMING (the theme's timing sheet) and TELEMETRY (the game's
  TELEMETRY page, which the game left empty), with the conditions as the blue `i` key.
- **The panel**: the page in the machined panel; the page's own row of tabs (the game's buttons that open the pages of
  the same rank: vehicle and information, liveries, upgrades; circuit, options, opponents; the garage's pages; the
  controls' pages) becomes the panel's tabs, under the settings' family (presets, realism, rules, controls, display,
  sound) on the settings' pages.
- **The footer**: the way back on the left (EXIT on the main menu, LEAVE TRACK in a session, back elsewhere), the
  slanted keys (options, controls, realism, profile, replays in the menus; options, controls, realism, display, sound in
  a session), the round red button: TRACK on the main menu (the mode's circuit page, then LOAD CIRCUIT: the launch is the
  button named `"go"` for `themeflow`), LOAD CIRCUIT on the circuit's pages, DRIVE at the monitor, TRACK in the garage
  (back to the monitor, then DRIVE), ACCEPT after the race, EXIT on EXIT GAME; CONTINUE on the vehicle's pages. The pad's
  triangle presses it.
- **The game's message line** (a refusal, a hint) is a yellow strip at the panel's foot while there is one.
- **Dialogs** are a data card over the page under it (dimmed), their widgets in their places.

## The pages with a layout of their own

| Pages | Layout |
|---|---|
| MAIN MENU | the car's band (the 3D car between its livery's arrows, its name, series and number, its class, team, livery, power and mass from `car.sheet()`, the engine's torque and power against the revs), the single player's and the multiplayer's entries (the navbar's tabs), the last session's data screen (its lap times as a chart, its best, average and top speed) or, before any, the next session's facts (`game.next()`: the opponents, the sessions run, the race's end, its start, its weather) |
| VEHICLE_PAGE and its pages, OWNED_VEHICLE_PAGE, the multiplayer client's, the career's and the first start's vehicle pages | the car's band with the 3D car, the team's own pictures, the page's tabs, its lists and keys below |
| SELECTCIRCUITPAGE, CIRCUIT INFORMATION, OPPONENT INFORMATION, the weather pages, TRACK INFORMATION, the host's circuit pages | the circuit's card (its name, its map, its description lines) beside the page's lists and settings |
| The settings' pages (in the menus and in a session), the championship's options, the server's rules | the settings sheet: groups under their headings, a yellow label and a value between its - and + keys, rails, lights; the five presets on a data screen; the controllers' test gauges (`game.inputs()`) |
| The garage's pages | the setup sheet (the four corners side by side), the car seen from above with its tyres' temperatures, pressures and wear, its brakes' and engine's temperatures (`game.hud()`), the gearbox's chart (ADVANCEDGARAGEPAGE5), the setup's changes |
| MONITORPAGE, MONITORPAGEIRC, POST RACE MONITOR | the classification, the live view in its bolted bezel with the watched car's line, its sector, its lap's time and its last lap against its best, the camera keys with their lights, the speed along the lap, the session's screen (time or laps, conditions, fuel in litres, laps, the session's keys, the chat) |
| TELEMETRY, TRACK MAP | the theme's data screens (below) |
| EXIT GAME | the credits the game scrolls (`lines`), the key to the series' credits, EXIT as the round button |
| The loading screen | the track's picture under a dark veil, its name, the bar as a row of red segments |

Every other page is drawn by the theme's generic layout inside the panel: the page's own places kept and mapped
without stretching, each widget the theme's (a metal button, a data table, a spinner with its keys, a slider, a check
box with its light, a text box on a data screen). A button the game puts over a spinner's rectangle stays beside its
box: over its right end (the player page's Create and Delete) the box ends before it, over its left part (the arrow to
the spinner's page) the caption keeps to its right. `themetest`: the 158 pages drawn by the theme, none in the game's
look, every widget drawn where it takes a press.

## The theme's own functions

- **The timing sheet** (the TIMING tab over the monitor): every car's laps, best and last lap, best sectors and ideal
  lap (the sum of its best sectors), the session's bests in purple and the personal bests in green; the chosen car's
  last laps as bars against its best, its sectors against the session's best, its ideal lap.
- **Telemetry** (the game's empty TELEMETRY page): the speed along the lap (the best lap, the last one, the lap being
  driven) with a cursor that reads both speeds at a point, the time gained or lost on the last lap against the best
  along the lap, the throttle, the brake and the gear (or the engine's speed); the laps of the session (times,
  sectors, their gap to the best) and its figures (your best, the session's best, the ideal lap, your average, the top
  speed). The port records the player's laps while driving (`game.trace()`); the theme also keeps the watched car's
  speed while the monitor is shown.
- **The setup's changes** (the garage's data screen): every setting that differs from the factory's setup, whatever
  garage page shows it (`game.setup()`), with its steps; every value changed since the start of the session (the
  values the garage's pages showed), from → to with its change, and a key that takes the values now as the new start.
  Each value changed is lit in the sheet with its change beside it.
- **The gearbox's chart**: each gear's line of the engine's speed against the car's, from the gears' overall ratios
  and the rev limit as the page writes them.
- **The tyres' view**: the car seen from above with the three tread zones' temperatures of each tyre in colour, its
  pressure, wear and brake temperature, the oil's and the water's temperatures.
- **The track map** (TRACK MAP): the circuit from its AIW (`game.map()`: the path, the pit lane) with every car where it
  is, beside the order.
- **The last session** (the main menu): the last session's lap times as a chart, its best, average and top speed; the
  last eight sessions are kept from one run to the next in the theme's own store (`sys.save`, `sys.load`: their tracks,
  names, lap times, bests, averages and top speeds, nothing else).
- **The engine's curve** (the main menu's car band): the torque at full load against the revs (`car.sheet().curve`), the
  power computed from it, the rev limit.

## The pad

The d-pad moves the focus through the page's keys and widgets (in the layouts of the theme's own: through all of them,
the pad's left and right adjusting a value in focus), the cross presses, the circle goes back (the game's), the triangle
presses the round red button, L2 and R2 the header's tab before and after, L1 and R1 the livery before and after on the
car's pages.

## Screens and languages

The six classes of the interface: in portrait the header on two lines, the panel's columns stacked, the footer's keys
over the way back and the round button; compact (4:3, 5:4, 3:2) narrower columns (the classification keeps the
position, the driver, the best lap and the gap); standard as the design; wide and beyond the classification adds the
class, the laps, the last lap and the three sectors, the middle grows; very wide and three screens keep the interface in
the safe zone, the lines, hatch and dashboard going on over the sides. No text under 11 px; the gaps follow the
faces' heights. On a small screen the garage's sheet comes first (its lines closer, a value alone on its line as wide as
two when one would cut it) and its data screens take the room it leaves (the setup's changes as their two counts and
the key when that room is short, none when there is no room); the monitor's session keys get lower, then side by side,
to leave the chat its lines.

Its texts in the game's eight languages (`lang/`), the game's dictionary for every text the game has (its pages'
captions, the navbar's tabs). Its fonts: Saira Condensed, Saira Semi Condensed (Latin Extended-A: Czech) and Share
Tech Mono for the figures (a text it cannot draw, Czech names, falls back to Saira).

## Limits

- The port's on-screen keyboard (the PS Vita's and the pad's) and the car's Escape box are drawn by the port, not by a
  theme.
- The trace of a lap needs a timed lap (`game.trace()`); the theme's own record of the watched car only fills while the
  monitor is shown.
- The car's figures the interface does not give out of a session (the gears' ratios, the wheelbase, the tyres' radius)
  are not shown; the gearbox's chart reads the garage's own values.
- Its pictures: one tile of hatch and the launcher's preview, drawn for the theme (`themes/telemetry/LICENSE.md`).
- A test copy of the theme may hold a `debug.txt` (pictures of each page with `sys.shot`, a tour of pages): the theme as
  shipped has none.
