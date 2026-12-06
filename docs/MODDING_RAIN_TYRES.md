# Rain tyres for Open-rFactor: a guide for modders

Open-rFactor plays rFactor 1's cars and tracks as the real game does. One of its port choices, `~Slicks In The Wet`
(on by default on the PC and the Vita), makes a slick lose grip in the wet as a real one does: a smooth tyre cannot
drain the water out of its footprint, and it loses more the more water there is and the faster it rolls. On a dry
track nothing changes. A car whose mod has no rain compound therefore stays on slicks in the rain and is slow there;
the AI does not stop for tyres it does not have. If you want your car to be quick in the rain in the port, give it a
rain compound, as described below.

**The port never modifies a mod by itself.** It reads your files as the game reads them and never writes to them, out
of respect for their authors: a rain compound should come from you, in your own files. Everything below is ordinary
rFactor 1 data; the real game reads it too. (In the copy of the game that the port's installer makes, a player may add
a rain compound to a car himself, with the launcher's tyres manager and the rules below; his files then differ from
yours and from the other players', which online play will have to know: `docs/PORTING_PC.md`, "The tyres manager".)

The manual's section "Slicks in the wet (port choice)" (`docs/PORTING.md`) gives the rule and its sources in full.

## How the port tells a slick from a treaded tyre

A TBC has no key for a tread, and its numbers do not tell a slick from a road tyre. The port reads what the files say
about a compound, in this order (`game/physics.c`, `compound_slick`):

1. `WetWeather=1` in the `[COMPOUND]`: a rain tyre (the game's own mark: its pit menu lists such a compound in a
   race, a warm-up or a test day, or once the track has been wet).
2. The compound's `Name` is one of the names the game's AI takes for rain, without case: `Intermediate Compound`,
   `Wet Compound`, `Monsoon Compound`.
3. The name holds a word of a treaded tyre (any case, anywhere in the name): for rain `wet`, `rain`, `inter`,
   `monsoon` (and `pluie`, `lluvia`, `pioggia`, `regen`); for the road `street`, `road`, `sport`, `radial`, `touring`,
   `semi` (semi-slick), `season` (all-season), `winter`, `snow`, `rally`; for loose surfaces `gravel`, `dirt`, `mud`,
   `terrain`, `offroad` (and `tierra`, `terre`, `sterrato`, `schotter`); and `tread`.

A compound that matches none of them is a slick. (The port's test log, with the word `log` in `autotest.txt`, lists
every compound of an AI car as it reads it in its `ai vehicle` lines: `(slick)`, `(treaded)` or `(rain)`.) So:

- **A rain tyre**: write `WetWeather=1` and name it `Wet Compound` (or `Intermediate Compound`, `Monsoon Compound`).
- **A road tyre** (street, sport, semi-slick): put such a word in its name (`Street`, `Sport Radial`,
  `Semi-slick`...). Do not set `WetWeather=1` on it: the game would then hide it from the pit menu in dry practice
  and qualifying.
- **A slick**: any other name (`Soft`, `Medium`, `Hard`, `Dry`, `Race`, `Option`...).

What a slick keeps in the wet: of its dry grip, the share a smooth tyre keeps of a treaded one's on wet asphalt at its
speed (0.81 at 32 km/h, 0.57 at 64 km/h, 0.50 at 97 km/h and above; Gallaway, Rose, Scott and Schiller 1974, Texas
Transportation Institute report 138-6), and never more than its own `WetLatLong`. A treaded tyre keeps its
`WetLatLong` as in the game. The track's `Wet` grip (the TDF) applies to every tyre, as in the game. With the port's
standing water (`~Aquaplaning`), every tyre that is not a slick also has a tread against hydroplaning.

## What to write

### The TBC

Add one `[COMPOUND]` after your dry ones (keep the dry compounds' order: the HDV's default compound is an index):

```
[COMPOUND]
Name="Wet Compound"
WetWeather=1
FRONT:
DryLatLong=(..., ...)
WetLatLong=(..., ...)
...the rest of the wheel block, as your dry compound's...
REAR:
...
```

- `Name="Wet Compound"`: the game's AI fits the last compound of exactly this name when the wetness on the racing line
  is 0.25 or more as it prepares its session, and keeps it otherwise; the port's `~AI Weather Tyre Stops` changes
  between it and the dry compound at a stop when the other grips more and the stop pays. `Intermediate Compound` and
  `Monsoon Compound` are the game's other rain names (its preparation takes only `Wet Compound`).
- `WetWeather=1`: the pit menu's filter (see above).
- Every wheel block (`FRONT:`, `REAR:`, or the four corners) needs its full set of keys: a block starts again from the
  game's defaults.

### The HDV

- `TireBrand=` names the TBC; `FrontTireCompoundSetting` / `RearTireCompoundSetting` stay on your dry compound.
- `[PITMENU]`: the AI changes rain tyres only when its crew changes all four (`AllTires`, both `FrontRearTires`, both
  `LeftRightTires` or the four `IndividualTires`; the default `FrontRearTires=(1,1)` does) and the menu is not
  `DamagedTiresOnly=1`.

## Advised values, with their sources

These are the values the port's own rain tyres for the stock cars use (made by a local tool from each car's dry
compound, never by hand):

