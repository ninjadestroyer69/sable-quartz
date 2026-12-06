# Retro 98: a menu theme

**Retro 98** (`themes/retro`, the launcher's "Retro 98", "Rétro 98" in French) draws Open-rFactor's menus, monitor and
loading screen as a racing game of the late nineties: a clear sky, frosted glass panels, silver pill buttons, one glossy
blue button for the thing to do next, big italic titles in Titillium Web. It is a theme of the port's menu themes (port
choice `~Menu Theme`; the guide for theme authors: [MODDING_THEMES.md](MODDING_THEMES.md)): it changes nothing of the
game's menus, which stay the default, and every button it shows acts through the same functions as the game's own page.

## What it draws

Every page of the game is drawn by the theme (none falls back to the game's look: `themetest`, below). The pages it lays
out itself:

| Page | Its layout |
|---|---|
| MAIN MENU (`pages/main_menu.lua`) | The design's "Choose a mode": the logo, the modes as picture tiles (Test day, Race weekend, Championship from the navigation bar's tabs; Multiplayer; the Garage with your car turning in 3D), the chosen mode's glass panel (the circuit's map, its event, the series, the car; the next weekend as the profile keeps it, `game.next()`: its sessions, the race's laps or minutes, the opponents, the start and the weather; "Change circuit" and the blue "Start", which opens the mode's circuit page and presses its LOAD CIRCUIT, as a player does), the settings, replays and profile pills, and the navigation bar's three branches as pills, the open one's tabs a row of pills over them (the panel and the tiles move up for it: nothing is covered), EXIT. A tile is chosen with one press and started with a second. |
| VEHICLE_PAGE, VEHICLE_PAGE_INFORMATION, VEHICLE_PAGE_SKINS, VEHICLE_PAGE_PARTS, OWNED_VEHICLE_PAGE, VEHICLE DEV ONLY (`pages/vehicle.lua`) | The garage: your car in 3D on a showroom's floor of light (it turns with the mouse), its liveries as round numbered buttons with the livery's name, the car's name in big italics over its series, number, team and state; on the right the page's tabs as pills and its glass panel (the teams' and cars' lists, buy and sell; the technical sheet; the liveries; the upgrades), the blue "Take to the track". |
| The technical sheet (VEHICLE_PAGE_INFORMATION) | A new function of the theme: the car's figures in two columns (engine, manufacturer, maximum power and torque with their engine speeds, mass, power-to-weight, rev limit, gears, fuel tank, driver, odometer, credits spent, selling price), from `car.sheet()` (in the player's units) and the game's own description of the car (the `vehicle.uit` lines the page lists); the power and the torque against the engine speed (the engine's curve at full throttle, the power computed from it, their peaks written on them); the team's lines; under it the "Preparation" panel of `car.upgrades()` (a LED per level). |
| MONITORPAGE, MONITORPAGEIRC, MONITOR MAXIMIZED, MONITOR MAXIMIZED IRC, POST RACE MONITOR (`pages/monitor.lua`) | The design's monitor: the session and its clock, the circuit in big italics, your position, lap and best lap; the standings on glass (your row a blue pill; the team, the last lap and the three sectors from a wide screen; a press on a row watches that car), the session's live picture framed in white with its LIVE tag, the car watched and the camera groups as pills, the circuit from above (`game.map()`: the white road and its blue line, the pit lane, every car, yours red) and the air, track and sky, your car's fuel (litres), tyres' wear and temperature, damage, speed, gear and engine speed, last lap as aqua bars (`game.hud()`), the chat when the page has it, the session's buttons as pills and DRIVE (or ACCEPT) the blue one. |
| The circuit's pages (SELECTCIRCUITPAGE, CIRCUIT INFORMATION, TRACK INFORMATION, OPPONENT INFORMATION, the four weather pages, CAREER_NEXT_RACE, CAREER NEXT RACE STANDINGS) | The generic panel beside a column of the circuit: its name, its thumbnail and its map of the menus (`game.track()`). |
| The player's pages (BASICPROFILEPAGE, the profile's pages) | The generic panel beside the driver's card: the profile, its credits and experience, the series, the car, its records on the circuit chosen (`game.records`). |
| The controls' pages (the controllers, their rates, dead zones and mappings, force feedback; in the menus and in a session) | The generic panel beside the controls' test: the steering, the pedals and the handbrake live as aqua bars (`game.inputs()`), the controllers plugged in, lit, with their force feedback (`game.controllers()`). |
| The garage's pages in a session (BASIC GARAGE SETUPS, the advanced setup pages) | The generic panel beside the setup's card: the car and the setup's general lines as the garage writes them (`game.setup()`). |
| EXIT GAME (`pages/exit.lua`) | A sunset tile, the game's credits scrolled by the theme (their titles, texts and pictures; the series' after "More Credits"), a farewell with the profile's summary when a series has none, the credits' switch, and EXIT as the blue button (pressed there, the game ends, as in the game). |
| The dialogs (the POPUPS layer) | A window of the late nineties: a glossy blue title bar with the dialog's title and a round close button (its EscTarget), the dialog's widgets on white glass, over the page veiled. |
| The loading screen | The circuit's loading picture, the circuit's name on glass, a bar of blue blocks filling one by one. |
| "Files to download" | The port's box of a multiplayer server's files, as a window with its two answers. |

