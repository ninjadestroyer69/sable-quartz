# Clean-room specification — Amount of work per frame: mirror, main loop, levels of detail (rFactor 1)

Source: `rFactor.exe` 1.255, private copy of the IDA database (`perf/rf.i64`, queries `perf/q.py`, raw outputs `perf/*.txt`). Decompilation and disassembly read for the behaviour only. The `sub_XXXXXX` and the addresses of variables are **landmarks**. Data consulted, without modification: `UserData/xfg/xfg.PLR`, `Config.ini`, `Brianza_JR.SCN`, `Barcelona_GP.SCN`, GEN of the AE86 and of the rTrainer. Written on 12 November 2026.

Neighbouring notes: `spec_tick.md` (world loop, AI at 40 Hz), `spec_cameras.md` (§1.10 HUD and mirror, §5.2 detail of the cars), `spec_reglages.md` part C §4.2 (factor Auto Detail Framerate), `PORTING.md` ("Mirror", "ShadowObject / Render / VisGroups").

---

## 0. What to remember

1. **The mirror is a complete scene view, rendered at each frame** when it is active. There is neither a frame skip nor a partial refresh. Its target is the texture `MIRROR.BMP`, and it is rendered **before** the main view of the same frame. What makes it cheaper than the main view: a fixed LOD multiplier of **0.5**, a short far plane (that of `View=rearview` of the SCN, 150 m on the stock tracks), **no shadow**, particles only if `Rearview Particles`, and above all **`Rearview Cull`** (1 by default). This key removes from the mirror any instance whose `VisGroups` contain bit 32. On Brianza_JR, this concerns 313 instances out of 530.
2. **The loop has neither a variable physics step nor a frequency key.** The game time of a frame is the real time elapsed × the time scale, **capped at 0.5 s**. The simulation catches up this time by steps of **1/360 s**, with 181 steps at most. At each step, the human player's car is integrated. One step out of nine (40 Hz) makes the AI pass of all the cars. A slow frame is therefore caught up **in full**, up to 0.5 s of game time. Beyond, the game time slows down. The keys "Physics Rate", "Sim Frame Rate" and "Delta Time" do not exist. There are only `Max Framerate` (limiter), `Delay Video Swap`, `VSync` (Config.ini) and `Auto Detail Framerate`.
3. **The number of cars drawn is capped at each frame.** The game keeps the N cars nearest to the watched car. N = `Max Visible Vehicles` (20 by default, from 6 to 105) when driving. With a track camera, N = min(105, Max + `Extra Visible Vehicles`). N is multiplied by the factor f of `Auto Detail Framerate` and never goes below 6. The same selection holds for all the views.
4. **The LOD is per mesh.** A mesh is drawn if LODIn·m < d ≤ LODOut·m. d is the distance from the camera to the centre of its bounding sphere, m the multiplier of the view. m is `LODMultiplier` of the camera × f for the main view, and 0.5 for the mirror. A frustum test (6 planes) and a rejection beyond the far plane are added. Nothing else reduces the work dynamically, except `Auto Detail Framerate`, which is 0 (disabled) in the test PLR.
5. **Main differences of the port** (Corrected on 22 November 2026: the port of 12 November 2026, kept as history; the manual's §14, item 3 **Performance**, gives what was ported from this note: the mirror redrawn at every frame with `Rearview Cull` and a field of about 126°, the "pace" reduction replaced by `Auto Detail Framerate`, the player at 360 Hz, six steps of 1/360 s per call of 1/60 s, the catching up up to 0.5 s per frame, `Max Visible Vehicles` applied, `select_visible` in `race.c`):
   - mirror redrawn one frame in three instead of every frame;
   - `Rearview Cull` not applied;
   - horizontal field of the mirror at 64° instead of about 126°; the port's culling frustum, however, already corresponds to 126°;
   - the port's own LOD reduction "pace", in place of the rule `Auto Detail Framerate`;
   - physics of the player at 600 Hz (60 Hz × 10 sub-steps) instead of 360 Hz;
   - catching up capped at 0.1 s instead of 0.5 s;
   - no cap `Max Visible Vehicles`, without effect as long as there are 20 cars or fewer.

---

## 1. Mirror

### 1.1 Keys of the PLR (section Graphic Options)

The PLR object is an array of keys. Each key keeps its value at +0x14, its default at +0x18, its minimum at +0x1C and its maximum at +0x20. For the integer and float keys, the value read is bounded to [min; max]. Addresses of the values given as landmarks.

| Key | Type, exe default, bounds | xfg value | Landmark |
|---|---|---|---|
| `Rearview` | integer 1, 0..3 (0 = off, 1 = centre and sides, 2 = centre, 3 = sides; split valid for the virtual mirrors only) | 1 | `dword_7544E8` |
| `Allow Rearview In Swingman` | boolean 0 | 0 | `byte_75450C` |
| `Virtual Rearview In Cockpit` | boolean 0 | 0 | `byte_754524` |
| `Rearview Width` | float 64, 0.25..179 (degrees) | 64 | `flt_75453C` |
| `Rearview Height` | float 14, 0.25..179 (degrees) | 14 | `flt_754560` |
| `Rearview Cull` | boolean 1 | 1 | `byte_754584` |
| `Mirror Adjustment Horizontal` / `Vertical` | float 0 | 0 / 0 | `flt_7545E4` / `flt_754608` |
| `Moving Rearview` | integer 3, 0..3 (bits: 1 position, 2 field, 4 ignore the head tracking) | 3 | `dword_7546BC` |
| `Rearview_Front_Clip` | float 0.5, 0..10000 (m) | 0.5 | `flt_7546E0` |
| `Rearview_Back_Clip` | float 0, 0..10000 (m) | 0 | `flt_754704` |
| `Rearview Particles` | boolean 0 (exe default), 1 in xfg | 1 | `byte_754728` |
| `Self In TV Rearview` | integer 0, 0..15 (bits: 1 rear wing and wheels, 2 body and suspensions, 4 cockpit, 8 steering wheel) | 0 | `byte_754740` |
| `Self In Cockpit Rearview` | same | 0 | `byte_754764` |

No key sets the resolution or the frequency of the mirror.

### 1.2 Creation (`sub_43A380`, called by the camera tick `sub_43C7B0` as long as it has not succeeded)

- The game looks for the loaded texture named `MIRROR.BMP`. It comes from the cockpit's materials. The port reads it in `cmaps.mas` at 1024 × 64; this size was not checked again here. As long as the texture does not exist, the creation is tried again at each frame.
- The scene view `REARVIEW` is taken only if the texture carries an internal flag (0x40), probably that of a render target. It is then looked for among the views of the SCN. On the stock tracks, `View=rearview` is a child of `View=mainview`. Without a `rearview` view in the SCN, there is no mirror.
- Settings set once (`sub_437F90`):
  - the render target is the texture `MIRROR.BMP`; the render window takes the size of the texture in pixels;
  - the vertical field is `Rearview Height` (the horizontal field is dealt with in §1.5);
  - the view is enabled if `Rearview` ≠ 0;
  - a pre-render function is attached (`sub_436F90`, §1.7);
  - **the LOD multiplier of the view is 0.5**. It is fixed: neither `Auto Detail Framerate` nor the camera changes it afterwards;
  - the particles follow `Rearview Particles`;
  - **the shadows are cut** in this view; another view flag, 0x400, is also cut, without its role having been identified;
  - clipping planes: see §1.6.
- Two 2D display objects are created for the virtual mirrors (§1.8).

### 1.3 When the mirror is active

- Change of the vehicle's camera (`sub_437CE0` → `sub_4342E0`):
  - nosecam, cockpit, TV cockpit: view active if `Rearview` ≠ 0;
  - swingman: view active only if `Allow Rearview In Swingman`. The view is then enabled even if `Rearview` is 0, but nothing displays it, since the virtual mirrors require `Rearview` ≠ 0;
  - onboard, internal cameras and track cameras: view disabled.
- At the disabling, the mirror's texture is cleared once (plain fill). Afterwards, the view is no longer rendered at all.
- Command "Toggle Mirror" (`sub_4390B0`):
  - in the cockpit without `Virtual Rearview In Cockpit`, `Rearview` switches between 0 and 1;
  - otherwise, it cycles 0 → 1 → 2 → 3 → 0;
  - the view is enabled or disabled at once.

### 1.4 Frequency and order of rendering

- The scene rendering (`sub_5EAF70`, called once per frame by `sub_497160`) walks the top-level views of the SCN. Each view (`sub_5EAB50`) renders its children **before** or **after** itself according to two flags.
- In nosecam, cockpit, TV cockpit and swingman, the game asks the main view to render its children **before** itself. The mirror therefore fills `MIRROR.BMP` just before the main view draws the cockpit that displays it. The mirror's picture has 0 frames of delay.
- **An active view is rendered at each frame, without exception.** The code has neither a counter, nor an alternation, nor a timer for the mirror. The only spaced-out updates of the engine are those of the reflection maps (their own timer) and of the static shadows (§3.6; Corrected on 22 November 2026: this cited §3.7, `Special FX`). They do not concern the mirror.

### 1.5 Resolution and field

- **Resolution**: that of the texture `MIRROR.BMP`, 1024 × 64 according to the port. No key of the PLR or of `Config.ini` changes it. `RenderTexSize` of `Config.ini` is not read by this exe.
- **Vertical field**: `Rearview Height` (14° by default). With `Moving Rearview` & 2, it is recomputed at each frame (§1.6).
- **Horizontal field**: the engine **deduces** it from the vertical field and the width / height ratio of the window. The value passed is ignored: a view keeps an imposed horizontal field only if it carries a flag that only the reflection maps set (`sub_5CBB10`). The horizontal field is therefore 2·atan(tan(vertical field / 2) × 1024 / 64), i.e. **≈ 126°** for 14°. The texture is a panoramic strip of the rear. The cockpit's meshes that use the material `MIRROR` (and the virtual mirrors) each display the part of it that their UVs designate.
- **Real role of `Rearview Width`**: it serves only the geometry of the mirror computed at the loading of the car (`sub_58E8D0`, §1.6). The horizontal field of the view does not depend on it. Strong certainty on the mechanism. The size 1024 × 64 comes from the port.

### 1.6 Position, orientation, clipping planes (`sub_58E350`, called at each frame by `sub_43A4C0`)

- At each frame, if the main view has a child, the game recomputes the position, the orientation and the field of the mirror, then applies them to that child view.
- **Base case** (outside the cockpit, or cockpit without a mirror normal, or `Moving Rearview` = 0):
  - viewpoint: `MirrorPos` of the cockpitinfo in the car's frame. Without `MirrorPos`, it is `Eyepoint` + (0; −0.09; −0.95);
  - looking backwards;
  - vertical field: `Rearview Height`.
- **Geometry of the mirror** (at the loading of the car, `sub_58E8D0`):
  - the game sets a mirror plane through `MirrorPos`, with a normal pointing towards the default eye;
  - on this plane, it looks for the left, right, top and bottom edges, so that, seen from the default eye, the mirror subtends `Rearview Width` in width and `Rearview Height` in height. The search is done by steps of min(width, height) × eye-mirror distance / (10π), with interpolation at the last step.
- **In the cockpit with `Moving Rearview` ≠ 0** and a mirror normal:
  - the current eye is computed: seat, head position, `Mirror Adjustment Horizontal` / `Vertical`, and head movements unless `Moving Rearview` & 4;
  - the viewpoint is the image of this eye by reflection on the mirror plane;
  - bit 1: the mirror's camera takes this reflected position;
  - bit 2: the orientation aims at the mirror from this point. The vertical field becomes the angle under which the reflected point sees the bottom and the top of the mirror. The horizontal field computed in the same way is still replaced by the deduction of §1.5.
- **Clipping planes**:
  - at the start, those of `View=rearview` of the SCN (Brianza_JR: 0.5 and 150 m; Barcelona: 0.05 and 150 m);
  - if `Rearview_Front_Clip` > 0, it replaces the near plane (0.5 by default);
  - if `Rearview_Back_Clip` > 0, it replaces the far plane (0 by default, so the SCN stays);
  - the factor `Auto Detail Framerate` does not touch these planes.

### 1.7 What the mirror draws

The mirror goes through the same scene walk as the main view. There is no reduced list of the mirror's own. For each instance and each mesh:

1. **Visibility groups** (`sub_5D28C0`): an instance is walked only if all the bits of its `VisGroups` are present in the run mask. This mask is "all the bits" at the start. Day and night switch the bits 512 and 1024, and the mirror switches bit 32:
   - pre-render function of the mirror (`sub_436F90`): if `Rearview Cull` is 1, bit 32 is **removed** from the mask;
   - pre-render function of the main view (`sub_436D90`): bit 32 is **put back**;
   - effect: with `Rearview Cull` = 1, any instance whose `VisGroups` contain 32 disappears from the mirror, with its children;
   - Brianza_JR: 313 instances out of 530 carry bit 32 (values 32, 34, 36, 38, 100, 102, 225, 228, 230, 292); Barcelona: 5 out of 241. The detail per track therefore depends on the creator. The bits 1 to 16 belong to `Track Detail` and are decided **at the loading** (§3.4).
2. **View culling and LOD per mesh** (`sub_5DAE60`): rejection if the mesh's sphere is outside the bounding sphere of the frustum or entirely beyond the far plane; LOD with m = 0.5 (§3.2); then test of the frustum's planes.
3. **Cars**:
   - they are exactly those that the selection of §3.1 left visible for this frame; the selection is common to both views;
   - each mesh of a car goes through the LOD of the GEN with m = 0.5. Examples: the AE86 bodywork (LODOut 100 m) disappears from the mirror beyond 50 m; a rTrainer body `<MAX>` from 0 to 10 m covers 0 to 5 m in the mirror.
4. **Its own car** (pre-render function of the mirror, then put back in order by that of the main view), according to the display mode of the watched car:
   - **cockpit**, with `Self In Cockpit Rearview`:
     - bit 2: body and four wheels visible; otherwise, they are hidden;
     - bit 4: cockpit visible; otherwise, it is hidden;
     - with 0 (default), the mirror shows neither the body, nor the wheels, nor the cockpit of its own car;
   - **swingman with the mirror allowed**, with `Self In TV Rearview`: bit 2 for the body and the wheels, bit 4 for the cockpit;
   - **TV cockpit**: body, cockpit, wheels and three ancillary pieces are always hidden in the mirror;
   - **nosecam**: nothing is changed;
   - bit 1 (rear wing and wheels) of both keys is applied by the car's display setting (`sub_58D060`, cockpit and TV cockpit), so in both views. Bit 8 (steering wheel) was not found on this path.
5. **Shadows**: never in the mirror (view flag cut). The shadow maps are computed only during the rendering of the main view.
6. **Particles**: according to `Rearview Particles`. The view flag is set or cut; the test itself was not followed to the end.
7. **Sky**: `skyboxi` is an instance of the SCN, walked like the others. A particular handling of the sky in the mirror was not seen.

### 1.8 Virtual mirrors (`sub_43A1F0`, `sub_4380A0`)

- Two 2D display objects are created from the same texture: centre, and sides. The choice of the vertices drawn depends on `Rearview`: 1 = the 18 vertices (centre and sides), 2 = the 6 of the centre, 3 = the 12 of the sides.
- They are drawn over the picture if all these conditions are met:
  - the current view is a vehicle camera set;
  - the mode is nosecam or TV cockpit, or swingman with `Allow Rearview In Swingman`, or cockpit with `Virtual Rearview In Cockpit`;
  - `Rearview` ≠ 0;
  - one is not looking back;
  - the mirror has been created.
- **Consequence for the work**: in nosecam and TV cockpit, the game also renders the mirror's view at each frame, for these virtual mirrors.

### 1.9 In the port

(Corrected on 22 November 2026: the port of 12 November 2026. Since, the mirror is redrawn at every frame, `Rearview Cull` removes bit 32 from the mirror's mask, the horizontal field is deduced from the target's ratio, about 126°, and the "pace" factor is gone (manual §14, item 3 **Performance**). Kept as history.)

- `race.c` `draw_mirror` + `track_set_mirror_lens` + `cockpit_mirror`:
  - **faithful**:
    - target 1024 × 64;
    - viewpoint `MirrorPos` (or `Eyepoint` + (0; −0.09; −0.95)) and looking backwards;
    - near and far planes (`Rearview_Front_Clip` / `Back_Clip`, otherwise the SCN);
    - LOD × 0.5, equivalent to the factor 4 on the squared distances;
    - no shadow;
    - its own car absent, as with `Self In Cockpit Rearview` = 0;
    - rendered before the main view;
  - **differences**:
    - **one frame in three** (`phase++ % 3`) instead of every frame: it is a port choice;
    - **`Rearview Cull` not applied**: the port draws in the mirror the instances of bit 32, i.e. 313 out of 530 on Brianza_JR, which should be removed from it. The doubt "meaning doubtful" of PORTING is resolved: 1 removes bit 32 from the mask during the mirror;
    - **field**: the port projects 64° × 14°, whereas the game gives about 126° × 14°. The port's culling frustum (`frustum_build`, ratio of the target) already corresponds to about 126°. The port therefore submits as many objects as the game, but displays a part of them outside the picture;
    - the port's "pace" factor also applies to the mirror (`track_lod_bias`, far plane ÷ √pace), whereas in the game, nothing changes the mirror's LOD;
    - `Moving Rearview` and `Mirror Adjustment` are not applied; `Self In …` is read only for the value 0;
    - the mirror exists only in the cockpit, whereas the game also renders it in nosecam and in TV cockpit (virtual mirrors) and in swingman if it is allowed. The port has less work here than the game.

---

## 2. Main loop

### 2.1 Order of a frame (`sub_463F90`)

1. Inputs, network, interface, sounds (several calls).
2. **Simulation**: catching up the clock (`sub_4625A0`, §2.3).
2 bis. Pose of each vehicle at the frame's clock (`sub_4420A0`, §6).
3. Camera tick (`sub_43C7B0`): choice of the view, creation of the mirror, pose of the cameras (including the mirror's, §1.6). Once per frame, on the pose
   drawn (§8).
4. Special effects (`sub_49FC90`).
5. `sub_497160`:
   - selection of the visible cars (§3.1) and update of the instruments of the watched car (`sub_497010`);
   - **rendering of the whole scene** (`sub_5EAF70`): all the active views, the mirror included, each once.
6. 2D overlays: virtual mirrors, HUD (`sub_4BAE20`).
7. **End of the frame** (`sub_48F620`):
   - limiter `Max Framerate` then presentation (`sub_48F070`);
   - **measurement of the time elapsed** since the previous measurement, which gives the time step of the next frame;
   - update of the factor `Auto Detail Framerate` (§2.5; Corrected on 22 November 2026: this cited §2.6, "What does not exist").
8. Sky and lighting (`sub_5C3C80`), sounds, network.

The dedicated server (flag `byte_AB8ADC`, probable meaning) skips the rendering, the limiter and the detail factor.

### 2.2 Time step of a frame

- Real Δt = time measured between two ends of a frame (the engine's high-resolution clock). This time includes the limiter and the presentation.
- Time scale (`sub_48E3B0`): 1 normally, 30 (acceleration) or 0.12 (slow motion).
- Game time added to the simulation clock:
  - in pause: 0;
  - scale 1: real Δt, through `sub_522050` (synchronisation, not studied);
  - other scale: real Δt × scale;
  - **in both cases, capped at 0.5 s per frame.**
- Beyond 0.5 s per frame (less than 2 fps), the game time falls behind the real time: the game slows down. Below, it follows the real time, whatever the cost of the catching up.

### 2.3 Catching up (`sub_4625A0`, see also `spec_tick.md` §2.1)

- Fixed step: **1/360 s**. The target step is the integer part of (game clock × 360).
- If the step counter is more than **181** steps behind, it is moved at once to "target − 181". The skipped steps are not simulated. In practice, this happens only after a jump of the clock, since the time per frame is already capped at 0.5 s, i.e. 180 steps.
- For each step:
  - step not a multiple of 9: if the player is human, **his car alone** is integrated up to the instant of the step (`sub_5A7520` → physics of the player `sub_581500`). The integrator of this function has an internal refinement mechanism (half-steps, reduction of the step) that was not detailed;
  - step a multiple of 9 (**40 Hz**): general pass (waypoint tracking, sorting, AI controller, physics of all the objects, contacts), as in `spec_tick.md`;
  - periodic tasks counted in steps: every 4 steps (90 Hz) if the player is human, otherwise every 9 steps for an AI that drives the player's car, call `sub_460E80` (telemetry to the extensions, or plugins); every 45 steps (8 Hz), `CrashRecovery` and AI brake temperatures; every 180 steps, extensions; every 360 steps (1 Hz), AI grip.
- **There is no cap on the work per frame other than the 181 steps.** A frame of 100 ms makes 36 player steps and 4 general passes. The game accepts the spiral up to 0.5 s per frame.
- After the catching up, the gap between the rendering clock and the simulation clock (+ Δt / 4, bounded to [0; 0.036 s]) is averaged over 4 frames (`dbl_756C68`). Only the force feedback thread reads it (`sub_4AD200`). It is not an interpolation of the rendering.
- The rendering reads the current positions of the cars. An interpolation of the AI cars between their 40 Hz steps was not looked for in this study.

### 2.4 Limiter and presentation (`sub_48F070`)

- `Max Framerate` (integer, default 0, xfg value 0):
  - 0: no limit;
  - F > 0: if less than 1/F s has elapsed since the exit from the previous limiter, the game sleeps (1/F − elapsed) in whole milliseconds, 1,000 ms at most;
  - F < 0 ("alternate timing"): busy waiting, with sleeps of 0 ms in a loop, up to 1/|F| s, 1 s at most.
- Then presentation of the frame. `Delay Video Swap` (boolean 0) adds a presentation flag: do not wait for a busy card. `VSync` comes from `Config.ini` (0 in the test file).
- `Active Sleep Time` (−1: disabled) and `Inactive Sleep Time` (25 ms) sleep in the message loop, respectively when the game is in the foreground and when it is not.

### 2.5 `Auto Detail Framerate`: global factor f (`sub_48F190`, once per frame)

Behaviour already described in `spec_reglages.md` C §4.2 and checked again here:

- The game keeps the last 4 frame durations and takes the mean of the two medians, M.
- Target: r = F × M, with F the value of the key, in frames per second.
  - If r ≤ 1 (rate above the threshold), target = 1.
  - Otherwise, target = max(0.5; 1 / r).
- Approach of f towards the target:
  - upwards: f += M × (|gap| + 0.01) × 0.2, without exceeding the target;
  - downwards: only if |gap| > 0.05, then f −= M × (|gap| + 0.01), without going below the target.
- **With F = 0, f = 1 permanently.** It is the case of the test PLR.
- What f multiplies: the number of visible cars (§3.1), the far plane and the `LODMultiplier` of the main view (vehicle cameras `sub_43A4C0`, track cameras `sub_43ACC0`). **f touches neither the mirror, nor the textures, nor the shadows.**

### 2.6 What does not exist

No string of the exe corresponds to "Physics Rate", "Sim Frame Rate", "Delta Time", "Time Step" nor to a maximum number of steps. The rates (360 Hz, 40 Hz, cap of 181 steps, cap of 0.5 s) are constants of the code.

### 2.7 In the port (`main.c`, `physics.c`, `ai.c`)

(Corrected on 22 November 2026: the port of 12 November 2026. Since, the player is integrated at 360 Hz, six steps of 1/360 s per call of 1/60 s (`spec_pc_entrees.md` §16.5), the catching up goes up to 0.5 s per frame, `Max Framerate` is applied, and `Auto Detail Framerate` replaces the "pace" reduction (`track.c` `track_detail_factor`; manual §14, item 3 **Performance**). Kept as history.)

- **Faithful**: AI at 40 Hz (`AI_TICK` 0.025 s, `ai.c`).
- **Differences**:
  - **physics of the player**: 60 steps of 1/60 s per second, each in 10 sub-steps (`SUBSTEPS`), i.e. **600 Hz**. The game integrates the player at 360 Hz. The port therefore does 1.67 times the game's physics work for the player, and at another rate;
  - **cap of the catching up**: 0.1 s per frame (6 steps of 1/60) instead of 0.5 s (180 steps of 1/360). Beyond 0.1 s per frame, the port already slows down the game time, which the game does only beyond 0.5 s;
  - **the time step** is measured at the start of the loop, and not after the presentation. The effect is comparable;
  - **no limiter `Max Framerate`** (without effect with 0); `Auto Detail Framerate` is present in the menu but has no effect on the rendering. Instead, the port applies its own reduction "pace" (`track_pace`: above 1/52 s per frame, the LOD distances and the far plane close in up to 4 times on the squared distances). **This mechanism does not exist in the game**, and it is active even with `Auto Detail Framerate` = 0.

---

## 3. Levels of detail and number of cars drawn

### 3.1 Visible cars (`sub_496C40`, at each frame, before the rendering)

- **List**: all the cars of the field, plus the extra entries (safety car).
- **Number allowed N**:
  - N₀ = `Max Visible Vehicles` (default 20, bounds 6..105; xfg value 20);
  - if the current camera is a track camera or one of a `.cam` file, or in server mode, N₀ = min(105, `Max Visible Vehicles` + `Extra Visible Vehicles`). `Extra Visible Vehicles` is 105 by default, bounds 0..105, xfg value 105;
  - N = max(6, integer part of N₀ × f), where 6 is the key's minimum.
- **If the field has N cars or fewer**: all are visible.
- **Otherwise**, for each car:
  - d = distance from its position to that of the watched car;
  - if the car is behind according to the axis of the current camera (one of two dot products negative), the world z component of the gap is **divided by 4** before the computation of the norm. The code reduces only this component. It is a peculiarity to reproduce as it is;
  - if the car is parked within 2 m of its garage slot, d × 3;
  - if it was visible at the previous frame, d − 5 m (hysteresis);
  - the distances are sorted; the (N+1)th smallest serves as the threshold; a car is visible if its distance is **strictly** below the threshold. The watched car (d = 0) is always visible.
- **Effect**:
  - a car that becomes invisible is hidden in all the views (rendering and shadow projection cut);
  - a car that becomes visible again takes back the display of its mode;
  - **the selection is the same for the main view and the mirror**.
- With 9 AIs + the player (10 cars) and 20 allowed, **all are drawn**, once per active view: at most 20 cars per frame with the mirror, plus their shadow maps in the main view.

### 3.2 LOD of a mesh (`sub_5DAE60`)

- Each instance mesh (GEN of the cars, SCN of the tracks) has `LODIn` and `LODOut`, in metres.
- d = distance from the camera to the centre of the mesh's bounding sphere; m = LOD multiplier of the view.
- **Visible if LODIn × m < d ≤ LODOut × m**, then test of the frustum's planes: entirely inside, cut or outside.
- Before that: rejection if the sphere is outside the bounding sphere of the frustum, or entirely beyond the far plane.
- m is:
  - main view: `LODMultiplier` of the active camera × f;
  - mirror: 0.5 fixed.
- A larger m keeps the details further away. The track cameras of Barcelona have `LODMultiplier` = 5 (`PORTING.md`).

### 3.3 Cameras (`ClipPlanes`, `LODMultiplier`)

- Main view:
  - near plane: that of the camera;
  - far plane: that of the camera × f; a vehicle camera's is the far plane of the SCN's `View=mainview`, put into it at `CamMan::Init` (its `.cam` gives only the near plane), a track camera's is its own (`spec_reglages` §4.1, corrected on 28 November 2026);
  - LOD multiplier: that of the camera × f.
- The vertical field comes from the camera, or from `Vertical FOV Angle` if it differs from 34. The horizontal field is deduced from the screen ratio (§1.5).
- `Size`, `Center`, `Clear`, `Color` and `MipmapLODBias` of the `.cam` files have no effect (`spec_cameras.md`).
- `Mipmap LOD Speed` and `Mipmap LOD Bias` of the PLR have **no reader** in the exe: they have no effect.

### 3.4 `Track Detail` and `VisGroups`

- `Track Detail` (default 1, bounds 0..3, xfg value 3) sets a **loading mask**:
  - 0 → {16};
  - 1 → {4, 8};
  - 2 → {2, 4, 8};
  - 3 → {1, 2, 4, 8};
  - the bits ≥ 32 are always present.
- A SCN instance whose `VisGroups` are not contained in this mask **is not loaded at all**, with its children (`sub_5DFD30`). This rule is already in `PORTING.md`.
- In the game, the run mask (§1.7) varies only for the bits 32 (mirror), 512 and 1024 (day and night).

### 3.5 Detail of the cars and textures

- **`Player Detail` / `Opponent Detail`** (0..3; default of the exe: `ObjDetail` of `Config.ini`; xfg values 3 and 2):
  - choice of the lines `<LOW>`, `<MED>`, `<HIGH>`, `<MAX>` of the GEN, with `<DASHHIGH>` for the player and `<DASHLOW>` for an opponent (`sub_58C300`);
  - it is **at the loading**, according to who drives;
  - the lines of a same level carry their own LOD ranges: rTrainer `<MAX>` 0-10 / 10-20 / 20-500 m, `<MED>` 0-6.5 / 6.5-10 / 10-350 m.
- **Textures**:
  - mips skipped at the loading: n = 3 − level, with `Player Texture Override` / `Opponent Texture Override` (−1: the detail above) (`spec_cameras.md` §5.2.4);
  - `Texture Detail` (default `TexDetail` of `Config.ini`, xfg value 3) sets in the same way the global skip n = 3 − level for the scene (`sub_5C9570`).
  - It also sets the size of the shadow caches, only if `Shadow Cache` is 1 (Corrected on 22 November 2026: the cache serves the moving maps only, and `spec_ombres.md` §2.3 gives the sizes with the number of maps and the blur threshold; the list below is the first reading). Per level, and in this order of distance bands, 0-10, 10-30, 30-50 and 50-5,000 m:
    - 0: 256, 128, 64, 32;
    - 1: 256, 128, 64, 32 (number of maps different from level 0);
    - 2 and 3: 512, 256, 128, 64.
- **`Garage Detail`** (0.6 in xfg): a car other than the player's, within 2 m of its garage slot, has its LOD distances multiplied by this value. The factor is reviewed when the camera changes (`sub_59FA10`, `sub_58B640`).
- **`Load Opponent Cockpits`**: connects or not the instruments of the opponents. The cockpit stays visible (`spec_cameras.md`).
- **`Wheels Visible In Cockpit`**: front wheels in the cockpit, at the loading.
- **Display mode of the car** (`sub_58D060`, one's own car and the watched car):
  - exterior: everything is visible;
  - cockpit: body hidden, cockpit visible;
  - TV cockpit: body hidden, wheels and pieces visible;
  - nosecam: body hidden;
  - in the cockpit, the body casts a shadow only if `Shadows` > 2. In exterior and in TV cockpit, it casts one if `Shadows` > 1.

### 3.6 Shadows, sky

- **`Shadows`** (default 1, bounds 0..4, xfg value 3): set at each frame by the main view.
  - 1: one category of shadows;
  - 2: the other category;
  - 3: both;
  - 4: both, plus an extra level;
  - 0: none.
  - The rendering of the main view handles two lists of shadow projectors, according to the bits 0x10000 and 0x20000. The exact link between each category and "static" or "dynamic" is not established.
  - Each projector recomputes its shadow map when it is needed, for example `ShadowCaster=(Dynamic, Solid, 256, 256)` of the AE86 bodywork.
- **`Shadow Updates`** (8): maximum number of static shadow maps recomputed per frame. All of them are at the very first frame.
- **`Shadow Blur`, `Shadow Cache`**: options of the engine set at the loading of the scene.
- **`Shadows In TV Cockpit`**: shadows of one's own car in TV cockpit.
- **`Sky Update Frames`** (150): the static shadows are recomputed every N frames; the sky, the colours, the fog and the light follow the frame (Corrected on 22 November 2026: this said "the sky and the lighting are recomputed every N frames"; `spec_pc_video.md` §9.5, `spec_ciel.md` §1.1).

### 3.7 `Special FX`

- `Special FX` (default 1, bounds 0..4, xfg value 4) sets the factor applied to the maximum number of particles of each system, at its creation (`sub_49C5E0`, integer part):

| Level | Factor |
|---|---|
| 0 | 0 |
| 1 | 0.216 |
| 2 | 0.36 |
| 3 | 0.6 |
| 4 | 1 |

- Two emitters tied to the wheels (`sub_49DB30`, `sub_49E210`) space out their emissions according to this level. The exact effect of these two emitters was not identified.

| Level | Minimum gap in time | Minimum gap in distance |
|---|---|---|
| 0 and 1 | 0.23 s | 3.7 m |
| 2 | 0.14 s | 2.2 m |
| 3 | 0.083 s | 1.33 m |
| 4 | 0.05 s | 0.8 m |

### 3.8 Others

- **`Max Headlights`** (256): cap of lights passed to the engine at the video initialisation.
- **`Pitcrew Detail`**: presence and animation of the pit crew (not detailed).
- **`Config.ini`**:
  - `ObjDetail` and `TexDetail` are only defaults of PLR keys;
  - `SubViews` = 2 enables side views for several screens;
  - `RenderTexSize` is not read by this exe.

### 3.9 In the port

(Corrected on 22 November 2026: the port of 12 November 2026. Since, `Max Visible Vehicles` and `Extra Visible Vehicles` are applied with the factor f (`race.c` `select_visible`), the cars' LOD is computed mesh by mesh from the centre of the mesh's sphere with the game's bounds (`spin.c`), `Garage Detail` is applied, and the shadows follow the game's scheme (manual §14, item 3 **Performance**; "Shadows (the game's rule)"). Kept as history.)

- **Faithful**:
  - `Track Detail` at the loading (`track.c`);
  - `Player Detail` / `Opponent Detail` and skip of mips (`spin.c`);
  - LODIn / LODOut of the track and car meshes, with `LODMultiplier` of the camera;
  - far plane of the camera.
- **Differences**:
  - **`Max Visible Vehicles` / `Extra Visible Vehicles` are not applied**: all the AIs are drawn. It has no effect up to 20 cars (105 with a track camera);
  - **factor f**: not applied, replaced by "pace" (§2.7);
  - **LOD of the cars**: distance measured from the car's origin, and not from the centre of each mesh; bounds [LODIn; LODOut[ instead of ]LODIn; LODOut];
  - **frustum**: one test per car, instead of one test per mesh;
  - `Garage Detail`, `Special FX` (if the port has particles), `Shadow Updates`, `Sky Update Frames`: no equivalent found;
  - the port's track and car shadows do not follow the game's scheme of shadow maps, which is not ported.

---

## 4. Levers faithful to the game, in order of probable gain for the port

These are findings, not settings: what the port does beyond the game, or what the game does and the port does not.

1. **Apply `Rearview Cull`**: remove from the mirror the instances whose `VisGroups` contain 32, i.e. 59 % of the instances of Brianza_JR.
2. **Field of the mirror**: deduce the horizontal field from the target's ratio (about 126° × 14°). The number of objects submitted does not change, it is already culled at 126°, but the picture becomes the game's.
3. **Replace "pace"** with the rule `Auto Detail Framerate` (§2.5): it is 1 as long as the key is 0, and never touches the mirror. To get an automatic reduction like the real game, the user sets the key, for example to 30.
4. **Physics of the player at 360 Hz** instead of 600 Hz, and cap of 0.5 s per frame. This needs the user's agreement, since the player's physics is concerned.
5. **Cap `Max Visible Vehicles`** with the selection of §3.1, useful as soon as there are more than 20 cars.
6. **Mirror at each frame**: it is what the game does. The "one frame in three" is a port choice, to be labelled as such or removed once points 1 to 3 are done.

---

## 5. Uncertainties

1. **Size of `MIRROR.BMP`**: 1,024 × 64 according to the port's loader. It was not read again here: the entry of `cmaps.mas` is compressed. The horizontal field of 126° depends on it.
2. **Flag 0x40 of the texture**: condition of the creation of the mirror, probably "render target". Its origin was not traced.
3. **View flag 0x400**: cut for the mirror, set by default for the views of the SCN. Its role was not identified.
4. **Particles in the mirror**: the flag is set according to the key, but the point where it is tested was not found.
5. **Cars "behind"** in the selection of §3.1: the division by 4 applies to the world z component of the gap. It was read in the disassembly, the FPU stack followed step by step. The meaning intended by the authors is uncertain; the observed rule is less so.
6. **Categories of shadows** of levels 1 and 2: link with "static" or "dynamic" not established.
7. **Integrator of the player**: one step per tick of 1/360 s, with an internal refinement not detailed.
8. **`sub_522050`**, called with Δt when the time scale is 1: not studied (probable synchronisation).
9. **Bit 8 (steering wheel)** of `Self In … Rearview`: not found on the mirror's path.

### 3.8 bis `Pitcrew Detail` (16 November 2026, read in the exe, `spec_stands` §8.2) [H]

(Note of 22 November 2026: this sub-section of §3 stands after §5, where it was added later; it keeps its number.)

PLR key `Pitcrew Detail` (`dword_754A88`), 0 to 2, default 1:
- **lane agents** (`TRACKWORKERLEFT` / `RIGHT.GMT`): drawn from 1;
- **crew of the stall** (`STARTBOX.GMT` of `pits.mas`): drawn from 2;
- the choice of the tyres carried by the crew (distances 3 / 2 / 1 / 0) has no effect, since no actor is created;
- the branch "a crew for each car" requires 3, which the bound of the key forbids.

There is therefore at most one crew and one agent, those of the player, and no animation (no `.ANM` installed).

## 6. Additions of 16 November 2026, night (work item 9): the drawn pose of the vehicles between their steps [H]

Read in the copy `p1_trans` (queries `cost_01` to `cost_07`). Completes §2.3 ("an interpolation of the AI
cars … was not looked for") and `spec_pc_video` §8 point 9.

- **Timestamp**: `sub_5A7520` (the step of a vehicle) stores the instant of the step (double, vehicle+0x286C) after the physics,
  for the three kinds of vehicles: human player (after `sub_581500` and the copy `sub_593310`), AI (after
  `sub_5A1290`, so the instant of the general pass, a step that is a multiple of 9), remote vehicle.
- **State in single precision** read by the rendering (filled by `sub_593310` for the player, by the AI's model
  `sub_598880` for an AI): origin of the model (+0x2898), matrix (+0x2874, the game's rows), world velocity (+0x28B0),
  angular velocity **in the vehicle's axes** (+0x28C8: Rᵀ·ω world for the player; the AI integrates it directly in
  its axes and turns its matrix by the exact rotation of ω·dt, `sub_60C4F0`).
- **Each frame** (`sub_463F90`), after the catching up of the steps and before the cameras and the rendering, `sub_4420A0` calls for
  each vehicle `sub_5A6500` with the game clock of the frame (`dbl_9D5C80`, not rounded to the step; the replay's clock
  when a replay plays). For the player, an AI or a remote vehicle:
  - dt = clock − instant of the last step, bounded to [−1; 1] s;
  - drawn origin = origin + velocity·dt;
  - drawn matrix = matrix turned by ω·dt in the vehicle's axes (exact rotation of axis ω/|ω|, `sub_60C4F0`);
  - the graphics model is placed there (`sub_588BB0`), and the pose also serves the vehicle's sound (`sub_449DA0`).
  The wheels are not carried (their pose comes from the last step); only a remote vehicle turns its wheels by
  speed × duration of the frame.
- It is therefore **not an interpolation** between two steps but an **extrapolation** (dead reckoning) of the last step up to
  the clock: at most 1/360 s for the player (his step follows the clock), at most 1/40 s for an AI (its general pass).
- **In the port** (16 November 2026, night; PORTING "Cost of the simulation"): the view, the cameras and the effects read
  this pose (`ai_pose_shown`, `player_shown`); since 18 November 2026, the cameras read it once per frame like the game, instead of
  reading it at each step (§8); the port had its own rule (the displacement of the last tick,
  matrix summed term by term), which stays that of the readers of the simulation.

## 7. The monitor in the loop (18 November 2026, copy `p2_2`) [H]

- `byte_AB8ADC` is not (only) the dedicated server: it is "the screen shows the interface" (the monitor and the pages of a session). `sub_463F90` does **at each frame** the simulation (`sub_4625A0`) before looking at this flag; it changes only the drawing (whole scene and HUD, or instruments of the watched car only, `sub_497010`), the limiter called by `sub_48F620` (`sub_48F070` only outside the interface) and the frame's sound (`sub_54AFC0`: `sub_54A540` in the car, `sub_54AF10`, the pits at the monitor).
- The time step of the frame (`sub_48F620`, §2.2) is measured whatever the screen: at the monitor, the session follows the real time × the scale, 0.5 s per frame at most, as in the car, at any frame rate.
- Port: until 18 November 2026, the monitor made one step of 1/60 s per frame (× 10 at 600 frames per second); since then, a single clock (`frame_clock`, `docs/PORTING.md` "A single game clock").

## 8. The cameras in the frame and the drawn pose (18 November 2026, copy `p2_2`) [H]

Completes §2.1 (order of a frame) and §6 (drawn pose). Detail: `spec_cameras` §8.

- **Order** (`sub_463F90`): catching up of the steps (`sub_4625A0`) → pose of each vehicle at the frame's clock
  (`sub_4420A0` → `sub_5A6500`, §6; the replay's clock when a replay plays) → camera tick `sub_43C7B0`, **once
  per frame**, in the car as at the monitor → effects → rendering. No camera moves in the steps.
- **Pose read**: the graphics object of the vehicle (vehicle + 0xAB4), filled by `sub_588BB0` with the carried pose: origin
  (+0xB08 of the vehicle), matrix, angles. The track camera (choice and aimed point) and the vehicle's cameras read this
  object: **the camera and the drawn car have the same pose at the same time**.
- **Time steps** (`sub_48F620`, end of the frame): `dbl_9D5C70` real time of the frame (dt_r: smoothing of the vehicle's
  cameras, looks); `dbl_9D5C78` game time of the frame, 0 in pause, × the scale, 0.5 s at most (dt_s: track
  cameras; in a replay, the replay's step); `dbl_9D5C80` the game clock.
- **In a replay**, a replayed car (control type 3) is interpolated at the replay's clock at each frame
  (`sub_44CFF0`, `sub_5C0520`); the 40 Hz of the replay (`spec_replay` §6.4) is that of the cars' state, not of the drawing.
- **In the port**: until 18 November 2026, the port moved its cameras at each step of 1/60 s on the step's pose,
  whereas the cars were drawn at the frame's clock (§6, `8081e3e`): a camera that followed a car
  stayed still between two steps while the car moved on, then caught up at once; the car shook in
  the picture as soon as the camera and the car moved (tooth of 3.5 px at 60 Hz at 1,000 frames/s on a distant
  track camera, up to 83 px at 145 frames/s near the camera). Since then: `race.c` `cameras_frame`, once per frame before
  the views, on the drawn pose, dt_s = the change of the drawn clock, dt_r = the real time measured (manual
  "Cameras and car drawn at the same pose"). At the monitor, the advance of the drawn poses is that of the frame (it
  stayed frozen at that of the last frame in the car).
