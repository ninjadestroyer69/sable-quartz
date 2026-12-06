# Car Tool

Car Tool is Open-rFactor's all-in-one tool for the cars: a studio where a car is shown alone and changed with the
mouse, one modification at a time. Today it sets a car's **wipers**; the next modifications (the steering, the sounds,
the physics, the liveries) will join them as modules, and the last one will be **creating a car** of one's own.

It is a program of Open-rFactor's releases, `cartool.exe`, closed: the launcher installs it beside `rfpc.exe` and opens
it, under the launcher's own licence, and its sources are not in the public repository (the author's decision of
5 December 2026: the tools are part of the project's own creation, to be used with its launcher). It is the game's
engine with Car Tool in it: the car is read and drawn by the game's own readers and renderer, as a race loads it.
`rfpc.exe`, built from the public sources, has no Car Tool: its words `+cartool` and `+wipertool` say so once in its
log, and the game goes on as without them. Its texts are in the game's language (the port's own texts,
`game/porttext.c`: the 7 languages of rFactor 1); its name, "Car Tool", is the same in every language. The manual's
section "Car Tool (the port's own)" (`docs/PORTING.md`) gives the rules it follows.

## Opening it

- **The launcher**: the Tools page, the card **Car Tool**, **Open Car Tool**. The launcher starts `cartool.exe
  +cartool` from the copy's `rfpc` folder, as Play starts the game, and hides its window until Car Tool closes (as after
  Play); it refuses while the game, Car Tool or another rFactor runs (one game at a time), and Play waits while Car Tool
  is open.
