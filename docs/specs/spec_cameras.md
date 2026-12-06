# Clean-room specification — Cameras (rFactor 1)

Source: `rFactor.exe` (working copy `cams2/a/rf.i64`, decompilation read for the behaviour only; raw outputs `cams2/a/r1.txt` … `r12.txt`). The addresses `sub_XXXXXX` are landmarks. Data consulted: `Barcelona_GP.cam`, `Barcelona_GP.AIW`, `AE86_N2_Cams.cam`, `AE86_N2_Cockpitinfo.ini`, `xfg.PLR`, installed RFMs. Written on 12 November 2026.

---

## Conventions

- **Manager** `CamMan` (initialisation `sub_43C690`, tick per frame `sub_43C7B0`, commands `sub_43B8E0`, change of mode `sub_439840`). It holds a "current view" which is one of two objects:
  - the **camera set of the watched vehicle** (`sub_4338E0`, update `sub_43A4C0`): internal types 0 = NOSECAM, 1 = COCKPIT, 2 = TVCOCKPIT, 3 = SWINGMAN, 4 = onboard camera of the "onboard" list, 5 to 8 = internal cameras without a command (not studied);
  - the **set of track cameras** (`sub_435410` reading, `sub_43B2B0` tick): a list of TrackingCam and a list of StaticCam.
- **World frame**: that of the AIW and of the car positions (y up).
- **The coordinates of the track cameras are stored negated.** `Position`, `ActivationLocation` and `ControlPoint` of a track `.cam` file are **minus** the world position. All the distances of the code are sums "value of the file + world position". Check on Barcelona: once negated, the cameras are 2–4 m above the nearest AIW point (at 7–19 m of horizontal distance); not negated, they would be 30 m above and 140 m from the track. In all that follows, A, C, P_i stand for the **world** values (= −value of the file).
- **Car frame** (offsets of the LocalCam, Eyepoint, CameraTarget, TVOffset): +x left, +y up, +z rear (comments of the cockpitinfo; NOSECAM z = −2.09 at the front, ONBOARD004 z = +2.09 at the rear). These offsets are not negated.
- **Angles** (pitch, heading, roll) in radians. For a unit direction d (from the camera towards the target, in the world), the convention of the track cameras, which is also that of the key `Orientation`, is: pitch = arcsin(d_y) (negative = downwards), heading = π − atan2(−d_x, −d_z), roll = 0.
- **Time steps**: two global frame steps are read. dt_r serves the LocalCams and the free view. dt_s serves the track cameras; in replay playback, dt_s is |replay step|, and it is negative for the aimed point when rewinding. See Uncertainties. Both are read once per frame by the camera tick, after the vehicles are posed (§8).

---

## 1. Groups and commands

### 1.1 Commands and common rules

Order of the camera commands in `sub_4A6EF0`: Driving Cameras, Onboard Cameras, Swingman Camera, Spectator Cameras, Tracking Cameras, Swingman Up/Down/Left/Right/Zoom In/Zoom Out/Reset, Cam Move Slowly/Forward/Backward/Left/Right/Up/Down, Cam Tilt Up/Down/Left/Right, Cam Turn Left/Right, Cam Zoom In/Out, (Toggle HWPlugin, Voice Chat PTT), **Camera Change**.

- The commands are ignored if the cameras are locked, if the automatic director is active (§1.10) or if the game is in certain states (menus, loading).
- Driving, Onboard, Swingman and Tracking first **leave the spectator mode** (§1.7); Spectator turns it on.
- When a command has really changed the camera, the current view is **reactivated**. For a LocalCam, the orientation snaps at once (§4.3); for a TrackingCam, the path is reset and the orientation snapped (§3.3). The offsets of the free view are reset.

### 1.2 Content of the lists

- **Vehicle** (`sub_475700`, `sub_434370`): the blocks `LocalCam=NAME` of the file `Cameras=` of the VEH are read (cached by file name).
  - The names SWINGMAN, COCKPIT, TVCOCKPIT and NOSECAM, compared case-insensitively, go into their fixed slot; in case of a duplicate, the last one wins.
  - **Any other name** goes into the onboard list, in the **order of the file**, 32 at most (the following ones are ignored). The name is neither sorted nor interpreted: "ONBOARDnnn" is only a habit.
  - An absent fixed camera is created by default (`sub_434F80`): OrientationRate = (360; 360; 360), zero offsets, Fov (60; 45), ClipPlanes (0.5; 500).
  - At `CamMan::Init`, the far plane of every one of these cameras is replaced by the far plane of the scene's view `MAINVIEW` (its SCN `ClipPlanes`); only the near plane of the file stays (`sub_475FD0`, `sub_434370`; `spec_reglages` §4.1, 28 November 2026).
- **Track** (`sub_435C60`, `sub_435410`): file `<folder of the track>\<base name of the track>.cam`.
  - The blocks `TrackingCam=` (128 at most) and `StaticCam=` (128 at most) go into two separate lists, each in the order of the file.
  - Initial current camera: the first TrackingCam, failing that the first StaticCam.

### 1.3 Starting view (`sub_43B6A0`)

PLR setting `Starting View` (0 to 4, default 1): 0 = TV cockpit, 1 = cockpit, 2 = nosecam, 3 = swingman, 4 = track cameras (group 1). With the value 4, the remembered vehicle camera is the swingman.

This view is applied at the initialisation and at each reset of the view. It also serves as a fallback when a restriction imposes a view (§1.10).

### 1.4 Driving Cameras (mode 11, `sub_437CE0`)

- The group has three cameras: NOSECAM (k = 0), COCKPIT (k = 1), TVCOCKPIT (k = 2). The vehicle set remembers a **driving index** k, the last driving camera used. Its initial value comes from the starting view.
- A press makes the vehicle set the current view, then:
  - if the remembered vehicle camera is a driving camera (type ≤ 2), k ← (k + 1) mod 3;
  - otherwise (swingman, onboard), k is kept;
  - the camera becomes the one of index k.
- Order of cycling: **cockpit → TV cockpit → nosecam → cockpit …**
- From the swingman or an onboard: back to the last driving camera, without advancing.
- From a track camera, the rule applies to the vehicle camera that stayed in memory:
  - if it was a driving camera (the normal case after cockpit → Tracking), it **advances by one notch** (cockpit → TV cockpit);
  - if it was the swingman or an onboard (or the starting view 4), k is taken back.
- The command has no effect as long as the **look back** is active on the vehicle set. The look back comes from the dedicated command, or from left and right held together according to an option (`sub_4390B0`).

### 1.5 Onboard Cameras (mode 15, type 4)

- If the view is already an onboard of the vehicle set: index ← index + 1, back to 0 after the last one.
- Otherwise, from a driving camera, the swingman or a track camera: the onboard of the **remembered index** is taken, that is the last one used (0 at the start), without advancing.
- If the car has no onboard, nothing happens.
- The index is kept when the watched car changes, bounded to [0; n − 1] (`sub_436620`).

### 1.6 Swingman Camera (mode 14, type 3)

- There is a single camera.
  - From another view, the press goes to the swingman.
  - **If already in swingman, the press has no effect**: neither reset, nor another camera.
- **Pit lane.** Consider the case where `Allow Swingman in Pitlane` = 0 (PLR, default 1), where the watched car is in the pit lane and where the game is not in replay playback.
  - The swingman request is replaced by the **TV cockpit**.
  - The game remembers that the swingman was wanted and restores it afterwards (`sub_439DB0`, probably at the exit of the lane).
  - If another car than one's own is watched, the press is simply refused.
- **Adjustments** (`sub_4390B0`, `sub_433A30`): they act only in swingman, in proportion to dt_r as long as the command is active.
  - Swingman Up / Down: the pitch of the orientation offset varies by −0.5 / +0.5 rad/s; Up makes the camera look down more steeply. It is bounded by PitchLimits (§4.4).
  - Swingman Left / Right: the heading of the offset varies by +2.0 / −2.0 rad/s, modulo 2π.
  - Zoom In / Out: the radius varies by −6 / +6 m/s, bounded by RadiusLimits.
  - These adjustments also shift the current smoothed angle by the same amount: the effect is immediate, without smoothing delay.
  - Swingman Reset: the orientation offset becomes **(−0.2; 0; 0) rad**, a fixed value and not the one of the file; the radius is not touched.
  - The adjusted radius and orientation offset are **kept when the watched car changes**. The radius is then bounded again to the RadiusLimits of the new car.

