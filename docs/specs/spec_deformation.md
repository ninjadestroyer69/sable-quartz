# Specification: deformation of the bodies (rFactor 1.255, PC)

Clean-room note. Behaviour read in a working copy of the executable's database, described in prose. The `sub_xxxxxx`
addresses are landmarks only. Degrees: **H** read, **M** deduced, **B** not found. SI units.

Read on 23 November 2026: `sub_58F0A0`, `sub_58A010`, `sub_58CF10`, `sub_58CD40`, `sub_58A830`, `sub_58FB40`,
`sub_58FAF0`, `sub_58C270`, `sub_58CFC0`, `sub_58D010`, `sub_58FDC0`, `sub_58FEB0`, `sub_590210` (and its call in
`sub_480D90`), `sub_587BE0`, `sub_587C20`, `sub_587CB0`, `sub_589FE0`, `sub_5DB0C0`, `sub_5DD5D0`, `sub_5DD440`,
`sub_5DC880`, `sub_5DC660`, `sub_44AB70`, the passage of `sub_5A5250` around 0x5A5290-0x5A54A8, those of `sub_491C60`
around 0x491F34, 0x491F68 and 0x492B41, `sub_491BB0`. Read again on 25 November 2026 (same copy): `sub_590210` whole,
`sub_5900A0`, `sub_480D90`, `sub_5A71A0` (§5, the return to the monitor). Read again on 28 November 2026 (another copy),
after the user's observation of the real game (the car whole back at the monitor): the dispatch on the type in
`sub_58A830` (its instructions), `sub_58CD40`, `sub_58CFC0`, `sub_58D010`, `sub_58FDC0`, `sub_58FEB0`, `sub_58FAF0`,
`sub_58C270`, `sub_491BB0`, `sub_491C60` (classes 1 and 5, the objects they act on), `sub_492E30` and its call in the
session's loop `sub_463F90`, the message of `sub_590210` (its instructions), `sub_480D90` and its ten callers,
`sub_4BC7C0`, `sub_4BC3B0`, `sub_481640`, `sub_590450`, `sub_58C220`, `sub_58A7C0`, `sub_44AB70`, `sub_44AD50`,
`sub_44D1D0`, the writes of the car's physics time (+0x286C). What they corrected: §12.

## 0. What to remember

1. **Every car** is dented: the player's (except with `Invulnerability`) and the AI's (except in phases 1 and 3), as soon
   as the raw impulse of a contact record exceeds `AeroMin`. The vector v = the impulse's direction × √min(1, `VertMult`
   · a), a = min(1, `AeroDiv` · J_d). **H**
2. **What deforms**: the meshes (every LOD, the `CollTarget` mesh included) of the instances the damage file names by
   `DeformableInstance`. Nothing else: neither the children of those instances nor the instances of the headlights,
   lights, mirrors, interiors… that are not named. **H**
3. **The dent**: each vertex closer than ρ = |v| + 0.12 m to the point (its **current** place) moves by (1 − d/ρ) v, then
   is brought back within its limit around its original place, then out of the force field spheres. **H**
4. **The list**: each deformable instance keeps 20 operations at most, ordered by time; they are done again from rest
   when the time goes back (playback). **H**
5. **The contact reads the dented hull**: the test of a car's segments against another car's `CollTarget` hull reads
   the moved vertices; each plane's normal stays that of the load. **H**
6. **The normals are made again** at each operation: the sum of the neighbouring faces' normals. **H**
7. **The repairs**: type 1 brings every vertex within 7.5 cm of its rest place (the repair at a stop); type 2 puts
   every vertex back at its rest place (a car reset in its garage: the return to the monitor, the getting in, a car put
   in its garage for good). Back at the monitor the car is **whole**. **H**, and seen in the real game for the return to
   the monitor (§12).

## 1. Reading the damage file (`sub_58F0A0`)

- The file is the vehicle's `DamageFile`. Two passes over all its lines, **without regard to the sections**:
  - first pass: the count of `RestrictionSphere` and `ForceFieldSphere` lines, and the `DeformableInstance` names (128 at
    most, the following ones ignored);
  - second pass, in the lines' order: `DefaultLimit` (its last value), `RestrictionLimit` (applies to the restriction
    spheres that follow it), each `RestrictionSphere=(x, y, z, r)` and `ForceFieldSphere=(x, y, z, r)`, and the
    suspension keys (`xxSuspConn`, `xxSuspIns`). **H**
