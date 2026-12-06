# Clean-room specification — PC finishing touches (work item 15): command line, trace, single instance, caps, display, force feedback (rFactor 1)

Clean-room study of `rFactor.exe` 1.255, written on 16 November 2026 for work item 15 of the inventory (PC version,
`rfpc`). IDA working copy `p1_aero/rf.i64` (queries `pf01.txt` to `pf25.txt`; `cmd.txt` put back as it
was). Behaviour only: no listing or pseudo-code is taken up, the `sub_…` and addresses are landmarks.
Certainty: **H** seen in the code, **M** deduced, **B** hypothesis.

## 1. Command line (`WinMain`, `sub_4661E0`) and single instance (`OSMan::Enter`, `sub_4668D0`)

### 1.1 The words (H)

`lpCmdLine` is searched as it is, word by word, anywhere in the line (substring; some readers ignore
case):
- `+fullproc`: without it, the process pins itself to the first processor of its system mask (if its mask is not
  already reduced to a single one); with it, nothing.
- `+highprio`: high priority class (`HIGH_PRIORITY_CLASS`).
- `+connect`: current folder set to the exe's (and the multiplayer connection, `sub_525F40`).
- then, in this order, after reading `Config.ini`: `config=` (another configuration file), `mainmenu=`,
  `trace=N` and `+logtime` (§2), `altosc`, `skipoptions`, `noPlayer`, `+gentelem`, `+profile "name"`, `relaunched`,
  `perfhud`, `+nosound`.

### 1.2 Single instance (H)

At the start of `Game::Enter` (`sub_463840`), before the video: a mutex named `Global\rFactor_APP_MUTEX_` is created and
owned. Failure, or mutex already there: message box on the desktop, title "Error", text "Another instance of rFactor is
already running." (both passed through the language's dictionary), OK button, then the game stops. Otherwise:
the system's screen saver, if it is active, is switched off for the duration of the game (a system setting, without writing the
ini file) and restored at the exit (`OSMan::Exit`), which also releases the mutex.

### 1.3 Port

- PC: mutex and box like the game (`plat_pc.c`), except in a test (`autotest.txt`: the tests launch several
  copies at once; `TestSingleInstance=1` takes it anyway). The screen saver: SDL keeps it away while
  its video runs (the same effect for the player), without changing the system's setting.
- `+highprio` ported; `+fullproc`: the PC always runs on all the processors (step E, limit of 2006 lifted).
- `plat_command_line` (plat.h) gives the line to the common code; the Vita has none.

## 2. The trace (`util.cpp`: `sub_5BD410`, `sub_5BD4A0`, `sub_5BD540`, `sub_5BD570`, `sub_5BD5A0`, `sub_5BD610`) (H)