Every other page is drawn by the theme's **generic layout** (`generic.lua`, `main.lua`): a header (the page's family in
spaced capitals: Settings, Controls, Garage, Circuit, Championship, Multiplayer, Replays..., the page's own heading in
big italics, the circuit in a session), the page's widgets in a glass panel (their places in the page kept, the page's
extent mapped without stretching), and beside it either the MAIN layer's navigation (the series' logo, the three
branches with all their tabs, the page shown marked, EXIT) or the family's picture tile. A page with a column of its
own (the player's, the circuit's, the controls', the garage) puts the MAIN layer's branches as pills in the header, the
open branch's tabs a row of pills under them, its panels under that row. A session's layers put their
"Monitor" and "Leave the track" in the header. The widgets are the theme's: silver pills (the tab of the page shown in
blue; the buttons that start the driving blue and glossy), lists on white with the chosen row a blue pill, spinners
with two round arrows (their box ending before the buttons the game puts over their right end: the player page's Create
and Delete), aqua sliders with a round knob, LED check boxes, white text boxes ringed in blue while they type;
the game's picture buttons get their words (Back, More) or their symbols (the replay's transport, refresh, stop, add).

## New functions

- The **technical sheet** of the car (above), and its power and torque diagram.
- The **mode tiles** of the main menu, the garage tile with the car in 3D, the chosen mode's panel with its two-step
  start.
- The **navigation column** of every MAIN page: all the game's menus one press away, the page shown marked.
- The **liveries as round buttons** (a press goes straight to that livery, through the game's own livery step).
- The **windows** of the dialogs, the **block bar** of the loading screen, the **farewell** of the exit page.
- The **cards of the families** beside the generic panel: the driver's (with the records), the controls' live test, the
  setup's.
- The **circuit from above** in the monitor, every car on it; the **date and time** in the profile's pill
  (`sys.date()`), in the language's short names.
- Each function of the interface the theme uses beyond the first one is tested before use (`if car.sheet then`): the
  theme runs on any version of the interface 1.

## Screens and languages

The six classes of the interface: stacked (portrait: the tiles in a grid under the chosen one, the monitor's picture on
top), compact (the garage's car and panel side by side, narrower columns), standard (the design as it is), wide (the
edges keep their size, the middle grows; the monitor's standings add the team, the last lap and the sectors), very wide
and three screens (the interface in the safe zone, the sky and its road going on over the sides). Every measure is the
1600 x 900 design's times `s`; no text is under 11 pixels (lists scroll). The game's eight languages: the game's own
words through its dictionary (the captions, the tabs, the headings), the theme's in `lang/` (English UK and USA, French,
German, Italian, Spanish, Brazilian Portuguese, Czech); the font covers Latin Extended-A.

## Limits

- The port's on-screen keyboard (PS Vita, pad) and the car's menu of Escape are not themed by the interface yet.
- The practice's, qualifying's and warm-up's lengths are not the profile's (the track's and the series'): the main menu
  names the sessions that run, not their minutes.
- The car's wheelbase, tracks, tyres and gear ratios are not read outside a session: not on the sheet.
- The theme draws everything with the interface's shapes (no picture but its preview): its edges are not smoothed.

## Testing

`theme=retro themetest` (with `themeshots` for a picture of each page): 158 pages, none in the game's look, every widget
that takes a press drawn where the theme takes it, the navigation and the spinners through the theme's own input, the 3D
car on the six CarView pages. `theme=retro themeflow` goes the whole way through the theme's own presses (its "go" is
the main menu's START). `themesizes=` draws it at any size off the screen.