- Defaults: `DefaultLimit` 1 m (`sub_587BE0`), `RestrictionLimit` 1 m. The limits and the radii are kept **squared**.
  **H**
- The names become blocks (one per instance found, 748 bytes: current time, the piece, its meshes, its force field
  spheres, its list of 20 operations):
  - `SLOT` (case ignored): the car's root instance;
  - the name of the front wing's, the rear wing's or a `DEBRISn`'s instance, if the piece is **mounted and visible**;
  - any other name: the instance of that exact name under the root (depth-first search), centred at that moment
    (`sub_587D00` type 9: c = 0.3 × the mean of its first mesh's vertices + 0.7 × the centre of the box of its meshes of
    best mark, `spec_contact` §18.4), counted only if mounted and visible. **H**
- The spheres are in the car's frame less the graphical offset; for a centred piece their centres are brought into the
  piece's frame (less its origin). **H**

## 2. Preparing an instance (`sub_58A010`)

For each mesh of the instance (its own list: every LOD, the `CollTarget` mesh, the shadows; not the child instances) and
each vertex of each primitive:
- its original place, its original normal and a fourth value (byte +24 of the vertex: not identified);
- its **limit**: `DefaultLimit`², then, for each restriction sphere that holds its original place (squared distance <
  radius²), the sphere's `RestrictionLimit`² if smaller. The limit is thus the **minimum** of `DefaultLimit` and of the
  limits of the spheres that hold it. **H**
- the **faces of its normal**: the mesh's vertices are sorted by original z; for each face of the mesh, each vertex whose
  original place is within 5 mm of one of the face's three corners takes the face, if the face "looks out" (dot product
  of the vertex's original place, in the instance's frame, and the face's normal > 0), unless a face of the exact same
  normal is already its own; 7 faces at most. A face's normal is the unit cross product of its edges in the file's order,
  (v₂ − v₀) × (v₁ − v₀), the hull's (`spec_contact` §16.2.1); a face without area has a zero normal. **H**
- for each `ForceFieldSphere`: the list of the vertices whose original place is within (radius + limit) of the centre (the
  only ones it can touch). **H**

## 3. An operation (`sub_58CF10`, `sub_58CD40`)

- An operation has 9 values: type (0 dent, 1 trim to 7.5 cm, 2 full repair; corrected on 28 November 2026, §12), time,
  point (3), vector (3), |v|. The dent takes the point less the piece's origin when the piece is centred; |v| is the
  vector's norm; a zero vector makes no operation. **H**
- A repair is made for each block by `sub_58CFC0` (type 1) or `sub_58D010` (type 2), with the time given and the other
  seven values 0, and put in the block's list only if the list holds at least one operation (its count, +24, not 0):
  an empty list is left as it is, its time too. **H**
- Insertion:
  - an identical operation (the 9 values) already in the list is not added: the list is only brought to its time;
  - full list (20): it loses one operation; a score per operation: a dent, its |v|; a trim (type 1) that follows a
    repair of either kind, −1; a full repair (type 2) at the head of the list or that follows a full repair, −1; any
    other, 1.7·10³⁸. The smallest goes (the first of equals): a redundant repair, else **the smallest dent** (not the
    oldest);
  - the operation enters at its time, after those of the same time; the list is brought to the operation's time from
    its place. **H**

## 4. Bringing a list to a time (`sub_58A830`)

- Time t ≥ the list's time: the operations from the given index (or from the first whose time exceeds the list's) whose
  time is ≤ t, in order.
- t < the list's time: if a done operation has its time in ]t, the list's time], every vertex goes back to its original
  place and every operation of time ≤ t is done again from the first; otherwise only the time changes. **H**
