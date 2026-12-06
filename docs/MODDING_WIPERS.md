# A car's wipers in Open-rFactor: a guide for modders

rFactor 1 turns a car's wipers only when the car's files ask for it: the GEN's instances named `WIPERLEFT` and
`WIPERFIGHT` (the executable's own spelling of the second one) under the car's root `SLOT<ID>`, and the cockpit info's
`WiperAngles` and `WiperRates`. Each blade turns about its instance's own vertical axis, through its instance's origin,
from its first angle to its second at an even speed and back, whatever the weather. A third name, `WIPERREAR`, is read
but never turned. No car of rFactor 1 and none of the mods tried names them: most mods draw a wiper that never moves
(Shift Street's Golf names its blade `WIPERRFEXT`). In the rain Open-rFactor then draws its own wiper on each closed
car's windscreen (`~Rain Wipers`).

Open-rFactor can give a car its real wipers without changing a mod: a **wiper file** per car model, which the port reads
when a race loads the model (port choice `~Wiper Files`, on by default on the PC). It holds **up to 8 blades**: two
front blades and a rear one, a single central blade, two on a rear window... The **wiper tool**, the wipers' module of
**Car Tool** (Open-rFactor's tool for the cars, `docs/CAR_TOOL.md`), writes it for you: the car alone in a studio, its
blades chosen with the mouse, placed, swept by hand and seen turning, the glass the rain falls on chosen a part at a
time, step by step. For a car
of a mod archive the launcher can also put the same wipers in the car's own files, the game's way, so that rFactor 1
itself turns two of them.

**The port never modifies a mod.** The manual's section "The wiper tool (the port's own)" (`docs/PORTING.md`) gives the
whole rule.

## Where the port looks, in order

1. **The car's own files.** A model whose GEN has `WIPERLEFT` or `WIPERFIGHT` and whose cockpit info gives a
   `WiperRates` above 0 keeps the game's rule: only a wiper file's blades of the port's own (below) are added to it,
   and its `[Glass]`.
2. **The player's file**, written by the wiper tool in the port's own folder: `Wipers\<the GEN's path under
   GameData\Vehicles, its separators as underscores>.ini` beside `rfpc.exe` (in a copy made by Open-rFactor's installer,
   `<copy>\rfpc\Wipers`). Its `GEN=` must name that model.
3. **Your file, beside the GEN**: `<GEN name>.wipers.ini` (for `Golf92.gen`, `Golf92.wipers.ini`), in the GEN's folder,
   loose or inside your mod's archive.
4. **None**: the port's own wiper, from the windscreen's shape (`~Rain Wipers`).

A model is one GEN: every VEH whose `Graphics=` names it shares its file.

## The wiper tool, step by step

**Open it.** The launcher's Tools page, **Car Tool**, **Open Car Tool**; in Car Tool, **Edit a car**: the copy's
cars, grouped by series as on "Steering per car" (a search box above them), each with its mark: **Your wiper file** (the
tool saved one), **Exported** (in its mod's files), **Modder's file** (a modder's wiper file beside its GEN), **The
game's wipers** (its own files turn them). Choose the car: its page lists its modifications, and **Wipers** opens the
wiper tool on it. From a command line: `cartool +cartool`, or `cartool +wipertool "<rFm>" "<VEH>"` for that car's
wipers directly (Car Tool is `cartool.exe`, a closed program of Open-rFactor's releases beside `rfpc.exe`:
`docs/CAR_TOOL.md`).

The car opens in about two seconds, **alone in a studio**: a floor with a grid and the car's shadow, a soft light, no
track, no session, no weather. The screen:

- **at the top**, Car Tool's bar (the way there, **Car Tool > the car > Wipers**, each part a way back; **Back** and
  **Quit**), then the tools (**Select**, **Move**, **Turn**, **Pivot**: keys 1 to 4), the views (**Free**, **Front**,
  **Side**, **Top**, **Rear**, **Cockpit**), **Undo**, **Redo**, **Help**, and the car's GEN (`*` when not saved);
- **on the left**, the wizard (its eight steps, ticked as they are done, the step's own text and buttons, **Previous**
  and **Next**), then the model's parts: each instance and its meshes (a click selects one, its box hides it; a blade's
  pieces carry their blade's number);
- **in the middle**, the car: the piece under the pointer lights up, the one selected is outlined, with its handle; the
  tool's messages show at its foot;
- **on the right**, the blades (one button each, **+** adds one), the blade chosen (**the game's WIPERLEFT at a mod's
  export**, or **turns in Open-rFactor only**), its piece, its glass and its values;
- **at the bottom**, **Play** / **Pause**, the speed (**x1** / **x0.25**), **From the start**, the clock, **Rain**,
  **Save**, **Try in a race**; under them, a line that always says what each mouse button does at that
  moment.

**The mouse and the keys.** Right button: turn around the car (in the cockpit view: look around); middle button or
Shift+right button: move the view; wheel: nearer or farther, toward the pointer. **F** frames the selection, **Esc**
deselects (or puts back a piece being dragged), **Space** plays or pauses, the arrows and Page Up / Page Down move or
turn by 1 cm or 1 degree (Shift finer, Ctrl larger), **Ctrl+Z** / **Ctrl+Y** undo and redo (59 steps), **Ctrl+S** saves,
**F1** shows the help. The wheel over a value turns it; a click on it types it (Enter takes it): the digits of the keys'
top row whatever the keyboard's layout and Shift (an AZERTY keyboard too), the keypad's whatever Num Lock, and no other
key of the tool acts while a value is typed. Leaving the wipers
(**Back**, the way at the top) or quitting with changes not saved asks first: save, leave without saving, or cancel.

**1. Choose the blade.** Click the wiper's piece on the car, or pick it in the parts list. A piece named `WIPER...`, or
an instance of its own, is taken whole; a blade merged into another mesh (the body, the windscreen's frame) is detached
from it at once. The body clicked by mistake is refused: the tool says so.

**2. Detach.** What the blade is: an instance of the model (nothing to detach), or faces detached from their mesh.
Ctrl+click a face adds it or takes it off; Shift+click adds or takes off a joined piece. The selected piece can be
placed here: **Move** drags its arrows, **Turn** its rings, the keys move it by a centimetre, the fields **Move (cm)**
and **Turn (deg)** take a value, **As the model** puts it back where the model holds it.

**3. Pivot.** The red point on the wiper's hinge: Ctrl+click the body where the wiper's arm comes out (or drag the
**Pivot** tool's arrows). The axis then stands across the blade's glass: the glass's normal at its point nearest the
pivot, averaged over a few centimetres and pointing out of the car, never the body's own slope under the pivot (a
scuttle is often nearly flat). A Ctrl+click on the glass itself takes that glass's normal there. With no glass of the
blade within 50 cm of the pivot, the tool says so and the axis stays. The Ctrl+click works on the red point too (the
handle steps aside while Ctrl is held), and it measures the wiped surface's **Reach** again from the new pivot.
**Axis across the glass** puts the axis back on that rule; **Axis: the car's up** gives the model's vertical. In the
**Pivot** tool the axis shows as a magenta line through the red point (20 cm each side), and two rings on the red point
tilt it: the magenta one forward or back, the violet one to the side (Shift finer; each drag is one step of Ctrl+Z /
Ctrl+Y); the arc and the wiped surface follow while you drag. Under the **Axis** fields, **N deg from the glass** says
how far the axis leans from the glass's normal: green under 5 degrees, orange above (a blade turned about a leaning
axis lifts off the glass at one end and sinks into it at the other). The fields **Pivot (m)** and **Axis** take values.
**Glass**: the glass the blade wipes, **Windscreen**, **Rear window** or **Other** (a glass mesh clicked).

**4. Sweep.** Grab the blade (left button held) and turn it to where it rests, let go; grab it again and turn it to the
other end of its sweep. The arc shows on the glass; **Angles (deg)** holds the two ends, **Start again** clears them.
The blue surface on the glass is what the rain wipes: the surface the blade's own line sweeps between the two radii of
**Reach**, so its first and last edges lie along the blade at its two ends (a blade seldom lies along a radius from the
pivot: its arm bends). The rain reads the same surface, by the same rule, and follows each change of the pivot, the
axis, the angles, the reach or the piece at once.

**5. Speed.** **Speed (deg/s)**, and **Delay (s)**: how long the blade waits behind the others when the wipers start.

**6. Glass.** The glass the rain falls on (the windscreen's water: its drops, its runs, what the blades wipe), shown and
chosen **a part at a time**. The port finds it by itself: a transparent part of the model's nearest level of detail, not
a wheel's, a wiper's or a lamp's, whose middle lies above half the body's height. That finding is sometimes wrong: it
may take a glass that is no window (the 360 Modena's gauges' glass, under the dashboard, then wet from the driver's
seat) or leave a real one (a lens low on the body: the Golf's front indicators). The step lists every transparent part
the rain could take, by its mesh and its primitive's number: **blue** gets the rain, **orange** stays dry, **by hand**
where your file decides, **Cockpit** for a part of the cockpit's own model; the car shows the same colours, the part
under the pointer white. A click on a part, on the car or in the list, changes it; **Rain** lets the rain fall at once
on the glass as it now stands (the model is loaded again after each click, in about a second), **As found** gives every
part back to the port's finding. A part is the finding's own unit: one primitive of a mesh, its faces of one material (a
window, a lens, a gauge's glass are each one), at the nearest level of detail. The port takes or leaves parts whole, and
the glass's unwrap that carries the water works on them, so a finer choice could not be kept, and a whole mesh or
instance would not tell a window from the frame or the lamp around it.

**7. Try.** **Play** turns the blades, **x0.25** slows them, **Rain** puts the port's rain on the glass (wiped behind
each blade, within the blue surface), the **Cockpit** view shows them from the driver's seat.

**8. Save and export.** **Save** writes the car's wiper file. For a car of a mod archive it also makes the mod's files
for the launcher's **Export** (below). **Try in a race** starts a race weekend in the rain with the car and the blades
being set; leaving the session (Escape) comes back to the editor.

**Several blades.** **+** beside the blades (or **Add a blade** at step 8; up to 8) adds a blade and starts the wizard
again for it; **Remove this blade** takes the active one away. At a mod's export, two blades become the game's
`WIPERLEFT` and `WIPERFIGHT` (the panel says "the game's WIPERLEFT at a mod's export": the first two by default); the
others turn in Open-rFactor only ("turns in Open-rFactor only"), through the file shipped beside the car. **Make it the
port's** / **Make it the game's** changes that. **Port's drawn blade** draws the port's own blade instead of a piece of
the car (its pivot, angles, reach and width set in the fields; the start: the wiper the port deduces from the
windscreen).

A good start for a windscreen wiper: the Front view, click the blade, Next, Ctrl+click its hinge, Next, turn it to its
rest then across the glass, Play, Save.

## The file

An INI file; `;` or `//` start a comment. The wiper tool writes every key with a comment.

```ini
[Wipers]
GEN=Shift_Street\VW_Golf_Mk2\Golf92.gen ; the model it is for (the player's file only)
Mode=Mesh            ; Mesh: the car's own blades; Shader: the port's drawn blades
Count=2              ; blades, 1 to 8
[Blade1]
Mode=Mesh            ; this blade: Mesh a piece of the car, Shader the port's drawn blade
Game=1               ; 1: one of the game's two at a mod's export; 0: Open-rFactor's only
Instance=WIPERRFEXT  ; the model's instance turned as this blade
Pivot=(-0.3310, 0.7660, -0.8630) ; the turn's centre, car space (m: x left, y up, z back)
Axis=(-0.1050, 0.8380, -0.5350)  ; the turn's axis
Angles=(-4.7, 79.6)  ; degrees: from the first to the second and back
Rate=120.0           ; degrees a second
Reach=(0.120, 0.470) ; the wiped surface along the arm, from and to the pivot (m)
Width=0.012          ; the wiped band either side of the blade's line (m)
[Blade2]
Mode=Mesh
Game=0
Glass=rear           ; the glass it wipes (rear: the rear window; else a glass mesh)
Mesh=golf92_wiper_rr_lod1.gmt ; the mesh its faces are detached from
Faces=0:12-47        ; primitive:triangle of that mesh, ranges with '-', ',' between
...
[Glass]
Off=golf92_gauges.gmt:4         ; this part left dry
On=golf92_bumper_f_a_lod1.gmt:4 ; this part given the rain
```

- **Count** blades, `[Blade1]` to `[Blade<Count>]`, 8 at most. A file of the first wiper tool (`Count=2`, no `Game=`
  key) is still read: its two blades are the game's two.
- **Mode=Mesh** (a blade's own `Mode=`, else the file's): the blade is either an **instance** of the model
  (`Instance=`) or **faces detached from one mesh** (`Mesh=` and `Faces=`: a blade merged into another object; they
  become a blade of their own under the root, the rest of the mesh stays). A face is its primitive's rank in the GMT
  (the primitives the port keeps, in the file's order) and its triangle's rank in that primitive (a strip's triangles
  without area are not counted): the tool writes them, you seldom will. `Move=` and `Turn=` place the piece (metres in
  car space, degrees about its `Centre=`). `Pivot` and `Axis` are the turn's; a pivot or an axis of `(0, 0, 0)` keeps
  the model's own (the instance's origin, its parent's vertical axis).
- **Mode=Shader**: the port draws its own blade (`~Rain Wipers`) where the file says: `Pivot`, `Axis`, `Rest` (the
  blade's way from the pivot at its first angle) and `Reach` (its arm, from and to the pivot). `Rate=0` keeps the port's
  rule (the wipers' period follows the rain); a speed of yours turns them as the game would.
- **Game=1** marks the blades that become `WIPERLEFT` and `WIPERFIGHT` at a mod's export (two at most: a third is the
  port's); in the port every blade turns as the file says. **Delay** (seconds) holds a blade behind the others.
- **Glass** is the glass the blade wipes: `rear` for the rear window, else a glass mesh's name; none, the windscreen.
  `Reach` and `Width` lay the wiped surface on it: what the blade's line sweeps between the reach's two radii, `Width`
  either side of it, where the water is wiped off. For a piece of the car the line is the blade's own: a straight line
  through the piece's vertices within the reach that lie nearest the glass (the rubber, not the arm above it), the
  piece placed as it is drawn (`Move=`, `Turn=`); it may pass beside the pivot, and the wiped surface then starts and
  ends along it, not along a radius. The port's drawn blade (`Mode=Shader`) lies along its radius (`Rest`).
- `Angles` are read with the smaller first, as the game bounces a blade between its two angles. Their sign follows the
  axis: if a blade sweeps off the glass, give the second angle the other sign.
- **[Glass]** chooses the glass the rain falls on, a part at a time (step 6): `On=<mesh>:<primitive>` gives that part
  the rain, `Off=<mesh>:<primitive>` leaves it dry, one key per part (64 at most). The mesh is its GMT file's name (the
  folder left out, the case ignored), the primitive its rank in that file, counted as `Faces=` counts it. A part not
  named is as the port finds it; a file without the section changes nothing. Only a transparent part of the nearest
  level of detail can be given the rain (not a wheel's, nor a blade's). The section is read for a car whose own files
  turn the game's wipers too.

## Into the mod's own files (Car Tool's Export)

For a car read from a mod archive, saving in the wiper tool also writes, beside the player's file
(`Wipers\<its name>\`), the files of the mod that the blades change, at their paths from the game's folder, and their
list (`export.txt`):

- the **GEN**: the game's two blades (`Game=1`) as instances renamed `WIPERLEFT` and `WIPERFIGHT`, their meshes replaced
  by copies re-pivoted on the pivot (`<mesh>_orw1.gmt`, `<mesh>_orw2.gmt`), inside an instance `ORW_AXIS1` /
  `ORW_AXIS2` turned to the axis when it is not the car's vertical; detached faces: the mesh replaced everywhere by a
  copy without them (`<mesh>_orwrest.gmt`), each blade added under the root with its faces' mesh (`<mesh>_orw<n>.gmt`,
  its LOD range the mesh's); a moved piece: its meshes placed (`<mesh>_orw<n>.gmt`);
- the **cockpit info**: `WiperAngles` and `WiperRates` (radians and radians a second, the game's units) for the game's
  two, the lines that held them replaced, else added at the end;
- the **modder's wiper file** `<GEN name>.wipers.ini` beside the GEN, for the blades of the port's only and the glass
  chosen at step 6 (`[Glass]`; alone, when no blade of the port's goes with it): each blade names its instance (its own
  name, or the `ORWBLADE<n>` the export adds for detached faces), which the port turns as it reads the file; a part of
  a mesh that blades were detached from is named on its copy without them (`<mesh>_orwrest.gmt`, which keeps its
  primitives);
- the **new meshes**, in the GEN's folder (on its `SearchPath`). An encrypted GMT is written plain.

The wiper tool's last step, **Save and export**, has **Export into the mod** and **Undo the export** under **Save**
(the launcher's "Wipers per car" held them until 5 December 2026: `docs/CAR_TOOL.md`, "Export and Undo: the wipers into
a zip of Mods"). **Export into the mod** opens a window: the cars whose files are ready, to tick (the car loaded is),
and the zip's name, `~Open-rFactor wipers` at first (`.zip` added). Open-rFactor puts the cars ticked into that zip of
`Mods`, the GEN and the cockpit info each made over the mod's own file (read only over that very file, by its size and
CRC, whatever the zips' names and order: an updated mod has its own files read again), the new meshes beside them. The
mod's archive is never written, and no VEH is added: the car does not appear twice. The name is a file name of Windows
without a folder, never the name of a mod's archive (or the launcher's rain tyres', or a folder of `Mods`): another
person's mod is never written. An existing zip of Open-rFactor's of that name keeps its other cars.

Open-rFactor knows its zips by their files, not by their names: each file made over a mod's carries the note
`Open-rFactor wipers` (the car, the mod's archive, the new files, the date), and every other file of the zip is one of
the new files those notes list. A zip renamed by hand stays one: the car's state says which zip it is in, and **Undo the
export** takes the car's files out of it (a zip is removed with its last car). A car is in one zip at a time: exporting
it into another takes it out of the first, so that two zips never lay a file over the same file of the mod. Only in a
copy made by Open-rFactor (`OpenRFactor.install`). Once exported, the car turns the game's own wipers, its player's
wiper file is no longer read, and the shipped modder's file turns the others. To change an exported car's wipers,
**Undo** its export first (its **Export** waits for it): the tool reads the car as the game finds its files, the
exported ones included.

The export needs a game blade's instance and its meshes written in the GEN itself. An instance made by an upgrade's
tokens (Shift Street's Golf: `Instance=WIPERLFINT<UPNUMBER>`, its mesh `MeshFile=<WIPERLFINT>`, set by each level of
its upgrade files) cannot become one of the game's two: the tool says so, and its wiper file still turns it in
Open-rFactor. A blade of the port's only on such an instance is exported, unmoved, by its name (the Golf's rear wiper
`WIPERCREXT`).

**For rFactor 1 itself**: unpack the zip (`~Open-rFactor wipers.zip`, or the name you gave it) over the game's folder
where the mod is installed loose (its paths are the game's, from the folder that holds `GameData`): the GEN and the
cockpit info replace the mod's, the new meshes join them, and the game turns its two wipers (the blades of the port's
only stay still there). Keep the mod's own two files to put them back.

## What the game does not do

- **From the cockpit**, rFactor 1 does not draw `WIPERLEFT`, `WIPERFIGHT` or `WIPERREAR`: they are instances of the
  root's, drawn in the outside's mode only. A car whose own files turn the game's wipers keeps that rule in the port.
  The blades of a wiper file are an addition of the port's (`~Wiper Files`): they are drawn from the cockpit too (the
  cockpit view and the TV cockpit), the turned piece alone, not the rest of the mesh it was cut from, so that the
  glass the driver sees wiped has its blade in front of it. They shake with the cockpit (its vibration moves the eye
  only). The port's drawn blades (`Mode=Shader`) are drawn in every view.
- **A rear window in the mirror.** The cockpit's mirror shows the car's own body only with `Self In Cockpit Rearview` &
  2 (the profile's setting, 0 by default): a rear wiper is seen from outside (the chase cameras), not in the mirror. The
  port's rain on the mirror is a picture's own drops (`~Rain Mirror Drops`), which no blade wipes.
- **Detached faces** come from one mesh: its other LOD meshes (`_lod2`, `_lod3`...) keep their copy of the blade, which
  does not turn at their distances.
- **A still copy of a blade** in another instance (Shift Street's Golf draws one in its cockpit instance,
  `Golf92_wiper_rf_lod0.gmt`, seen from outside too) stays at rest beside the turning blade: add it as another blade
  with the same pivot, axis and angles to turn it too.
- **An open car** (a roadster, a single-seater: the port finds no roof over the driver's eye) has no wet windscreen in
  the port's rain, so a "Port's drawn blade" is not drawn there (the Panoz pace car): give it the car's own blade
  mesh instead ("Car's piece"), which turns on any car.