- Object (`dword_B24458`): level, time (float, negative without `+logtime`), `trace.txt`, `tracedyn.txt`.
- `trace=N`: level N; if it is positive, `<LogDir>trace.txt` is opened for writing (the folder `LogDir` of
  `Config.ini`, `UserData\Log\` by default, created if missing) and starts with `"\nTRACE LEVEL = N"`; if it does not open,
  the level goes back to 0.
- `+logtime`: the time is `GetTickCount() × 0,001` (seconds since the system's start); each line then
  carries it.
- A line: `"\n%7.1fs: %-12.12s%5d: "` (with the time) or `"\n%-12.12s%5d: "` (without), the name of the source file
  after its last backslash and the line number, then the message, then `fflush`.
- Levels: 2 for the entry into each module (`Entered Game::Enter()`, `VidMan`, `DynMan`, `HWInput`, `Sound`,
  `OnScreen`, `PlayerFile`, `Steward`, `CamMan`, `SpecialFX`, `Render`, `AIDatabase`…), 1 for the errors ("Next state
  %d was not expected"…).
- `tracedyn.txt`: at the start of each frame, below level 3 it is closed; from 3, remade (emptied) when it
  reaches 15,000 bytes; each step of the frame writes a letter into it (`a`, `b`, `c`…; `i` and `j` around the world
  loop), `fflush` each time: the last letter tells where a frame stopped.
- Port (`trace.c`): the same mechanics, the same formats and files (in `<LogDir>` of the own folder), the entries
  and the steps of the port at their own files and lines (no text or line number of the exe taken up).

## 3. Display

### 3.1 `Keyboard Flags` (`sub_4A8140`) and `WindowedMode` (H)

`byte_AAD7A8` is the `WindowedMode` of `Config.ini` (the configuration object starts at `0xAAD678`, the key is stored
at +304; `LogDir` at +168 is `dword_AAD720`). The keyboard: exclusive with bit 2 of `Keyboard Flags`, non-exclusive
otherwise; foreground when bit 1 **differs** from `WindowedMode`, background otherwise (windowed with bit 1:
background); without bit 4, Windows key blocked; refused, foreground and background swapped once. The
pads: exclusive, background, on the game's window (`hWndParent`), always.

Port: the whole rule; the PC's window stands for `WindowedMode` (1 as long as it is not full screen). The
PC's entry boxes read the game's key queue (DirectInput), and no longer the window's messages: the exclusive mode no longer
gets in the way of anything.

### 3.2 Order of the opening (H)

`Game::Enter` (`sub_463840`): single instance, profile (`sub_45F470`), …, video (`sub_48E5E0`, the window), then the
inputs (`sub_4B3A70` → `HWInput::Setup`). The pads are therefore opened on the game's window, which already exists. Port:
with a window, DirectInput is opened only at its creation; the port's helper window now serves only without a window
(`Headless`) and for the arrival notices of the option `ControllerHotPlug`.

### 3.3 Synchronisation and anti-aliasing (reference `spec_pc_video` §1.5, §1.6)

- Windowed, `VSync` is not read (immediate presentation, the compositor shows the whole frame); full screen,
  `VSync=1` waits for the vertical retrace, `VSync=0` presents at once (tearing). Port: windowed MAILBOX (otherwise
  IMMEDIATE), full screen FIFO or IMMEDIATE (otherwise MAILBOX); the option `Tearing` sets IMMEDIATE windowed too.
- `FSAA` 3 and 6: the game's maskable types, kept only if the card announces them. Vulkan has only powers of
  two: the port does not have these types, hence no anti-aliasing, like the game on a card that does not announce them (before:
  4 and 8, a port choice).
- Exclusive full screen of the options (`ExclusiveFullscreen`, `UseConfigVideoMode`): `VK_EXT_full_screen_exclusive` in
  application-controlled mode, taken at each swap chain as long as the window has the focus, taken again after Alt-Tab,
  like the game's exclusive Direct3D 9 device (`spec_pc_video` §2.3).

### 3.4 `NoFocusPause` (option of the port)

The game pauses the session when the focus is lost (`spec_pc_video` §2.3). The option removes only this pause
(`plat_focus_pause`): `Inactive Sleep Time`, the keys and the mouse not read and the reset of the force feedback when
the focus comes back stay the game's.

### 3.5 `SubViews=2` (reference `spec_pc_video` §9.10)

Read in the exe: three views in a fan; the port (`race.c`, `display_subviews`, `~One View` PC 0) does exactly that.
No screenshot is needed.

## 4. Caps

### 4.1 GMT meshes (H)

- The material library (`sub_5D92A0`) reads a number then creates each material one by one (`operator new` per
  material, in a loop over the file's number): no bound.
- The GMT (`sub_5D4A10`) is read whole into a block of its size (`operator new(Size)`), its primitives stay there in
  place: no bound.
- The port had `GMT_MAX_MATERIALS` 48 and `GMT_MAX_PRIMS` 96: removed (tables at the file's size, on the
  Vita too, which reduces the memory there). The game's only bound is that of the stages (16, "Too many textures stages").
- `MAX_MESHES`, `MAX_TEX`, `INST_MAX` (tracks): removed by the work item of the rendering (3ff93ea, "tables sans plafond", i.e. tables without a cap).
- `SPIN_TEX` (textures of a car model): a list of the port's own; the game keeps its textures in its
  manager, without a list per model: removed (a list that grows).

### 4.2 Sound voices (H)

Miles 7.0d (`mss32.dll` of the installation) mixes at most 64 samples (preference `DIG_MIXER_CHANNELS`, 64 by
default, read in the player's DLL). The game calls `AIL_set_preference` only for two other preferences (`sub_548060`:
the 42, at 8 or 50; `sub_54A140`: the 31). `AUDIO_VOICES` 64 is therefore the game's bound: kept, on both machines.

### 4.3 Fixed tables of `spin.c` (18 November 2026, queries `pcf26`, `pcf27`)

- **Damage file** (`sub_58F0A0`): `DeformableInstance` is read into an array of **128** names (the lines beyond
  ignored); `RestrictionSphere` and `ForceFieldSphere` are first counted then all allocated (`operator new`):
  no bound. Port: `SPIN_DEFORM` 128 (32 before), names of 64 characters; `SPIN_SPHERES` 16 removed (a list that grows).
- **GEN** (`sub_5E0AF0`, `sub_5DF780`…): `SEARCHPATH`, `MASFILE`, `INSTANCE`, `MESHFILE` are handled line by line
  (paths added to a list, instances created one by one): no bound read in these loops. The port's tables
  `SPIN_GEN_DIRS` 40, `SPIN_MESHES` 256, `SPIN_DEFS` 64, `SPIN_INST` 96, `SPIN_PARTS` 1024, `SPIN_MATS` 192,
  `SPIN_FRAMES` 8, `SPIN_REG` 1024, `SPIN_WANTS` 256, `SPIN_PICKS` 32, `SPIN_IMPACTS` 64 and `SPIN_OCC` 1408 (boxes of
  the occlusion, a tool of the port) stay tables of the port (§4.3 of the PC manual, state on 18 November 2026).

## 5. Force feedback (completes `spec_pc_entrees` §5.4, §10.2)

- **ω_av** (H, `sub_4AA060`): front right wheel if its flag (+0xDD4 of the watched vehicle) is set, otherwise front
  left if its own (+0xC70) is, otherwise 0. The port does it (`ffb.c`).
- **Third term of N** (H): the player's car in the pit lane (+0x27A8) and the PLR value of the aid
  `Auto Pit Lane` (`dword_752CEC`, the text "Auto Pit Lane: " of the aids' message), not the copy capped by the series
  (+0xA0 of the vehicle). The port reads the same value (`phys_aid_level(PHYS_AID_AUTOPIT)`, the PLR key clamped to 0..1).
- **Jolt on two axes** (H): the sum is in double; its components in the car's axes (`sub_4A4B30`)
  are truncated to integers (x, −z); the size, `|ΣF| × (jolt × 0,1)` in double, truncated then clamped to ±10,000. Port:
  sum and rotation in double, the same truncations.
- **Hit between cars** (H, `spec_contact` §8, §16.7): `sub_5A7780` calls `sub_572390` for the player whether it is A
  (its pass) or B (the pass of another car): both enter the jolt. Port: the push received by
  `phys_apply_impulse` enters it too (it did not).
- **Monitor, garage, replay** (H): the world loop (`sub_4625A0`) is called at each frame by `sub_463F90` (except
  in one mode, `dword_7508EC` = 2) and ends with the update of the force feedback (`sub_4B3CD0`, if there are
  effects): it takes place at each frame of a session, whatever the page (monitor, garage) and during a replay,
  on the watched car. Port: `ffb_frame` at each frame of a session, monitor included (`race.c`).
- **Dead zone** (H through `spec_pneu_joueur` §1.2): wheel+0x174 and +0x17C are the hub's speeds on the tyre's T and
  L axes; the angle is therefore the slip relative to the wheel, which is what the port does.
- **Wheel in the air** (H, queries `pcf01` to `pcf25`, 18 November 2026): the vehicle's methods take **vehicle + 4**
  (the call of `sub_5962C0` does `mov ecx, dword_756A6C ; add ecx, 4`), whereas the effect (`sub_4AA060`) reads the vehicle
  itself (`dword_756A64`): its +0x2ACC + 488·i is therefore the methods' +0x2AC8 + 488·i, that is the +0x184 of each
  wheel record (records of 488 bytes at +0x2944 on the methods' side). The same offset of 4 is seen on ω
  (effect +0x2978, copy of the player +0x2974) and on the mode (effect +0x1FB4, `sub_5A7520` +0x1FB0). This field is **the
  triangle under the wheel**: for the player (mode 0), the copy `sub_593310` puts there at each step the triangle of the wheel of the
  multibody model (+0x2D4 of the wheel, that of the first corner off the ground, the one under the contact point after a
  contact; set to 0 only for a torn-off wheel); for an AI (mode 1, `sub_5A1290` → `sub_597FB0` → `sub_592930`),
  the ground probe under the hub, which starts from the previous triangle and accepts a surface up to 1.2 m above, without a limit
  below (0 only outside the mesh). The triangle is kept off the ground: **a wheel in the air still reads the terrain
  under it** (sum of the classes, dirt or gravel, kerb). The float that `sub_5A1630` writes at +0x188 of the wheel
  (springs in series × `AISpringRate` of the HDV, 0.4 by default) is another field (+0x2AD0 seen from the effect). Port:
  `phys_ffb` gives the class of the kept triangle (player: triangle of the multibody's wheel and its material, `MbCar.wheel_ter`
  ; AI: last probe), −1 only for a torn-off wheel or one without a triangle.
- **Mimic Steering on another car** (H): the effect reads, on the watched car whatever it is, ω of each
  wheel (+0x30 of the wheel record on the methods' side), the front contact flags (bytes +0xC70 and +0xDD4 of
  the effect) and the triangle of each wheel; the rule of ω_av, of the vibrations of the steering, of the brake, of the engine and of the kerb
  is the same as for one's own. Port: at each 40 Hz tick of the watched AI (`ai_set_watch`), `phys_ffb_wheels`
  records ω, the front contact and the class of the terrain under each wheel (`ai_ffb_wheels`), which `race_ffb_watch` gives to the
  force feedback; a replay keeps the old path (rotations recorded alone, ω of the front right wheel).

## 6. Presentation in a window, frame rate, loss of the device (18 November 2026, work item "frozen picture at Orchard")

Copy `p1_aero/rf.i64`, queries `dl01.txt` to `dl13.txt` (`cmd.txt` put back as it was). Read for the work item
of the loss of the Vulkan device (`rfpc`, the user's journal `user_run_1118/log_freeze_orchard.txt`).

### 6.1 The presentation parameters (`sub_5F0830`, the opening and the `Reset` of the device) (H)

- The block of the presentation parameters (`D3DPRESENT_PARAMETERS`, 56 bytes, at `this + 0x2630`) is reset to zero, then
  filled according to the "full screen" flag that `sub_48DEA0` passes (bit 2: `WindowedMode=0`; bit 0x40: `VSync` of
  `Config.ini`; bit 0x80: the option of NVPerfHUD).
- **Full screen**: `Windowed` 0, "discard" swap, frequency of the mode; **presentation interval 1 (ONE)**
  only if `VSync=1` **and** if the adapter announces the interval (a bit of the adapter's description that the
  engine fills); otherwise **`D3DPRESENT_INTERVAL_IMMEDIATE`** (0x80000000).
- **Window**: `Windowed` 1, "discard" swap, frequency 0, **interval `D3DPRESENT_INTERVAL_IMMEDIATE` written
  explicitly**, whatever the value of `VSync`. Neither `DEFAULT` (0) nor `ONE`: the zero of the reset is
  replaced.
- One back buffer, no automatic depth (the engine makes its own), the depth format
  D24X8 (77) of `spec_pc_video` §1.8.
- No other write of the interval in the engine (search of the accesses to `+0x2664`, `+0x2650`, `+0x2660` between
  0x5C0000 and 0x620000: only `sub_5F0830`). The `Reset` of the loss of the device takes up this same block.

**What Direct3D 9 does with these values** (documented behaviour of Direct3D 9, not read in the exe): in a window,
`DEFAULT` and `ONE` wait for the vertical retrace (one presentation at most per refresh); `IMMEDIATE` presents
at once, several times per refresh if needed, and the desktop's compositor (Vista and later) shows the
last whole frame at each refresh, without tearing. In exclusive full screen, `IMMEDIATE` tears.

**Conclusion (H)**: in a window, the game **is not** set on the screen's refresh: its frame rate is bounded
only by the machine, by `Max Framerate` and by `Active Sleep Time`. The port's rule (in a window, `VSync` not read,
MAILBOX, otherwise IMMEDIATE) is the game's; full screen, `VSync=1` → FIFO (interval 1), `VSync=0` → IMMEDIATE
(tearing), also the game's.

### 6.2 What bounds the frame rate (H)

- `Max Framerate` (PLR, default 0; `sub_48F070`, before each presentation of the loop): 0 nothing; F > 0 sleep of
  (1/F − elapsed) in whole milliseconds, 1 s at most; F < 0 busy wait by sleeps of 0 ms. Already ported
  (`display_limit`).
- **Sleeps of the message loop** (`sub_466D30`, called at each turn; H for the rule, M for the name of the two variables read): when the game is in the foreground, it sleeps
  `Active Sleep Time` ms if the value is positive or zero (default −1: no sleep; PLR key read with the bounds
  −1 and 25); otherwise `Inactive Sleep Time` (25 ms by default), reduced to 5 ms in two states of the network. Nothing else.
- Direct3D 9 keeps at most a few frames ahead (the driver's queue): the loop waits for the card when it is
  the bottleneck. There is therefore, in a window and with `Max Framerate=0` and `Active Sleep Time=-1`, no limit: the card
  draws without stopping, like `rfpc` (1,300 to 3,900 frames per second in the user's journal). The game's way of
  bounding the frame rate is `Max Framerate` (or `Active Sleep Time`) of the PLR.

### 6.3 The loss of the device (`sub_5FF150`, the presentation; method +0x204 of the class `cubeDirectX`, table at 0x701194) (H)

At each presentation (through the swap object with "do not wait" when `Delay Video Swap` asks for it, otherwise through the
device):
- "still drawing": noted, the frame is not presented (§1.6 of `spec_pc_video`);
- **`D3DERR_DEVICELOST`**: a "lost" flag is raised and `TestCooperativeLevel` is called:
  - still lost: **nothing else**, the presentation returns 0 and the loop goes on (simulation, sound, interface); the
    test is made again at the next presentation;
  - **`D3DERR_DEVICENOTRESET`**: the resources of the video memory are released (method +0x108, `sub_602410`, with its
    four flags at 1: the back buffer and the depth, the surfaces of the target textures, the vertex
    and index buffers of the scene's objects and their dynamic buffers), the engine's state cache is cleared
    (1 KiB set to 0xFF), then `Reset` with **the same parameters** (§6.1). Successful: the device is put back in
    order (method +0x14, `sub_5F05D0`: back buffer as the target, depth attached, render states), then the
    resources are **restored** (method +0x10C, `sub_602740`): each target texture is remade ("Error restoring
    render target for texture %s" otherwise) **and cleared**; the geometry buffers of the scenes are remade and
    **filled again from the copies that the engine keeps**; the presentation returns −2 and `sub_48F070` raises a
    flag that has two dynamic geometries remade at the end of the frame (`sub_49AB20`, `sub_41FBB0`);
  - `Reset` failing: "Cannot reset device ;(" (still lost) or "Device lost ;o - error 0x…" in the trace; a new
    try at the next presentation.
- The game's textures, for their part, are in the "managed" pool of Direct3D 9: the engine neither releases nor reloads them,
  **Direct3D 9 restores them alone** from its copy in system memory. Nothing is read again from the disc.
- The session is never interrupted: during the loss, no frame is shown (the screen keeps the last one), the
  loop runs; on the return, the drawing resumes at the next frame.

(M) What becomes of the static shadow maps: they are target textures, hence cleared by the restoration;
no call that would have them remade at once was seen in `sub_602740` (flags 0xF00 are set on the
adapter's description, meaning not established): they come back when the engine redraws them (signal of the sky every
`Sky Update Frames`, or a pending shadow).

### 6.4 For the PC port

- **Frame rate**: nothing to change in the presentation rule (§6.1); the load of the GPU in a window without a limit is the
  game's. The player bounds it as in the game, through `Max Framerate` of the PLR.
- **Loss of the device**: like the game, the session goes on without a picture; at each end of a frame the port tries to
  remake its Vulkan device (the equivalent of `TestCooperativeLevel` then `Reset`: instance, surface, device,
  swap chain); successful, it restores what Direct3D 9 and the engine restored: the textures from a copy kept
  in memory (the "managed" pool), the buffers from theirs, the target textures remade and cleared, the
  programs remade from their SPIR-V; the drawing resumes at the next frame.
- **The user's system journal** (not the exe): at 01:26:33, 93 events `nvlddmkm` 153 in 0.6 s, **without**
  the event `Display` 4101 or the `LiveKernelEvent` 141 that Windows writes when its watchdog (2 s) resets the
  card (this pair exists on the machine: 21 October, 3 November, with a few 153 just before): the loss of
  18 November is not a timeout but a reset of the context by the NVIDIA driver itself, which
  points to a fault in the GPU's work (memory access, descriptor) rather than a frame that is too long.