### 1.7 Spectator Cameras

It is not a separate list: it is a **spectator mode** set on the track's TrackingCams, with a free view.

- **Press on Spectator:**
  1. if the mode was not active, it is turned on and lights the free view (mouse, Cam commands, §3.8), whose offsets are reset;
  2. a press counter is incremented (it is set back to 0 when the mode is left) and a flag "press pending" is raised;
  3. if the current view is not already the track cameras, it goes there, in group 1.
- **At the next tick of the track cameras** (`sub_43B2B0`):
  - first press (counter ≤ 1): an ordinary automatic selection (§2), only once;
  - following presses: **next TrackingCam in the order of the file**, with a return to the first one after the last (`sub_436900`). The StaticCams and the groups are ignored. If the current camera is a StaticCam, its rank in the list of the StaticCams serves as the rank in the list of the TrackingCams (oddity of the exe);
  - without a pending press: the camera does not change, and there is no more automatic selection.
- In spectator mode, the track camera **no longer aims at the car and no longer moves along its path**, because its update is not called. Only the free view turns it or moves it.
- **Leaving the mode**: through Driving, Onboard, Swingman or Tracking. On a track camera, Tracking restarts the automatic selection without changing the group.

### 1.8 Tracking Cameras (modes 1, 2, 4, 8, 9, 10)

- **Content.** All the TrackingCams **and** StaticCams of the track, filtered by a **group mask**.
  - Key `Groups=(n)`: bit mask, default 1. It is absent from all the installed `.cam` files: all the cameras are then in group 1.
  - The shown groups 1, 2, 3 and 4 correspond to the bits 1, 2, 4 and 8.
- **From another view** (mode 10): the variable `Trackside1First` is read, a DefaultScoring variable of the RFM or of the GDB (`sub_484650`).
  - If it exists and is not zero: fixed group 1 (mode 1).
  - Otherwise, which is the case of all the installed files: mode **CYCLE** (9), with the mask at 1.
  - Then comes the automatic selection (§2).