- **A command line**: `cartool +cartool` opens the home; `cartool +wipertool "<rFm>" "<VEH>" ["<track>"]` (the wiper
  tool's own words, still accepted) opens Car Tool on that car's wipers directly: the series' rFm file name ("" the
  profile's), the vehicle's VEH file name, the track of "Try in a race" ("" the profile's).

## The pages

Every page is drawn over the studio: a floor with a grid, a soft light, the car's shadow; no track, no session, no
weather. A bar at the top shows the way there, **Car Tool > the car > the module** (a click on a part goes back to it),
with **Back** (Escape does the same, except inside a module, where Escape belongs to the module, and in the list,
where it first clears the search) and **Quit**. The window's title is "Car Tool", and "Car Tool — <module>" inside a
module.

1. **The home**: "What do you want to do?", two cards over the empty studio turning slowly.
   - **Create a car**: greyed, marked **Soon**; a click says in one sentence that it comes in a later version.
   - **Edit a car**: the list of the cars.
2. **The list of the cars**: every car of the copy, its mods included (the archives and the folders of `Mods`), as the
   launcher's lists show them ("Steering per car", the tyres manager): the series first (each
   rFm with a vehicle filter of its own, its cars under it), then "Other cars (in no series)" by folder; each car
   "name - example"; sorted by folder, then series, then name; the search box above (a car's name or its HDV, as typed,
   no case). Each car carries its state for the modules (for the wipers: **Your wiper file**, **Modder's file**,
   **Exported**, **The game's wipers**, or nothing). A click on a series opens it; a click on a car loads it.
3. **The car's page**: the car in the studio (it turns slowly until the right button turns it; the wheel zooms), and
   on the right its name, its example, its VEH file, then **Modifications**: one card per module, with its sentence and
   the car's state for it (for the wipers: the player's file and its path, the modder's file, the export, the game's
   own wipers, or none). A click on a card opens the module. Below them a single line says that other modifications
   will come. **Change car** goes back to the list.
4. **A module**: its own editor on the car, under the bar. The wipers' editor is the wiper tool as it was
   (`docs/MODDING_WIPERS.md`): the toolbar, the wizard (eight steps, the sixth the glass the rain falls on, chosen a
   part at a time), the parts, the blades, Play, Rain, Save, **Try in a race**.

**Work not saved.** Leaving a module whose work is not saved (Back, the way at the top, Quit, the window's close box)
asks first: **Save and leave** (or **Save and quit**), **Leave without saving** (or **Quit without saving**),
**Cancel**. Left without saving, the car is as its files have it again. Leaving the car's page never asks: a module's
work is saved or dropped when the module is left.

**Typing.** A box of Car Tool (a module's value, the list's search) takes what is typed by Car Tool's own rule
(`cartool_key_char`), not the game menus' one: the keypad's keys by their place whatever Num Lock, and in a number box
the ten keys of the top row their digits whatever Shift and the keyboard's layout (an AZERTY keyboard types signs
there without Shift), the key right of its 0 the minus; any other key as the keyboard's language types it. The game
reads Num Lock only while its key is held and takes the character of the keyboard's tables with Shift as pressed:
before this rule no digit came into a value on an AZERTY keyboard, and the keypad typed none at all. While a box is
typed in, no other key of the tool acts (its shortcuts wait for Enter or Escape). The game's menus keep the game's
rule.

**A key held.** While a box has the keys (the list's search, a value being typed: `cartool_typing`), a key types once,
then again only after the delay of the profile's Key Repeat Rate, as in the game's text boxes (`uikeys_frame`'s
typing). Until 4 December 2026 the menus' page modes applied there, where the keypad's digits and Backspace come every
frame while held: a digit pressed a moment typed itself many times.

**Try in a race** (a module's): the race weekend of the words starts with the car and the module's work (for the
wipers, the blades being set, in the rain); leaving the session (Escape) loads the car again into the studio and opens
the module again, its work kept.

## The list: one rule with the launcher

The launcher's lists read the cars through `platforms/pc/shared/orf_cars.c`, a part of the launcher, which is a closed
program; the engine, `rfpc`, is GPL and does not link it. Car Tool rebuilds the same list from what the engine already
holds, the game's
own catalogue of the vehicles (`content.h`: every VEH of the copy, the mods' archives and folders mounted by `modfs.c`)
and the series (`rfm.h`), with the same rule (`game/carlist.c`):

- a car is one HDV (`HDVehicle=` of its VEH files, found as the game finds it under the VEH's `VehiclesDir`);
- its series are the rFm files whose vehicle filter is not `*` and takes one of its VEH files under the rFm's own
  `VehiclesDir` (the copy's, `Config.ini`, when the rFm names none);
- its group in "Other cars" is its first folder under `VehiclesDir`; its example is a VEH's `Description=`, else its
  team;
- the car loaded is a VEH of its first series (a series taking every vehicle comes last), opened as the game opens it.

The tree of the list (the groups, the search, the rows' text) is the launcher's own `cartree.c`, shared: it moved to
`game/cartree.c` (GPL, no dependency), and the launcher's lists build it from `orf_cars.c` as before.

## Export and Undo: the wipers into a zip of Mods

A mod's car whose wipers Car Tool saved has the mod's files its blades change ready beside its wiper file
(`docs/MODDING_WIPERS.md`, "Into the mod's own files (Car Tool's Export)"). The wipers' last step, **Save and export**,
puts them into the game, under **Save** and **Add a blade**:

- **Export into the mod** opens a window: the cars whose export is ready (ticked boxes; the car loaded at the top,
  ticked), then **The zip's name, in the Mods folder**, `~Open-rFactor wipers` at first (`.zip` is added), its check
  under it, and **Export** and **Cancel** (Enter and Escape). The cars ticked go into that zip of `Mods`.
- **Undo the export** takes the car loaded out of the zip that holds it.
- Under them, the car's state with its zip (exported and read by the game, the mod changed since, another archive read
  instead, the zip turned off on the launcher's Mods page) or why a button is greyed: a car of the game's own folders
  (its wiper file is all the port needs), the player's own installation (only a copy made by Open-rFactor is written),
  work not saved, nothing saved yet, or a car already exported (undone first: Car Tool edits the car as the game finds
  its files, the exported ones included).

**The zip's name.** A file name of Windows without a folder (none of `< > : " / \ | ? *`, no device's name such as
`CON`). It is never the name of an archive of `Mods` that is not one of Open-rFactor's zips of wipers: a mod's
archive, the launcher's rain tyres, one that cannot be read, or a folder of `Mods` (read in the zip's place) is refused
with the reason, and another person's mod is never written. An existing zip of Open-rFactor's of that name is
completed: its other cars stay in it.

**Open-rFactor's zips of wipers, whatever their names.** Such a zip is known by its members: each one made over a mod's
file carries the note `Open-rFactor wipers` (the car, the archive it was made over, the new files, the date), each
other one is a new file those notes list. Every zip of `Mods` is read so: a car's state names the zip it is in, and
**Undo** finds it even in a zip renamed by hand. A car is in one zip at a time: exporting it into one takes it out of
the others (a zip left empty is removed), so that two of them never lay a file over the same mod's file. In the game
nothing changes: the port mounts an entry made over another archive's file by that file's size and CRC, whatever the
archives' names (`game/modfs.c`).

The launcher's Tools page held these two buttons, on its screen "Wipers per car", until 5 December 2026: it is gone (the
card **Car Tool** stays), and an export made there is read and undone here the same (its zip,
`~Open-rFactor wipers.zip`, is one of Open-rFactor's like any other).

## The files

Car Tool's own files (its shell, its modules, the wipers' editor) are closed and not in this repository. What is here:

- `game/cartool.h`: the interface `main.c` calls; `game/cartool_public.c`: its public piece, which `rfpc.exe` links
  (Car Tool absent, said once in the log).
- `game/carlist.c`, `game/carlist.h`: the list of the cars; `game/cartree.c`, `game/cartree.h`: its tree.
- `game/wipertool.h`, `game/wiperfile.c`: the wiper file Car Tool writes and the engine reads (`docs/MODDING_WIPERS.md`).
- `game/main.c`: `+cartool`, `+wipertool`, the studio's frames and "Try in a race".
