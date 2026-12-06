# Menu themes: a guide for theme authors

A **menu theme** draws Open-rFactor's menus, its monitor and its loading screen its own way: another layout, other
colours and fonts, new functions (a timing sheet, a console, telemetry views), for every page of the game. A theme is a
folder of [Lua 5.4](https://www.lua.org/manual/5.4/) scripts and pictures. It never replaces the game's functions: every
button, list, spinner and slider it shows acts through the same functions as the game's own page (the menus of
`UIData/UI.OSC`), and the game's menus stay the default. The port's choice is `~Menu Theme` (`game/port.h`; manual
"Menu themes (port choice)"); the code is `game/theme.c` (the theme's life, its sandbox), `game/theme_api.c` (the
interface below), `game/themefont.c` (its fonts) and the main loop's host functions in `game/main.c`.

The example theme is **Pit Wall** (`themes/pitwall`): read it beside this guide. Its `generic.lua` draws any page of the
game in the theme's style; copy it to start a theme.

The other themes shipped, each with its own page: [Timing Board](THEME_TIMING_BOARD.md) (`themes/timing`, a race
control's timing wall).
The other themes shipped with the program each describe their layouts, their own functions and their limits in their
folder: **Paddock** (`themes/paddock/README.md`: a bright TV studio, the broadcast's graphics).
**Desk** (`themes/desk`, a computer desktop: windows, a taskbar whose green button always leads to the track, a timing
spreadsheet, a live view, a race console) has its own page: [THEME_DESK.md](THEME_DESK.md).
The themes shipped with the program have their own pages: **Retro 98** (`themes/retro`), a racing game of the late
nineties with a technical sheet of the car: [THEME_RETRO.md](THEME_RETRO.md).
**Engineer** (`themes/engineer`, design F: the race engineer's station, its garage read as data) has its notes in its
own file, [themes/engineer/THEME.md](../themes/engineer/THEME.md): its layouts, the functions of its own, its limits.
**Telemetry** (`themes/telemetry`, machined metal and data screens; its timing sheet, telemetry, setup's changes and
tyres' view): its layouts, its own functions and its limits in [THEME_TELEMETRY.md](THEME_TELEMETRY.md).

## Choosing a theme

- **PC.** The launcher's Mods page, under "Mod menus": "Menu theme", the game's menus (the default) or one of the themes
  found in the `themes` folder beside `rfpc.exe`. It writes `~Menu Theme=1` and `MenuTheme=<folder>` in `rfpc.ini`
  (`ThemesDir` names another folder of themes). "Screens for the menu theme" is `~Theme Screens` (below).
- **PS Vita.** `~Menu Theme=1` and `~Menu Theme Name=<folder>` in `rfvita_options.ini`; the themes are the VPK's
  (`app0:themes`), or `ux0:data/rfvita/themes` when that folder is there.
- `~Mod Menus=1` comes first: a mod's menus are the mod's, no theme is used.
- The themes are shipped with the program (the repository's `themes/`, copied by the build beside `rfpc.exe` and into
  the VPK).

## The theme's folder

```
themes/<name>/
  theme.ini          the description (below)
  main.lua           the first script (theme.ini's Main)
  *.lua              the theme's other scripts (require "pages.monitor" reads pages/monitor.lua)
  lang/<Language>.txt  its own texts, one file per game dictionary (English-UK.txt, French.txt...)
  fonts/, images/... its fonts (TrueType), pictures (PNG, TGA, BMP, JPEG, DDS), any data file
  FONTS.txt          (in the repository) fonts the build fetches into fonts/: "<file> <SHA-256> <URL>" a line
```

`theme.ini`:

```ini
[Theme]
Name=Pit Wall                 ; its name in the launcher
Name.fr=Pit Wall              ; Name.<code> and Description.<code>: the launcher's languages (lang/README.md's codes)
Author=Open-rFactor
Version=1.0
Description=A race engineer's pit wall: ...
Description.de=Die Boxenmauer eines Renningenieurs: ...
Preview=preview.png           ; a picture of the theme
Api=1                         ; the interface it is written for (sys.api); a theme asking for more is refused
Main=main.lua                 ; its first script
CarView=MAIN MENU, VEHICLE_PAGE  ; the pages that choose the car, where it shows the 3D car (car.view)
```

**The 3D car is required:** every theme shows the menus' car with `car.view` on its choice of the car. `CarView` names
those pages (each a page of the menus with the showroom or the vehicles' lists); a theme without it, or naming another
page, is refused with a line in `log.txt`, and the game's menus are used. `CarView` may take several lines (their pages
added, in order); 2047 characters in all at most: a theme beyond is refused the same way (`theme.ini's CarView lines are
over 2047 characters in all`).

## The theme's life

The theme's `main.lua` runs once at the start, after the game's menus are read; it defines global functions that the
program calls (each is optional):

| Function | When |
|---|---|
| `on_load()` | once, after `main.lua` ran |
| `on_resize(screen)` | at the start and whenever the window changes size: the theme lays itself out again at once |
| `on_screen(kind, page)` | the game shows another screen (`kind` `"menus"`, `"monitor"`, `"replay"`, `"loading"`) or page (its UI.OSC name) |
| `on_language(file)` | the game's dictionary changed (a series that loads another one): the theme's texts are read again first |
| `on_frame(dt)` | every frame of the menus and the monitor: the theme draws the whole screen (`dt` seconds since the last) |
| `on_input(ev)` | each input event; return `true` when the theme took it |
| `on_loading(fraction)` | each picture of a track's load (0 to 1): the theme draws the loading screen |

```lua
function on_frame(dt)
  local page = ui.page()
  gfx.rect(0, 0, screen.w, screen.h, "#0E0F11")
  gfx.text("fonts/Barlow-Medium.ttf", 24, 32, 20, lang.upper(page.name), "#ECEDEE")
end
```

`on_input(ev)`: `ev.type` is `"move"`, `"down"`, `"up"` (`ev.button` `"left"`, `"right"`, `"middle"`), `"wheel"`
(`ev.dir` +1 forward), `"key"` (`ev.key`: `"enter"`, `"escape"`, `"tab"`, `"up"`, `"down"`, `"left"`, `"right"`, `"pageup"`,
`"pagedown"`, `"home"`, `"end"`, `"delete"`, `"backspace"`, `"space"`, `"f1"`..`"f12"`, or `"char"`; `ev.char` the
character typed, UTF-8) or `"pad"` (`ev.button`: `"up"`, `"down"`, `"left"`, `"right"`, `"cross"`, `"circle"`, `"square"`,
`"triangle"`, `"start"`, `"select"`, `"l1"`, `"r1"`, `"l2"`, `"r2"`); `ev.x`, `ev.y` the pointer in pixels. What the theme
leaves (it returns `false` or nothing) has the game's meaning, as the game's menus with the mouse and the pad:

- Enter presses the page's EnterTarget, Escape its EscTarget or goes back a page.
- The wheel scrolls the list under the pointer (as `ui.scroll`, the theme's view of it following: `ui.first`).
- The pad's Circle goes back a page, Start is the EXIT button; up and down move the selection of the list under the
  pointer, left and right step the spinner or slider under it; L1 and R1 open the page's tab before or after (the
  navbar's tabs of the open branch); L2 and R2 scroll the list under the pointer by six rows, the right stick by rows.
- The pad's Cross is the left button at the pointer while it is held (the stick moves the pointer, as the game's
  cursor): `"down"` then `"up"`, so a theme's buttons need nothing more. A theme that moves a focus of its own with the
  d-pad or the arrows (it takes their `"pad"` or `"key"` events) gets the Cross as `"pad"`, `"cross"` first, until the
  pointer moves again; the Cross it leaves is the left button.

While a text box has the keyboard, the keys type into it (the theme gets no key events). On the PS Vita the menus'
cursor is the pointer and the Cross follows the same rule; a finger on the screen is the left button where it is.

## The interface

Positions and sizes are pixels of the screen. Colours are strings `"#RRGGBB"` or `"#RRGGBBAA"`, or what `gfx.rgba` gives.
Texts are UTF-8. Every function checks its arguments: a wrong one is an error of the script (the theme stops, below).

### gfx: drawing

| Function | |
|---|---|
| `gfx.rect(x, y, w, h, colour)` | a rectangle |
| `gfx.gradient(x, y, w, h, top, bottom [, vertical])` | a gradient (`vertical` false: left to right) |
| `gfx.poly({x1, y1, x2, y2, ...}, colour)` | a convex polygon (cut corners, arrows) |
| `gfx.line(x0, y0, x1, y1, width, colour)` | a line |
| `gfx.image(file, x, y [, w, h [, colour [, u0, v0, u1, v1]]])` | a picture of the theme (its own size without w, h; tinted; a part of it); `true` when drawn |
| `gfx.image_size(file)` | its width and height |
| `gfx.game_image(name, x, y, w, h [, colour])` | a picture a page of the game shows (its MAS name, or the file a widget's `images` gives) |
| `gfx.clip(x, y, w, h)`, `gfx.unclip()` | what is drawn outside the rectangle is cut |
| `gfx.text(font, size, x, y, text [, colour [, align [, w]]])` | a text, `y` its line's top; `align` `"left"`, `"center"`, `"right"` (in `x .. x + w` with `w`); its width |
| `gfx.measure(font, size, text)` | its width, height (all its lines) and number of lines |
| `gfx.fit(font, size, text, w)` | the text cut with "…" to fit `w` |
| `gfx.has(font, text)` | the font has every character of the text |
| `gfx.view(x, y, w, h)` | the session's 3D view (the monitor's camera) in that rectangle |
| `gfx.loading_picture(x, y, w, h [, "cover" or "contain"])` | the track's loading picture while a track loads |
| `gfx.rgba(r, g, b [, a])`, `gfx.alpha(colour, a)` | a colour; a colour with its alpha times `a` (0..1) |

Fonts: `"fonts/Barlow-Medium.ttf"` (a TrueType file of the theme, at `size` pixels per em) or `"game:<name>"` (a menu font
of the game by its OptionsFont name, `size` the height of its line). **No text is drawn under 11 pixels**: a smaller size
is drawn at 11 (lists scroll instead). Pictures and fonts are read once and kept while the theme draws them.

```lua
gfx.gradient(0, 0, w, 64, "#131518", "#0E0F11")
gfx.poly({ x + 10, y, x + 200, y, x + 200, y + 40, x, y + 40, x, y + 10 }, "#1C1F23") -- a cut corner
local tw = gfx.text("fonts/BarlowCondensed-Bold.ttf", 26, x, y, "OPEN rFACTOR", "#FF6A13")
```

### car: the 3D car

| Function | |
|---|---|
| `car.view(x, y, w, h [, opts])` | the menus' car (the showroom's: its model, livery, installed upgrades, lights, materials and reflections), alone, over what the theme drew (no floor, panels or sphere of the showroom); `opts`: `yaw` (degrees; without it the car turns as the showroom's), `auto` (the showroom's turn), `dist` (metres, 5 the showroom's), `height` (the point it looks at, 0.5 m above the car's origin), `elev` (radians, the camera's elevation) |
| `car.turn(held, x, y)` | the pointer turning it as the game's mouse turns the showroom (call it with the left button held, and once let go) |
| `car.info()` | `{name, team, classes, category, number, path, state = "owned" / "buy" / "locked", owned, allowed, price, price_text, unlock, skins, skin, skin_name}` |
| `car.skin(dir)` | the livery before (-1) or after (+1), as the skin list picks it |
| `car.sheet()` | the car's sheet as the vehicle page computes it (its installed upgrades counted when owned): `{name, engine, manufacturer, classes, category, power (W), power_rpm, torque (N m), torque_rpm, mass (kg), units = "metric" / "imperial" (the profile's Measurement Units)}`; its VEH's `number`, `driver`, `team`, `description`, `full_team`, `founded`, `headquarters`, `starts`, `poles`, `wins`, `championships`, `price`, `unlock` (as written, "" when absent); `owned`, and when owned `odometer` (metres), `money_spent`, `sell_price`; from the same reading of its HDV and engine: `fuel_max` (litres), `gears` (forward), `rev_limit` (rpm), `curve` (the engine's points at full throttle `{rpm, N m}`, without boost or ram). The wheelbase, tracks, tyres and gear ratios are not read outside a session (no figure of the game's pages) |
| `car.upgrades()` | its upgrade types: `{type (translated), level (installed, 0 none), levels}` |

Changing the car or its livery through the pages' lists (`ui.select`) changes the car shown, as in the game.

```lua
car.view(px, py, pw, ph, { dist = 5.5, height = 0.4 })
if car.info().state == "buy" then gfx.text(F, 18, px, py, lang.tr("Purchase"), "#FF6A13") end
```

### ui: the pages and their widgets

`ui.page()` gives the page the game shows, `ui.under()` the page under a dialog (drawn, never pressed), as tables:

```lua
{ name = "VEHICLE_PAGE", layer = "MAIN", modal = false, enter = "<EnterTarget>", escape = "<EscTarget>",
  controls = { { id = 12, type = "list", kind = "APP_SELBOX_VEHICLETREELIST", name = "", state = "shown",
                 x = 30, y = 140, w = 300, h = 250,          -- its place in the page's 800 x 600
                 caption = "...", text = "...", texts = {...}, images = {...},
                 count = 40, selected = 3, first = 1, visible = 14, ... }, ... } }
```

Each widget (control): `id` (for the actions, valid until the page changes), `type`, `kind` (its UI.OSC class), `name`
(its OSC Name), `state` (`"shown"` or `"disabled"`), `x`, `y`, `w`, `h` (in the page's 800 x 600), `layer` (a widget of
the page's layer, shared by its pages), `caption` (its Caption1, translated), `text` and `texts` (what its own drawing
writes: its value, its lines, translated as the game shows them), `images` (the pictures it shows: `{name, x, y, w, h,
file}`), `font` (its first menu font), `tooltip`, `targets` (the pages its Do_Page opens), `codes` (its Run_Code),
`back` (it goes back a page), and by type:

| `type` | | fields | actions |
|---|---|---|---|
| `button` | a button (`branch`: a navbar branch's button, `label` its tab's name) | | `ui.press(id)` |
| `toggle` | a button whose caption follows a value | `on` | `ui.press(id)` |
| `list` | rows | `count`, `selected`, `first`, `visible`; `ui.rows(id)` | `ui.select(id, row)`, `ui.scroll(id, rows)` |
| `spinner` | a value stepped | `value`, `locked` | `ui.adjust(id, -1 or 1)` |
| `slider` | a value placed | `value`, `share` (0..1) | `ui.set(id, share)`, `ui.adjust(id, dir)` |
| `check` | on or off | `on`, `locked` | `ui.press(id)` |
| `textbox` | a text typed | `value`, `typing` | `ui.press(id)` (the keyboard to it), `ui.set_text(id, text)` |
| `text` | a text or a value of the page | | |
| `picture` | a picture of the page (its art, a logo, a flag, a track's picture in `images`) | | |
| `showroom` | the 3D car | | draw `car.view` there |
| `view` | the session's 3D view | | draw `gfx.view` there |
| `video` | a video of the game (Bink) | | |
| `timeline` | the replay studio's timeline | | `ui.press(id, fx)` at that fraction |
| `navbar` | the main menus' navigation bar | `open` (its branch open), `branches` (the three branches' own labels), `tabs` (`{branch, index, label, page, code}`) | `ui.tab(branch, index)` |

`ui.rows(id)`: `{ {text, cols = {...}, depth, kind = "item" / "folder" / "text", open, owned, selected, icon, color}, ... }`
(`cols`: the row's columns, as the page writes them).

Two widgets give more than their drawing: the controls pages' input test (`APP_PICTURE_TESTSTEERING`, `THROTTLE`,
`BRAKE`, `CLUTCH`) has `share`, the value the game fills its gauge with (steering -1..1, the pedals 0..1, as
`game.inputs()`); EXIT GAME's credits (`APP_ANIMATION_CREDITS`) has `lines`, the lines the game scrolls up its box
(`{kind = "text" / "title" / "subtitle", text}` or `{kind = "picture", picture, w, h}`, a picture of the menu's files for
`gfx.game_image`), and `mod` (true: the series' credits, shown after "More Credits", the code "Toggle Credits").

| Function | |
|---|---|
| `ui.press(id [, fx, fy])` | a press of the widget (at that fraction of its rectangle, its middle without): its class's action, then its OSC actions, its sound; as the game's mouse or pad |
| `ui.adjust(id, dir)`, `ui.select(id, row)`, `ui.scroll(id, rows)`, `ui.set(id, share)`, `ui.set_text(id, text)` | above |
| `ui.first(id, shown [, keep])` | the first row (1-based) a list drawn with `shown` rows of the theme starts at: the theme's own view of the list, which the wheel, `ui.scroll` and a scroll bar move, and which follows the selected row (or the row `keep`) only when that row changes. The game's `first` and `visible` are its own drawing's (its rows' height): a theme draws its rows from `ui.first` |
| `ui.tab(branch, index)` | a tab of the navbar |
| `ui.open(page)`, `ui.back()`, `ui.code(code)` | Do_Page, Do_Last_Page, Run_Code (the game's codes: "Check, then goto Main"...) |
| `ui.enter()`, `ui.enter(true)` | the page's EnterTarget, EscTarget |
| `ui.exit()` | the EXIT button (EXIT GAME, and there the game ends) |
| `ui.control(name)` | the current page's widget of that Name, else of that kind (`ui.control("APP_BUTTON_CIRCUITSELECT")`) |
| `ui.message()` | the message line ("" none) |
| `ui.typing()` | the kind of the text box that has the keyboard ("" none) |
| `ui.typing(false)` | its keyboard closed as the player's cancel (the port's or the system's keyboard; with the PC's keyboard the box gives it back, its text kept) |
| `ui.region(id, x, y, w, h)`, `ui.at(x, y)` | where the theme drew a widget this frame; the widget there (with the point's fractions) in the last frame drawn: `local id, fx, fy = ui.at(ev.x, ev.y)` |
| `ui.region(name, x, y, w, h)` | a button of the theme's own named (`"go"`: the theme's launch, which `themeflow` presses); `ui.at` gives that name |
| `ui.sound(id, click)` | the widget's focus sound (its click sound with `true`) |
| `ui.pages()` | every page of the menus `{name, layer, modal}` |
| `ui.download()`, `ui.download_answer(yes)` | the port's box of the files a multiplayer server asks for: `{text, yes, no}` (its two answers' captions; "" none), nil while closed |

A press acts at once: the page may change, and the ids of the old page act no more. `ui.region` is how the theme's own
input finds a widget and how the test word `themetest` presses it: declare every widget a press reaches.

```lua
local ok = ui.press(ui.control("APP_BUTTON_CIRCUITSELECT").id)   -- LOAD CIRCUIT
function on_input(ev)
  if ev.type == "down" then
    local id, fx = ui.at(ev.x, ev.y)
    if id then ui.press(id, fx) return true end
  end
end
```

### game: what the game knows

| Function | |
|---|---|
| `game.profile()` | `{name, money, money_text, experience}` |
| `game.series()` | `{name, file, season}` (the current rFm) |
| `game.track()` | `{name, path, thumb, map, event}` (the circuit chosen; its pictures of the menus, for `gfx.game_image`: its thumbnail, its map) |
| `game.opponents()` | the opponents the next session's field takes |
| `game.car()` | as `car.info()` |
| `game.mode()` | `"testday"`, `"quickrace"`, `"weekend"`, `"championship"`, `"multiplayer"`, `"replay"`, `"none"` |
| `game.session()` | `{active, driving, replay, name, key, clock, race, laps, green}` |
| `game.standings()` | the monitor's order: `{pos, name, team, class, laps, best, gap, laps_down, last, s1, s2, s3, sector, player, ai, status, in_pits, watched}` |
| `game.watch(pos)` | the monitor's camera on that car |
| `game.hud()` | the watched car: `{session, laps, laps_total, sector, lap_time, last_lap, s1, s2, best_s1, speed (m/s), rpm, gear, fuel (0..1), pit_state, in_pits, lap_dist, tod, time_shown, time_kind, watched}` |
| `game.weather()` | the monitor's conditions as the game writes them: `{air, track, now, forecast}` |
| `game.cameras()`, `game.camera(i)` | the monitor's camera groups `{name, ok}` (`current`); one pressed |
| `game.laptime(seconds)` | "m:ss.mmm" ("" for none) |
| `game.inputs()` | the player's controls as the controls pages' test reads them, in the menus too: `{steer (-1 left .. 1 right), throttle, brake, clutch, handbrake (0..1)}` |
| `game.setup()` | every line of the car's garage object, whatever page of the garage shows: `{index, group ("GENERAL", "FL", "FR", "RL", "RR"), label (translated), key (the game's name), text (as its spinner writes it), value, count, factory (steps of the setting), live (the session lets it change now)}` |
| `game.laps(pos)` | the laps the session's results keep for that car of the standings: `{lap, time, s1, s2, s3, pit, place, fuel}` |
| `game.map()` | the track seen from above from its AIW, normalised into `w` x `h` (the longer side 1, y down; `metres`: the metres of one unit): `path` and `pit` (`{x, y}` points), `sectors` (`{x, y, sector}`: where each sector starts, the start line first), `cars` (`{x, y, pos, player, in_pits}` where they are now); nil without the track's AIW |
| `game.next()` | the next session as the game keeps it, the current mode's options of the profile (the season's in a championship), nothing computed: `{mode, track (its GDB's name), opponents, practice, qualifying, warmup (the sessions run: true / false), race_laps, race_minutes, race_length (the game's share of the track's distance), finish (the race's end as its spinner writes it), finish_index (0 the track's distance share, 1 laps, 2 time, 3 laps and time), start_minutes, start_time (its spinner's text), time_scale, weather (its spinner's text; in a championship or multiplayer weather_index)}`; the practice, qualifying and warm-up lengths are the track's and the series', not the profile's: nil |
| `game.records([track])` | the profile's records by track and class, as its stats page lists them: `{ {track, records = { {class ("*" every class), laps, best, qual, race}, ...} }, ...}`; with a track's name, that track's only |
| `game.controllers()` | the game controllers the system gives: `{slot, name, buttons, axes, ffb, lost}` (the controls pages name the devices) |
| `game.trace()` | the player's laps recorded while driving: `{current, last, best}`, each `{lap, time, samples = {{d (metres into the lap), t, speed, throttle, brake, steer, gear, rpm}, ...}}` (a sample every 10 m or 50 ms of a timed lap); emptied at each session |

`game.hud()` adds, for the player's car: `throttle`, `brake`, `steer`, `clutch`, `fuel_l` (litres), `oil` and `water` (°C),
`tyres` (four, front left first: `{temps = {three tread zones, °C}, pressure (kPa), wear (1 new), brake_temp}`),
`wheels_off`, `suspension_damage`, `body_damaged`, `best_lap`; for every car `s3`, `best_s2`, `best_s3` (an AI's
throttle, brake, steer, fuel and temperatures when the camera watches it). `game.standings()` adds `best_s1`, `best_s2`,
`best_s3`, `lap_dist`, `pits` (its stops), `number` (its VEH's), `finish_t` (its time at the flag), `dnf_why` (0 none, 1
engine, 6 accident, 9 fuel), `last_laps` (its last five laps' times, the latest first) and, once `game.map()` was read for
the track, `x` and `y` (its place on the map). The session's classification is the standings' order with `status`
(1 took the flag, 2 retired, 3 disqualified).

### lang: languages

| Function | |
|---|---|
| `lang.tr(english)` | the game's dictionary's text (the language the player chose, a mod's dictionary too), else the English |
| `lang.t(key [, default])` | the theme's own text for `key` in `lang/<Language>.txt`, else `default`, else `key` |
| `lang.upper(text)` | capitals that keep their accents (É, Ü, Č: `string.upper` knows ASCII only) |
| `lang.file()` | the dictionary's name (`"French"`) and the theme's text file in use |

The theme's texts: `lang/<the dictionary's name>.txt` (the game's eight: `English-UK`, `English-USA`, `French`, `Deutsch`,
`Italian`, `Spanish`, `Portuguese-BR`, `Czech`), else the language before its "-" (`English.txt`), else `English-UK.txt`,
else `English.txt`. Lines `key = text`, UTF-8, `\n` a line feed. Show the game's texts through `lang.tr` (the same
words as the game, mods included) and measure every caption (`gfx.measure`) so that the longest translation (German,
often) fits.

A game's text its dictionary leaves in English takes the theme's line `game.<text>` (the text trimmed, as the game
writes it) when the language is not English: the Czech and Spanish dictionaries have no entry for the navigation bar's
tabs (`game.PLAYER = Hráč`, `game.RACE WEEKEND = Závodní víkend`, `game.REPLAY FRIDGE = Záznamy`...), the branches
(`game.Customize`, `game.Control`) nor the next session's `Laps` and `Sunny`. Every text the interface hands the theme
follows it (`lang.tr`, captions, labels, values, rows, `game.next()`); the game's own menus stay as the game shows them.

### sys

| Function | |
|---|---|
| `sys.screen()` | the screen: `{w, h, ratio, s, class, screens, safe = {x, y, w, h}, platform}` (below) |
| `sys.time()`, `sys.frame()` | seconds (a monotonic clock), the frame's number |
| `sys.log(text)`, `print(...)` | a line of `log.txt` ("theme: <name>: ...") |
| `sys.read(file)` | a file of the theme as a string (nil when it is not there) |
| `sys.mouse()` | the pointer's x, y, the left and right buttons |
| `sys.cursor(show)` | the system's pointer shown or hidden (a theme that draws its own) |
| `sys.memory()` | the theme's memory and its limit, bytes |
| `sys.shot(name)` | in a test only (`autotest.txt`): the frame drawn written as `<run folder>/themeshots/<name>.tga`; `false` otherwise |
| `sys.date()` | the local date and time: `{year, month, day, wday (1 Sunday), hour, min, sec}` |
| `sys.save(key, text)`, `sys.load(key)` | the theme's own store, kept from one run to the next (a window's place, a note, a tab chosen): `sys.save` keeps the text under the key (`nil` or `""` takes the key out) and gives `true`, or `false` and why; `sys.load` gives the text, `nil` without (below) |
| `sys.api`, `sys.theme` | the interface's version (1), the theme's folder name |

## Screen classes and the safe zone

Every theme meets every screen: from portrait to three screens, from 640 x 480 and the PS Vita's 960 x 544 to 4K and
beyond. `sys.screen()` gives, for all themes alike:

- `s = min(H / 900, W' / 1200)`, `W'` the safe zone's width: the scale of a design made for 1600 x 900 (design A's).
- `class`, by the ratio W / H: `"stacked"` under 1.0 (portrait), `"compact"` 1.0 to 1.55 (1:1, 5:4, 4:3, 3:2),
  `"standard"` 1.55 to 1.95 (16:10, 16:9), `"wide"` 1.95 to 2.7 (18:9 to 21:9), `"ultrawide"` 2.7 to 4.2 (32:9),
  `"triple"` three screens.
- `screens`: 3 from a ratio of 4.2, else 1; `~Theme Screens` (rfpc.ini, the launcher's "Screens for the menu theme")
  forces 1 or 3 where the ratio is not enough (three 5:4 screens make 3.75).
- `safe`, the zone the interface lives in: the whole screen, but at most 2.4 x H wide, centred, in `ultrawide`, and the
  middle screen in `triple`. The theme's backdrop goes on over the sides.

Nothing is stretched, nothing is cut, no text is under 11 pixels. `on_resize` comes at once when the window changes size:
lay the page out again then, without reading anything again.

## Languages

All the game's languages at least: its eight dictionaries. The game's texts come through `lang.tr` (what the page's
widgets give is already translated: `caption`, `text`, `rows`); the theme's own texts from its `lang/` files. The
dictionaries are in the code page 850; the interface converts both ways, a theme sees UTF-8 only. Check that the theme's
fonts have the languages' letters (`gfx.has`): Czech needs Latin Extended-A (č, ř, ů...).

## A generic layout: every page

The game has 158 pages (the inventory below) and the port a few boxes of its own. A theme draws the important ones with
a layout of its own and **every other with a generic layout**, in its style: Pit Wall's `generic.lua` keeps each page's
places (its widgets' rectangles, mapped into the theme's content area without stretching), leaves out the game's art and
draws each widget as the theme's own button, list, spinner, slider, check box, text box or text; its input presses them
(`ui.at`), the pad moves a focus between them. No page then falls back to the game's look, and every widget keeps its
function. A dialog (`page.modal`) is drawn over the page under it (`ui.under()`).

Three rules of the game's pages the generic layouts keep (Pit Wall's, Telemetry's, Retro's and Desk's):

- A button the game puts over a spinner's rectangle belongs to its row, as in the game's art: over its right end (the
  player page's Create and Delete, and the empty frame around them) the spinner's box ends before it, moved left as far
  as its caption lets it; over its left part (the arrow to the spinner's page) the caption starts after it. The zone of
  each is its drawing.
- A button without a caption or an action that holds other buttons is the game's frame around them: an outline or a
  group box, which takes no press.
- An open branch's tabs hang under its button and push the next branches down (the game's navbar), so a theme puts them
  under their branch's button, tab or pill, the page making room: never over the page, never over the branch's button.
  A press on the open branch's button folds it; on a folded one it opens it on the main menu (`ui.press` does both).

## The sandbox and the limits

- Lua 5.4.8 with the libraries `base`, `string`, `table`, `math` and `utf8` only: no `io`, `os`, `package`, `debug` or
  `coroutine`; `load` takes text only (no binary chunk), `dofile` and `loadfile` are gone, `string.dump` too;
  `require(name)` reads `name.lua` of the theme's folder; `print` writes to `log.txt`. A theme reads its own files only
  (`sys.read`, its pictures and fonts: relative paths, no `..`).
- Memory: 96 MiB on the PC, 24 MiB on the PS Vita, for the theme's Lua state (its pictures and fonts are the program's).
- Time: a call of the theme (`on_frame`, `on_input`...) is stopped after 250 ms (its first run after 3 s); the time the
  game's own functions take (a press that loads a series) is not counted.
- The theme writes nothing but its store (`sys.save`): one file per theme, `themes_data/<the theme's folder>.txt` in
  the port's own folder (`run/` beside `rfpc.exe`, or the Open-rFactor copy's; `ux0:data/rfvita` on the PS Vita), never
  in the game's folder nor in the theme's; its name is the running theme's folder, so that no theme reads or writes
  another's. A key is 1 to 32 of `A-Z a-z 0-9 _ -`; a text is valid UTF-8; 64 KiB of texts and 256 keys per theme at
  most: beyond, `sys.save` refuses (`false`, a line in `log.txt`). Each `sys.save` writes the file whole beside it, then
  in its place (a write cut short leaves the old file). The file is read once, bounded (above 128 KiB it is not read; a
  damaged one keeps the keys before the damage), and its reader is fuzzed (`tools/filefuzz`). During the tests
  (`themetest`, `themeflow`) nothing is written: the store stays in memory.
- An error, a call stopped or the memory exhausted stops the theme: `log.txt` says `theme: "<name>" stopped:
  <file>:<line>: <what>` with its traceback, the screen's message line says it, and the game's menus are back for the
  rest of the run. So does a theme not found or refused at the start (its line in `log.txt`).

## Testing a theme

Test words of `autotest.txt` (the port's test file, manual "Platform layer and the port's choices per platform"):

- `theme=<name>`: that theme for the run, whatever `rfpc.ini` says.
- `themetest`: every page of the menus opened in turn in the theme; for each one, a line in `log.txt`: its widgets by type,
  those drawn where they take a press (`ui.region`), the 3D car on the `CarView` pages; then each navigation button of
  the page pressed through the theme's own input must open its page, and up to three spinners pressed on their right
  and their left must come back to their value (they are pressed at 97 % and 3 % of the region the theme declares for
  them: a theme's spinner keeps its "less" at the left end of its region and its "more" at the right end). The last line gives the totals; the program then ends. `themeshots`
  adds a picture of each page (`<run folder>/themetest/NNN.tga`). A keyboard a page opens (a text box given the keyboard
  by the button that opened its page) is closed at once, as cancelled: the tests type nothing.
- `themeflow`: the whole way through the theme's own input: the main menu's button the theme names `"go"`
  (`ui.region("go", ...)`), the track loaded, the monitor's DRIVE, five seconds in the car, back to the monitor, the
  interface's readers of the session called as a theme calls them (`game.setup`, `game.map`, `game.trace`, `game.laps`,
  `game.hud`: an `apicheck` line), LEAVE TRACK, the main menu again, EXIT and EXIT GAME's EXIT: the program ends. Each step
  is a line of `log.txt`. `themeflowlaps=N` keeps the car out until the player's lap N, with a test word that drives it
  (`mppilot=V`: along the line at V km/h at most), so that `game.trace` has whole laps.
- `themefail=error`, `themefail=loop`, `themefail=memory`: the theme fails that way after 30 frames (its return to the
  game's menus, its lines in `log.txt`).
- `themesizes=1080x1920,3840x2160,...` or `themesize=...` (`themesizeat=N` the theme's frame to start at, `themesizename=TAG`,
  `themesizequit` to end after): the theme's frame drawn at each size off the screen (a render target that stands for
  the screen, `sys.screen()` giving that size), then read back tile by tile: `<run folder>/themesizes/TAG_WxH.tga`. Every
  class of screen can so be checked from one window, a picture larger than the screen never drawn on it. With
  `themesizescreen`, the window's frame just before is written too (`TAG_screen_WxH.tga`): the picture at the window's
  size must be the same (but for what moves from one frame to the next and the screen's antialiasing of the edges).
- `themelangat=N:<file of the game's folder>`: at the theme's frame N the game's dictionary becomes that file (as a
  series that brings another one): `on_language` and the theme's texts follow.
- `themeinputtest` (`themeinputon=<page>`, `PROFILE_NATIONALITY` by default, `+` for a space): that page in the theme,
  the wheel turned three notches over its first list, then the pad's Cross pressed with the pointer on its first
  navigation button. `log.txt`: the list's first row in the theme before and after (`ui.first`), the page the Cross
  opened; then the program ends. `themeinputon=tab:B:I`: the page is the navbar's tab I (from 0) of branch B, reached as
  the player does (the branch opened, then its tab pressed). `themeinputshot`: pictures through the test
  (`<run folder>/themeinput/NN.tga`). `themeinputbranch=N`: instead of the wheel and the Cross, the branch N's button
  pressed in the middle of the region the theme drew it in, with the mouse, then with the pad's Cross; `log.txt` gives
  the page and the branch open after each press (the game folds an open branch and opens a folded one on the main menu).

## The interface's stability

`sys.api` is 1. Stable: the callbacks, every function of this guide and the fields of the pages' widgets. A later
interface may add functions and fields; one that changes a meaning gets another `Api` number, and a theme asking for a
number the program does not have is refused (its line in `log.txt`).

## The pages

The inventory is made by the test word `themetest` on the game's `UI.OSC` (rFactor 1.255): each page, its layer (the
POPUPS layer's pages are dialogs, drawn over the page they were opened from), its role, its widgets as the theme's model
gives them, where its buttons lead, and how Pit Wall draws it ("its own layout" or its generic layout). The pages of a mod
whose menus are used (`~Mod Menus=1`) are not themed.

| # | Page | Layer | Role | Widgets | Its buttons lead to | Pit Wall |
|---|---|---|---|---|---|---|
| 1 | ADVANCED CONTROL 1 | MAIN | Controls: the first controller's sensitivities, the input test bars | 56: 16 buttons, 5 spinners, 8 sliders, 1 check, 9 texts, 15 pictures, 1 view | ADVANCED CONTROL 2, ADVANCED CONTROLS MAPPING AND KEYBOARD, FORCEFEEDBACK, ADVANCED KEYBOARD, BASIC PAGE, ADVANCED SOUND, ADVDISPLAYWORLDPAGE, ADVANCEDRULESPAGE, ... | generic |
| 2 | ADVANCED CONTROL 2 | MAIN | Controls: the second controller's sensitivities | 56: 16 buttons, 5 spinners, 8 sliders, 1 check, 9 texts, 15 pictures, 1 view | ADVANCED KEYBOARD, ADVANCED CONTROLS MAPPING AND KEYBOARD, ADVANCED CONTROL 1, BASIC PAGE, ADVANCED DIFFICULTY, ADVANCEDRULESPAGE, ADVDISPLAYWORLDPAGE, ADVANCED SOUND, ... | generic |
| 3 | ADVANCED CONTROL1_DEADZONE | MAIN | Controls: the first controller's dead zones | 56: 16 buttons, 5 spinners, 8 sliders, 1 check, 9 texts, 15 pictures, 1 view | ADVANCED DIFFICULTY, ADVANCEDRULESPAGE, ADVDISPLAYWORLDPAGE, ADVANCED SOUND, ADVANCED CONTROLS MAPPING AND KEYBOARD, BASIC PAGE, ADVANCED KEYBOARD, FORCEFEEDBACK, ... | generic |
| 4 | ADVANCED CONTROLS MAPPING AND KEYBOARD | MAIN | Controls: the commands' assignments, the controller files | 52: 19 buttons, 1 list, 6 spinners, 10 texts, 14 pictures, 1 view | ADVANCED KEYBOARD, ADVANCED CONTROL 1, ADVANCED CONTROL 2, BASIC PAGE, FORCEFEEDBACK, NAME CONTROLLER, ADVANCEDRULESPAGE, ADVANCED DIFFICULTY, ... | generic |
| 5 | ADVANCED DIFFICULTY | MAIN | Difficulty: the driving aids | 48: 13 buttons, 17 spinners, 3 sliders, 7 texts, 6 pictures, 1 view | BASIC PAGE, ADVANCEDRULESPAGE, ADVANCED CONTROLS MAPPING AND KEYBOARD, ADVDISPLAYWORLDPAGE, ADVANCED SOUND | generic |
| 6 | ADVANCED KEYBOARD | MAIN | Controls: the keyboard's and the digital inputs' rates | 51: 15 buttons, 5 spinners, 8 sliders, 8 texts, 13 pictures, 1 view | ADVANCED CONTROL 2, ADVANCED CONTROL 1, ADVANCED CONTROLS MAPPING AND KEYBOARD, BASIC PAGE, ADVANCED SOUND, ADVDISPLAYWORLDPAGE, ADVANCEDRULESPAGE, ADVANCED DIFFICULTY, ... | generic |
| 7 | ADVANCED SOUND | MAIN | Sound: the volumes and options | 42: 13 buttons, 8 spinners, 6 sliders, 7 texts, 6 pictures, 1 view | BASIC PAGE, ADVDISPLAYWORLDPAGE, ADVANCED CONTROLS MAPPING AND KEYBOARD, ADVANCEDRULESPAGE, ADVANCED DIFFICULTY | generic |
| 8 | ADVANCEDRULESPAGE | MAIN | Rules: flags, penalties, pits, fuel, tyres, damage | 46: 13 buttons, 18 spinners, 7 texts, 6 pictures, 1 view | BASIC PAGE, ADVANCED DIFFICULTY, ADVANCED CONTROLS MAPPING AND KEYBOARD, ADVDISPLAYWORLDPAGE, ADVANCED SOUND | generic |
| 9 | ADVDISPLAYWORLDPAGE | MAIN | Display: the world's detail | 52: 13 buttons, 24 spinners, 7 texts, 6 pictures, 1 view | BASIC PAGE, ADVANCED DIFFICULTY, ADVANCEDRULESPAGE, ADVANCED CONTROLS MAPPING AND KEYBOARD, ADVANCED SOUND | generic |
| 10 | BASIC PAGE | MAIN | Settings: the five presets and their pages | 30: 12 buttons, 5 spinners, 6 texts, 5 pictures, 1 view | ADVANCED DIFFICULTY, ADVANCEDRULESPAGE, ADVANCED CONTROLS MAPPING AND KEYBOARD, ADVDISPLAYWORLDPAGE, ADVANCED SOUND | generic |
| 11 | BASICPROFILEPAGE | MAIN | Player: the profiles, the series, vehicle, team, helmet, nationality | 45: 14 buttons, 1 list, 6 spinners, 2 text boxes, 10 texts, 10 pictures, 1 view | PROFILE ADD, R_FACTOR_DELETE_PROFILE, PROFILE_RACING_SERIES, VEHICLE_PAGE, PROFILE_HELMET, PROFILE_NATIONALITY | generic |
| 12 | CAREER NEXT RACE STANDINGS | MAIN | Championship: the standings before the next race | 26: 7 buttons, 1 list, 8 texts, 8 pictures, 1 view | MAIN MENU, SELECTCIRCUITPAGE, CAREER_NEXT_RACE | generic |
| 13 | CAREER_NEXT_RACE | MAIN | Championship: the next race, LOAD CIRCUIT | 26: 7 buttons, 1 list, 8 texts, 8 pictures, 1 view | CAREER NEXT RACE STANDINGS, MAIN MENU, SELECTCIRCUITPAGE | generic |
| 14 | CAREER_NO_VEHICLE_FOR_SEASON | MAIN | Championship: no owned vehicle for the season (message) | 19: 6 buttons, 7 texts, 4 pictures, 1 view | CAREER_SEASON_SELECT | generic |
| 15 | CAREER_OPTIONS_SELECT | MAIN | Championship: the season's options, CREATE SEASON | 31: 6 buttons, 10 spinners, 2 sliders, 6 texts, 5 pictures, 1 view | CAREER_PAGE_ONE | generic |
| 16 | CAREER_OVERWRITE_SEASON_WARNING | MAIN | Championship: a new season aborts the current one (confirm) | 20: 7 buttons, 7 texts, 4 pictures, 1 view | CAREER_VEHICLE_SELECT, CAREER_SEASON_SELECT | generic |
| 17 | CAREER_PAGE_ONE | MAIN | Championship: the season's standings and status | 22: 6 buttons, 1 list, 8 texts, 5 pictures, 1 view | CAREER_SEASON_SELECT, CAREER_NEXT_RACE | generic |
| 18 | CAREER_SEASON_SELECT | MAIN | Championship: the seasons, resume or create | 21: 7 buttons, 1 list, 6 texts, 5 pictures, 1 view | CAREER_PAGE_ONE, CAREER_VEHICLE_SELECT | generic |
| 19 | CAREER_VEHICLE_IN_ACTIVE_SEASON | MAIN | Career: selling a vehicle of an active season (confirm) | 22: 7 buttons, 9 texts, 4 pictures, 1 view | VEHICLE_PAGE | generic |
| 20 | CAREER_VEHICLE_SELECT | MAIN | Championship: the owned vehicle for the season | 30: 6 buttons, 1 list, 7 texts, 13 pictures, 2 views | CAREER_OPTIONS_SELECT | generic |
| 21 | CICUIT_WEATHER_RACE | MAIN | Weather: the race's conditions | 58: 14 buttons, 6 spinners, 6 sliders, 4 checks, 15 texts, 11 pictures, 1 view | CIRCUIT INFORMATION, CIRCUIT_WEATHER_WARMUP, CIRCUIT_WEATHER_QUAL, CIRCUIT_WEATHER, OPPONENT INFORMATION, MAIN MENU, SELECTCIRCUITPAGE | generic |
| 22 | CIRCUIT INFORMATION | MAIN | Circuit: information, opponents, race details, LOAD CIRCUIT | 34: 8 buttons, 1 spinner, 3 checks, 12 texts, 8 pictures, 1 view | MAIN MENU, SELECTCIRCUITPAGE, OPPONENT INFORMATION | generic |
| 23 | CIRCUIT INFORMATION STATISTICS | MAIN | Circuit: the driver's statistics there | 14: 5 buttons, 5 texts, 3 pictures | - | generic |
| 24 | CIRCUIT_WEATHER | MAIN | Weather: the practice's conditions | 56: 13 buttons, 6 spinners, 6 sliders, 4 checks, 15 texts, 11 pictures | CIRCUIT INFORMATION, CICUIT_WEATHER_RACE, CIRCUIT_WEATHER_WARMUP, CIRCUIT_WEATHER_QUAL, OPPONENT INFORMATION, MAIN MENU, SELECTCIRCUITPAGE | generic |
| 25 | CIRCUIT_WEATHER_QUAL | MAIN | Weather: the qualifying's conditions | 56: 13 buttons, 6 spinners, 6 sliders, 4 checks, 15 texts, 11 pictures | CIRCUIT INFORMATION, CICUIT_WEATHER_RACE, CIRCUIT_WEATHER_WARMUP, CIRCUIT_WEATHER_QUAL, CIRCUIT_WEATHER, OPPONENT INFORMATION, MAIN MENU, SELECTCIRCUITPAGE | generic |
| 26 | CIRCUIT_WEATHER_WARMUP | MAIN | Weather: the warm-up's conditions | 57: 13 buttons, 6 spinners, 6 sliders, 4 checks, 15 texts, 11 pictures, 1 view | CIRCUIT INFORMATION, CICUIT_WEATHER_RACE, CIRCUIT_WEATHER_QUAL, CIRCUIT_WEATHER, OPPONENT INFORMATION, MAIN MENU, SELECTCIRCUITPAGE | generic |
| 27 | CLIENT TEAM SELECT | MAIN | Multiplayer client: the server series' vehicle and team | 36: 8 buttons, 2 lists, 9 texts, 14 pictures, 2 views | MAIN MENU, SELECTCIRCUITPAGE, CLIENT TEAM SELECT, CLIENT_TEAM-SELECT_INFO, CLIENT_TEAM-SELECT_SKINS | generic |
| 28 | CLIENT VEHICLE SELECT | MAIN | Multiplayer client: the vehicle | 14: 5 buttons, 5 texts, 3 pictures | - | generic |
| 29 | CLIENT_TEAM-SELECT_INFO | MAIN | Multiplayer client: the vehicle's and team's information | 32: 8 buttons, 2 lists, 9 texts, 10 pictures, 2 views | CLIENT_TEAM-SELECT_SKINS, CLIENT TEAM SELECT, MAIN MENU, SELECTCIRCUITPAGE | generic |
| 30 | CLIENT_TEAM-SELECT_PARTS | MAIN | Multiplayer client: the upgrades | 33: 9 buttons, 11 texts, 10 pictures, 2 views | CLIENT TEAM SELECT, CLIENT_TEAM-SELECT_INFO, MAIN MENU, SELECTCIRCUITPAGE, CLIENT_TEAM-SELECT_SKINS | generic |
| 31 | CLIENT_TEAM-SELECT_SKINS | MAIN | Multiplayer client: the liveries | 32: 8 buttons, 2 lists, 9 texts, 10 pictures, 2 views | MAIN MENU, SELECTCIRCUITPAGE, CLIENT TEAM SELECT, CLIENT_TEAM-SELECT_INFO | generic |
| 32 | CONTROL 2 DEADZONE | MAIN | Controls: the second controller's dead zones | 56: 16 buttons, 5 spinners, 8 sliders, 1 check, 9 texts, 15 pictures, 1 view | ADVANCED CONTROL 2, FORCEFEEDBACK, ADVANCED CONTROLS MAPPING AND KEYBOARD, ADVANCED SOUND, ADVDISPLAYWORLDPAGE, ADVANCEDRULESPAGE, ADVANCED DIFFICULTY, BASIC PAGE, ... | generic |
| 33 | DELETE PROFILE | MAIN | Player: delete the profile (confirm) | 19: 7 buttons, 6 texts, 4 pictures, 1 view | BASICPROFILEPAGE | generic |
| 34 | EXIT GAME | MAIN | Exit: the credits; EXIT again quits | 20: 6 buttons, 6 texts, 6 pictures, 1 view | codes: Toggle Credits | generic |
| 35 | FILTER VEHILES | MAIN | Opponents: the vehicles' filter | 14: 5 buttons, 5 texts, 3 pictures | - | generic |
| 36 | FORCEFEEDBACK | MAIN | Controls: force feedback | 46: 15 buttons, 7 spinners, 1 slider, 8 texts, 13 pictures, 1 view | ADVANCED KEYBOARD, ADVANCED CONTROLS MAPPING AND KEYBOARD, ADVANCED CONTROL 1, ADVANCED CONTROL 2, BASIC PAGE, ADVANCED DIFFICULTY, ADVANCEDRULESPAGE, ADVDISPLAYWORLDPAGE, ... | generic |
| 37 | MAIN MENU | MAIN | The main menu: the navigation bar's branches and tabs, the series, the showroom | 17: 5 buttons, 5 texts, 4 pictures, 2 views | - | its own layout (design A) |
| 38 | MP RULES SETTINGS 2 | MAIN | Multiplayer host: more rules, LOAD CIRCUIT | 16: 6 buttons, 5 texts, 3 pictures, 1 view | codes: Move control to options | generic |
| 39 | MPLOBBY | MAIN | Multiplayer: the server list, LOAD GAME (join) | 64: 14 buttons, 1 list, 12 checks, 20 texts, 15 pictures, 1 view | MPLOBBY_FR_AND_BK, MPLOBBY_CHAT, MULTIPLAYER ADD SERVER, MPLOBBY_EXPANDED, MPLOBBY_ADVANCED_TAB, MPLOBBY_MINI_CHAT | generic |
| 40 | MPLOBBY_ADVANCED_TAB | MAIN | Multiplayer: the server list's filters | 45: 14 buttons, 1 list, 16 texts, 12 pictures, 1 view | MPLOBBY_FR_AND_BK, MPLOBBY_CHAT, MULTIPLAYER ADD SERVER, MPLOBBY, MPLOBBY_EXPANDED, MPLOBBY_MINI_CHAT | generic |
| 41 | MPLOBBY_CHAT | MAIN | Multiplayer: the lobby's chat | 25: 7 buttons, 9 texts, 7 pictures, 1 view | MPLOBBY_MINI_CHAT, MPLOBBY_FR_AND_BK | generic |
| 42 | MPLOBBY_EXPANDED | MAIN | Multiplayer: the server list, expanded | 35: 14 buttons, 1 list, 9 texts, 9 pictures, 1 view | MPLOBBY_FR_AND_BK, MPLOBBY_CHAT, MULTIPLAYER ADD SERVER, MPLOBBY, MPLOBBY_ADVANCED_TAB, MPLOBBY_MINI_CHAT | generic |
| 43 | MPLOBBY_FR_AND_BK | MAIN | Multiplayer: friends and bookmarks | 28: 8 buttons, 1 list, 1 text box, 9 texts, 7 pictures, 1 view | MPLOBBY_MINI_CHAT, MPLOBBY_CHAT | generic |
| 44 | MPLOBBY_MINI_CHAT | MAIN | Multiplayer: the server list and the lobby's chat | 39: 17 buttons, 1 list, 10 texts, 9 pictures, 1 view | MPLOBBY_FR_AND_BK, MPLOBBY_CHAT, MULTIPLAYER ADD SERVER, MPLOBBY, MPLOBBY_EXPANDED, MPLOBBY_ADVANCED_TAB | generic |
| 45 | MPRULESSETTINGS | MAIN | Multiplayer host: the server's rules | 50: 6 buttons, 24 spinners, 2 sliders, 11 texts, 5 pictures, 1 view | codes: Move control to options | generic |
| 46 | MPSETTINGS | MAIN | Multiplayer: the network settings | 48: 8 buttons, 1 check, 3 text boxes, 22 texts, 12 pictures, 1 view | - | generic |
| 47 | MULTIPLAYER_CREATEGAME | MAIN | Multiplayer host: the server's name, password, message | 28: 6 buttons, 3 text boxes, 9 texts, 8 pictures, 1 view | SELECTCIRCUITPAGE | generic |
| 48 | OPPONENT INFORMATION | MAIN | Opponents: the classes' filter and the field | 32: 11 buttons, 2 lists, 9 texts, 8 pictures, 1 view | MAIN MENU, SELECTCIRCUITPAGE, CIRCUIT INFORMATION; codes: Multi Filter add all, Multi Filter remove all, Multi Filter invert all | generic |
| 49 | OWNED_VEHICLE_PAGE | MAIN | Career: an owned vehicle | 38: 11 buttons, 1 list, 9 texts, 14 pictures, 2 views | MAIN MENU, SELECTCIRCUITPAGE, BASICPROFILEPAGE, VEHICLE_PAGE_INFORMATION, VEHICLE_PAGE_SKINS, VEHICLE_PAGE_PARTS | generic |
| 50 | PROFILE_HELMET | MAIN | Player: the helmet | 23: 6 buttons, 1 list, 9 texts, 5 pictures, 1 view | BASICPROFILEPAGE | generic |
| 51 | PROFILE_NATIONALITY | MAIN | Player: the nationality | 23: 6 buttons, 1 list, 8 texts, 6 pictures, 1 view | BASICPROFILEPAGE | generic |
| 52 | PROFILE_RACING_SERIES | MAIN | Player: the racing series | 25: 7 buttons, 2 lists, 8 texts, 6 pictures, 1 view | BASICPROFILEPAGE, PROFILE_RACING_SERIES_FILTERS | generic |
| 53 | PROFILE_TEAM | MAIN | Player: the team | 24: 7 buttons, 1 list, 7 texts, 8 pictures | BASICPROFILEPAGE, MAIN MENU, SELECTCIRCUITPAGE | generic |
| 54 | PROFILE_VEHICLE | MAIN | Player: the vehicle | 18: 6 buttons, 6 texts, 5 pictures | BASICPROFILEPAGE | generic |
| 55 | REPLAY MINIMIZED | MAIN | Replays: the files (play, delete, rename), the settings | 27: 5 buttons, 2 lists, 4 spinners, 9 texts, 6 pictures | DELETE REPLAY, RENAME REPLAY; codes: Check, then goto replay | generic |
| 56 | SELECTCIRCUITPAGE | MAIN | Circuit: the circuits, information, race details | 30: 8 buttons, 2 lists, 9 texts, 9 pictures, 1 view | MAIN MENU, SELECTCIRCUITPAGE, CIRCUIT INFORMATION, OPPONENT INFORMATION | generic |
| 57 | TRACK INFORMATION | MAIN | Circuit: information, LOAD CIRCUIT | 24: 9 buttons, 6 texts, 7 pictures, 1 view | MAIN MENU, SELECTCIRCUITPAGE, CIRCUIT INFORMATION, OPPONENT INFORMATION | generic |
| 58 | VEHICLE DEV ONLY | MAIN | Vehicle: the game's development page | 34: 10 buttons, 9 texts, 12 pictures, 2 views | VEHICLE_PAGE_PARTS, VEHICLE_PAGE_SKINS, VEHICLE_PAGE_INFORMATION, BASICPROFILEPAGE, MAIN MENU, SELECTCIRCUITPAGE, VEHICLE_PAGE | generic |
| 59 | VEHICLE_PAGE | MAIN | Vehicle: the vehicles, the showroom, buy and sell | 41: 13 buttons, 2 lists, 9 texts, 14 pictures, 2 views | MAIN MENU, SELECTCIRCUITPAGE, BASICPROFILEPAGE, VEHICLE_PAGE_INFORMATION, VEHICLE_PAGE_SKINS, VEHICLE_PAGE_PARTS | generic |
| 60 | VEHICLE_PAGE_INFORMATION | MAIN | Vehicle: the vehicle's and team's information | 33: 9 buttons, 2 lists, 9 texts, 10 pictures, 2 views | VEHICLE_PAGE, MAIN MENU, SELECTCIRCUITPAGE, BASICPROFILEPAGE, VEHICLE_PAGE_SKINS, VEHICLE_PAGE_PARTS | generic |
| 61 | VEHICLE_PAGE_PARTS | MAIN | Vehicle: the upgrades (buy, sell, install) | 36: 12 buttons, 2 lists, 9 texts, 10 pictures, 2 views | VEHICLE_PAGE, VEHICLE_PAGE_INFORMATION, MAIN MENU, SELECTCIRCUITPAGE, BASICPROFILEPAGE, VEHICLE_PAGE_SKINS | generic |
| 62 | VEHICLE_PAGE_SKINS | MAIN | Vehicle: the liveries | 33: 9 buttons, 2 lists, 9 texts, 10 pictures, 2 views | VEHICLE_PAGE_INFORMATION, VEHICLE_PAGE, MAIN MENU, SELECTCIRCUITPAGE, BASICPROFILEPAGE, VEHICLE_PAGE_PARTS | generic |
| 63 | ADVANCED PAGE 6 (DAMPERS) | ADVANCED GARAGE LAYER | Garage: suspension and dampers per corner | 77: 6 buttons, 39 spinners, 18 texts, 14 pictures | ADVANCED PAGE 7 GARAGE, ADVANCEDGARAGEPAGE1, ADVANCEDGARAGEPAGE5, BASIC GARAGE SETUPS | generic |
| 64 | ADVANCED PAGE 7 GARAGE | ADVANCED GARAGE LAYER | Garage: the basic setup's sliders and estimates | 48: 6 buttons, 4 sliders, 24 texts, 14 pictures | BASIC GARAGE SETUPS, ADVANCEDGARAGEPAGE5, ADVANCED PAGE 6 (DAMPERS), ADVANCEDGARAGEPAGE1 | generic |
| 65 | ADVANCEDGARAGEPAGE1 | ADVANCED GARAGE LAYER | Garage: chassis, brakes, springs | 57: 6 buttons, 25 spinners, 12 texts, 14 pictures | BASIC GARAGE SETUPS, ADVANCEDGARAGEPAGE5, ADVANCED PAGE 6 (DAMPERS), ADVANCED PAGE 7 GARAGE | generic |
| 66 | ADVANCEDGARAGEPAGE5 | ADVANCED GARAGE LAYER | Garage: engine, gears, aerodynamics, steering | 59: 6 buttons, 27 spinners, 13 texts, 13 pictures | BASIC GARAGE SETUPS, ADVANCED PAGE 6 (DAMPERS), ADVANCEDGARAGEPAGE1, ADVANCED PAGE 7 GARAGE | generic |
| 67 | BASIC GARAGE SETUPS | ADVANCED GARAGE LAYER | Garage: the setup files (save, delete, load, assign, defaults) | 45: 11 buttons, 2 lists, 7 spinners, 12 texts, 13 pictures | GARAGE_SAVE_FILE_TEXT_INPUT, DELETE GARAGE SETUP, ADVANCED PAGE 7 GARAGE, ADVANCEDGARAGEPAGE1, ADVANCED PAGE 6 (DAMPERS), ADVANCEDGARAGEPAGE5 | generic |
| 68 | GARAGE FILE MANAGER | BASIC GARAGE LAYER | Garage: the setup files' manager | 1: 1 button | - | generic |
| 69 | GARAGE_CONFIRM_LOSS CHANGES | BASIC GARAGE LAYER | Garage: unsaved changes will be lost (confirm) | 6: 3 buttons, 3 texts | GARAGEPAGE | generic |
| 70 | GARAGEPAGE | BASIC GARAGE LAYER | Garage: fuel, tyres, gears, pit strategy | 1: 1 button | - | generic |
| 71 | CHAT_EXPANDED | QUICKRACE LAYER | Monitor: the chat, expanded | 6: 2 buttons, 1 text, 2 pictures, 1 view | MONITORPAGE | generic |
| 72 | MONITOR MAXIMIZED | QUICKRACE LAYER | Monitor: the 3D view maximized | 35: 7 buttons, 1 list, 1 text box, 13 texts, 12 pictures, 1 view | MONITORPAGE, BASIC GARAGE SETUPS, CONTROLS_MAPPING, CHAT_EXPANDED, MONITOR MAXIMIZED IRC | generic |
| 73 | MONITOR MAXIMIZED IRC | QUICKRACE LAYER | Monitor with the chat: the 3D view maximized | 32: 5 buttons, 14 texts, 12 pictures, 1 view | MONITORPAGEIRC, BASIC GARAGE SETUPS, CONTROLS_MAPPING, CHAT_EXPANDED, MONITOR MAXIMIZED | generic |
| 74 | MONITORPAGE | QUICKRACE LAYER | Monitor: the grid, the 3D view, DRIVE, the session's buttons | 32: 9 buttons, 2 lists, 1 text box, 12 texts, 7 pictures, 1 view | CHAT_EXPANDED, BASIC_IN_GAME, BASIC GARAGE SETUPS, MONITOR MAXIMIZED, MONITORPAGEIRC, MONITORPAGE | its own layout (design A's monitor) |
| 75 | MONITORPAGEIRC | QUICKRACE LAYER | Monitor with the chat | 25: 5 buttons, 12 texts, 7 pictures, 1 view | CHAT_EXPANDED, BASIC_IN_GAME, BASIC GARAGE SETUPS, MONITOR MAXIMIZED IRC, MONITORPAGE | generic |
| 76 | POST RACE MONITOR | QUICKRACE LAYER | Monitor: the race's results | 28: 4 buttons, 1 list, 1 text box, 15 texts, 6 pictures, 1 view | MONITORPAGE, MONITORPAGEIRC; codes: Reset Main Nav Menu | generic |
| 77 | TELEMETRY | QUICKRACE LAYER | Monitor: telemetry (not in the game's demo) | 9: 5 buttons, 2 texts, 2 pictures | CONTROLS_MAPPING, ADVANCED PAGE 6 (DAMPERS), TRACK MAP, MONITORPAGE | generic |
| 78 | TRACK MAP | QUICKRACE LAYER | Monitor: the track map | 7: 2 buttons, 2 texts, 3 pictures | MONITOR MAXIMIZED | generic |
| 79 | MP CLIENT DEV | MPCLIENT | Multiplayer client: development page | 7: 2 buttons, 2 texts, 2 pictures, 1 view | back | generic |
| 80 | MP CLIENT GRID MONITOR | MPCLIENT | Multiplayer client: the grid and conditions | 41: 11 buttons, 1 list, 1 text box, 15 texts, 12 pictures, 1 view | MPCLIENTGRID, MP CLIENT SETTINGS VIEW, BASIC GARAGE SETUPS, CONTROLS_MAPPING, VOTE_REMOTE_SERVER, MP CLIENT GRID MONITOR IRC, MP CLIENT DEV | generic |
| 81 | MP CLIENT GRID MONITOR IRC | MPCLIENT | Multiplayer client: the grid with the chat | 37: 8 buttons, 16 texts, 12 pictures, 1 view | MPCLIENTGRIDIRC, MP CLIENT SETTINGS VIEW IRC, BASIC GARAGE SETUPS, CONTROLS_MAPPING, VOTE_REMOTE_SERVER, MP CLIENT GRID MONITOR, MP CLIENT DEV | generic |
| 82 | MP CLIENT SETTINGS VIEW | MPCLIENT | Multiplayer client: the server's settings | 49: 11 buttons, 1 list, 1 text box, 28 texts, 7 pictures, 1 view | MPCLIENTGRID, BASIC GARAGE SETUPS, CONTROLS_MAPPING, MP CLIENT GRID MONITOR, VOTE_REMOTE_SERVER, MP CLIENT SETTINGS VIEW IRC, MP CLIENT DEV | generic |
| 83 | MP CLIENT SETTINGS VIEW IRC | MPCLIENT | Multiplayer client: the server's settings with the chat | 45: 8 buttons, 29 texts, 7 pictures, 1 view | MPCLIENTGRIDIRC, BASIC GARAGE SETUPS, CONTROLS_MAPPING, MP CLIENT GRID MONITOR IRC, VOTE_REMOTE_SERVER, MP CLIENT SETTINGS VIEW, MP CLIENT DEV | generic |
| 84 | MP_CLIENT_CHAT_EXPANDED | MPCLIENT | Multiplayer client: the chat, expanded | 5: 1 button, 2 texts, 2 pictures | - | generic |
| 85 | MPCLIENT TRACK MAP | MPCLIENT | Multiplayer client: the track map | 8: 1 button, 4 texts, 3 pictures | - | generic |
| 86 | MPCLIENTCHAT | MPCLIENT | Multiplayer client: the chat and the votes | 10: 6 buttons, 2 texts, 2 pictures | MPCLIENTGRID | generic |
| 87 | MPCLIENTGRID | MPCLIENT | Multiplayer client: the session's grid | 36: 12 buttons, 2 lists, 1 text box, 13 texts, 7 pictures, 1 view | MP CLIENT SETTINGS VIEW, MP CLIENT GRID MONITOR, CONTROLS_MAPPING, BASIC GARAGE SETUPS, MPCLIENTGRID, MPCLIENTGRIDIRC, VOTE_REMOTE_SERVER, MP CLIENT DEV | generic |
| 88 | MPCLIENTGRIDIRC | MPCLIENT | Multiplayer client: the grid with the chat | 31: 8 buttons, 15 texts, 7 pictures, 1 view | MP CLIENT SETTINGS VIEW IRC, MP CLIENT GRID MONITOR IRC, CONTROLS_MAPPING, BASIC GARAGE SETUPS, MPCLIENTGRID, VOTE_REMOTE_SERVER, MP CLIENT DEV | generic |
| 89 | HOST CIRCUIT SELECT TRACK INFO | MPHOST | Multiplayer host: the next circuit's information | 14: 4 buttons, 6 texts, 4 pictures | MPHOSTGRID, ADVANCED PAGE 6 (DAMPERS), ADVANCED CONTROLS MAPPING AND KEYBOARD; codes: Move control to realtime | generic |
| 90 | HOST CIRCUIT SELECT WEATHER | MPHOST | Multiplayer host: the next circuit's weather | 4: 1 button, 1 text, 2 pictures | - | generic |
| 91 | HOST_CIRCUIT_SELECT | MPHOST | Multiplayer host: the next circuit | 32: 13 buttons, 3 lists, 1 text box, 6 texts, 8 pictures, 1 view | MPHOSTGRID, CONTROLS_MAPPING, BASIC GARAGE SETUPS, MP HOST GRID MONITOR, VOTE_REMOTE_SERVER, HOST_CIRCUIT_SELECT, HOST_CIRCUIT_SELECT_IRC, MP_HOST_CHAT_EXPANDED | generic |
| 92 | HOST_CIRCUIT_SELECT_IRC | MPHOST | Multiplayer host: the next circuit with the chat | 25: 7 buttons, 2 lists, 7 texts, 8 pictures, 1 view | MPHOSTGRIDIRC, CONTROLS_MAPPING, BASIC GARAGE SETUPS, MP HOST GRID MONITOR IRC, VOTE_REMOTE_SERVER, HOST_CIRCUIT_SELECT, HOST_CIRCUIT_SELECT_IRC, MP_HOST_CHAT_EXPANDED | generic |
| 93 | MP HOST GRID MONITOR | MPHOST | Multiplayer host: the grid and conditions | 41: 13 buttons, 1 list, 1 text box, 13 texts, 12 pictures, 1 view | MPHOSTGRID, HOST_CIRCUIT_SELECT, CONTROLS_MAPPING, BASIC GARAGE SETUPS, MP HOST MODIFY QUALIFICATION ORDER, VOTE_REMOTE_SERVER, MP HOST GRID MONITOR, MP HOST GRID MONITOR IRC, ... | generic |
| 94 | MP HOST GRID MONITOR IRC | MPHOST | Multiplayer host: the grid with the chat | 34: 7 buttons, 14 texts, 12 pictures, 1 view | MPHOSTGRIDIRC, HOST_CIRCUIT_SELECT_IRC, CONTROLS_MAPPING, BASIC GARAGE SETUPS, MP HOST MODIFY QUALIFICATION ORDER, VOTE_REMOTE_SERVER, MP HOST GRID MONITOR, MP HOST GRID MONITOR IRC, ... | generic |
| 95 | MP_HOST | MPHOST | Multiplayer host: development page | 4: 1 button, 1 text, 2 pictures | - | generic |
| 96 | MP_HOST_CHAT_EXPANDED | MPHOST | Multiplayer host: the chat, expanded | 6: 2 buttons, 1 text, 2 pictures, 1 view | MONITORPAGE; back | generic |
| 97 | MPHOSTCHAT | MPHOST | Multiplayer host: the chat | 9: 4 buttons, 2 texts, 3 pictures | CONTROLS_MAPPING, MPHOSTGRID, HOST_CIRCUIT_SELECT | generic |
| 98 | MPHOSTGRID | MPHOST | Multiplayer host: the grid (kick, add AI, restart, finish) | 36: 12 buttons, 2 lists, 1 text box, 13 texts, 7 pictures, 1 view | BASIC GARAGE SETUPS, CONTROLS_MAPPING, MP HOST GRID MONITOR, HOST_CIRCUIT_SELECT, MPHOSTGRID, MPHOSTGRIDIRC, VOTE_REMOTE_SERVER, MP_HOST_CHAT_EXPANDED | generic |
| 99 | MPHOSTGRIDIRC | MPHOST | Multiplayer host: the grid with the chat | 31: 8 buttons, 15 texts, 7 pictures, 1 view | BASIC GARAGE SETUPS, CONTROLS_MAPPING, MP HOST GRID MONITOR IRC, HOST_CIRCUIT_SELECT_IRC, MPHOSTGRID, VOTE_REMOTE_SERVER, MP_HOST_CHAT_EXPANDED | generic |
| 100 | AUTOJOIN FAILURE PAGE | MULTIPLAYER | Multiplayer: an automatic join failed | 5: 1 button, 1 text, 3 pictures | - | generic |
| 101 | AUTOJOIN WAIT PAGE | MULTIPLAYER | Multiplayer: an automatic join waits | 5: 1 button, 1 text, 3 pictures | - | generic |
| 102 | JOIN FAILURE PAGE | MULTIPLAYER | Multiplayer: the join failed (why) | 4: 1 text, 3 pictures | MPLOBBY_MINI_CHAT | generic |
| 103 | MPCONNECTION | MULTIPLAYER | Multiplayer: the connection | 1: 1 picture | - | generic |
| 104 | MPINTERNET | MULTIPLAYER | Multiplayer: join by address | 7: 2 buttons, 1 text box, 3 texts, 1 picture | MPLOBBY, MPCONNECTION | generic |
| 105 | MULTI CLIENT PASSWORD ENTRY | MULTIPLAYER | Multiplayer: the server's password | 6: 1 button, 1 text box, 1 text, 3 pictures | - | generic |
| 106 | MULTIPLAYER ADD SERVER | MULTIPLAYER | Multiplayer: add a server to the favourites | 8: 2 buttons, 1 text box, 2 texts, 3 pictures | MPLOBBY | generic |
| 107 | CHAMPIONSHIP START NEW SEASON WANING | POPUPS (dialog) | Confirm: leave with unsaved changes | 5: 2 buttons, 1 text, 2 pictures | codes: Run delayed Action; back | generic |
| 108 | DELETE GARAGE SETUP | POPUPS (dialog) | Confirm: delete the setup | 5: 2 buttons, 1 text, 2 pictures | BASIC GARAGE SETUPS | generic |
| 109 | DELETE REPLAY | POPUPS (dialog) | Confirm: delete the replay | 5: 2 buttons, 1 text, 2 pictures | REPLAY MINIMIZED | generic |
| 110 | DEMO_PAGE | POPUPS (dialog) | The game's trial message | 3: 1 button, 1 text, 1 view | back | generic |
| 111 | GARAGE_SAVE_FILE_OVERWRITE_CONFIRMATION | POPUPS (dialog) | Confirm: overwrite the setup | 6: 2 buttons, 2 texts, 2 pictures | BASIC GARAGE SETUPS | generic |
| 112 | GARAGE_SAVE_FILE_TEXT_INPUT | POPUPS (dialog) | Garage: the setup's name | 7: 2 buttons, 1 text box, 2 texts, 2 pictures | BASIC GARAGE SETUPS | generic |
| 113 | MP HOST MODIFY QUALIFICATION ORDER | POPUPS (dialog) | Multiplayer host: Edit Grid (two panes) | 8: 2 buttons, 2 lists, 2 texts, 2 pictures | MPHOSTGRID | generic |
| 114 | MULTIPLAYER_QUICKCHAT | POPUPS (dialog) | Multiplayer: the quick chat messages | 22: 1 button, 6 text boxes, 7 texts, 8 pictures | back | generic |
| 115 | NAME CONTROLLER | POPUPS (dialog) | Controls: the controller file's name | 5: 1 button, 1 text box, 1 text, 2 pictures | back | generic |
| 116 | NO_OPPONENTS | POPUPS (dialog) | Message: no opponents selected | 4: 1 button, 1 text, 2 pictures | back | generic |
| 117 | NO_PLAYER_CARS_PAGE | POPUPS (dialog) | Message: no car for the player in the filter | 5: 1 button, 2 texts, 2 pictures | back | generic |
| 118 | POPUP_ADDPROFILE_FORCED | POPUPS (dialog) | Player: the first profile's name | 6: 1 button, 1 text box, 2 texts, 2 pictures | SELECT SEASON | generic |
| 119 | POPUP_CONTROL_SET | POPUPS (dialog) | Controls: waiting for a command's key or button | 5: 3 texts, 2 pictures | - | generic |
| 120 | PROFILE ADD | POPUPS (dialog) | Player: a new profile | 15: 2 buttons, 3 text boxes, 5 texts, 5 pictures | BASICPROFILEPAGE, PROFILE ADD PAGE 2 | generic |
| 121 | PROFILE ADD PAGE 2 | POPUPS (dialog) | Player: a new profile's series | 12: 1 button, 2 lists, 4 texts, 5 pictures | MAIN MENU | generic |
| 122 | PROFILE ADD PAGE 3 | POPUPS (dialog) | Player: a new profile's team and vehicle | 11: 4 buttons, 2 lists, 3 texts, 2 pictures | BASICPROFILEPAGE | generic |
| 123 | PROFILE ADD PAGE 4 | POPUPS (dialog) | Player: a new profile's vehicle | 5: 1 button, 1 list, 1 text, 2 pictures | BASICPROFILEPAGE | generic |
| 124 | PROFILE EXISTS PAGE | POPUPS (dialog) | Message: the player already exists | 5: 1 button, 2 texts, 2 pictures | BASICPROFILEPAGE | generic |
| 125 | R_FACTOR_DELETE_PROFILE | POPUPS (dialog) | Confirm: delete the player | 5: 2 buttons, 1 text, 2 pictures | BASICPROFILEPAGE | generic |
| 126 | RENAME REPLAY | POPUPS (dialog) | Replays: the new name | 5: 1 button, 1 text box, 1 text, 2 pictures | REPLAY MINIMIZED | generic |
| 127 | REPLAY OVERWRITE CONFIRM | POPUPS (dialog) | Confirm: overwrite the replay | 4: 1 button, 1 text, 2 pictures | back | generic |
| 128 | REPLAY_SAVE_OVERWRITE_CONFIRMATION | POPUPS (dialog) | Replays: save as | 7: 2 buttons, 1 text box, 2 texts, 2 pictures | REPLAY STUDIO PAGE | generic |
| 129 | RF PROGRESS BAR | POPUPS (dialog) | The progress bar (video export) | 7: 6 texts, 1 picture | - | generic |
| 130 | UNSUPPORTED_FEATURE | POPUPS (dialog) | Message: unsupported feature | 3: 2 texts, 1 picture | - | generic |
| 131 | VOTE_REMOTE_SERVER | POPUPS (dialog) | Multiplayer: votes, the remote server, add AI | 35: 11 buttons, 11 texts, 13 pictures | back | generic |
| 132 | REPLAY STUDIO MAXIMIZED | REPLAY STUDIO | Replay studio: maximized, its clips | 24: 14 buttons, 7 texts, 2 pictures, 1 view | REPLAY STUDIO PAGE; codes: Reset Main Nav Menu, Check, then goto Main | generic |
| 133 | REPLAY STUDIO PAGE | REPLAY STUDIO | Replay studio: the timeline, the clips, the cameras | 43: 21 buttons, 14 texts, 5 pictures, 1 view | REPLAY STUDIO MAXIMIZED, RPLAY STUDIO 2, MAIN MENU, SELECTCIRCUITPAGE, REPLAY_SAVE_OVERWRITE_CONFIRMATION; codes: Reset Main Nav Menu, Check, then goto Main | generic |
| 134 | RPLAY STUDIO 2 | REPLAY STUDIO | Replay studio: the bookmarks | 41: 19 buttons, 14 texts, 5 pictures, 1 view | REPLAY STUDIO PAGE, MAIN MENU, SELECTCIRCUITPAGE, REPLAY STUDIO MAXIMIZED, REPLAY_SAVE_OVERWRITE_CONFIRMATION; codes: Reset Main Nav Menu, Check, then goto Main | generic |
| 135 | BASIC_IN_GAME | CONTROLS_IN_GAME | In session: the presets | 30: 8 buttons, 5 spinners, 6 texts, 11 pictures | DIFFICULTY_IN_GAME, RULES_IN_GAME, CONTROLS_MAPPING, DISPLAY_IN_GAME, SOUND_IN_GAME | generic |
| 136 | CONTROLLER_ONE | CONTROLS_IN_GAME | In session: the first controller's sensitivities | 56: 13 buttons, 5 spinners, 8 sliders, 1 check, 9 texts, 20 pictures | CONTROLLER_ONE_DEADZONE, CONTROLS_MAPPING, CONTROLLER_TWO, FORCEFEEDBACK_IN_GAME, RATES, DIFFICULTY_IN_GAME, BASIC_IN_GAME, DISPLAY_IN_GAME, ... | generic |
| 137 | CONTROLLER_ONE_DEADZONE | CONTROLS_IN_GAME | In session: the first controller's dead zones | 56: 13 buttons, 5 spinners, 8 sliders, 1 check, 9 texts, 20 pictures | CONTROLLER_ONE, CONTROLS_MAPPING, CONTROLLER_TWO, FORCEFEEDBACK_IN_GAME, RATES, DIFFICULTY_IN_GAME, BASIC_IN_GAME, DISPLAY_IN_GAME, ... | generic |
| 138 | CONTROLLER_TWO | CONTROLS_IN_GAME | In session: the second controller's sensitivities | 56: 13 buttons, 5 spinners, 8 sliders, 1 check, 9 texts, 20 pictures | CONTROLLER_TWO_DEADZONE, CONTROLS_MAPPING, CONTROLLER_ONE, FORCEFEEDBACK_IN_GAME, RATES, DIFFICULTY_IN_GAME, BASIC_IN_GAME, DISPLAY_IN_GAME, ... | generic |
| 139 | CONTROLLER_TWO_DEADZONE | CONTROLS_IN_GAME | In session: the second controller's dead zones | 56: 13 buttons, 5 spinners, 8 sliders, 1 check, 9 texts, 20 pictures | CONTROLLER_TWO, CONTROLS_MAPPING, CONTROLLER_ONE, FORCEFEEDBACK_IN_GAME, RATES, DIFFICULTY_IN_GAME, BASIC_IN_GAME, DISPLAY_IN_GAME, ... | generic |
| 140 | CONTROLS_MAPPING | CONTROLS_IN_GAME | In session: the commands' assignments | 51: 15 buttons, 1 list, 6 spinners, 10 texts, 19 pictures | MULTIPLAYER_QUICKCHAT, RATES, FORCEFEEDBACK_IN_GAME, CONTROLLER_ONE, CONTROLLER_TWO, DIFFICULTY_IN_GAME, BASIC_IN_GAME, DISPLAY_IN_GAME, ... | generic |
| 141 | DIFFICULTY_IN_GAME | CONTROLS_IN_GAME | In session: difficulty | 46: 8 buttons, 17 spinners, 3 sliders, 7 texts, 11 pictures | BASIC_IN_GAME, RULES_IN_GAME, CONTROLS_MAPPING, DISPLAY_IN_GAME, SOUND_IN_GAME | generic |
| 142 | DISPLAY_IN_GAME | CONTROLS_IN_GAME | In session: display | 49: 8 buttons, 23 spinners, 7 texts, 11 pictures | DIFFICULTY_IN_GAME, RULES_IN_GAME, CONTROLS_MAPPING, BASIC_IN_GAME, SOUND_IN_GAME | generic |
| 143 | FORCEFEEDBACK_IN_GAME | CONTROLS_IN_GAME | In session: force feedback | 46: 12 buttons, 7 spinners, 1 slider, 8 texts, 18 pictures | CONTROLS_MAPPING, CONTROLLER_TWO, CONTROLLER_ONE, RATES, DIFFICULTY_IN_GAME, BASIC_IN_GAME, DISPLAY_IN_GAME, SOUND_IN_GAME | generic |
| 144 | RATES | CONTROLS_IN_GAME | In session: the rates | 52: 12 buttons, 5 spinners, 8 sliders, 8 texts, 19 pictures | CONTROLS_MAPPING, CONTROLLER_TWO, CONTROLLER_ONE, FORCEFEEDBACK_IN_GAME, DIFFICULTY_IN_GAME, BASIC_IN_GAME, DISPLAY_IN_GAME, SOUND_IN_GAME | generic |
| 145 | RULES_IN_GAME | CONTROLS_IN_GAME | In session: rules | 44: 8 buttons, 18 spinners, 7 texts, 11 pictures | DIFFICULTY_IN_GAME, BASIC_IN_GAME, CONTROLS_MAPPING, DISPLAY_IN_GAME, SOUND_IN_GAME | generic |
| 146 | SOUND_IN_GAME | CONTROLS_IN_GAME | In session: sound | 40: 8 buttons, 8 spinners, 6 sliders, 7 texts, 11 pictures | DIFFICULTY_IN_GAME, RULES_IN_GAME, CONTROLS_MAPPING, DISPLAY_IN_GAME, BASIC_IN_GAME | generic |
| 147 | FIRST_PROFILE_HELMET | FIRST_TIME_PLAYER | First start: the helmet | 32: 2 buttons, 5 spinners, 1 text box, 13 texts, 11 pictures | FIRST_PROFILE_NATIONALITY, FIRST_PROFILE_HELMET_LISTBOX | generic |
| 148 | FIRST_PROFILE_HELMET_LISTBOX | FIRST_TIME_PLAYER | First start: the helmet list | 15: 1 button, 1 list, 6 texts, 7 pictures | FIRST_PROFILE_NATIONALITY_LISTBOX | generic |
| 149 | FIRST_PROFILE_NATIONALITY | FIRST_TIME_PLAYER | First start: the nationality | 32: 2 buttons, 5 spinners, 1 text box, 13 texts, 11 pictures | BASICPROFILEPAGE, FIRST_PROFILE_NATIONALITY_LISTBOX | generic |
| 150 | FIRST_PROFILE_NATIONALITY_LISTBOX | FIRST_TIME_PLAYER | First start: the nationality list | 14: 1 button, 1 list, 5 texts, 7 pictures | MAIN MENU | generic |
| 151 | FIRST_PROFILE_PAGE | FIRST_TIME_PLAYER | First start: the first profile | 25: 1 button, 5 spinners, 3 text boxes, 6 texts, 10 pictures | FIRST_PROFILE_RACING_SERIES_LISTBOX | generic |
| 152 | FIRST_PROFILE_RACING_SERIES | FIRST_TIME_PLAYER | First start: the series | 33: 2 buttons, 5 spinners, 1 text box, 14 texts, 11 pictures | FIRST_PROFILE_RACING_SERIES_LISTBOX, VEHICLE_PAGE, FIRST_VEHICLE-PAGE | generic |
| 153 | FIRST_PROFILE_RACING_SERIES_LISTBOX | FIRST_TIME_PLAYER | First start: the series list | 17: 2 buttons, 2 lists, 6 texts, 7 pictures | PROFILE_RACING_SERIES_FILTERS, FIRST_TIME_VEHICLE_PAGE_LISTBOX | generic |
| 154 | FIRST_TIME_VEHICLE_PAGE_LISTBOX | FIRST_TIME_PLAYER | First start: the vehicle and team lists | 26: 3 buttons, 2 lists, 7 texts, 13 pictures, 1 view | MAIN MENU, SELECTCIRCUITPAGE, FIRST_VEHICLE_SKINS_LISTBOX, FIRST_VEHICLE_PAGE_INFORMATION_LISTBOX, FIRST_PROFILE_HELMET_LISTBOX | generic |
| 155 | FIRST_VEHICLE-PAGE | FIRST_TIME_PLAYER | First start: the vehicle | 34: 3 buttons, 5 spinners, 1 text box, 14 texts, 11 pictures | FIRST_TIME_VEHICLE_PAGE_LISTBOX, FIRST_PROFILE_HELMET | generic |
| 156 | FIRST_VEHICLE_PAGE_INFORMATION_LISTBOX | FIRST_TIME_PLAYER | First start: the vehicle's information | 29: 3 buttons, 2 lists, 7 texts, 16 pictures, 1 view | FIRST_TIME_VEHICLE_PAGE_LISTBOX, FIRST_VEHICLE_SKINS_LISTBOX, MAIN MENU, SELECTCIRCUITPAGE, FIRST_PROFILE_HELMET_LISTBOX | generic |
| 157 | FIRST_VEHICLE_SKINS_LISTBOX | FIRST_TIME_PLAYER | First start: the liveries | 32: 3 buttons, 2 lists, 7 texts, 19 pictures, 1 view | FIRST_VEHICLE_PAGE_INFORMATION_LISTBOX, FIRST_TIME_VEHICLE_PAGE_LISTBOX, MAIN MENU, SELECTCIRCUITPAGE, FIRST_PROFILE_HELMET_LISTBOX | generic |
| 158 | REPLAY_FULLSCREEN | BLANK | The replay's picture alone | 1: 1 view | - | generic |

Besides the pages of `UI.OSC`:

| Screen | Role | In the model | Pit Wall |
|---|---|---|---|
| The loading screen | a track's load (`loadbar.c`): its picture, its fraction | `on_loading(fraction)`, `gfx.loading_picture` | its own layout |
| "Files to download" | the port's box of the files a multiplayer server runs that this machine lacks (`netdl.c`) | `ui.download()`, `ui.download_answer` | its own box |
| Edit Grid | the host's order of the grid (MP HOST MODIFY QUALIFICATION ORDER, a page of UI.OSC with the port's two panes) | its two lists | generic |
| The password page | MULTI CLIENT PASSWORD ENTRY (a page of UI.OSC) | its text box | generic |
| The monitor's camera buttons | the port's row of camera groups over the monitor's picture | `game.cameras()`, `game.camera(i)` | its own buttons |
| The car's menu of Escape | the port's box in the car (Cancel, Exit To Monitor, Restart Race) | not a menu page: drawn in the car by the session, not themed | |