- **Press while the view is already the track cameras:**
  - if there is at least one camera in the groups 2, 4 or 8: the next mode is taken, 1 → 2 → 4 → 8 → CYCLE → 1, skipping the empty groups 2, 4 and 8. The message "Trackside Camera Group 1 / 2 / 3 / 4 / CYCLE" is shown. It also appears at the first press when such groups exist. Composition (`sub_43B8E0`, read on 27 November 2026): "Trackside Camera Group" through the dictionary (`0043BB5F`), at most 70 bytes of it; the messages holding that text are taken out (by substring); then " 1" to " 4" for the groups 1, 2, 4, 8 (the exe's texts, not looked up), any other mode a space and "CYCLE" through the dictionary (`0043BD03`); level 3. No installed dictionary has these two keys;
  - otherwise (standard case): **no effect**. A new press does not go to the next camera and restarts nothing: the automatic selection runs at every frame anyway.
- **Mode CYCLE**: at each crossing of the **finish line** by the watched car (lap event, `sub_491C60` → `sub_436000`), the mask advances 1 → 2 → 4 → 8 → 1 skipping the empty groups. If there is no other group, it stays at 1.
- A change of group reactivates the current camera.
- If both lists are empty, the command does nothing.

### 1.9 Camera Change (`sub_43A270`)

The command acts once per press (it has its own latch).

- Outside the swingman:
  - if k = 2 (TV cockpit), k ← 0 and the swingman is taken;
  - otherwise, it behaves like Driving Cameras.
- In swingman: like Driving Cameras, so back to k, which is 0.

Cycle obtained: **nosecam → cockpit → TV cockpit → swingman → nosecam**.

### 1.10 Restrictions and special cases

- **`Forced Driving View`** (multiplayer server setting). It is checked at each frame when one's own car is watched online (`sub_43C3C0`).
  - Values: 0 = no constraint; 1 = cockpit, TV cockpit, nosecam; 2 = cockpit, nosecam; 3 = cockpit; 4 = track cameras only.
  - A forbidden view is replaced by the constrained starting view: in 1, a starting view outside {0, 1, 2} becomes the cockpit; in 2, outside {1, 2}, the cockpit; in 3, the cockpit; in 4, the track cameras in group 1.
  - The message "Forced Driving View: …" is shown.
  - Special case of mode 2: from the TV cockpit, with the starting view cockpit, the fallback goes to the nosecam.
- **Replay playback**: the rule of the swingman in the pit lane does not apply. The aimed point and the aiming of the track cameras follow the replay step (|step|, signed for the aimed point).
- **Automatic director** (`sub_43C210`, outside the commands, armed by the interface). At a random interval between two bounds, it draws a view at random among driving, swingman, onboard and track cameras, and changes the watched car with a probability of 1/3. Not needed for the player.
- **For information.** The HUD is allowed in nosecam, TV cockpit and swingman; in cockpit if `Allow HUD in cockpit`; in onboard and on the track cameras if `Any Camera HUD`. The mirror is possible for the types 0 to 3 (in swingman only if `Allow Rearview In Swingman`), never in onboard. The mapping of the PLR variables is probable.

---

## 2. Automatic choice of a track camera (`sub_43B2B0` → `sub_4352B0`)

- **When.** At **every frame** where the current view is the set of track cameras, unless the cameras are locked or in spectator mode (§1.7). There is neither a wait nor an evaluation on leaving a radius.
- **Point tested.** The reference position p of the watched car, raw and not smoothed (the vehicle's position, not CameraTarget).
- **Criterion.** For each camera c, with A_c the world position of ActivationLocation and R_c = ActivationRadius:
  f_c = |p − A_c|² − R_c².
  The camera of **smallest f_c** is kept among those for which (Groups & current mask) ≠ 0.
- **Order of the walk.** The TrackingCams in the order of the file, then the StaticCams in the order of the file. The comparison is strict: on a tie, the first one met wins. StaticCam and TrackingCam are in **the same draw**.
- **Consequences:**
  - there is **no "inside the radius" test**. A camera is always chosen, even outside all the radii: it is the one whose activation sphere is the "least far" in the sense of f. There is therefore no situation "no camera active";
  - between two cameras, the boundary is the radical plane of the two spheres (power diagram). A large radius enlarges the zone of its camera;
  - there is **no hysteresis**, no priority to the current camera and no minimum time. The switch happens as soon as another camera has a strictly smaller f.
- **Default values.** ActivationRadius is 100 m for a TrackingCam (default of the reader) and 25 m for a StaticCam (default of the constructor). ActivationLocation is (0; 0; 0), Groups is 1.
- **Switch.** If the chosen camera changes, it is activated (TrackingCam: §3.3; StaticCam: nothing) and the offsets of the free view are reset. In the same frame, the selection takes place **before** the update of the camera.
- **Mask without any camera.** The exe would use an invalid pointer (case not handled). The port must keep the current camera.
- **Role of the flags.** No flag takes part in the selection.
  - Flags1 bit 1 (value 1): zoom according to the distance, TrackingCam only (§3.6).
  - Flags1 bit 2 (value 2): advance along the path slaved to the car's speed, with a start from the nearest end, TrackingCam only (§3.4).
  - Flags1 bit 4 (value 4): shake when a fast car passes, StaticCam only (§3.5).
  - No other bit of Flags1 is read. **Flags2 is never read**: it is only read from the file, copied and written back.
- **Example, Barcelona_GP**: 14 TrackingCams (Flags1 = 0 or 1), 3 StaticCams (Flags1 = 4), no Groups. All the installed track cameras use Flags1 ∈ {0, 1, 4}.

---

## 3. Active track camera

### 3.1 Order of the operations at each frame (`sub_43ACC0`)

1. Shake of the current StaticCam (§3.5).
2. Computation of the smoothed aimed point S (§3.2), always, even in spectator mode.
3. Outside the spectator mode: update of the camera (TrackingCam: path then aiming; StaticCam: nothing).
4. Pose of the view: position and angles of the camera, plus the free view and the Cam offsets (§3.8).
5. FOV, clip planes and LOD (§3.6, §3.7).

### 3.2 Aimed point (`sub_5882E0`)

The target is the reference position P of the watched car, of speed V (m/s), smoothed by a critically damped spring. The state is global: S (smoothed position), W (smoothed speed), F (anticipation), P_prev and V_prev. The step is dt = dt_s, signed.

1. **Spreading at the foot of the camera.** Let D = P − C (C: world position of the camera), reduced to the horizontal plane (x, z). If |D_xz| < 0.1·|V|, then P_xz ← P_xz + D_xz·√(0.01·|V|² / (|D_xz|² + 0.001)). The point is pushed away radially by about 0.1·|V| m, which avoids a sudden pivot when the car passes at the foot of the camera.
2. **Lateral anticipation.** Let e be the x (lateral) axis of the car expressed in the world. Set a = e·(e·(V − V_prev)) / |dt|. If |a| > 60, a is brought back to a norm of 60. Then L = 1.1·a.
3. **Snap** if the watched car has changed since the previous call: S ← P, W ← V, F ← 0.
4. **Otherwise, integration**: n = ⌊100·|dt|⌋ + 1 sub-steps, τ = dt / n. For j = 1 … n:
   - P_j = P_prev + (P − P_prev)·j/n and V_j = V_prev + (V − V_prev)·j/n;
   - E = P_j − S; if |E| > 25 m, snap (S ← P, W ← V) and end of the loop;
   - dead zone: E ← E·max(0; |E| − 0.8) / |E|;
   - F ← F + 10·|τ|·(L − F);
   - ΔW = 10·τ·E + 2√10·|τ|·(V_j − W) + |τ|·F;
   - S ← S + τ·(W + ΔW/2), then W ← W + ΔW.
   It is a critical spring of angular frequency √10 ≈ 3.16 rad/s, which follows the car's speed.
5. P_prev ← P (after the spreading of step 1) and V_prev ← V are kept. The aimed point is S.

### 3.3 TrackingCam: activation (`sub_43F0D0`) and aiming (`sub_440530`)

- **Activation** (each time it becomes current or is reactivated): the path parameter t is 0, the direction +1, the path is marked "not initialised", the orientation takes back that of the file (`Orientation`) and a snap flag is raised.
- **At each frame, outside the spectator mode:**
  1. path (§3.4), which gives the position C;
  2. aimed point T = S + PositionOffset. PositionOffset is in world axes, not turned, default 0; no installed `.cam` uses it;
  3. direction d = (T − C) / |T − C|, with |T − C| ≥ 0.001;
  4. if Flags1 & 1: zoom (§3.6);
  5. target angles: pitch = arcsin(d_y); heading = π − atan2(−d_x, −d_z), or 0 if d_x = d_z = 0; roll = 0;
  6. if the snap flag is raised, the current orientation takes the target and the flag falls;
  7. **TrackingRate** r:
     - if r > 0: n = ⌊512·|dt_s|⌋ + 1 and k = r·|dt_s| / n. If k ≥ 1, the orientation takes the target. Otherwise s = 1 − (1 − k)ⁿ, that is about 1 − e^(−r·|dt_s|), and the orientation is interpolated **spherically** (quaternions) from the current orientation towards the target, by a fraction s;
     - if r ≤ 0 (default, and all the cameras of Barcelona): the orientation takes the target, instantly. The visible smoothing then comes only from S.
- For a TrackingCam, `Orientation` is therefore only the starting orientation, overwritten from the first frame on.

### 3.4 Path (MovementPath; `sub_43FD90`, `sub_43E700`, `sub_43F130`)

- **Reading.** The ControlPoints are taken in order, 20 at most. With fewer than 4 points, there is no path: the camera stays at `Position`.
- **Curve.** World points P_0 … P_{m−1}. Cumulated lengths: ℓ_0 = 0 and ℓ_i = ℓ_{i−1} + |P_i − P_{i−1}|. Useful length: L = ℓ_{m−3}.
- **Evaluation at t:**
  - if t < 0: P_1;
  - if t ≥ L: P_{m−2};
  - otherwise i is taken such that ℓ_i ≤ t < ℓ_{i+1} (i ≤ m − 4) and u = (t − ℓ_i) / (ℓ_{i+1} − ℓ_i). The uniform Catmull-Rom is applied on P_i, P_{i+1}, P_{i+2}, P_{i+3}:
    C(u) = ½·[(−u³ + 2u² − u)·P_i + (3u³ − 5u² + 2)·P_{i+1} + (−3u³ + 4u² + u)·P_{i+2} + (u³ − u²)·P_{i+3}].
- **Properties to reproduce:**
  - the curve goes from **P_1** (t = 0) to **P_{m−2}** (t = L); the first and the last point serve only as tangents;
  - the piece P_{i+1} → P_{i+2} is run over the length of the chord P_i → P_{i+1}: there is a shift of one notch;
  - the remembered t is bounded to [0; L].
- **Advance, before the aiming:**
  - **without Flags1 & 2**: t ← t + MovementRate·direction·|dt_s|, with direction = +1 always. The camera slides from P_1 towards P_{m−2} at MovementRate "metres of parameter" per second, then **stops at the end** until its next activation. With MovementRate = 0 (default), it is still **at P_1, and not at `Position`**.
  - **with Flags1 & 2**: at the first frame after the activation, |S − C(0)| and |S − C(L)| are compared. If the end L is strictly nearer, direction = −1 and t = L; otherwise direction = +1 and t = 0. The camera is set at this end, without advancing that frame. Then, t ← t + MovementRate·|V|·direction·|dt_s|, where V is the car's raw speed: the camera goes along with the car starting from the nearest end.
- **Example, Barcelona TRACKING001**: 6 points about 0.52 m apart, so L ≈ 1.56 m. With MovementRate 0.5, the camera makes a tracking shot of about 3.1 s at each activation, then stops. Here `Position` = P_4 = P_{m−2}, but the camera starts at P_1.

### 3.5 StaticCam

- `Position` and `Orientation` come from the file and stay fixed. There is no aiming, no zoom, no path, and the activation has no effect.
- **Flags1 & 4: shake** (`sub_43ACC0`, `sub_43FBA0`). At each frame where this StaticCam is current:
  - the **first** car, in the order of the cars, such that |p − C|² < 250 (about 15.8 m) and |V|² > 1225 (35 m/s) is looked for;
  - if it exists: intensity κ = 1 − |p − C|² / 250. The base orientation is remembered the first time. Then, each angle is base ± min(0.5; 0.5·κ·dt_s)·dt_s, with a sign drawn at random independently for each axis and at each frame;
  - otherwise: exact return to the base orientation.

### 3.6 Fov=(a, b) and zoom

- a is the **horizontal** field and b the **vertical** field, in degrees. The view receives both in radians (`sub_5CBB10`).
  - The vertical b is used as it is.
  - The horizontal is computed again according to the frame's format: h = 2·atan(tan(b/2)·width/height), unless the view is in "imposed horizontal" mode, which is not observed for the main view. **In practice, a is ignored.**
- **Flags1 & 1** (TrackingCam): z = clamp(35 / |T − C|; 0.1; 1) and the current FOV is (a·z; b·z). The field is full up to 35 m; beyond, the apparent size of the car stays constant, up to a zoom ×10 from 350 m on. Example Barcelona, b = 25: at 100 m, the vertical is 8.75°.
- Without this bit, the FOV is the one of the file. The PLR setting `Vertical FOV Angle` does not touch the track cameras.

### 3.7 Other keys

- **ClipPlanes=(near, far)**: clip planes of the view. The far one is multiplied by a global factor (`flt_9D5C34`: Auto Detail Framerate's f, 1 with the key at 0, `spec_reglages` §4.2). A track camera keeps its own planes (`spec_reglages` §4.1).
- **LODMultiplier**: level-of-detail multiplier of the main view, multiplied by the same factor. Barcelona uses 5.
- **Size, Center, Clear, Color, MipmapLODBias**: read, copied and written back, but **never used** for the rendering (their only readers are the saving and the copy). They have no effect: the view stays full screen and the background is not cleared to this colour.
- **ListenerPos / ListenerVol** (extra keys): position of the audio listener (default: position of the camera) and volume (default 1).
- **Groups**: see §1.8.

### 3.8 Free view and "Cam" commands

- **In spectator mode** (free view active): the mouse turns the camera (heading, and pitch bounded to ±π/2). The commands Cam Move, Tilt, Turn and Zoom translate it and turn it, with bounded accelerations (`sub_43B8E0`, `sub_439DD0`, constants not resolved). The offsets start again from zero at each change of camera.
- **Outside the free view**: holding Cam Move Left/Right/Up/Down/Forward/Backward shifts the **rendered** position of the camera during the frame only, in proportion to 325/b. Nothing is remembered. The same rule holds for the vehicle's cameras.

---

## 4. Onboard cameras (LocalCam)

### 4.1 Base point and orientation (`sub_43A4C0`, points set by `sub_590CB0`)

Each type receives a base point B (in the world) and a base orientation Q. R stands for the rotation of the car.

| Type | Base point B | Orientation Q |
|---|---|---|
| NOSECAM, SWINGMAN, onboard | graphic origin of the car + R·**CameraTarget** | orientation of the car |
| TVCOCKPIT | origin + R·(**CameraTarget + TVOffset**) | orientation of the car |
| COCKPIT | origin + R·(**Eyepoint** + seat setting + head movement) | car ∘ rotation of the head, plus cockpit vibration (`sub_58E2B0`, see the October notes on the head and the cockpit) |

- In the cockpitinfo, CameraTarget is Eyepoint by default if it is absent, and TVOffset is 0 by default. Without a cockpit file, the three points are the centre of the 4 wheels + (0; 0.75; 0).
- **Look back** active (except the internal types 5 and 6): Q ← (−pitch; heading + π; −roll).

### 4.2 Orientation and position (`sub_43D170`)

- **Target of the orientation:**
  - for all the types **except SWINGMAN**: composed rotation R_cam = R(Q)·R(OrientationOffset), then the angles are extracted from it. The offset (pitch, heading, roll) is a rotation in the car's frame, **applied in full**. ONBOARD004 (heading 3.14) therefore indeed looks **backwards**, and ONBOARD006/007 look sideways (heading ±0.22);
  - for **SWINGMAN**: term-by-term addition, (pitch, heading, roll) = angles of Q + OrientationOffset.
- **Smoothing** (§4.3), which gives the current angles.
- **Position.** Pivot P = B + R(Q)·PositionOffset, in the car frame. The camera is placed at **P − ρ·v**, where v is the current (smoothed) aiming direction and ρ = Radius. In practice, ρ = 0 for all the cameras except the swingman, which therefore orbits behind its pivot and looks at it.
- The speed of the camera (for the audio) is that of the car.

### 4.3 OrientationRate

- **Snap at the activation**: each time the camera becomes current, the three angles take the target directly.
- **Then, for each axis** (pitch r_p, heading r_y, roll r_r, in 1/s), with dt = dt_r:
  - n = ⌊512·dt⌋ + 1 and h = dt / n;
  - s = 1 − Π(1 − r·h), bounded to 1. s = 1 as soon as r·h ≥ 1, and s ≈ 1 − e^(−r·dt) otherwise;
  - Δ = (target − current), brought back into ]−π; π]. The angle becomes angle + s·Δ, brought back into ]−π; π].
