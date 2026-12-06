# Mods as archives: a player's guide

Open-rFactor reads a mod from its archive, without unpacking it into the game's folders: one `.zip` or `.7z` file per
mod in a folder called `Mods`, at the root of your game's folder. Your `GameData` stays as it is, and removing a mod is
taking its archive out. This is a feature of Open-rFactor, not of rFactor itself: the original game does not see these
archives. How it works, for developers: [PORTING.md](PORTING.md), "Mod archives (port choice)".

**Only the `Mods` folder counts** (since 3 December 2026; the setting *Mods folder only*, on by default). rFactor's own
content stays as it is: its six series (OWChallenge06, NSCRS06, SRGrandPrix05, Panoz, Lienz2006, ANY_DEV_ONLY), their
cars and their tracks. A mod unpacked into the game's folders ("installed loose": its folder in `GameData\Vehicles`
or `GameData\Locations`, its file in `rFm`, a car or a track added to one of the game's folders, talents added to
`GameData\Talent`) is ignored: its series, cars and tracks do not appear, offline, online and on a dedicated server.
`log.txt` names each one (`mods: GameData/Vehicles/MyCar/: not in Mods: ignored (a folder installed loose; ~Mods
Folder Only)`). To play it, put it in `Mods` as an archive (the launcher's **Pack a mod from a folder** makes one from
its folder). For developers: PORTING.md, "Mods folder only (port choice)".

## Adding a mod

1. Find the `Mods` folder at the root of your game's folder (beside `GameData`, `UIData`, `rFm`). An Open-rFactor copy
   made by the installer has one already; in your own rFactor installation, make it yourself.
2. Put the mod's archive there as you downloaded it: `Mods\MyMod.zip`. Nothing to unpack.
3. Start Open-rFactor. Its cars, tracks and series appear in the menus as if the mod were installed.