| Key | Advised value | Why |
|---|---|---|
| `DryLatLong` | the dry compound's x 0.843 | a full-wet tread keeps at most 60 % of land (FIA F1 Technical Regulations of the grooved era, art. 12.6.5: 240 of 400 cm² front, 375 of 625 cm² rear); its rubber then carries 1 / 0.6 of the slick's pressure, and rubber friction falls as the pressure to the -1/3 (Schallamach 1952, Proc. Phys. Soc. B 65, 657): 0.6^(1/3) = 0.843. The same law at an intermediate's 70 % gives 0.888, about the 6 % of lap time Pirelli gives for intermediates on a dry track (5 or 6 s on a lap of 1 min 30 s, 29 September 2020) |
| `WetLatLong` | = its `DryLatLong` | the grooves keep the water out of the footprint; the wet road's own loss is the track's `Wet` (terrain.tdf), which the TBC's own note says comes on top of the tyre's terms, and ISI's note gives a rain tyre a wet grip as high as its dry |
| `Temperatures` | (40, the dry's start temperature but 40 at most) | the centre of the published windows of full wets (F1 full wets about 30 to 50 °C; Pirelli's P Zero RW rally rain tyre 20 to 60 °C) |
| `GripTempPress` | the dry's first two terms x (40 + 273.16) / (the dry's optimum + 273.16), the third kept | the same grip loss per degree as the slick (Pirelli's rain window is as wide as its dry one) |
| `RollingResistance`, `Heating` (rolling term) | the dry's x 1.2 | a deep tread's hysteretic rubber (a tyre's rolling resistance falls by more than 20 % as its tread wears away, TRB Special Report 286, 2006) |
| `Radius`, `Width` | the dry's (an F1 car: `Radius` + 5 mm, FIA art. 12.4.2: 660 mm dry, 670 mm wet) | the other series' rain tyres come in the slicks' sizes |
| everything else | the dry compound's | pressures, stiffness, slip peaks, load sensitivity, wear and the AI keys |

On a dry track such a tyre is slower than the slick (its `DryLatLong` is lower: 4 to 7 % a lap at Brianza with the stock
cars); in the rain it beats the slick: in full rain at 97 km/h and above a slick keeps 0.50 of its dry grip in the port,
the rain tyre 0.843 of the slick's.

## An example: the rTrainer

ISI's stock cars have no rain compound in their files (the port's installer adds one to the stock cars in the copy it
makes, never to a mod). The rTrainer's `Slicks` compound (`Trainer_Tires_lvl2.tbc`) has `DryLatLong=(1.450, 1.450)` and
`WetLatLong=(1.450, 1.450)`: in the game it grips in the rain exactly as on a dry track, so no rain tyre could ever be
quicker. With the port's rule, a wet track (wetness 0.4, Raining) leaves it 0.80 of its dry grip at speed. The rain
compound made for it by the rules above:

- `Name="Wet Compound"`, `WetWeather=1`;
- `DryLatLong=(1.22298, 1.22298)` and `WetLatLong=(1.22298, 1.22298)` (1.450 x 0.6^(1/3));
- `Temperatures=(40.0, 20.0)` (the slick's optimum 102 °C, start 20 °C);
- `GripTempPress=(1.33558, 0.584316, 0.5)` front (the slick's 1.6 and 0.7 times 313.16 / 375.16);
- `RollingResistance=3480.0` and `Heating=(1.56, 0.013)` (the slick's 2900 and 1.30 times 1.2);
- every other key the slick's.

In Raining at Brianza the AI then fits it at its session's preparation and keeps it; as the track dries, it goes back
to the `Slicks` at a stop once they grip more again and the stop pays over the laps left.

## A grooved tread on the screen: the `TREAD` material

rFactor 1 can show a car's tyres with another tread for each compound, by itself: no stock car uses it, but the real
game and the port both do it (`docs/specs/spec_objets_etat.md` §3 and §3.1). What it needs, in your car's wheel GMTs:

- **The material's name.** The faces of the tread, and only them, in a material named exactly `TREAD`, `TREADMED` or
  `TREADLOW` (in capitals; the three follow the same rule: the names suggest levels of detail, but any of them may
  cover all of a car's levels when they share one texture). The wheel's meshes must be in the instances `LFTIRE`, `RFTIRE`, `LRTIRE`, `RRTIRE` (or a spare wheel's
  `AUX…TIRE`).
- **The image of each compound.** The material's base texture has several images, and the image shown is the entry of
  the texture's reading order at the compound's number: 0 for any compound, 1 for `Intermediate Compound`, 2 for
  `Wet Compound`, 3 for `Monsoon Compound` (the compound's `Name`, without case). In the material's stage: the number
  of files, then the reading order; the files are `<name>00.dds`, `<name>01.dds`... (or the stage's own extension).
  Give the order **four entries** (the number goes up to 3), and give every other stage of the material that has images
  (a specular or a bump map) four entries too: the game reads each stage's order with the same number, and a shorter
  one would be read past its end. A slick and a rain tyre need two files and the order `0, 1, 1, 1` (file 00 dry,
  file 01 grooved for the three rain compounds). Use a stage kind that does not play by itself (5 or 6).
- **No blur on the tread.** Each time a wheel's speed band changes, the game puts the band's image on every animated
  material of the wheel, then the compound's image on `TREAD`: a `TREAD` material never blurs. Keep the sidewall (and
  its blurred images) in another material; only the tread's faces go into `TREAD`.
- **One image per car in the real game.** The game takes the compound fitted last (the rear's when the front and the
  rear differ) for the four wheels. The port's choice `~Tread Per Wheel` (on by default) shows each wheel its own.
- **One `TREAD` for every car in the real game.** The game keeps the materials by name for the whole scene, the
  first definition loaded winning: in a field where two cars name `TREAD`, both draw it with the first car's textures
  (on their own UV). The three names give three cars of a series their own: the port's installer gives the stock cars of
  each stock series different names (`docs/PORTING_PC.md`, "Rain treads in the copy"); a series of one car model is
  safe; beyond three, or in a field mixing series, give the cars the same layout, or accept that the real game shows the
  first car's tread on the others. The port's choice `~Tread Per Car` (on by default) keeps
  each car's own `TREAD`; off, the port draws it as the game does.
- **Your own texture names.** The textures are shared by name too: name the tread's texture after your car.
- **The same pattern on both sides.** Your four wheels read one texture: check how each wheel's mesh runs over it. Many
  cars' right wheels are the left ones turned half a turn about the vertical (the stock rF3, Howston, ZR, Rhez,
  Rayzor, Venom and Panoz: `docs/specs/spec_objets_etat.md` §3.3), so their band runs backwards round the tyre and
  their outer shoulder is the left's inner one: a chevron drawn for the left wheels points backwards on the right ones
  (the stock Howston's dry texture does just that, in the real game too). A directional pattern needs the wheels to run
  the same way round the texture (the right wheels mirrored across, as the stock Hammer's, or their own texels, as the
  rTrainer's); otherwise draw a pattern that a half turn leaves the same (an S, slanted grooves; a pattern shifted round
  the tyre counts as the same: a turning wheel never shows the shift), or give the right wheels their own UV band. A
  directional rain tyre is mounted so that the chevron's tip meets the road first: on the top of the tyre it points to
  the car's front.
- **A relief: the bump map's images.** The game reads each stage of the material with the primitive's one counter, the
  bump map's too (`spec_objets_etat.md` §3.2): give the bump stage its own texture of two files with the order
  `0, 1, 1, 1`, file 00 your dry tread's normal map (flat or your slick's), file 01 the grooves' normals (x along the
  texture's u, y along its v, z out of the tread, each stored as (n + 1) / 2; the GMT's tangent and binormal must run
  with u and v). A shader that reads a bump map is needed (`L2BumpSpecMapT0`, `L1BumpSpecMapT0`...) and the tread's
  primitives must carry tangents; a card or a `Shader Level` that cannot draw that level takes the material's lower
  level, often the base map alone: draw the grooves in the base map's file 01 as well, so that every level shows them.
  Moving a slick's tread from a diffuse shader to a bump one changes its dry lighting a little (the tangent frame's
  light against the vertex normal's): keep the shader the dry tread had if its picture must not change.
- **In your MAS.** A loose file in a folder of your GEN's `SearchPath` is found before any MAS member of the same name,
  and a stock car's only folder is `GameData\Vehicles`: keep your files in your car's own MAS.

What the port's installer does for the stock cars, in the copy it makes (`docs/PORTING_PC.md`, "Rain treads in the
copy"), is this recipe made automatic: in the wheel GMTs of the rain tyre's level, the faces of the tread (normals
pointing out from the axle, on the tyre's outer radius, mapped by a band round the tyre and not by the sidewall's
flat projection) are moved into a `TREAD`, `TREADMED` or `TREADLOW` (a different one for each car of a stock series)
copied from their material; its texture `ORFTREAD_<car>_00` is the car's own
tread texture byte for byte, `ORFTREAD_<car>_01` the same with grooves of the car's kind drawn over the tread (an
original design per kind: F1 2006 extreme weather, Formula 3, formula school, sports car, GT, GT1 / GT2, tarmac rally,
rallycross on asphalt), a chevron or an S as the car's wheels allow (above); when the tread's material reads a bump
map, `ORFTREAD_<car>_B00` is that map's file at rest byte for byte and `ORFTREAD_<car>_B01` the same with the grooves'
walls; the GMTs and the files go into the car's MAS.