- **Roll**: if r_r = 0, the roll is **forced to 0** and the horizon stays flat. It is the case of the AE86 swingman, (1.25; 2.5; 0).
- **Pitch or heading with a rate 0**: s = 0, the angle stays frozen at its snap value and the camera no longer follows the rotations of the car. This happens with a file without OrientationRate, since the reader sets 0 by default.
- **AE86 values:**
  - 999 (cockpit, onboard 1, 2, 5, 6, 7) and 360 (TV cockpit, onboard 4): practically rigid;
  - 90 (nosecam, onboard 3): slight delay, s ≈ 0.8 per frame at 60 frames/s;
  - swingman 1.25 / 2.5: slow following.

### 4.4 Swingman: Radius, RadiusLimits, PitchLimits

- **Radius**: distance between the camera and the pivot.
- **RadiusLimits=(min, max)**: bound the zoom (§1.6) and the radius kept when the car changes. The value read from the file, for its part, is not bounded.
- **PitchLimits=(a, b)**, in degrees, bound the offset pitch set by Swingman Up/Down:
  - interval [−b·π/180; −a·π/180];
  - the upper bound is brought back into [−π/2; π/2], the lower bound is ≥ −3.11 rad and does not exceed the upper bound;
  - without the key, the interval is [−2.95; −0.01] rad.

### 4.5 FOV and other keys of the LocalCams

- **Fov=(a, b)**: same meaning as in §3.6. b (vertical) is used, a is ignored in practice.
- **PLR `Vertical FOV Angle`**: if it differs from its neutral value (34, "use default"), it **replaces b for all the cameras of the vehicle set**: cockpit, TV cockpit, nosecam, swingman and onboard.
- **ClipPlanes**: only the near plane counts; the far plane is the SCN's `View=mainview` one, put into the vehicle's cameras at `CamMan::Init` (`spec_reglages` §4.1, corrected on 28 November 2026). Both × f as in §3.7 for the far one.
- **LODMultiplier**: as in §3.7.
- **Size, Center, Clear, Color, MipmapLODBias, Flags1, Flags2**: without effect for the LocalCams. Flags1 is tested only for the track cameras.
- The looks (Look Left/Right/Up/Down/Roll) and the free view are added after the camera (off topic here).

### 4.6 TVOffset and CameraTarget

- **TVOffset** shifts, in the car frame, the base point of the TV cockpit alone. It is added to CameraTarget, then come PositionOffset and OrientationOffset of TVCOCKPIT. No particular aiming is associated with the TV cockpit.
- **CameraTarget** is the base point of the nosecam, of the swingman, of the onboards and of the TV cockpit. On the other hand, it is **not** the point aimed at by the track cameras, which aim at the reference position of the car (§3.2). This is contrary to the comment of the cockpitinfo.

## 5. Watched car: steering wheel and detail

Source: copy `cams2/b/rf.i64` (became unreadable at the end of the study; make a new copy of the master for any follow-up).

Vocabulary used in the whole note:

- **Watched car**: the car that the camera follows (the "focus"). Global index `dword_756A60`, pointer `dword_756A64`. The HUD (name, sector, speed, gear, revs) also shows this car.
- **Player's car**: the original car of the local player (index `dword_756A68`, pointer `dword_756A6C`). "View Original Vehicle" and the restart of a session (`sub_461680`) put the focus back on it.
- **Control type** of a car (field `+0x1FB4`, changed by `sub_59F670`): 0 = local player, 1 = local AI, 2 = remote car (network), 3 = replay, −1 = empty slot. It is read again at each frame. "Toggle AI Control" makes the player's car go from 0 to 1 and back, without reloading anything.
- **View mode** of a car (field of the graphic object `+0xCE0`, set by `sub_58D060`): 0 = normal outside view, 1 = cockpit, 2 = TV cockpit (roll-bar camera), 3 = car inactive or not drawn. Only the watched car receives the mode of the active camera (`sub_439780`). The others are in mode 0, or in 3 when they are inactive. A car that is not watched is therefore never in cockpit view.


### 5.1 Steering wheel (instance `WHEEL`) and arms (instance `ARMS`)

#### 5.1.1 Instances

At the loading of the car (`sub_590CB0`), the engine looks by their name, in the car's scene, for the instances `COCKPIT`, `SUSPENSION`, `HELMET`, `ARMS`, `BODY` (or `DRIVER` failing that), `WHEEL` and `BACKFIRE`. An instance absent from the GEN at the loaded level of detail (§5.2) simply does not exist: all that follows is skipped for it.