The archive may start where mods usually start: `GameData\…` (with `rFm\…` beside it), `rFactor\GameData\…`,
`Vehicles\…` or `Locations\…`, a folder around them (`MyMod v1.2\GameData\…`), or a car's or a track's own folder.
Open-rFactor finds where its content begins. `log.txt` (Open-rFactor's log, in its `run` folder) says how each archive
was read, for example:

```
mods: MyMod.zip: zip, 412.0 MiB, 1830 files mounted (...), "rFactor/" as the game's folder; brings 24 VEH, 1 GDB, 1 rFm
```

## What works and what does not

| Archive | Read? |
|---|---|
| `.zip`, stored or compressed (deflate, the usual zip), larger than 4 GB too | yes, on the PC and the PS Vita |
| `.7z` (LZMA, LZMA2, with or without 7-Zip's filters) | yes on the PC; not on the PS Vita, which reads zips only (a 7z needs 16 to 64 MB of memory to unpack, much of the console's) |
| `.zip` with another compression (bzip2, LZMA, zstd...) or a password, `.7z` with PPMd or a password | no: the log names the files; pack the mod again |
| `.rar` | **no**: the licence of the RAR decoder does not allow it in Open-rFactor. Unpack it with any archiver, then pack its folder again as `.zip` (the launcher's Mods page does it for you) |

- **The mod of the series you chose wins.** The archive that holds the rFm of the series in use (the one picked in
  the game's series list, or your profile's when the game starts) is read first: its files replace the game's own and
  those of the other archives, as if it were unpacked over the game. Choose another series and its own archive (or the
  game's files) wins instead.
- **The menus stay the game's** unless you turn on *Mod menus* (the launcher's Mods page, or `~Mod Menus=1` in
  `rfpc.ini`): a mod that brings its own menus (its files under `UIData`, such as a different `UI.OSC`) then shows them
  when its series is your profile's at the start. Off (the default), the game's menus whatever the series.
- **For the other archives, a file of rFactor's own in the game's folders wins.** If `GameData` already holds one of
  rFactor's own files an archive also has, the game's file is read, except while that archive's series is chosen (the
  log and the launcher's Mods page list such conflicts). A loose mod's file never wins: it is ignored (above).
- **Between two archives, the one last in alphabetical order wins** (except the series' archive, which wins while its
  series is chosen). To patch a mod, put the patch in an archive whose name sorts after it: `zz_MyMod_patch.zip`
  replaces the files it holds.
- **Nothing is written in an archive.** Your setups, profiles and results go where they always went.
- **A compressed file is unpacked once** into Open-rFactor's cache (its `run\cache\mods` folder), the first time the
  game opens it, never into `GameData`. The first start after adding a big compressed mod takes longer (a few seconds
  for hundreds of MB); the next ones do not. A changed archive is unpacked again, a removed one has its cache removed.
  The files stored without compression (as `.mas` files usually are in a packed mod) are read where they are, with no
  cache at all.
- A folder at the top of `Mods` is read as a mod, as its zip would be (below, "A mod as a folder (for modders)");
  nothing deeper is a mod of its own: `Mods\Old\MyMod.zip` is ignored.
- **In a multiplayer session, the server's archives win.** While you are on a server, its archives (the ones that hold
  its series, its track and its cars) are read before every other archive of yours, even the series' one, so that you
  drive exactly the server's track and cars when you have another mod of the same name (below, "A server's archive of
  the same name").

## A server's archive of the same name

Two mods can carry the same name (two repacks of a track called `C1`, a `C1.zip` that is not the server's). On a
server, Open-rFactor never decides by a name: each archive of the server is known by its name and its fingerprint (its
size and its list of files with their checksums), and your game uses the server's for the whole session.

- **Your archive is the server's** (the same name, the same fingerprint): it is read first for the session, nothing is
  downloaded.
- **You have no archive of that name**: the download box offers it, and it is kept as `Mods\<its name>`, as before.
- **You have another archive of that name**: the box offers the server's, and it is kept apart, in
  `Mods\Servers\<its fingerprint>\<its name>`. Your own `Mods\<its name>` is never replaced: offline and on other servers
  you keep driving yours. The next time you join that server, the copy is found again and nothing is downloaded.
- **Another archive of yours holds a track or a car of the same name** (`ZZ_C1.zip`, or the mod of the series you
  chose): the server's archive is downloaded all the same and read first during the session.
- **The server cannot send its archive whole** (it holds a program, for instance) **and you have another archive of that
  name** (a newer or an older version): only the files of the server's archive that differ from yours, or that you lack,
  are downloaded, kept apart in `Mods\Servers` (the box: "Differences in C1.zip"); your archive is never written. During
  the session your archive is read as the server's: its files the same as the server's are read, its other files of
  cars and tracks are hidden, the server's are read above it. The next time you join, the copies are found again and
  nothing is downloaded. A program or a file the game does not read is never sent (the log names it); a file of the
  game's that the server cannot send (a name or a size off the rules) stops the join ("con.tga of C1.zip cannot be sent
  by the server.").
- **The server cannot send its archive whole and you have none of that name**: the files of its track or its cars that
  you lack, or that differ from yours, are downloaded one by one, the ones that differ kept in `Mods\Servers` too.
- **You refuse the box**, or the download fails: you do not join, and the failure page says which archive the server
  needs.

`Mods\Servers` belongs to Open-rFactor: what is in it is read only while you are on the server it came from. Each copy
has a small note beside it (`copy.ini`: which archive, which server, when it was downloaded and last read), and the game
deletes the copies it no longer needs, at its start and back at the menus after an online session (never while you are
on a server):

- a copy whose very archive you now have in `Mods` under its name (you installed the server's version);
- a copy no session read for 30 days;
- when the copies take more than 10 GB, the ones read longest ago, until they are back under it.

`log.txt` says which copy went, how big it was and why. A copy deleted is downloaded again the next time you join its
server (the download box, as for any download). Only the copies with their note are ever deleted: a file you put in
`Mods\Servers` yourself is left. The launcher's Mods page shows how many copies there are and how much they take
(**Servers' copies**), and **Empty…** deletes them all at once, after a question (not while the game runs).

## The best archive: a zip with its MAS files stored

Open-rFactor reads all the archives above, but not all as quickly:

- a **zip whose MAS files are stored** (not compressed again: a MAS is already the game's own archive, and it holds
  nearly all of a mod's bytes) is read where it is: its MAS files never go into the cache, only its small compressed
  files (a car's VEH, HDV and INI files, a track's GDB) do, the first time the game opens them. The PS Vita reads it
  too. The launcher's **Pack a mod from a folder** writes such zips;
- a zip whose MAS files are compressed has each of them unpacked into the cache the first time the game opens it;
- a **7z** is unpacked block by block: the first file the game opens in a block brings the whole block into the cache,
  and 7-Zip usually puts a whole mod in one block. rTrainer and Brianza packed by 7-Zip at its level 9: 1.2 s of
  unpacking and 88 MB of cache at the first start, against 0.01 s and 2 MB for the same two as zips with their MAS
  files stored. And the PS Vita does not read 7z at all.

The launcher's Mods page converts a 7z, or a zip whose MAS files are compressed, into a zip with its MAS files stored
(below).

## The launcher's Mods page (PC)

`Open-rFactor.exe` has a **Mods** page:

- it lists the archives of `Mods`, their size, what each brings (cars, tracks, rFm files) and its conflicts;
- a switch turns an archive off without moving it (saved in `rfpc.ini` as `DisabledMods=`);
- **Pack a mod from a folder** (in an Open-rFactor copy): choose an unpacked mod's folder, and the launcher writes
  `Mods\<name>.zip` with everything where the game expects it, then checks that the game sees the mod. The folder you
  chose is not changed;
- **Mods folder only**: the switch of the setting above (on by default; off, the mods installed loose are read again,
  as rFactor reads them);
- **Servers' copies** (in an Open-rFactor copy): the archives servers sent that are kept apart in `Mods\Servers` (above,
  "A server's archive of the same name"), how many and how much, and **Empty…** to delete them after a question;
- **Showrooms**: the showroom shown in the menus of every series (below, "Showrooms");
- **Tidy a mod installed loose** (hidden for now, since 4 December 2026, until it works for every mod): the page lists
  the mods unpacked into `GameData` or `rFm` that Open-rFactor ignores,
  one row each (a car's or a track's folder with its rFm files, an rFm alone with its pictures, files added to a
  folder of the game), with **Tidy** (in an Open-rFactor copy): the mod is packed into `Mods\<name>.zip` and checked;
  then, if you agree, its loose files are moved to `Mods\Set aside\<name>\`. Nothing is deleted: remove that folder
  yourself once the archive works for you;
- **Convert to zip** (in an Open-rFactor copy): a 7z, or a zip whose MAS files are compressed, has a **Convert…**
  button under its name (and the card **Convert all…** when there are several). First a question says what becomes what, the size now and about the
  size after; nothing is written before you answer it. Then the launcher writes the zip beside the archive (its MAS
  files stored, the rest compressed, the same paths, folders and dates), reads it back whole and checks every file
  against the archive's (its size and SHA-256); only then the zip takes its name and the archive is moved to
  `Mods\Set aside\`. Nothing is deleted: remove the set-aside archive yourself once the zip works for you.
  - The zip keeps the archive's place in alphabetical order, so that the same archive wins a conflict as before:
    `MyMod.7z` becomes `MyMod.zip`, or `MyMod.7z.zip` when `MyMod.zip` is taken or would come elsewhere among your
    archives (a `MyMod.patch.zip`, for one). A zip whose MAS files are compressed keeps its own name.
  - An archive you turned off stays off under its new name.
  - The launcher's own `~Open-rFactor rain tyres.zip` is never converted, and its rain tyres still apply to the
    converted archive's tyre files (they are the same files).
- **Unpack to edit** (in an Open-rFactor copy): a zip or a 7z has this button under its name. The launcher unpacks it
  into `Mods\<its name without the extension>\`, reads every file back and checks it against the archive's (its size and
  SHA-256) and that the game finds the same content where it found the archive's; only then the folder takes its name
  and the archive is moved to `Mods\Set aside\`. The folder is then read in the archive's place, offline (below). Not
  offered for Open-rFactor's own archives (`~Open-rFactor …`, and Car Tool's zips of wipers whatever their names: an
  archive whose files are made over another archive's, which a folder cannot hold), nor when `Mods` already holds a
  folder of that name.
- **Repack** (in an Open-rFactor copy): a folder of `Mods` has this button. The launcher writes `Mods\<name>.zip`, its
  MAS files stored and the rest compressed (the same paths, folders and dates), reads it back whole, checks every file
  against the folder's and that the game finds the same content; only then the zip takes its name and the folder is
  moved to `Mods\Set aside\`. The zip plays online too.
- Both first ask a question that says what becomes what, the size and the free space on the disc (nothing starts
  without room for it), show their progress with a **Stop** button (stopped, nothing is left in `Mods`), and delete
  nothing: remove what was set aside yourself once the result works for you.

In your own rFactor installation the launcher writes nothing, its `Mods` folder included: there it only lists the
archives and turns them on and off (Convert is greyed). Convert your archives in an Open-rFactor copy, or with any
archiver: a zip whose MAS files are stored ("Store", no compression for them) is the best archive.

## A mod as a folder (for modders)

A mod can also be a folder at the top of `Mods`, `Mods\<name>\`, holding what its zip would hold (`GameData\…`,
`rFm\…`, `UIData\…`, or a car's or a track's own folder, as above). Open-rFactor reads it exactly as it reads that zip,
so that a mod is made or changed without packing it after each change (the setting `~Mod Folders`, below).

- **Only at the top of `Mods`.** Its subfolders are its content: a folder or an archive inside it is never a mod of its
  own. `Set aside` (the launcher's), `Downloading` and `Servers` (the multiplayer's) and `Showrooms` (below,
  "Showrooms") are never mods, nor is a folder whose name starts with a dot; inside a mod, a folder whose name starts with a dot (`.git`, `.svn`) is left out. An empty folder,
  or one with nothing of the game in it, is not mounted. `log.txt` says why for each (`mods: <name>/: …`).
- **Its place among the archives.** A folder stands where the zip it would be packed into stands (`MyMod\` as
  `MyMod.zip`), with the same rules: its series' files read first while its series is chosen, the conflicts, the last
  name winning. The launcher's Mods page lists it with the mark *folder*, and its switch turns it off as an archive's.
- **A folder and an archive of the same name** (`Mods\MyMod\` beside `Mods\MyMod.zip` or `MyMod.7z`): the folder is
  read, since it is the one being edited, and the archive is not mounted. The log says so, the Mods page shows the
  archive greyed ("Not read: the folder MyMod of the same name is read in its place, offline"), and a car is never
  listed twice.
- **A change is seen at the next load.** The folder's files are opened where they are, each time the game opens them,
  and never copied into the cache: change a VEH, an HDV, an upgrade file, a MAS, then start a session (or the game) and
  the change is there. A file added or removed, a new car or a new name in the lists are seen at the next start of the
  game, when the lists are made.
- **Nothing is written in it.** Your setups, profiles and results go where they always went. A rain tyre (the tyres
  manager) or a car's wipers (Car Tool's Export) made for one of its cars goes into Open-rFactor's own archives,
  `Mods\~Open-rFactor rain tyres.zip` and a zip of wipers (`Mods\~Open-rFactor wipers.zip`, or the name you give it,
  below), and applies over the folder's file as over an archive's.
- **Offline only.** The multiplayer reads the archives of `Mods` only, so that every machine compares and sends the very
  same files: in the multiplayer's pages, on a server or a client, and on the dedicated server, the folders are left
  out (the lists are read again without them, and with them again once you leave the multiplayer). A folder is never
  listed, announced, sent, or compared with a server's mods. With the same mod as a folder and as a zip, you play the
  folder offline and the zip online. A series that only a folder holds cannot be hosted: the game opens another series
  meanwhile (your profile keeps yours) and says, as the launcher's *Dedicated server* page does, "This mod is a folder:
  Repack it on the Mods page to play online."
- **Speed.** At the start a folder costs its listing, not its size: a part of a large mod (two cars with their sounds
  and shared files, 1,660 files) is listed in 2 ms; a stand-in with every name of a 49 GB mod (100,296 files in 5,231
  folders) in 0.13 to 0.2 s, its mount 0.1 to 0.17 s longer than the same names as a zip's (measured on the project's
  test PC, the folder's names already in Windows' memory; the first start after the machine's start lists them from
  the disc). Its files are then read as a stored zip's are, with no cache.
- **The launcher** unpacks an archive into a folder (**Unpack to edit**) and packs a folder back into a zip with its MAS
  files stored (**Repack**): above, "The launcher's Mods page (PC)".
- **The PS Vita** reads a folder of `ux0:data/rfvita/Mods` the same way.
- **The setting** (PC and PS Vita): `~Mod Folders` (a `~Mod Folders=0` line in `rfpc.ini` or `rfvita_options.ini`):
  `1` (the default) the folders read, `0` none, the archives alone (the log says so).

## Showrooms

In the menus your car stands in a showroom: rFactor shows each series' own (the `Vview.scn` of the series' vehicles
folder, with its meshes and textures), so each mod brings its own. Open-rFactor can show one showroom of your choice in
every series instead (since 4 December 2026). This is not rFactor's: by default nothing changes, each series shows its
own showroom. For developers: [PORTING.md](PORTING.md), "The showroom picked (port choice)".

- **The folder `Mods\Showrooms`.** The launcher makes it in each Open-rFactor copy when it starts, and Open-rFactor does
  when it starts in a copy (or in the PS Vita's folder). Put a showroom there as you downloaded it: a zip, a 7z or a
  folder, nothing to unpack. In your own rFactor installation nothing is written: make the folder yourself.
- **A showroom pack** is a zip, a 7z or a folder of `Mods\Showrooms` that holds a `Vview.scn` somewhere inside (at any
  depth, whatever its case). The folder of that `Vview.scn` (the shallowest one) is the showroom's folder: its files are
  read from there and below, nothing else of the pack. Its name is its file's without the extension
  (`Wind_Turbine_Showroom.7z`: `Wind_Turbine_Showroom`), or the folder's. A folder and an archive of the same name: the
  folder is read. A RAR is not read (its licence does not allow it in Open-rFactor): unpack it into a folder there.
- **Never a mod.** What `Mods\Showrooms` holds is never mounted as a mod, offline, online or on a dedicated server: none
  of its cars, tracks or series is read, and the multiplayer never lists, offers or sends it. It is read only as the
  showroom you pick. `log.txt` has one line per pack at the start (`mods: Showrooms/<name>: a showroom: its Vview.scn
  in …`).
- **A showroom left at the top of `Mods`** (`Mods\Wind_Turbine_Showroom.7z`) is read as a mod, as before. When it holds a
  `Vview.scn` and no car, track or series (no VEH, GDB or rFm file), the launcher's Mods page says under it: "This mod
  seems to be a showroom: put it in Mods\Showrooms to choose it." Nothing is moved for you.
- **Choosing it.** The launcher's Mods page, card **Showrooms**: "The mod's showroom (default)", then each pack by its
  name with its picture when it brings one (the first PNG, JPEG or BMP beside its `Vview.scn`, by name); tick one. It is
  saved in the copy's `rfpc.ini` (`Showroom=<its name>`; no line: each series' own). **Open the folder** opens
  `Mods\Showrooms`. A pack ticked that is no longer there: the menus show each series' own showroom until it comes back
  (the card and `log.txt` say so).
- **What it changes.** The pack's `Vview.scn` is staged in place of the series' one, whatever the series: change series
  and the same showroom stays, your car in it.

How the pack's files are read. rFactor reads the showroom and the car in front of it through one list of folders and MAS
files, the showroom's first. With a pack picked, that list is:

1. the pack's folder (its `Vview.scn`'s `SearchPath=.`), its other `SearchPath` lines from there, and the MAS files its
   `MASFile` lines name, found in the pack;
2. then the series' own showroom as rFactor reads it (the series' vehicles folder, its `Vview.scn`'s `SearchPath` and
   `MASFile` lines), so that what the series' cars expect of their showroom is still there;
3. then the car's own folders and MAS files, as always;
4. last, a `MASFile` of the pack that the pack does not hold, taken from the series' folders (a pack made for one series
   may name that series' `shared.MAS`); found nowhere, it is left out, as rFactor leaves out a MAS it does not find, and
   `log.txt` says so once per series (`showroom: the pack's MASFile … found neither in the pack nor in the series'
   folder …: ignored`). It serves the car only with what the files above lack: a mesh, or a texture of which they
   hold neither the `.DDS` nor the file the car names (rFactor tries a texture's `.DDS` first, in the whole list: a
   `SPECULAR.DDS` of Shift Street's `shared.mas` would paint a car magenta whose own `SPECULAR.TGA` is in its MAS).

**The car in the menus sees the pack's files.** As in rFactor, the showroom and the car are one scene read through that
one list: a texture the car names that the pack also holds (an environment map, for one) is read from the pack, before
the series' and the car's own. That is the game's rule for any showroom, kept; it changes the car's look in the menus
only, never on a track.

## Rain tyres for a car in an archive (PC)

The launcher's tyres manager (page Tyres, in an Open-rFactor copy) lists the cars of your archives too, and says where
each tyre file is read from. A rain tyre for a car in an archive is never written into that archive: the launcher keeps
its own, `Mods\~Open-rFactor rain tyres.zip`, whose name comes after the others so that its tyre files are read in
place of theirs. Your `GameData` stays as it is.

- Each tyre file in it is made over one version of the car's file. If the mod's archive is updated and that file
  changes, the game reads the new file (without the rain tyre) and the manager shows it as "Changed": **Make it again**
  gives the new file its rain tyre.
- Turn the mod's archive off, or take it out of `Mods`, and its rain tyres no longer apply; the manager lists them under
  "Rain tyres that do not apply", to remove or to keep for when the mod comes back.
- **Remove** a rain tyre in the manager, or turn `~Open-rFactor rain tyres.zip` off on the Mods page (or delete it): the
  car's own files are read again, untouched.
- An archive whose name sorts after `~Open-rFactor rain tyres.zip` (one starting with `~~`, or with an accented letter)
  and holding the same tyre file wins over it: the manager says so.

## Wipers for a car in an archive (PC)

Car Tool's wipers (`docs/MODDING_WIPERS.md`) save a car's blades in Open-rFactor's own folder. For a car in an archive,
its last step's **Export into the mod** puts the mod's files the blades change into a zip of `Mods` that Open-rFactor
writes, never into the mod's archive (an Open-rFactor copy only):

- **You name the zip**: `~Open-rFactor wipers` at first, `.zip` added. Tick the cars to put into it (those whose
  wipers are saved and ready). An existing zip of Open-rFactor's of that name keeps its other cars. The name of a mod's
  archive, of the launcher's rain tyres or of a folder of `Mods` is refused, with the reason: a mod of someone else is
  never written.
- **Renamed by hand, it stays Open-rFactor's.** Car Tool knows its zips by their files (each carries the note
  "Open-rFactor wipers"), not by their names: each car's state says which zip it is in, and **Undo the export** takes
  it out of that zip whatever its name. A car is in one zip at a time: exporting it into another takes it out of the
  first, and a zip left empty is removed.
- **Each file is made over one version of the mod's file** (its size and CRC), whatever the zips' names and order: if
  the mod is updated and that file changes, the game reads the mod's new file and Car Tool says "the mod changed since
  its export": export it again.
- Turn the zip off on the Mods page, or take it out of `Mods`, and the car has the mod's own wipers again.

## On the PS Vita

The same rules: put the archives in `ux0:data/rfvita/Mods` (zips only), or a mod's folder (above, "A mod as a
folder"). There is no launcher there: to turn an archive off, move it into a subfolder of `Mods` (a folder that holds
only archives is no mod: nothing of the game in it). A mod unpacked into the console's `GameData` or `rFm` is ignored, as on the PC,
and the launcher's PS Vita page never copies one there: put the mod's zip in the console's `Mods` folder yourself (the
page does not copy `Mods` yet). A showroom goes into `ux0:data/rfvita/Mods/Showrooms` (a zip or a folder); there is
no launcher to pick it: a `~Showroom=<its name>` line in your profile's `rfvita_options.ini` does.

## Troubleshooting

- *The mod does not appear*: look for its `mods:` lines in `log.txt`. "not in Mods: ignored" means it is installed
  loose: put its archive in `Mods` (or pack its folder with the launcher's Mods page). "no game content found" means the
  archive holds no `GameData`, `rFm`, `Vehicles` or `Locations` folder and no car or track: check what is inside it.
- *A car looks wrong after adding a patch*: check the conflict lines (`mods: conflict: ...`): the archive of the
  series chosen wins over all; for the others, a loose file of the game wins, then the archive last in alphabetical
  order. The line `mods: the series' archive ...` says which archive is read first.
- *The setting* (PC): `~Mod Archives` (the launcher's Mods page, or a `~Mod Archives=...` line in `rfpc.ini`, read when
  the game starts): `2` zip and 7z (the default), `1` zip only, `0` none, the game's folders only, as rFactor.
  `~Mods Folder Only` (the same page's switch, or a `~Mods Folder Only=...` line): `1` only rFactor's own content and
  the archives of `Mods` (the default), `0` the mods installed loose read too, as rFactor.
