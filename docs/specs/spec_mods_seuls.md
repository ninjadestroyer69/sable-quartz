# Clean-room specification — Systems that only a mod would use (work item 16)

16 November 2026. Read in the copy `p2_6/rf.i64` (private queries, a separate script in the session's notebook; `cmd.txt` of `p2_6` not touched). Nothing is copied: the `sub_…`, addresses and offsets are only landmarks. Certainty: **H** (read in the code, without ambiguity), **M** (read, with a share of interpretation), **B** (deduced).

No installed file uses these systems, except one important point (§5.1): **phase 2** of the start ("Grid Walkthrough") also runs without a script, and the player's profile has `QUICK Grid Walkthrough="1"`.

---

## 1. The script file (`sub_55A510`, `sub_60DB70`, `sub_60DA80`, `sub_60D110`, `sub_60D3E0`, `sub_60D920`) [H]

**Path.** It is the path of the track's GDB (`dword_752734`, which also serves for `<track>.MAS` and `<track>MAP.MAS`), cut at its last dot, followed by `.cin`. The file is read outside the archives, as an ordinary file.

**Format**: the game's common text tree (that of the rFm).
- The reading cuts the text into elements. An end of line (CR or LF, consecutive ones swallowed) closes the element. A brace `{` or `}` outside a `//` comment also closes the current element; if nothing visible has been read yet, the brace is the element.
- Each element is trimmed (blanks at the start, everything that follows `//`, blanks at the end). An empty element is skipped.
- `{`: the following elements become the children of the **last node created** (until `}`). `}`: back to the parent.
- Otherwise `key=value` (cut at the first `=`, both trimmed) or `key` alone (without a value). The node is added at the end of the current parent's children.
- A child is looked up by name **ignoring case**, the first that matches (`sub_60D3A0`). A node without a value reads as an empty string.

**Events.** An event is a top-level node whose name is that of the event. The only one the game starts is **`PreRacePresentation`**. Its actions are its **`CinematicEvent`** children: the first is looked up by name, the following ones are **the next siblings of this node, whatever their name**.

Example:
```
PreRacePresentation
{
  CinematicEvent { Type=CAMERA_ACQUIRE_CONTROL }
  CinematicEvent { Type=GRIDWALK }
  CinematicEvent { Type=SCRIPT_END }
}
```

## 2. Reading an action (`sub_55A660`) [H]

The action is reset, then its state set to −1 ("invalid").
- No node, or no `Type` child: invalid action; **the script stops** (state −1).
- `Type` (ignoring case): `CAMERA_SELECT` 4, `CAMERA_TARGET_SELECT` 5, `CAMERA_ACQUIRE_CONTROL` 2, `CAMERA_RELEASE_CONTROL` 3, `CAMERA_SET_LAST` 6, `COMMENTARY_START` 7, `COMMENTARY_STOP` 8, `FLY_OVER` 9, `GRIDWALK` 10, `WAIT` 11, `SCRIPT_END` 12. Any other text: type 0, the action is **skipped** (state 4) without reading its other keys.
- For a known type:
  - `Probability` (atof), 1 without the key;
  - `Time` (atof), 0 without the key; a leading `+` is noted, but nothing reads this note;
  - `Iterations` (atol), brought back to 1 if it is missing or < 1;
  - `Wait`: true unless the value is `no` (ignoring case); true without the key.
- Then according to the type:
  - 4 and 6: `Camera` is resolved at once (§4); camera found → state 2, otherwise state 4 (skipped).
  - 5: target = −1, state 4. With `Position` (atol) between 1 and the number of cars, the car whose **place** equals this number becomes the target (state 2); none → skipped. Without `Position`, `Driver=<PLAYER>` (ignoring case) takes the player's car (state 2); any other value skips it.
  - 7: `Commentary`: `GREETING` 0, `WELCOME_TO_COUNTRY` 1, `TRACK_INFO` 2, `WEATHER` 3, `CROWD` 4 → state 2; other or missing → skipped.
  - 2, 3, 8 to 12: state 2.
- An action in state 4 as soon as it is read has its iterations set to 0.

## 3. Execution (`sub_55AFD0`, `sub_55ACC0`, `sub_55A5E0`, `sub_55AD30`, `sub_55ABC0`, `sub_55AFA0`) [H]

States of the script: −1 invalid, 1 without an event, 2 event ready, 4 running, 5 ended by `SCRIPT_END`. "Plays" = state 3 or 4 (`sub_55A4D0`).

- **Choice of the event**: reset, node of the event looked up; missing → 1. Present → the first action is read; failure → −1; otherwise state 2, clocks t₀ (total duration) and t₁ (time since the last wait) at 0.
- **Start** (state 2 or 3): camera `<original>` and `<last>` = the current camera; watched car stored; state 4.
- **Each frame in state 4**: t₀ += dt, t₁ += dt. Up to 10 passes in the same frame, according to the state of the current action:
  - **2 (to draw)**: if iterations remain, draw `rand()/32767` (the game's `rand`); draw ≥ `Probability` → action skipped (4); otherwise (a `GRIDWALK` is reset) it waits (3). The iterations go down by one (not below 0). Without an iteration: 4. (With `Probability=1`, one action in 32,768 is skipped.)
  - **3 (waiting)**: as long as `Time` > t₁, nothing else this frame. Then according to the type:
    - 2: the hold of the cameras is taken (the automatic choice of the track camera stops, `byte_74EF6C`, read by `sub_43B2B0`) → 4;
    - 3: the hold is given back if this script had it → 4;
    - 4: the camera is chosen (§4) → 4;
    - 5: the watched car becomes the target (`sub_45F620`) → 4;
    - 6: `<last>` = the action's camera → 4;
    - 7 and 9 (`COMMENTARY_START`, `FLY_OVER`): **nothing** → 4;
    - 8 (`COMMENTARY_STOP`): **never handled**: the script stays on this action for ever (it still "plays");
    - 10: the walk along the grid advances (§6); finished → 4;
    - 11 (`WAIT`): 4, and nothing more this frame;
    - 12 (`SCRIPT_END`): script in state 5 → 4.
  - **4 (finished)**: a `GRIDWALK` is ended (§6.4); with `Wait`, t₁ = 0; iterations remaining → 2; otherwise **the next sibling** is read (failure, or no sibling → script −1).
- **Stop** (`sub_55ABC0`, and `sub_55AFA0` which first ends a running walk): clocks at 0, state 1; hold given back if this script had it; the camera **`<last>`** is chosen; the watched car stored at the start is put back; the action is reset.

## 4. Cameras and targets (`sub_55A410`, `sub_435ED0`, `sub_439CC0`, `sub_439C70`, `sub_435F10`, `sub_439840`) [H, unless stated]

- `<player>`: the car's camera according to `Starting View` (0 and 4: TV cockpit, 1: cockpit, 2: nosecam, 3: swingman).
- `<original>`, `<last>`: those of the script.
- `<any trackside>` and `<none>`: **no** camera: the action is skipped.
- Any other name: looked up first among the cameras of the watched car (COCKPIT, TVCOCKPIT, NOSECAM, SWINGMAN, then the onboard ones by their name), then among the TrackingCam and StaticCam of the track.
- **Choosing** a camera of the car switches the view to it. Choosing a track camera makes it the track's current camera; the view shows it only if it is already on the track cameras (otherwise the car's mode takes over again, `sub_439840`) [M]. Without the hold (§3, type 2), the automatic choice of the track camera replaces it at the next frame.

## 5. Phase 2 of the steward: pre-race presentation (`sub_489470` state 7, `sub_488900`, `sub_48B200`, `sub_484870`, `sub_464AE0`) [H]

### 5.1 Entry
At the start of a **race**: the script is stopped, the `.cin` file read, the event `PreRacePresentation` chosen. Then:
- with the reconnaissance: phase 0 (already ported), **the grid girls are placed** (§8);
- otherwise, with the game mode's **`Grid Walkthrough`** (`dword_7532F0`; `QUICK` is 1 in the installed profile): **phase 2**, start t₂ = the time, end at the latest t₂ + 300 s, **grid girls placed**;
- otherwise: as before (formation at 5 s or lights), without grid girls.
- At the end of the reconnaissance (already ported), with `Grid Walkthrough`: phase 2 (300 s more) instead of the formation or the lights. 15 s before this end, without `Grid Walkthrough`, the grid girls are removed.

Phase 2 does **not** require a script: without a `.cin` file, it takes place all the same.

### 5.2 Each frame of phase 2
1. At the first frame: the view switches to the track cameras (`sub_439840(10, 1)`, group 1 with `Trackside1First`, otherwise CYCLE; nothing without a track camera).
2. A ready script (state 2) starts; a running script advances (§3).
3. At t₂ + 300 s: end of the phase.
4. End (`sub_48B200`): either E = Space seen (the steward's byte kept until the session restarts) **and** t₀ of the script > 1 s; or, the script not playing, t > t₂ + T_end with T_end = 4 s (formation, rolling start) or 1.5 s (standing start). Then: walk ended and script stopped (§3), the Space key blocked 0.5 s, then formation (phase 3) or lights at once (standing start).
5. Otherwise, the script not playing and t > t₂ + T_view with T_view = 3 s (formation, rolling) or 1.5 s (standing): once only, the script is stopped and, **if the player is in his car and the view is on the track cameras**, the starting view is put back (`sub_43B6A0`).

~~Consequence [H]: in a standing start, T_view = T_end, the end comes first and the starting view is **never** put back: the race starts on the track camera, until the player changes the view.~~ **Wrong** (corrected on 18 November 2026, copy `p2_2`, after the user's remark: in the real game, the track camera goes away before the lights). See §5.2 bis.

### 5.2 bis The complete sequence of the start, starting view included (18 November 2026) [H unless stated]

The steward's byte +229 (`unk_9D4A70` + 0xE5 = `byte_9D4B55`) says "the view of the phase is done". It is lowered at the start of the race session (`sub_489470`), **at each change of phase** (`sub_464AE0`, which writes `byte_9D4B55 = 0` before everything else; missed in the reading of 16 November: the byte is written there through its global address, not through the steward's pointer) and by the end of the view of phase 2 (`sub_48B200`, below). It is raised by the first frame of phase 2 and by `sub_484870`.

`sub_484870` ("the starting view put back"): if +229 is low: the script is stopped (`sub_55AFA0`); if a car of the field is that of the player of this machine (`sub_47FC20`, the first one found) and the current camera group is not that of the vehicle's cameras (`dword_74EF54 != dword_74EF64`: track cameras, or other), the starting view is put back (`sub_43B6A0`: `Starting View`, or the view imposed by the multiplayer); then +229 is raised (once per phase).

Each frame, in order: `sub_488900` (the steward's state machine), then `sub_48B200` (the host's decisions). Race session, the mode's `Grid Walkthrough` at 1, without reconnaissance, without a `.cin` script:
1. **Getting into the car** (`sub_4BC3B0`): the session leaves its pause, starting view (`sub_43B6A0`).
2. **Phase 2** (set at the start of the session, `sub_489470`: t₂ = 0, end at the latest at 300 s). First frame (`sub_488900`, case 2): +229 low → track cameras (`sub_439840(10, 1)`), +229 raised. The script, if there is one, starts and plays.
3. **End of phase 2** (`sub_48B200`, case 2), the script not playing: t > t₂ + 1.5 s (standing start) or t > t₂ + 4 s (formation, rolling); or Space seen with the script played more than 1 s. Then: Space blocked 0.5 s (`sub_4A58B0(57, 0,5)`), script stopped, then:
   - standing start: `sub_4844A0` posts the event of the lights: first light at t + 3 s, green at t + 3 + 5 + 2r s (r drawn in [0; 1[); its handling (`sub_484560`) goes to **phase 4** (`sub_464AE0(4)`, +229 low);
   - formation or rolling: `sub_4843F0(3, ∞)` posts the event of phase 3; its handling (`sub_484450`) goes to **phase 3** (+229 low).
4. **View given back during phase 2** (`sub_48B200`, case 2), only if the end is not reached: the script not playing and t > t₂ + 3 s (formation, rolling) or 1.5 s (standing): +229 lowered then `sub_484870`. In a standing start the two thresholds are equal: the end comes first, this path is never used.
5. **Phases 3 and 4**: `sub_488900` calls `sub_484870` **at each frame** (cases 3 and 4). As the change of phase lowered +229, **the first frame of the phase gives back the starting view** (the player in his car, on the track cameras), once only per phase.

Consequences:
- **standing start**: track cameras 1.5 s; at the first frame of phase 4, the starting view; 3 s later the first light (with N_f lights, N_f − 4 light up at once, `spec_formation` §3.6.4), all at +4 s, the green 1 to 3 s later. The track camera has therefore gone **before** the lights;
- **formation (type 1) and rolling (type 2)**: track cameras 3 s, starting view at 3 s (step 4), formation at 4 s; the first frame of phase 3 would give it back again if the player had taken the track cameras again in the meantime; in type 1, the switch from the formation to the lights (phase 4) gives it back once more;
- **without `Grid Walkthrough`**: the session starts in phase 4 (standing) or 0 then 3: the first frame of phase 4 or 3 also gives back the starting view if the player is on the track cameras;
- a player who takes the track cameras again after the first frame of a phase stays on them until the next phase (the view is given back only once per phase).
- The green (phase 5) also lowers +229, but nothing reads it afterwards: the race no longer puts the view back. **M**: `sub_47FC20` is read as "car of the player of this machine" (not read in full).

### 5.3 What phase 2 changes
- The announcer's sound does not start again in phase 2 (already ported in `sound.c`).
- The switch to phase 3 or 4 removes the grid girls (`sub_464AE0`: phase > 2) and places the badly aligned cars (already ported).

## 6. `GRIDWALK`: the walk along the grid (`sub_55BAB0`, `sub_55B970`, `sub_55B070`, `sub_55BAF0`, `sub_55B5E0`, `sub_55B030`) [H]

### 6.1 The camera
A **TrackingCam** named `GRIDWALK_CAM` (same class as those of the `.cam` files): Fov (90; 62.5), so 62.5° vertical; `TrackingRate` 2; `MovementRate` set at each frame (§6.3); LOD × 1.25; Flags1 0; zero offset.

**Path** (in world coordinates; the game keeps them negated, as for any TrackingCam): n cars, n + 5 points P₀…P_{n+4}.
- P_{3+i} = middle of the grid cells i and i+1 (i = 0…), plus 0.65 m in height. The cells beyond those of the AIW are extended as the game does (`sub_41B4E0`).
- P₂ = 2P₃ − P₄, P₁ = 2P₂ − P₃, P₀ = 2P₁ − P₂ (same step as the first middles), then +0.25 m, +0.75 m, +2.25 m of height for P₂, P₁, P₀.
- (The points 106 to 108, extended in the same way after the last middle, are used only with 102 cars and more.)
Curve: the Catmull-Rom of the TrackingCams (`spec_cameras` §3.4): from P₁ (t = 0) towards P_{n+2}.

### 6.2 The steps (`sub_55BAF0`, at each frame of the action)
- **Creation** (first frame): the current camera is stored, the walk camera created and activated, the view switches to the track cameras (`sub_439840(10, 1)`), a first update without advance (orientation set on the aimed point).
- **0**: TV module 2 posted (without delay), step 1, timer 3 s.
- **1**: timer counted down; at 0, step 2 (timer 2 s, never read).
- **2**: aimed node k = 1; TV module 0 posted (without delay); step 4 (the game's condition "module free" is always true, `sub_519CA0`).
- **4**: at **each frame**: cell g = g + 1 (start −1), k = g + 2; if g < n, the car whose place equals g + 1 is the cell's car (0 otherwise), and the current TV module goes to its next element (`sub_516D70`); otherwise timer 3 s, step 5, g = n − 1.
- **5**: timer counted down; at 0, the walk is **finished**.
- The camera is updated (§6.3) only if the cumulated length of node k exceeds t; update with advance from step 2 on.
- At each frame, the main view is that of the walk camera: position, angles, vertical FOV 62.5°, clipping planes of the TrackingCam, LOD × 1.25.

The grid is therefore gone through in n frames; the camera, for its part, advances at 3.25 m/s at most: in 6 to 7 s of walk, it covers only ~15 to 20 m. Behaviour of the game.

### 6.3 Update (`sub_55B5E0`)
- Aimed point: node k + 1; but as long as g < 0, the cell's car is outside the field, or at step 5: node 4 (or cell 0 without node 4).
- FOV: the horizontal field (90) goes up by 20°/s up to 90: without effect.
- Wanted speed v* = (ℓ_k − t)/(ℓ_k − ℓ_{k−1}) × 3.25 (ℓ: cumulated lengths of the nodes). The `MovementRate` r goes towards v* by at most 1·dt going up, 1.5·dt going down, bounded to [0; 3.25].
- Then the update of a TrackingCam: t += r·|dt| (bounded to [0; L]), position, aiming with `TrackingRate` 2 (`spec_cameras` §3.3).
- First update: zero advance, orientation set on the aimed point.

### 6.4 End of the walk (`sub_55B030`, once only)
The TV channel is emptied (`sub_519450(−1)`), module 1 posted without delay, the stored camera taken back.

## 7. TV modules 0, 1, 2 (`sub_51AA50`, `sub_519450`, `sub_519BD0`, `sub_519AC0`, `sub_517930`, `sub_519CB0`…`sub_51A060`) [H]

The channel is already ported (`race.c`, modules 12, 16, 18). Additions:
- Posting with "without delay": the module starts in the same frame (0 s instead of 0.5 s). `sub_519450(−1)` empties the channel at once.
- Existence according to `Settings Type`: 0 in modes 2 to 5; 1 in modes 1 to 5; 2 in modes 3 to 5 only. Priorities: 0 → 100, 1 → 50, 2 → 49. The additional condition `sub_5173F0` always returns 0: only `Broadcast Overlay` counts.
- Module 0 ("STARTING" / "GRID", then the names of the cars two by two): **never ends by itself**; only an emptying of the channel stops it. Its "next element" advances by half a pair.
- Module 1 (place, name, team of the watched car): 4 s; its "next element" starts it again at 4 s.
- Module 2 (name of the circuit, row of dots): 10 s.
- The texts fall outside the screen (`spec_hud` §14.7). **But module 0 has background 2**: at each frame where it is on the channel (after its delay), a **black band at 50 %** (colour 0x80000000) is drawn: x from the area's origin over 1024 units, y from 256 over (origin + 512) units, in a frame of 1024 × 768 scaled to the screen (×W/1024, ×H/768): with a zero origin, **the whole width, from a third of the height down to the bottom**.

## 8. Grid girls (`sub_487DA0`, `sub_485650`, `sub_55CEF0`, `sub_55CCF0`, `sub_482670`, `sub_486930`) [H, unless stated]

**When**: placed at the start of a race with reconnaissance or `Grid Walkthrough` (§5.1), removed at the switch to phase 3 or 4, at the end of the session, and in phase 1 15 s before the end without `Grid Walkthrough`.

**Archives** opened for the placing, closed afterwards: `<track>.MAS`, `<track>MAP.MAS` (same base as the `.cin`), then `CDB.MAS` of `VehiclesDir` (missing: "Could not load CDB.MAS", **nothing is placed**), then `CMAPS.MAS` of `VehiclesDir` (missing: "Could not load CMAPS.MAS", nothing). The installation has no `CDB.MAS`: no grid girl.

**For each car** i of the field, in the order of the cars:
- Threshold: 0 if its grid place p satisfies (p − 1) mod 3 = 0, or if it is the player's car; otherwise 1. The grid girl is created only if `Pitcrew Detail` ≥ threshold, and is **drawn** only with `Pitcrew Detail` ≥ 2.
- Model: `GRIDGIRLA/B/C.GMT` according to `rand() % 3` (0, 1, 2), instance `GridModel%02d` (i). Loaded like a mechanic ("CUBE error loading pitcrew mesh …" in case of failure).
- Placing: the car's grid cell (its place − 1; `[AUX]` 0 for the safety car). With R the rotation of the cell and ν the draws of the shared centred table (`flt_B24054`, that of the effects): dz = 0.25ν₁ − 1.25, dx = 0.25ν₂, origin = cell + R·(dx; 0; dz), that is about 1.25 m in front of the cell.
- Ground (if the instance exists): search for the ground on the vertical (start 8 m above); y = ground − y_min of the model's box.
- Yaw: that of the cell + 0.1ν₃; pitch and roll zero.
- The grid girl is placed at y − 1.02 m; the sign (below) at y + 0.2 m [M: the difference of 1.22 m is that of the code; its direction depends on the origin of the models, which no installed file shows].
- Animation: `GIRLA` or `GIRLB` (`rand() & 1`: 1 → A) + `.ANM`. **No file is opened** (`sub_55BE70` reads nothing, as for the pit crew, `spec_stands` §8.2); with a model of at least one mesh, no segment is created and the animation stays empty. **There is therefore no `.ANM` format to establish**: the game never reads one. The grid girl is motionless.
- Sign (if the grid girl is created): `GGIRLSIGN.GMT`, instance `GridSign%02d`, same yaw. Then the **global** materials (register by name) `WCNUMBER` ← `<Number>.BMP`, otherwise `WCNUMBER.BMP`, and `WCFLAG` ← `<NATIONALITY>.BMP` in capitals (if the name is shorter than 27 letters), otherwise `WCFLAG.BMP`. None of the three: "Unable to adjust texture for material: …".
- As the materials are shared by name, **all the signs show the number and the flag of the last car handled** [M+].
- Nationality: that of the car's current driver, turned into the index of the game's table of 165 nationalities (`off_69B408`, comparison **with** case); unknown → index 0, "Albanian". The `British` of the installed files thus gives `ALBANIAN.BMP`.
- Draws: 3 from the table ν per grid girl created, in the order ν₁, ν₂, ν₃; 2 `rand()` (model, animation) per car.

## 9. Team logos on the stalls (`sub_483920`, `sub_483640`, `sub_483220`, `sub_4835B0`) [H, unless stated]

At the loading of the track (`sub_4900B0`), before the search for the doors and tents of the pits:
- `LOGOMAP.MAS` of the track's folder is opened (missing: nothing).
- For i = 0…51, as long as there is a team i in the table of `PitGroupOrder` (in order, or backwards with `ReversePitOrder`):
  - T = the first 4 letters of the team's name;
  - M = from `Mod Name` of the rFm, otherwise `Game Name`: the first 4 letters, unless 4 consecutive digits are found in it (searched from the end − 4 towards the start, position 0 excluded): then these 4 digits; nothing without a key;
  - the global material `PBOX%02d` receives `Logo<T><M>.bmp`, otherwise `Logo<T>.bmp`, otherwise `PBOX%02d.bmp`.
- The archive is closed again. No installed track has a material `PBOXnn`.

## 10. Points of §16 already handled elsewhere (checked in `docs/PORTING.md`)

- Helicopter (`HELICOPTER`, `Ambient\helicopter.wav`): ported ("Spotter, hits, friction, tyres and sounds without content").
- Echo zone `Special2=(5)`: not portable (an effect of `mss32.dll`, not of the exe), reason in the manual.
- Pit horn: ported as it is (never sounds).
- Music in `.wav`: ported (`audio.c`).
- `IncludeFile`, `Group=` / `GroupMethod`: ported by the work item of the rendering.
- `ListenerPos` / `ListenerVol`: left open in the manual (caller of the methods 8 and 9 of the cameras not found). The cinematic scripts do not call them either [H: none of the functions of this work item calls these methods].