- The list's time becomes t.
- **Dent** (type 0): ρ = |v| + 0.12 m. For each vertex of each mesh of the block, d = distance of its **current place**
  to the point; if d < ρ: place += (1 − d/ρ) v; then, if the displacement from the original place exceeds the limit, it
  is brought back to the limit along itself. Then, for each `ForceFieldSphere` in the file's order, each vertex of its
  list that **moved** (place ≠ origin) and is strictly inside the sphere (0 < distance² < r²) goes back on its line origin
  → place, to the point where it cuts the sphere of radius min(r, the origin's distance to the centre) nearest its origin
  (the two roots of the quadratic, the smaller in absolute value): a vertex that started inside goes back to its original
  place. **H**
- **Trim** (type 1): every vertex farther than 7.5 cm from its original place (0.005625 m², its displacement's square, as
  compared) brought back to 7.5 cm along its displacement; the others stay. **H**
- **Full repair** (type 2): every vertex to its original place. **H**
- The dispatch subtracts 1 from the type twice: 0 the dent, 1 the trim, 2 the copy of the original places, any other
  nothing (only the time changes). The reading of 23 November 2026 had the two repairs the other way round (§12). **H**
- If an operation was done (or a return to rest): each mesh is marked to be sent to the card again (bit 0x800 cleared)
  and **every vertex** of the block takes a normal again: at its exact original place, its original normal (and its
  fourth value); moved, the sum of the unit normals of its faces as they are now, made unit (a sum of zero length: its
  normal stays). **H**

## 5. Who calls

- **Damage** (`sub_5A5250`), in the branch raw J > `AeroMin` after the aerodynamic damage, **for every car** (no test of
  the player in that branch): a replay message class 1, sub-type 7 is written (the point × (1/2; 1/1.5; 1/3.5) and the
  vector in three signed bytes / 127, `sub_592630`, then the car's physics time, +0x286C) and `sub_58FB40` is called with
  that time, the exact point and the exact vector: the point less the car's graphical offset, the operation in each
  block, then the HUD's place (below). **H** (Corrects `spec_replay` §16.4, which said the message was the player's only.)
- **The messages** (`sub_491C60`): the game posts its messages into the frame's queue (`dword_A41A68` the count,
  `dword_AAD66C` the next place, 431 bytes each, 1023 at most; `sub_491BB0` only writes the sender's identity at +427);
  the session's loop drains the queue at **every frame**, live as in a playback (`sub_463F90` → `sub_492E30` →
  `sub_491C60`), after the recorder has written them (`sub_4527B0`); a playback fills it from the file (`sub_44D1D0`).
  - class 1, sub-type 7: `sub_58FB40` with the decoded point and vector and the message's time, for a car of control
    type 2 or more only (a car of the network or of the playback): a local car took its dent already in `sub_5A5250`;
    **H**
  - class 1, sub-type 8, whatever the car's type: `sub_58FEB0`, the **full repair** of each block (`sub_58D010`: type 2)
    at the time read past the header (its 4 bytes: the reset's clock), and the HUD's eight places at 0; **H**
  - class 5, sub-types 0 and 1 (the repair at a stop), a car of any type but −1: `sub_59B3C0`, then `sub_58FDC0`, the
    **trim** of each block (`sub_58CFC0`: type 1) and the eight places brought down to 1 at most, at the time read past
    the header: the message has no payload (its header gives 0 bytes), that time is what an earlier message left there,
    undefined. **H**
- **Change of session** (`sub_480D90` → `sub_590210`): with its first argument 1 (the restart of a session), `sub_58FAF0`
  brings each block to time 0 (at rest) and empties its list, and the eight places at 0; no message. With 0, for a
  local car (control type ≤ 1), a message class 1, sub-type 8 of 4 bytes: its time and, past the header, the float of
  the clock (`dbl_9D5C80`, written right after `sub_491BB0`); the frame's pass over the queue handles it at the next
  frame: the **full repair** of the body (type 2). `sub_590210` does not touch the lists itself. **H** (Corrected on 28
  November 2026: this said the deformation was kept, the message applied by a playback only, §12. Corrects
  `spec_circuits` §8 no. 10, which read `sub_58FAF0` as the removal of the free pieces.)
- **Who resets a car with 0** (the callers of `sub_480D90` with its first argument 0): the return to the monitor
  (`sub_4BC7C0`), the getting in from the monitor (`sub_4BC3B0`), the end of a stop that puts a car in its garage for
  good (`sub_4292C0` event 6: a car whose scoring status is not 0, an AI car or the player's under the AI), the session's
  simulation from the monitor (`sub_4C0F30`, each AI car), a vehicle loaded again (`sub_481640`, a car of the network)
  and the player's car at a session's load (`sub_460C60`). With 1: every car at the restart of a session (`sub_461680`),
  `sub_44CC30`, `sub_4D8E70`, `sub_52FA50`. **H**
- **Back to the monitor: what the reset gives back** (read on 25 November 2026, corrected on 28 November 2026): the
  player's car is reset (`sub_480D90`). Its physics is read again from its files (`sub_5A71A0`: the vehicle's files read
  again into its object, its damage file by `sub_5A1630`; that every piece is mounted again there, without damage, is
  deduced, **M**); its physics time (+0x286C) is set to the session's clock (`dbl_9D5C80`), so that its next dents come
  after the repair. The drawing's reset (`sub_590210`, whatever its first argument) calls `sub_5900A0`, which puts back on
  the car the record of each of its pieces (`sub_58FF30`): the two wings, the tyre and the spindle of each of the four
  wheels, the twelve `DEBRIS`; it also sets back to 1 the flags "wheels present" (+3301) and "driver present" (+3302),
  then applies the display mode again (`sub_58D060`); its message repairs the body at the next frame (above). Not given
  back: the pieces fallen, which stay on the track until `Parts Duration` (`spec_circuits` §10.6). Neither the car's
  drawing (`sub_590450`, only for a vehicle loaded again or removed) nor its blocks (`sub_58C220`) are made again. Back
  at the monitor the car is therefore drawn **whole**: all its pieces new, its dents gone, its old pieces on the ground.
  **H** (the dents: seen in the real game, §12)
- **A playback's time** (`sub_44AB70`, `sub_44AD50`, `sub_44D1D0` → `sub_58C270`): each vehicle brought to the
  playback's time (done again from rest if it goes back). **H**
- **The HUD's place** (`sub_58FB40`): (round(atan2(z, x) · 4/π) + 10) mod 8 of the point; |v|² ≤ 0.1225: at least 1,
  else 2; the spray of sparks of `sub_58FB40` never happens (its pointer stays null). **H**

## 6. The contact reads the dented hull (`sub_5DD5D0`, `sub_5DD440`, `sub_5DC880`)

- The root's `CollTarget` mesh is one of the meshes of the `SLOT` block; the deformation writes into the primitives'
  vertices (`sub_5DB0C0`, mode 1: the primitive's vertex array, +28). **H**
- The test of a segment against the hull (`sub_5DC880`) reads each triangle's three vertices in those same arrays
  (through the face's indices): the dented hull is the one the other cars touch. **H**
- What is not made again: the normal of each triangle's plane (the mesh's array of planes, +388, computed at the load),
  each triangle's sphere (+16 to +28 of the face) and the mesh's (prefilters against the sphere of the set of segments,
  `sub_5DC660`). The plane goes through the first vertex as it is (d = n·v₀); the point-in-triangle test takes the three
  vertices as they are and the dominant axis of the load's normal. **H**
- A car's feelers (its segments) are not made again: only the target changes. **M**

## 7. The headlights, the lights and the other instances

- The instances of the headlights and lights (`HLIGHTDS`, `HLIGHTPS`, `BLIGHTDS`, `BLIGHTPS`, `REVERSELIGHT`,
  `RAINLIGHT`, `WARNINGLIGHT`) are named by no installed damage file: their meshes (the lamp unit, the glows `HLGLO_*`,
  `BLGLO_*`) keep their place when the body around them is dented; the `HEADLIGHT` projector (its `Pos` and `Dir` in its
  instance's frame) too. **H** for the rule; census by the port.
- Census of the installed cars (the port's tool, test word `denttest`, 24 November 2026, 676 models): lamps in 663
  models (`BLIGHTPS` and `BLIGHTDS` 646, `HLIGHTDS` 609, `HLIGHTPS` 602, `RAINLIGHT` 75, `REVERSELIGHT` 71,
  `WARNINGLIGHT` 3), none named by a damage file; other instances not named in 675 models (`BACKFIRE` 632,
  `HAWKSLIGHT` 433, `EXTDRIVERBODY` 183, `DEBRIS2` 99, `DEBRIS1` 68, `DEBRIS3` 52, windows, seats, interiors, engines,
  roll cages, mirrors: 74 names); `HELMET` named by 48 models (it is dented).
- The children of a deformable instance are instances of their own: not deformed. **H**
- A detached piece keeps its dents (the block stays) and still takes the car's operations (the point brought into its
  frame, at its original place on the car). **H**

## 8. Uncertainties

1. A vertex's fourth value (+24) put back with its normal at its origin: nothing writes it for a moved vertex; no effect
   found.
2. The time of the repairs at a stop (class 5): the message's memory past its header, undefined. (Corrected on 28
   November 2026: the time of the reset's message, class 1, 8, is defined, its 4 bytes, §5.)
3. An instant replay of a live session: the operations read back (point and vector quantised to 1/127) are not
   identical to the live ones (exact values) and add to them (**M**, deduced from the comparison of the nine values).

## 9. Port (23 November 2026)

See `docs/PORTING.md`, "Deformation of the cars: the game's rule, every car": `deform.c` (the rule), `physics.c` (each
car's hull, its list, the operations given to `race.c`), `spin.c` (each drawn car's meshes), `race.c` (replay messages,
queues, time). The repairs and the return to the monitor (28 November 2026): `docs/PORTING.md`, "The car repaired back
at the monitor (the game's rule)".

## 10. What a hit does to the suspension and the wheel (reading of 24 November 2026)

Read again in a working copy of the executable's database: `sub_5A5250` (its calls), `sub_5728A0` and its four callers
(`sub_572CE0`, `sub_57B3F0`, `sub_57B5F0`, `sub_5A5250`), `sub_57B3F0`, `sub_57B5F0`, `sub_59B670`, `sub_59B3C0`,
`sub_569640`, `sub_569260`, and every access to the wheel's bytes and doubles these functions write (+0x1EC, +0x1ED,
+0x1F0 to +0x208, +0x228). Degrees: **H** read, **M** deduced.

1. **Nothing moves a hub.** The damage of a contact record (`sub_5A5250`) calls, for the wheels, only the puncture
   (`sub_569260`: the tyre's spring × 0.18, its damper × 4, its grip × 0.7), the bent wheel (`sub_5728A0`) and the tearing
   off (`sub_59B670` → `sub_57B3F0`). None of these functions touches a mounting point, the length of an arm or of a link,
   the rack, a spring, a damper, a bar or the brake. **H**
2. **The bent wheel** (`sub_5728A0`): only the wheel's three angles on its carrier (+0x1F0 not touched, +0x1F8 toe,
   +0x200 camber), the byte "geometry changed" (+0x1ED) and the sum (+0x208, reason 4 past 0.015 rad); the wheel is then
   put back on its carrier (`sub_56BA40`, `sub_569640`): its place there is always the carrier's point along its x axis
   (+0xD4), only its orientation takes the rotation (`spec_annexes_physique` §7.5). The player only (control type 0).
   **H**
3. **The tearing off** (`sub_57B3F0` with 1): the byte "detached" (+0x1EC), and either the wheel's links to its rigid
   axle disabled (+0x228 and bit 0 of their flags), or its ball joints and hinges with the carrier disabled; no tyre any
   more, no brake on the axle (`spec_freins_moteur` §3.3 point 6). Putting it back (`sub_57B3F0` with 0, the repair
   `sub_59B3C0`) sets the wheel and the carrier at the mounting point of the carrier's pose, then `sub_5728A0(-1)` gives
   back the original toe and camber. **H**
4. **The repair** (`sub_59B3C0` → `sub_57B5F0`): the body's and the wings' aero brought back, then, with the suspension
   (`a2`), `sub_5728A0(-1)` for the four wheels; nothing else of the suspension is to put back, nothing having changed
   it. **H**
5. **The AI** never bends a wheel (type 1); its only "suspension failure" is the one of the `Failure Rate` timer
   (`spec_annexes_physique` §2.12: +0.05 on a field of a wheel drawn at random), never a hit. **H**
6. `sub_572CE0` (a compact state read back, its caller `sub_52D580`) calls `sub_5728A0` again with a value coded on
   sixteen bits: the bent wheel of a transmitted state, not another effect. **M**

**Consequence for the port**: whatever moves a hub, changes the wheelbase or the track, makes a wheel rub or lock after
a hit is a port choice (`~Hub Damage`, `docs/PORTING.md`, "The deformation's suspension and hub (port choice)"); it adds
to the game's bent wheel and tearing off, which stay as they are.

## 11. The pieces: on the car or free, never half (reminder, 24 November 2026)

- A wing or a `DEBRIS` is either mounted (its dents alone, sections 3 to 7) or a rigid free object (`spec_contact` §17.5,
  `spec_circuits` §10, §12): `sub_5A5250` has, per piece, only the test of its threshold and its draw; no state in
  between, no mount by halves, no piece that hangs or drags. **H** (reading of `spec_contact` §17 and §18.)
- The free object is a rigid body (its frame, its angular momentum, `spec_circuits` §12): its vertices no longer move
  against each other; it keeps its dents from before (section 7). **H**
- Any soft body, any piece half torn off, any spark of a piece rubbing, any piece or half of one torn off by the air,
  a wing's half (hanging or gone) taking its share of the wing's lift and drag, the weight of a piece gone taken off its
  car is therefore a port choice (`~Part Half Torn Off`, `~Soft Pieces`, `~Part Torn Off By The Air`, `~Part Loss
  Changes The Car`; `docs/PORTING.md`, "Pieces half torn off and soft bodies (port choice)", "Panels, hinges and pieces
  torn off by the air (port choice)").
- No support between the pieces: each piece is tested alone at each hit (its point, its threshold, its draw,
  `spec_contact` §17.4) and goes only with its child instances (`spec_contact` §18.1: no installed car has any). What
  rests on a piece stays where it was when the piece goes: the Metro 6R4's rear wing, which rests on its rear clamshell
  (`DEBRIS1`) only, stays in the air when the clamshell goes; a lamp on a bumper (`DEBRIS1`) too. **H** (reading of
  `spec_contact` §17.4 and §18.1, 24 November 2026; the port's census, test word `denttest`: of 676 models, 29 have a
  piece resting only on other pieces, 51 an instance that never comes off resting only on pieces.) A piece left without
  a support coming off, and what rests on it following it, is a port choice (`~Part Needs A Support`, `docs/PORTING.md`,
  "Nothing hangs on nothing: pieces and panels without a support (port choice)").

## 12. Corrections of 28 November 2026: the return to the monitor and the two repairs

**What the user saw.** In the real game (rFactor 1.255, a Ferrari 360 Modena at Brianza_JR, a test day, 28 November
2026), a car that hit a wall comes back to the monitor **whole**: its body as new in its garage. The port, which followed
§5 as it was read on 23 and 25 November, showed the same car with its rear left crushed. An observation of the real game
beats a reading: the executable was read again (the functions listed at the top), and the reading was wrong on four
points.

1. **The two repairs were the other way round.** In `sub_58A830` the type is tested by subtracting 1 twice: 0 is the
   dent, 1 the trim (each vertex farther than 7.5 cm from its rest place brought back to 7.5 cm), 2 the copy of the rest
   places. The reading of 23 November had 1 the full repair and 2 the trim. `sub_58CFC0` (the stop's repair,
   `sub_58FDC0`) makes type 1, `sub_58D010` (the reset's, `sub_58FEB0`) type 2. The HUD's places agree: the stop's
   brings them down to 1 at most (the light dents stay), the reset's sets them to 0. The scores of §3 were read by
   number and stay; only their names change.
2. **The reset's message is handled live.** `sub_491BB0` only writes the sender's identity into the message; it was
   taken for the place where a live message would be handled, and as it handles nothing the message was taken for a
   replay's. The messages go into the frame's queue, which the session's loop drains at every frame through the same
   dispatcher as a playback (`sub_463F90` → `sub_492E30` → `sub_491C60`, §5). So the message class 1, sub-type 8 that
   `sub_590210` posts for a local car reset with 0 repairs the whole body at the next frame, live: at the return to the
   monitor, at the getting in, for a car put in its garage for good.
3. **Its time is defined.** `sub_590210` writes the clock past the header right after `sub_491BB0`, before the frame's
   recorder takes the message: the message has 4 bytes, that float (`spec_replay` §10.1 saw the 4 bytes in a real
   file), and the dispatcher gives it to the repair. Only the stop's repair (class 5) has no payload and an undefined
   time.
4. **"The deformation is kept" with 0** was true of `sub_590210` alone, which does not touch the lists: its message
   does, a frame later.

What it changes: back at the monitor the car is whole (the user's observation); the repair at a stop only trims the
dents to 7.5 cm (not yet seen in the real game: a car repaired at its stop should keep its dents, shallower, and its
HUD's places at 1 where they were 2); a car's list takes no repair while it holds no operation. What the reset gives
back besides the body (§5): every piece's record (`sub_5900A0`) and the physics read again from the files
(`sub_5A71A0`, `sub_581220` for the player's full model; that the wheels torn off or bent are mounted again straight
there is deduced, **M**: no write of their flags, +0x1EC and +0x1ED, was found in it, the vehicle's description and
its full model being built again from the files).