#### 5.1.2 Steering value shown `s`

Each car keeps a steering value for the display, `s`. It is bounded to [−1; 1] at each write (`sub_47F580`), set back to 0 at the loading and at each reset of the car. It is written again at each graphic frame by `sub_5A6500`, according to the **current** control type of the car:

- **0, local player**: the steering of the player's full physics, that is the first field of the player's global physics object (`dbl_B1AF30`). It is the steering input, as a fraction of the travel (±1 at the stop; direction of the sign: see §5.4), read as it is. The physics and the copy to the network multiply it by a factor (`dbl_B1AFAC`) that the display does not use.
- **1, AI** (including the player's car put under AI control): the AI's steering wheel command. It is the output of the AI tick, bounded to ±1 and copied without smoothing into the car's command field (`+0x293C`); see `spec_steer.md` and `spec_tick.md` §2.4. It therefore changes at the rate of the AI tick (25 ms). The display takes it as it is at each frame, without interpolation or filter.
- **2, remote car**: the steering received in the network packet (`sub_480F30`), bounded to ±1.
- **3, replay**: the recorded steering, bounded to ±1. Point not read in full, see §5.4.

It is **never** the angle of the front wheels: neither the steering lock of the HDV (`SteerLock…`) nor the angle of the wheels takes part.

#### 5.1.3 Angle and axis of the steering wheel

Notation:

- `R` = "Steering Wheel Range" of the controller file **of the local player** (`sub_4A0310`), in degrees. Default 270, allowed range 90 to 1440. The same value serves **all** the cars, AIs included. It is read at the loading of each car (`sub_58F040`): a car already loaded keeps the old value if `R` is changed during a session.
- `A` = "SteeringWheelAxis" of the car's cockpit info file, after merging the upgrades (`sub_5662B0` → `sub_5641F0`), normalised at the loading. Default if the key is missing: (0; 0; 1).

Angle of the steering wheel, in degrees:

  **θ = s · R / 2**, that is θ = s · R · π / 360 in radians.

The steering wheel therefore makes ±R/2 at the stop, that is ±135° with the default of 270°.

The engine forms the rotation vector `A · R·π/360 · s` (`sub_58F040`, then `sub_58D890`), turns it into a matrix (rotation of angle |θ| around −A in its convention, `sub_60C4F0`), then into three Euler angles. These angles **replace** the local orientation of the instance `WHEEL` at each frame (`sub_5D2E50`). They are not added to the previous frame. The pivot is the local origin of the instance; its position does not change. For s = 0, the orientation is the model's. The visible direction of the rotation depends on the engine's conventions: see §5.4.

#### 5.1.4 When the steering wheel turns

At each frame, for **all** the cars that have an instance `WHEEL` (`sub_58D890`), whatever the control type and the view mode. A single condition: the car must be less than 400 m from the camera in horizontal distance (square of the distance in x, z < 160,000 m²). Beyond, the whole part animated per frame is skipped (steering wheel, arms, suspension animation), except in a context of a secondary camera not identified (§5.4).

**The steering wheel therefore also turns seen from the outside, on all the cars**: AIs, remote cars, the player's car. Mode 0 (outside) does not hide `WHEEL`. Mode 2 (TV cockpit) always shows it.

#### 5.1.5 PLR option "Steering Wheel" (0 / 1 / 2)

The test "driven by the player" is: **current control type = 0** (local player) **and** view mode of the car = 1 (cockpit). Both are read again at each frame (`sub_58D890`). This case is called *J*.

- **0** (moving steering wheel): no effect, the steering wheel always turns.
- **1** (fixed steering wheel): in case *J*, the angle is forced to 0 (straight steering wheel, orientation of the model). Outside case *J*, the steering wheel turns normally.
- **2** (no steering wheel): in case *J*, angle 0 **and** instance `WHEEL` hidden. Going to cockpit mode already hides it (`sub_58D060`, case 1). The loop per frame shows it again as soon as one of the two conditions falls (going under AI, another view) and hides it again when case *J* comes back.

Consequence: the option is **ignored** for the AI cars, for the remote cars, for the player's car under AI control (type 1), and in all the views other than the cockpit (TV cockpit and outside included). This confirms the PLR's comment, "in cockpit only while player-controlled".

#### 5.1.6 The driver's arms (`ARMS`)

- The arms are **not** turned with the steering wheel. At the loading, the engine takes at most the first two children of the instance `ARMS` and looks on each for a keyframe animation named **`CATSTEER`** (`sub_590CB0`).
- At each frame (same 400 m gate):
  - if the car **is the watched car**, `ARMS` is shown and each `CATSTEER` animation found is placed at the time **t = s + 1 − 0.025 = s + 0.975**. This time is in units of the animation: t ∈ [−0.025; 1.975]. It is bounded at the top by the duration of the animation, not at the bottom. The pose is interpolated between the two keyframes that frame it (`sub_5ECAC0`). At the reset of the car, t = 1.0;
  - **otherwise, `ARMS` is hidden.**
- The arms are therefore visible **only on the watched car**, whatever the view (cockpit, TV cockpit or outside) and whatever the driver. If the model has no `CATSTEER` animation, the arms stay still.

#### 5.1.7 Points of comparison for the port

- `ARMS` is not turned as a block with the steering wheel: the game plays the animation `CATSTEER` at the time s + 0.975 and hides `ARMS` on any car that is not watched. (No installed car has an instance `ARMS`.)
- The value `s` of an AI is its raw steering wheel command, neither the angle of the wheels nor a smoothed value.
- The scale is `R`, the value of the local player's controller, for all the cars. No key of the HDV, of the VEH or of the cockpit changes it. The cockpit info gives only the axis.

### 5.2 Detail and textures

#### 5.2.1 Keys

| PLR key | Range, default | Role |
|---|---|---|
| Player Detail | 0 to 3, default computed at the start | GEN level and textures of the "player" car; also animates the suspension of the watched car (§5.2.5) |
| Player Texture Override | −1 to 3, default −1 | if ≥ 0, replaces Player Detail for the textures only |
| Opponent Detail | 0 to 3 | GEN level and textures of the other cars |
| Opponent Texture Override | −1 to 3, default −1 | if ≥ 0, replaces Opponent Detail for the textures only |
| Texture Detail | global | **does not apply to the cars**: replaced during the loading of each car, restored afterwards |

#### 5.2.2 Who is "player"

The choice is made **only once, at the loading of the car** (`sub_47FF90`, which calls `sub_58C300` then `sub_590CB0`). It depends on the control type of the car **at that moment**:

- **GEN** (`sub_58C300`): type 0 (local player) or 3 (replay) → Player Detail and "high" dashboard (`<DASHHIGH>`). Any other type (AI, remote) → Opponent Detail and "low" dashboard (`<DASHLOW>`).
- **Textures** (`sub_590CB0`): type 0 → player settings. Any other type, **replay included** → opponent settings.

"Player" therefore means the local player's car only. The watched car is **not** treated as a player car.

#### 5.2.3 GEN level

Level `L` = Player Detail or Opponent Detail: 0 → `<LOW>`, 1 → `<MED>`, 2 → `<HIGH>`, 3 → `<MAX>`.

The car's GEN is first rewritten into a temporary scene file, which the engine then loads. During this rewriting, each token between angle brackets is handled so:

- a level token equal to `L` is removed and the line goes on;
- a different level token is replaced by `//`, which comments out the end of the line. A line is kept only if all its level tokens are `L`. The levels do not accumulate: `<HIGH>` does not include `<MED>`;
- `<DASHHIGH>` is kept for a player or replay car, `<DASHLOW>` for the others; the other one is commented out;
- in the game, `<SPIN>` is commented out and `<NOTSPIN>` is kept (it is the reverse in the showroom);
- `<ID>` becomes the slot number on 3 digits; `<VEHDIR>` and `<TEAMDIR>` become the folders. The other tokens are looked up in the car's upgrades.

#### 5.2.4 Reduction of the textures

During the loading of the car's scene, the engine sets a global reduction `n`:

- **player car** (type 0): n = 3 − P, with P = Player Texture Override if it is ≥ 0, otherwise Player Detail;
- **other car**: n = 3 − O, with O = Opponent Texture Override if it is ≥ 0, otherwise Opponent Detail.

Each texture created during this loading (`sub_5D0FD0` → `sub_5D0A40`) follows these rules:

1. If it exceeds the maximum size of the hardware, it is first divided by 2 until it fits. In this case, **no** detail reduction is applied afterwards.
2. Otherwise, up to `n` times, as long as width > 16, height > 16 and number of mip levels > 1: width and height are divided by 2 and the finest mip level is removed. This amounts to skipping the first `n` mips.
3. The textures marked "without reduction" are not touched.

Final size of a texture W × H: W / 2ᵏ × H / 2ᵏ, with k = min(n; number of divisions possible before reaching 16 px or a single mip). In short: level 3 → full resolution, 2 → ½, 1 → ¼, 0 → ⅛, with a floor of 16 px. At the end of the loading of the car, the global reduction goes back to 3 − Texture Detail.

#### 5.2.5 The watched car is not reloaded

"View Next Vehicle", "View Previous Vehicle" and "View Original Vehicle" (`sub_43B830`, `sub_43B870`, `sub_43B8C0`) change only the focus. On a change of focus, `sub_43B4C0` does this:

- it sets the old watched car back to mode 0 and puts the new one into the camera's mode;
- it reloads the list of the onboard cameras of the new car (`sub_436620`);
- it computes again the set of the active cars and their LOD multiplier.

**There is no reloading of the GEN or of the textures.** A watched AI, even in cockpit, keeps the GEN level and the opponent textures of its loading, with the dashboard `<DASHLOW>`. The player's car put under AI keeps its player settings. The game never loads a car at the player's detail because it is watched.

What the watched car alone has:

- the camera's view mode: inside `COCKPIT` in mode 1, visibility settings of the TV cockpit in mode 2;
- the arms `ARMS` and their animation (§5.1.6);
- the update of the instruments (§5.3);
- the animation of the suspension (deformation of `SUSPENSION` according to the wheels, `sub_58BF10`), which takes place only if it is less than 50 m from the camera **and** if Player Detail ≥ 1. Player Detail therefore serves here the watched car, whoever its driver. During the playback of a replay, all the cars less than 50 m away are animated so. The animated wheels depend on the mode: all four in mode 0; the two front ones in cockpit; in TV cockpit, all four if "Shadows In TV Cockpit" is on, otherwise the two front ones;
- an LOD multiplier forced to 1.0. The other parked cars (less than 2 m from their garage) take that of "Garage Detail" (`sub_59FA10`);
- the HUD, and the distance reference for "Max Visible Vehicles".

The only (re)loadings of cars take place on entering a session or at the arrival of a vehicle. In multiplayer, a car can first be shown as a provisional box (`SLOT%03d` with 4 tyres); it is loaded for good on the return to the monitor (`sub_4BC7C0` → `sub_481640`). This loading does not depend on the camera.

### 5.3 Cockpits of the opponents ("Load Opponent Cockpits")

- Boolean, default 1. It is read **at the loading** of each car (`sub_590CB0`). Changing the option during a session does nothing before the next loading.
- The cockpit's instruments are connected to the model (`sub_590A50` → `sub_566E00`) **only if** the option is 1 **or** if the car is the local player's car (`sub_47FC20`). These instruments are:
  - the needles of the 7 dials (Speedometer, Tachometer, WaterTemp, OilTemp, OilPressure, FuelPressure, FuelLevel);
  - the digit displays: gear, speed, place, laps, LCD, aids;
  - the rev LEDs `RPMLED00` to `RPMLED31`;
  - the environment maps `CMAPS.MAS`.
- The instance `COCKPIT`, the steering wheel and the arms are **loaded in every case**, since they come from the GEN (at the opponent level, with `<DASHLOW>`). **The cockpit of an AI is therefore visible when it is watched in cockpit view, even if the option is 0.**
- At each frame, the instruments are updated only for the **watched car** (`sub_497010` → `sub_5687C0`), with its own data according to its control type: the player's physics for type 0, state of the car for the types 1 and 2, replay for type 3. Each dial is updated only if it was connected at the loading.
- With the option at 1, a watched AI in cockpit therefore has needles, an LCD and LEDs that work, with its own data. With the option at 0, the cockpit is inert: the faces are never redrawn and show the file's picture as it was loaded, without a needle, and the engine draws neither digits nor LEDs (Corrected on 22 November 2026: this said "the needles stay in the model's pose"; `spec_aiguilles.md` §1.3).

### 5.4 Uncertainties

1. **Direction of rotation of the steering wheel.** The magnitude is certain: |θ| = |s|·R/2 around the axis `A`. The visible direction depends on the engine's matrix conventions (rotation around −A, matrix applied by rows). Assumption: s > 0 (steering to the right) turns the top of the steering wheel to the right, seen from the driver. Medium confidence: **to be checked by eye** on a car in a right-hand corner.
2. **Source of `s` in a replay** (type 3). Probably the recorded steering, decoded by the same function as the network (`sub_480F30`), which writes directly the shown value bounded to ±1. Medium confidence. The types 0, 1 and 2 are certain.
3. **Names of the modes 1 and 2.** Mode 1 shows `COCKPIT` and only the front wheels; mode 2 depends on "Shadows In TV Cockpit". These two facts give mode 1 = cockpit and mode 2 = TV cockpit, with a strong confidence. The exact link between each camera and its mode is a matter for the sections 1 to 4.
4. **The 400 m gate.** It is also skipped when the current camera context is not the main one (`dword_74EF54` ≠ `dword_74EF64`). The exact meaning of this context was not identified; a mirror or another view is probable.
5. **Exact rendering with "Load Opponent Cockpits" = 0.** It is known that the needles and the displays are neither updated nor drawn. The rendering shown is that of the model's default textures, the faces without a needle (`spec_aiguilles.md` §1.3, Corrected on 22 November 2026). Fairly strong confidence.
6. **Texture cache.** If two cars use the same texture file, the resolution of the first loaded may serve both. Not checked.
7. **Player's car loaded under AI** (for example with the PLR key "AI Controls Driver"). It would be loaded with the opponent settings, since the choice depends on the control type at the loading. Assumption not checked.
8. **Common function of the "View" commands.** `sub_43B800` could not be decompiled: the IDA copy became unreadable at the end of the session. Its role (setting the focus on the given slot) is deduced from its three callers and from the reaction of `sub_43B4C0`. Strong confidence.


---

## 6. Checks made on the files and port choices (outside the exe)

- **Orientation convention of the track cameras, checked on the AIW** (12 November): positions negated, direction d = (−cos p·sin h; sin p; cos p·cos h) for `Orientation=(p, h, r)`. For each camera of Barcelona_GP and of Brianza_JR, the waypoints less than 250 m away in a cone of 12° around d were counted: the 3 StaticCams of Barcelona see 47 / 17 / 18 of them with this convention, 0 with the other sign of d_z. The `Orientation` of the TrackingCams are only starting orientations (no check possible).
- **Heading of the `OrientationOffset` of the LocalCams**: the camera has the heading of the track cameras' frame, its forward axis is the front of the car; a positive heading therefore turns towards +x of the car (its left). Visual check: ONBOARD006 of the AE86 (rear left fender, heading +0.22) sees the track with a vanishing point shifted by ~175 px towards the right of the picture out of 1,055 px, which is what a heading of 12.6° to the left gives with a vertical field of 50.11°.
- **Buttons of the monitor**: the only addition of the port to the interface (`UI.OSC` has none). Five buttons, one per command (Driving, Onboard, Swingman, Spectator, Tracking), which call exactly the command of §1.
- **Full-resolution livery of the watched car**: request of the user, **contrary to the game** (§5.2.5: no reloading on a change of focus). The port uploads the generic maps of the watched car at the size of the file and frees them on a change of car.
- **Not ported** (state of 12 November; on 16 November: director, look back at the monitor and 400 m gate ported, `CATSTEER` without content, see §7). The global factor of the far plane (`flt_9D5C34`) is taken as 1.

---

## Uncertainties

1. **Negation of the coordinates of the track cameras.** The code indicates it (all the distances are sums "file + world"), and the heights on Barcelona confirm it. High confidence.
2. **Aimed point and selection point = reference position of the car**, the one passed to `sub_588BB0`, identical to the vehicle's position. It is not CameraTarget. The possible gap between the physical origin (aiming of the track cameras) and the graphic origin (base of the LocalCams) is not measured. Medium to high confidence. **Resolved on 18 November 2026 (§8.2)**: both read the origin of the vehicle's graphic object (vehicle + 0xAB4), posed at the frame's clock.
3. **Direction of the swingman's adjustments** (Up = more negative pitch, Left = positive heading, Zoom In = radius that decreases). It is deduced from two constant bytes worth 0 and 1; the visual direction depends on the angle convention. Medium confidence.
4. **Swingman Reset = (−0.2; 0; 0)**: the object aimed at by the call is deduced as being the swingman. Medium to high confidence.
5. **dt_r and dt_s.** They are two globals that are only read here. Their nature (real time against simulated time) is assumed. If dt_s were not in seconds, the amplitude of the shake (§3.5) would change. With the formula as it is, it is tiny: about 1.4·10⁻⁴ rad at 60 frames/s. Medium confidence on the visible effect. **Resolved on 18 November 2026 (§8.3)**: dt_r is the real time of the frame, dt_s its game time (in seconds), written by `sub_48F620`.
6. **`Trackside1First`** is absent from all the installed files, hence the mode CYCLE. If a mod defines it, the fixed group 1 is obtained. The effect of CYCLE is visible only with `Groups` ≥ 2, which do not exist in the installed tracks.
7. **Driving from a track camera**: the camera advances by one notch (cockpit → TV cockpit) instead of taking back. It is a direct reading of the code, of medium to high confidence, to be checked in the game.
8. **Spectator "next" from a StaticCam**: the rank of the StaticCam is used as the rank of the TrackingCam. If this rank exceeds the number of TrackingCams, the exe reads outside the list. The port must bound the index.
9. **Return to the swingman after the pit lane** (`sub_439DB0`, called by `sub_482890`): the assumed trigger is the exit of the lane.
10. **Press or hold.** The camera choice commands act once per press; the swingman's adjustments and the Cam commands are multiplied by dt and assumed held.
11. **Constants of the free view** (mouse, Cam accelerations) and **global factor** `flt_9D5C34` (far plane, LOD): not resolved, because initialised at run time.
12. **PLR variables of the HUD and of the mirror** (`byte_7548E4` = Any Camera HUD, `byte_75501C` = Allow HUD in cockpit, `byte_75450C` = Allow Rearview In Swingman): probable mapping.
13. **Internal types 5 to 8 of the vehicle set** and **automatic director**: not detailed.

## 7. What remained on 16 November 2026 (work item 12 of the inventory; copy `p2_2`)

**H**: read directly; **M**: deduced with a good confidence. The `sub_…` are only landmarks.

### 7.1 The "imposed view" at the start of the service (`sub_562CA0`, `sub_563220`, `sub_563750`, `sub_439D70`) — H

- At the start of the service of a car (`sub_562CA0`), if it is the local player's car, if its flag "service view
  requested" (+2072 of the stop) is not set yet and if `dword_752D58` is 0 (the player drives: without `No AI
  Control`, `spec_stands` §8.13), the flag is set and the camera manager (`unk_74EF48`) receives a call with
  0x13 if the pits are on the left (`LeftHandedPits` computed again from the stall, `sub_41BDD0`), otherwise 0x12.
- **This call does nothing.** Its target (0x5F5F80) is an empty function of one argument (`retn 4`): the body of the method
  was removed from 1.255 and the linker merged it with other empty functions (IDA names it `pfnAPC`). Neither the
  mode, nor the previous mode, nor the latch is set.
- **What these modes would have chosen.** `sub_439840`: mode 18 (0x12) takes the internal camera of type 7 of the vehicle's
  camera set, mode 19 (0x13) the one of type 8 (`sub_437CE0`: offsets of the free view at zero, camera
  reactivated, display mode 0, no mirror). These cameras are made by the code at the loading of the list
  (`loc_433C90`): type 5 `2SEATER`, 6 `3SEATER`, 7 `LEFT_OF_PITS`, 8 `RIGHT_OF_PITS`. The last two: `Fov` (60, 45),
  `ClipPlanes` (0.2, 500), `LODMultiplier` 1, `OrientationRate` (2.0; 0.4; 2.0), `PositionOffset` zero, `Radius` 5
  (`RadiusLimits` (0, 10)), `OrientationOffset` (−0.542549; 0.558251; 0.009575) for `LEFT_OF_PITS` and (−0.578722;
  −0.569233; −0.007931) for `RIGHT_OF_PITS`: a camera that turns around the car at 5 m, looking down by 31° and
  turned by 32° to one side or the other. No command leads to them and the call of the service is empty: they are never
  seen in 1.255.
- **The end**: 2 s before the end of the service (`sub_563220`) or outside state 3 (`sub_563750`), if the flag is set, it
  falls and `sub_439D70`: if the current mode is 16 to 19, the previous mode (never set, see above); the black
  bands of the instant replay aim at 0 in 0.5 s (`sub_437960`, already open while driving: nothing); the byte +36 of the
  manager (the latch that suspends the director) falls back to 0.
- **For the port**: nothing to do; the view does not change at the service, as in the game.

### 7.2 The automatic director (`sub_43C210`, `sub_435FA0`, armed by `[AUTOLAUNCH]`) — H

- **What it does** (at each frame of the manager, instead of the camera commands, as long as it is armed and the
  latch +36 is at 0): a countdown on the game time of the frame (in replay playback |the step|); at 0 or below, a
  group at random `rand() % 4`: 0 Driving Cameras (mode 11), 1 Swingman (14), 2 Onboard (15), 3 Tracking (10); the
  group's command is made, then **a second time** if the group's mode is not the current mode (`sub_435F10`:
  11 nose, 12 cockpit, 13 TV cockpit, 15 onboard, 14 the rest of the vehicle, and for the track cameras the mode of their
  group, 1, 2, 4, 8 or 9, never 10); one time in three (`rand() % 3 == 0`) the watched car goes to the next one
  (View Next Vehicle, `sub_43B830`); then the countdown restarts. It reactivates the view and resets the offsets of the free view.
- **The arming** (`sub_435FA0`): bounds lo and hi (lo at least 0; hi ≤ lo or ≤ 0: lo + 5), countdown = lo + `rand()` %
  (hi − lo). Armed only by the mode **`[AUTOLAUNCH]` of `Config.ini`** (`config.cpp`: `Mode=` among a first name,
  `QuickRace`, `Replay`, `MultiServer`, `MultiClient`, `Movie`; `LaunchTime`, `VCRCycle`, `VCRFile`, `IPAddress`): at the
  main menu, after `LaunchTime` seconds without the mouse or the keyboard moving (`sub_5BCE00`), the mode
  `QuickRace` (1) launches a quick race **without a car of the local player** (`sub_5BCC50`: `dword_756A54` = 1, which
  `sub_45F660` translates into `byte_73476D` = 0, all the cars to the AI; game mode 2, the monitor's page), and on entering the session the director is armed
  between **1 and 15 s** (`sub_5BCD10`); `Movie` (5) opens `DEMO_PAGE`; the slightest gesture brings back to the main menu and
  disarms (`sub_5BCF50`). No installed `Config.ini` has a block `[AUTOLAUNCH]`.
- **For the port**: the director is ported (`camera.c`, applied by `race.c`), with the game's draw
  (`gamerand.h`); the test word `director` arms it like `QuickRace` (1 to 15 s). The kiosk mode `[AUTOLAUNCH]` itself
  is ported since 16 November 2026 (evening), with its session without the player's car (`spec_petits_systemes` §9, manual, "Small systems of the game").

### 7.3 The look back at the monitor — H

`sub_4390B0` (the update of the vehicle's camera set, called at each frame by the manager whatever the
page) reads the commands Rear Look, and Look Left with Look Right when `Alternate Rearlook Activation` allows it; the internal
types 5 and 6 ignore it. The look back therefore also holds for the watched car at the monitor.

### 7.4 The 400 m gate and `CATSTEER` — H

- `sub_58D890`, each frame and each car: the animated part (steering wheel, arms, suspension, `spec_circuits` §11.4) is
  done only if the car is less than 400 m from the camera on the ground (x and z), or outside the main view; otherwise these
  instances keep their last pose.
- `CATSTEER`: at the loading, the animation of this name is looked for on the **first two meshes** of the instance `ARMS`
  (its list of meshes, `sub_5ECC90`), a keyframe animation of the engine (`sub_5ECAC0`: duration, keys of 32 bytes,
  position and quaternion per bone). No installed GEN has an instance `ARMS` (0 out of 642 cars), no file contains
  `CATSTEER` nor any `.ANM`: nothing in the installation can exercise it. The port keeps the visibility rule of `ARMS`
  (watched car only); the animation has no content to port.

### 7.5 `Forced Driving View` — H (§1.10)

Setting of the multiplayer server, checked at each frame when one's own car is watched online (`sub_43C3C0`): 0 free;
1 cockpit, TV cockpit, nose; 2 cockpit, nose; 3 cockpit; 4 track cameras only; a forbidden view is replaced
by the constrained starting view, with the message "Forced Driving View: …". In single player it does not apply; the port has
no multiplayer.

## 8. The camera tick in the frame and the pose it reads (18 November 2026, copy `p2_2`)

**H**: read directly; **M**: deduced with a good confidence. The `sub_…` are only landmarks. Raw outputs
`p2_2/jit1.txt` to `jit9.txt` (not copied here).

### 8.1 Once per frame, after the steps and the pose of the vehicles — H

- `sub_463F90` (the game loop) does in order, at each frame: the catch-up of the steps (`sub_4625A0`, steps of 1/360 s
  and general pass at 40 Hz, `spec_perf` §2.3); then `sub_4420A0` with the game clock of the frame (`dbl_9D5C80`, or
  the replay's clock `dbl_752530` when a replay plays), which poses each vehicle at this clock (`sub_5A6500`,
  `spec_perf` §6); then the **camera tick** `sub_43C7B0`, **only once**; then the effects (`sub_49FC90`); then the
  rendering of the scene (`sub_497160`), or, when the screen shows the interface (`byte_AB8ADC`, the monitor), the instruments of
  the watched car (`sub_497010`). The camera tick takes place in both cases (in the car and at the monitor).
- No camera moves in the steps: `sub_4625A0` calls nothing of the camera manager.

### 8.2 The pose that the cameras read: the one that is drawn — H

- `sub_5A6500` works on the vehicle + 4; the vehicle's graphic object is at + 0xAB0 from there, that is **vehicle + 0xAB4**.
  `sub_588BB0` fills it at each frame with the pose carried to the frame's clock: the three angles (+0x14), the matrix
  (+0x20), the origin (+0x54), and a base point (+0x08) = origin + matrix × an offset kept in the object (+0x48).
- **Track camera.** The choice (`sub_43B2B0` → `sub_4352B0`, §2) takes the position vehicle + 0xB08, that is
  the origin of this object. The aimed point (`sub_5882E0`, §3.2) is a method of this object, called on vehicle + 0xAB4:
  P is its origin, the lateral axis e comes from its matrix; the speed V is the vehicle's (+0x4C, the state of the last
  step; the carrying does not change the speed). The shake of the StaticCams (§3.5) also reads the origin of the object of each
  vehicle (+0xB08).
- **Cameras of the vehicle.** `sub_43A4C0` takes the base point and the angles through `sub_588980` (nosecam, swingman, onboard,
  internal types), `sub_5889C0` (TV cockpit) and `sub_58E2B0` (cockpit), all on vehicle + 0xAB4: the carried pose.
- **Consequence**: the camera and the drawn car take the same pose, at the same time (the frame's clock), in the
  same frame. A track camera that follows a car keeps it still or sliding gently in the picture, at any
  frame rate, and an attached camera does not move relative to the body. Resolves uncertainty 2: selection point and
  aimed point are the graphic origin, the same as the base of the LocalCams.

### 8.3 The two time steps — H (values), M (states of the replay)

- `sub_48F620` (end of frame, object `unk_9D5BF8`) writes at each frame: at + 0x78 (`dbl_9D5C70`) the measured **real time**
  of the frame, without a cap; at + 0x80 (`dbl_9D5C78`) the **game time** of the frame, 0 during a pause, otherwise the real time ×
  the time scale, 0.5 s at most; at + 0x88 (`dbl_9D5C80`) the game clock, their sum. Resolves uncertainty 5.
- **dt_r** = `dbl_9D5C70`. `sub_43A4C0` and `sub_43ACC0` pass the two steps to the update of the camera; that of the
  LocalCams (`sub_43D170`) uses only the first one for the smoothing of `OrientationRate` (§4.3): the vehicle's cameras
  are smoothed on the real time, during a pause as in accelerated time. The looks too (`spec_reglages` C §2.1).
- **dt_s** = `dbl_9D5C78`: the track camera (aimed point, path, zoom, shake). When a replay plays
  (`dword_7508EC` = 2), it is the absolute value of the replay's step (`sub_44B3A0`); for the aimed point only, this step
  is made negative in the states 2 to 5 of `dword_7525AC`, read as going backwards (M: the exact meaning of each state was not
  read; the port takes the sign of the change of the replay's time).

### 8.4 In a replay, the drawn car follows the replay's time at each frame — H (calls), M (role of the 40 Hz)

- When a replay plays, `sub_4420A0` calls `sub_5A6500` for each vehicle with the replay's clock. For a car
  being replayed (control type 3), it is `sub_44CFF0`: the replay's state interpolated at this clock (`sub_5C0520`, `spec_replay`
  §6.5, or `sub_5C0B30` outside the pair of samples) is set (`sub_480F30`) **at each frame**.
- The pose "only when the index ⌊40 t⌋ changes" of `spec_replay` §6.4 (`sub_44D1D0`, on the change of the time) is
  that of the state of the cars and of their effects (`sub_5A6500`, `sub_59B9E0`, `sub_58C270`), not that of the drawing.

### 8.5 In the port (18 November 2026)

- `race.c` `cameras_frame` (at the start of `race_offscreen_prepare`, once per frame, before the mirror, the vibration of the
  cockpit and the views): the followed car posed at the frame's clock (`follow_set`, the drawn pose), then the view
  moved by dt_s (the time of the steps since the previous tick plus the change of the advance of the drawn poses: the
  change of the drawn clock, 0.5 s at most) and by dt_r (the real time measured between two ticks; word `steps=N`:
  N/60 s). The steps only accumulate their time (`cameras_pending`); a replay gives the change of its time
  (`cameras_replay_pending`, backwards included).
- Before (until 18 November 2026): the port moved its cameras at each step of 1/60 s on the pose of the step, whereas the
  car was drawn at the frame's clock since `8081e3e`: between two steps the camera stayed still and the car
  advanced, then the camera caught up at once. At 1,000 frames/s, the car made a sawtooth of 3.5 px at 60 Hz
  in the picture of a distant track camera; at 145 frames/s, up to 83 px near the camera.
- `replay.c`: the views of the replayed cars follow each change of the replay's time (they waited for the index at
  40 Hz).
- The instant replay (in the car and at the monitor) advances once per frame by the frame's time (`rp_frame_time`), like
  the game's replay clock; it advanced at each step of 1/60 s (whole frame at 60 Hz beyond 60 frames/s).
- Measurements before/after and tool (`camlog`, `tools/camlog.py`): manual, "Cameras and car drawn at the same
  pose (the game's rule)".
