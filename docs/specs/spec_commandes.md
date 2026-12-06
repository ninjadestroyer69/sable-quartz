# Clean-room specification — The 133 commands of rFactor 1 and their porting (rfvita)

14 November 2026. Behaviour note for rfvita. Read in the 1.255 exe (private copy `p1_aero/rf.i64`, never the master; outputs `p1_aero/c1.txt` to `c14.txt`), in the game's files, read only (`UserData/Controller/*.ini`, `UserData/xfg/Controller.ini`, `UserData/xfg/xfg.PLR`, `UserData/xfg/Multiplayer.ini`, `UserData/xfg/*.cch`, a few HDVs) and in the port, read only (`game`, state of 14 November after `2907b3f`). The `sub_XXXXXX`, `byte_/dword_/flt_XXXXXX` and displacements are **search landmarks**; no code of the exe is reproduced.

Confidence: **H** = read in the exe or a file; **M** = deduced (use, cross-checking); the rest is in §19.

Neighbouring notes, read first and **not repeated** here (we refer to them): `spec_reglages.md` part B (axes, digital ramps, steering) and C (looks), `spec_cameras.md` (§1 cameras, §3.8 free view, §5 watched car), `spec_hud.md` (§3, §6 to §10), `spec_lcd_tableau.md` (§2.2, §3.1), `spec_replay.md` (§5.1, §6.3), `spec_aides.md` (§1.3, §8, §9), `spec_controle_ia.md` (Toggle AI Control, Driver Hot Swap), `spec_annexes_physique.md` (§3.2 to §3.4: launch control, boost), `spec_transmission_joueur.md` (§4.1 to §4.4), `spec_freins_moteur.md` (§2.6 starter, §4.5 limiter), `spec_perf.md` (§1.3 mirror), `spec_menus_seance_options.md` (§2.9, §6.1, §6.3), `spec_effets.md` (sound numbers), `spec_meteo.md` (headlights).

---

## 0. What to remember

1. **Three numberings.** The controller file writes the 133 commands in one order (that of the port's `k_cmds`); the exe stores them in its **binding table** in another order ("internal", 0 to 132); and the game's commands menu shows them under other **names** ("Throttle", "Clutch", "LCD Mode", "Request Pit", "Look Behind"…). The table of §2 gives both numbers. The notes `spec_hud.md` ("Display Mode (11)", "controls 126..132") speak of the **internal** numbers.
2. **Three read modes**, set command by command (`sub_4AB1D0`, §1.3): **edge** (one press = one action), **edge with keyboard repeat** (Display Mode, Pit Menu; on a pad button: plain edge), **hold** (the command is "pressed" as long as it is held). A command bound to a **half-axis** is "pressed" at **every frame** where the axis exceeds 0.5, whatever its mode (no edge).
3. **The game's defaults**: the "Keyboard" preset (`sub_4A1FD0`) on top of the registration defaults (`sub_4A0310`). The `Controller.ini` of the player `xfg` is this preset, apart from its wheel, its pedals and its paddles. The shipped `AZ Keyboard.ini` file is **older** (99 commands, HUD keys shifted by one digit).
4. **The port's tally** (§20.1): **34 complete**, **10 partial**, **65 absent, to port**, **24 not applicable** on the Vita (network, plugins, force feedback). The most visible gaps: brake bias and boost while driving, clutch, direct gears, TC Override, Pause, Time Acceleration, seat adjustment, mirror on/off, free camera, next/previous car while driving, swingman settings, labels, screenshot, Toggle AI Control.
5. Resolved here (they were open elsewhere): **Time Acceleration** = switch ×1 ↔ **×30** of the simulation time (not on the network nor in replay playback); **Restart Race** = the "Restart Race" choice of the exit menu, **only in a race**, in phase 3 or 5 to 8; **brake bias** = one notch of `RearBrakeRange` per press, repeat after 0.5 s every 0.06 s, both keys together = back to the garage's notch; **boost** = one notch per press, **Temporary Boost** held = highest notch; **View Next / Previous Vehicle** = the car placed **one place ahead / behind**; **TC Override** held = traction control off; constants of the **free view** (keys `Freelook …`, `Freemove …`).
6. **For the port** (§20): no new key (user's decision of 14 November); every command exists, is read with the game's mode, stays `(0, 89)` and is set in the commands page. A **batch 0** (base) connects the 133 commands at once in `controls.c`, `main.c` and the headers; the following batches then touch only their modules.

---

## 1. Common mechanics

### 1.1 The three lists (H)

- **Controller file** (`sub_4A0310`, keys `Control - <name>` in `[ Input ]`): 133 keys in the order of §2 (column "file No."). Each key is an object of 36 bytes stored in the controller object **at the place of its internal number** (landmark: offset `0x10C0 + 36 × internal` in the object; "Control - Neutral" at `+0x1198` = internal 6, "Control - Reverse Gear" at `+0x1540` = internal 32, "Control - Vehicle Status" at `+0x22C0` = internal 128).
- **Binding table** (`unk_AB39F4`, 133 × 116 bytes; binding i at `0xAB39F4 + 116·i`, "pressed" byte at `0xAB3A10 + 116·i`, value at `0xAB3A14 + 116·i`). This is the **internal number**. The names passed to the hardware plugins by `sub_4B0DA0` follow the same order ("Accelerate", … "ToggleMFDA" … "ToggleMFDF") and confirm the table.
- **Shown names** (`sub_4A6EF0`, on entering the inputs and at each change of the text of a Quick Chat): one name per binding, for example "Throttle" (0), "Clutch" (7), "LCD Mode" (11), "Request Pit" (12), "LCD Up / Down / Increase / Decrease" (13 to 16), "TC Override" (17), "Brake Bias (F) / (R)" (20, 21), "Look Behind" (27), "Vehicle Labels" (28), "Toggle HUD Stats / Tach / MFD" (56 to 58), "EXT Up … Cancel" (86 to 91), "Cam Move Slowly" (107), "Toggle HWPlugin" (122), "Voice Chat PTT" (123), "Camera Change" (124), "Reset FFB" (125), "Driving Aids" (128), "Vehicle Status" (129). The Quick Chats take "Vote Yes", "Vote No", "Ping" if their text in the PLR is `/vote yes`, `/vote no`, `/ping`, otherwise "Quick Chat #n" (`sub_4A55B0`). These are most likely the labels of the game's commands page (M, §19).

### 1.2 Binding and "unbound" value (H)

- A binding carries a type (0 keyboard key, 1 pad button, 2 half-axis), a code, a pointer to the state of the button or axis, the "pressed" byte (+0x1C), the value 0..1 (+0x20) and 16 samples for the sampling thread (`spec_reglages.md` B.3.1).
- In the file, `(0, 89)` is the "unassigned" value (a new binding has code 89, `sub_4A4C40`, `sub_4A63A0`). The port already writes `(0, 89)` (`controls.c`, `UNBOUND_CODE`).
- A test "command assigned" exists (`sub_4A4C60`): it serves the starter (§6.5) and, for **Neutral**, the sequential gearbox checks whether the binding is still `(0, 89)` (§4.4).

### 1.3 Read modes (H for the table, M for the keyboard)

`sub_4AB1D0` binds each command with a mode m (0, 1 or 2); `sub_4A6680` passes it to the binding:
- **keyboard key**: the mode is written in a per-key table (`byte_AB1CC4`) read by the keyboard handler, not found. Reading **M**: 0 = one press gives a single "pressed" reading, 1 = the same with the keyboard's **auto-repeat**, 2 = "pressed" as long as the key is held;
- **pad button**: only m = 2 gives the hold (`sub_4A6500`, flag +8 of the button); m = 0 and m = 1 give an **edge** (`sub_4A6350`: "pressed" at the first reading where it is down, then nothing until the release);
- **half-axis**: value = |axis| (curve of `spec_reglages.md` B.2), "pressed" if > 0.5, **at every reading**, without memory: an edge command bound to an axis acts at every frame as long as the axis exceeds 0.5.

Modes by internal number:

| Mode | Internal numbers |
|---|---|
| 2 hold | 0 to 7 (pedals, steering, Shift Up/Down, Neutral, Clutch); 17, 18 (TC Override, Launch Control); 20, 21 (bias); 24 (Temporary Boost); 25 to 27 (looks); 41 (Zero Free Move); 44 (Horn); 46 (Handbrake); 47 to 54 (looks up/down/roll, seat); 100 to 121 (swingman, free camera); 123 (Push To Talk) |
| 1 edge + keyboard repeat | 11 (Display Mode), 13 to 16 (Pit Menu Up/Down/Inc/Dec) |
| 0 edge | 8 to 10, 12, 19, 22, 23, 28 to 31, 40, 42, 43, 45, 55 to 99, 122, 124 to 132 |
| 2 or 0 | 32 to 39 (Reverse Gear, First … Seventh Gear): **2 if `Gear Select Button Hold` = 1** (default), 0 otherwise |

After these bindings, a "direct gears bound" flag is set if one of the bindings 32 to 39 is not `(0, 89)` (§4.3).

The fixed keys the game sets before the commands (`sub_4A6B70`): both Ctrls, left Alt, both Shifts, `[`, `]`, numpad 1 to 9, `*`, `/`, Backspace and the four arrows in mode 2; `-` and `=` in mode 1; digits, F1 to F11, Insert, Home, Page Up, Delete, End, Page Down, Pause, Space, numpad `+` and `-` in mode 0. Then each keyboard binding rewrites the mode of its key.

### 1.4 Where and when the commands are read (H)

| Reader | Commands | When |
|---|---|---|
| `sub_4B0DA0` (update of the inputs, once a frame, session state 5 or menus) | all: value and "pressed"; then the hardware plugins may replace them | every frame; in demo mode (`unk_B23C4C`) and state 5, all at 0 |
| `sub_461870` (at the head of the world loop `sub_4625A0`, skipped during an instant replay and the playback of a replay) | Reset FFB, the 11 aids, Pit Request, Speed Limiter, bias, boost, Ignition, Starter, seat / mirror, Toggle AI, Driver Hot Swap | every frame of the real-time session, **in the car only, pause included** (it returns at the monitor, §22.2), if there is a local car and no dedicated server |
| `sub_57BE30` → `sub_4AD200` (physics step of the player, 360 Hz) | pedals, steering, handbrake, clutch, Shift Up/Down, Neutral, direct gears, TC Override, Launch Control | every step of 1/360 s of the player's car in type 0 |
| `sub_43C7B0` → `sub_43B8E0`, `sub_4390B0`, `sub_43A270` | cameras, watched car, free view, looks, swingman, mirror on/off, Camera Change | every frame where the camera handler runs (car and monitor), except locked cameras |
| `sub_4BAE20` → `sub_4B9B00`, `sub_4BA630` | Display Mode, Pit Menu, labels | every frame in the car; Display Mode and Pit Menu not during the playback of a replay file |
| `sub_51E260` (MFD element of the HUD) | Toggle HUD Stats / Tach / MFD, the 7 direct pages | only when the HUD is drawn |
| `sub_519BD0` | Toggle Overlays | when the overlays are drawn |
| `sub_48F620` (main loop of the game) | Pause, Time Acceleration, fixed keys Ctrl+T / Ctrl+G / Ctrl+F | every frame, menus included |
| `sub_463F90` (real-time session) → `sub_4527B0`, `sub_539CC0` | Instant Replay, Toggle use of hardware plugins | every frame of the session |
| `sub_48B630` → `sub_482F60` | Restart Race | every frame of the session |
| `sub_497160` (rendering), `sub_4C8510` (interface) → `sub_48EFD0` | Screenshot | every frame, menus included |
| `sub_5A6500` (update of a vehicle) | Horn, Headlights | player's car in full physics (type 0) |
| network object (`sub_533310` → `sub_52F7C0`, `sub_52D580`, `sub_52F760`); `sub_54E4D0` → `sub_54C4D0` | Realtime Chat, Passenger Select, Quick Chat, Push To Talk | multiplayer |

### 1.5 The game's defaults (H)

- `sub_4A0310` registers each key with a default; nearly all are `(0, 89)`. Exceptions: Accelerate `(0,30)`, Brake `(0,44)`, Steer Left `(0,51)`, Steer Right `(0,52)`, Shift Up `(0,56)`, Shift Down `(0,184)`, Clutch In `(0,16)`, Toggle AI Control `(0,23)`, Driver Hot Swap `(0,17)`, Passenger Select `(0,25)`, Display Mode `(0,28)`, Pit Request `(0,31)`, Pit Menu `(0,200/208/205/203)`, TCOverride `(0,24)`, Launch Control `(0,53)`, Speed Limiter `(0,38)`, Bias `(0,26)` / `(0,27)`, Look Left / Right / Rear `(0,47/49/48)`, Instant Replay `(0,19)`, Pause `(0,25)`, Toggle Free Move `(0,22)`, Display Vehicle Labels `(0,15)`, Toggle use of hardware plugins `(0,34)`. Passenger Select and Pause have the same default key (P): the game does not prevent it (Passenger Select acts only on the network).
- **`Basic Controls`** (key of the controller, 0 to 3): choosing a value ≠ 0 applies `sub_4A1FD0`. Value 1 ("Keyboard"): pedals and steering on the keyboard as above; values 2 and 3: pedals, steering and paddles on the first or the second device (the game's DirectInput codes, not applicable on the Vita). For any value ≠ 0, the rest receives the **keyboard preset**: Clutch In Q, Rear Look B, Look Left V, Look Right N, Bias `[` `]`, boosts unbound, Speed Limiter L, Instant Replay R, Display Mode Enter, Pit Request S, Pit Menu arrows, Restart Race unbound, Toggle Free Move U, Zero Free Move unbound, Pause P, TCOverride O, Launch Control `/`, **Headlights H**, Realtime Chat T, Quick Chat 10 / 11 / 12 = `1` / `0` / `2`, Toggle Mirror `3`, HUD Stats `4`, Tach `5`, MFD `6`, Overlays `7`, Screenshot F12, the 11 aids F1 to F10 then F11, View Next / Previous / Original numpad `+` / `-` / Enter, Driving / Onboard / Swingman / Spectator / Tracking = Insert / Home / Page Up / End / Page Down, Swingman Up / Down / Left / Right / Zoom In / Zoom Out / Reset = numpad 8 / 2 / 4 / 6 / 9 / 7 / 5, Toggle use of hardware plugins G, everything else unbound.
- The keyboard codes are DirectInput **position codes** (names of a QWERTY keyboard: on AZERTY, Q is the A key, Z the W key, A the Q key…).
- Shipped files (`UserData/Controller/`): `AZ Keyboard.ini`, `LogitechDFP360Degrees.ini` (99 keys, version 1.000), `LogitechWingManFF.ini` (95), `LogitechWingManFFThorsten.ini` (125), `LogitechDFP360DegPaddle.ini`, `LogitechDFP900DegStick.ini`, `LogitechG25.ini`, `LogitechG27.ini` (133). The wheels put pedals and steering on device 1, often Pit Request, Speed Limiter, Headlights, Horn, Handbrake, Starter, looks and the direct gears (G25 / G27: First … Sixth Gear and Reverse Gear on the H-pattern gate) on buttons; the rest follows the keyboard preset. The old files put Toggle Mirror … Overlays on `4` … `8` and Horn H / Headlights J. Detail per command: column "Default" of §2 and remarks of the sections.

### 1.6 Messages of the message centre (H)

All the messages of the commands are of level 3 (white, `spec_hud.md` §10). Three ways to remove an old message, to reproduce as they are:
- **exact** (`sub_4B4A30(text, 0)`): "Pitstop Requested" / "Unrequested", "PAUSED", headlights, splits, standings;
- **by substring** (`sub_4B4A30(text, 1)`): "Speed Limiter:", "Brake Bias (F:R)", "Engine Boost:", "Seat Position:", "Mirror Position:", "Trackside Camera Group", "AI Control: ", "Player Control: ";
- **full clearing** (`sub_4B57F0`): **only** the switches of the aids.

---

## 2. Summary table

Legend. **File** = No. in the controller file (and `k_cmds`); **Int.** = internal No. (binding table); **Default** = the game's keyboard preset (§1.5; "—" unbound); **Read**: E = edge, E·r = edge with keyboard repeat, H = hold, A = analogue (half-axis, or ramp on a button); **Port**: C complete, P partial, A absent, NA not applicable on the Vita.

| File | Int. | Key `Control - …` | Default | Read | Effect | Port | § |
|---|---|---|---|---|---|---|---|
| 0 | 0 | Accelerate | A | A | throttle | C | 3 |
| 1 | 1 | Brake | Z | A | brake | C | 3 |
| 2 | 2 | Steer Left | `,` | A | steering left | C | 3 |
| 3 | 3 | Steer Right | `.` | A | steering right | C | 3 |
| 4 | 4 | Shift Up | left Alt | H (edge computed at the step) | upper gear | P | 4.2 |
| 5 | 5 | Shift Down | right Alt | H (edge computed) | lower gear | P | 4.2 |
| 6 | 6 | Neutral | — | H (edge computed) | neutral | C | 4.4 |
| 7 | 32 | Reverse Gear | — | H or E (GSBH) | direct reverse | P | 4.3 |
| 8–14 | 33–39 | First … Seventh Gear | — | H or E (GSBH) | direct gear 1 to 7 | A | 4.3 |
| 15 | 7 | Clutch In | Q | A | clutch pedal | A | 3.2 |
| 16 | 8 | Toggle AI Control | I | E | car handed to the AI / taken back | A | 14 |
| 17 | 9 | Driver Hot Swap | W | E | driver change (network) | NA | 15 |
| 18 | 10 | Passenger Select | P | E | passenger (network) | NA | 15 |
| 19 | 11 | Display Mode | Enter | E·r | next page of the MFD / LCD | C | 5 |
| 20 | 12 | Pit Request | S | E | request / cancellation of a stop | C | 5 |
| 21 | 13 | Pit Menu Up | ↑ | E·r | pit menu, scrolling | P | 5 |
| 22 | 14 | Pit Menu Down | ↓ | E·r | the same | P | 5 |
| 23 | 15 | Pit Menu Inc | → | E·r | value +, Standings Func | C | 5 |
| 24 | 16 | Pit Menu Dec | ← | E·r | value −, Realtime Splits | C | 5 |
| 25 | 17 | TCOverride | O | H | traction control off while held | A | 4.5 |
| 26 | 18 | Launch Control | `/` | H | launch control | P | 4.6 |
| 27 | 19 | Speed Limiter | L | E | the lane's limiter | P | 6.3 |
| 28 | 20 | Bias Forward | `[` | H + own repeat | bias towards the front | A | 6.1 |
| 29 | 21 | Bias Rearward | `]` | H + own repeat | bias towards the rear | A | 6.1 |
| 30 | 22 | Increment Boost | — | E | boost notch + | A | 6.2 |
| 31 | 23 | Decrement Boost | — | E | boost notch − | A | 6.2 |
| 32 | 24 | Temporary Boost | — | H | highest boost while held | A | 6.2 |
| 33 | 25 | Look Left | V | H | look left | C | 9 |
| 34 | 26 | Look Right | N | H | look right | C | 9 |
| 35 | 27 | Rear Look | B | H | look back | C | 9 |
| 36 | 29 | Instant Replay | R | E | instant replay | C | 11.1 |
| 37 | 30 | Pause | P | E | pause of the session | A | 11.2 |
| 38 | 31 | Restart Race | — | E | restart the race | P | 11.4 |
| 39 | 40 | Toggle Free Move | U | E | free view on/off | A | 10.4 |
| 40 | 41 | Zero Free Move | — | H | reset of the free view | A | 10.4 |
| 41 | 28 | Display Vehicle Labels | Tab | E | labels of the cars | A | 12.1 |
| 42 | 42 | Ignition | — | E | ignition switch | C | 6.4 |
| 43 | 43 | Starter | — | E | starter | C | 6.5 |
| 44 | 44 | Horn | — | H | horn | A | 7.2 |
| 45 | 45 | Headlights | H | E | headlights | P | 7.1 |
| 46 | 46 | Handbrake | — | A | handbrake | C | 3 |
| 47 | 47 | Look Up | — | H | look up | C | 9 |
| 48 | 48 | Look Down | — | H | look down | C | 9 |
| 49 | 49 | Look Roll Left | — | H | head tilted left | C | 9 |
| 50 | 50 | Look Roll Right | — | H | head tilted right | C | 9 |
| 51 | 51 | Adjust Seat Fore | — | H | seat forward (Shift: mirror) | A | 8 |
| 52 | 52 | Adjust Seat Aft | — | H | seat back (Shift: mirror) | A | 8 |
| 53 | 53 | Adjust Seat Up | — | H | seat up (Shift: mirror) | A | 8 |
| 54 | 54 | Adjust Seat Down | — | H | seat down (Shift: mirror) | A | 8 |
| 55 | 73 | Screenshot | F12 | E | screenshot | A | 12.3 |
| 56 | 74 | Time Acceleration | — | E | time ×30 / ×1 | A | 11.3 |
| 57 | 75 | Steering Help | F1 | E | next aid level | A (decision) | 13 |
| 58 | 76 | Opposite Lock | F2 | E | the same | A (decision) | 13 |
| 59 | 77 | Braking Help | F3 | E | the same | A (decision) | 13 |
| 60 | 78 | Stability Control | F4 | E | the same | A (decision) | 13 |
| 61 | 79 | Spin Recovery | F5 | E | the same | A (decision) | 13 |
| 62 | 80 | Invulnerability | F6 | E | the same | A (decision) | 13 |
| 63 | 81 | Auto Shifting | F7 | E | the same (Upshifts / Downshifts / On) | A (decision) | 13 |
| 64 | 82 | Traction Control | F8 | E | the same | A (decision) | 13 |
| 65 | 83 | Anti-lock Brakes | F9 | E | the same | A (decision) | 13 |
| 66 | 84 | Auto Pit Lane | F10 | E | the same | A (decision) | 13 |
| 67 | 85 | Auto Clutch | F11 | E | the same | A (decision) | 13 |
| 68 | 55 | Toggle Mirror | `3` | E | mirror: cycle of `Rearview` | A | 7.3 |
| 69 | 56 | Toggle HUD Stats Bar | `4` | E | stats bar on/off | C | 5 |
| 70 | 57 | Toggle HUD Tachometer | `5` | E | rev counter on/off | C | 5 |
| 71 | 58 | Cycle HUD MFDs | `6` | E | MFD shown / hidden | C | 5 |
| 72 | 59 | Toggle Overlays | `7` | E | `Broadcast Overlay` on/off | A | 12.2 |
| 73 | 60 | Realtime Chat | T | E | chat line (network) | NA | 15 |
| 74–82 | 61–69 | Quick Chat #1 … #9 | — | E | preset message (network) | NA | 15 |
| 83 | 70 | Quick Chat #10 | `1` | E | the same | NA | 15 |
| 84 | 71 | Quick Chat #11 | `0` | E | the same | NA | 15 |
| 85 | 72 | Quick Chat #12 | `2` | E | the same | NA | 15 |
| 86–91 | 86–91 | External Signal Up / Down / Left / Right / Select / Cancel | — | E | signals for plugins | NA | 15 |
| 92 | 92 | View Next Vehicle | numpad `+` | E | watch the car placed ahead | A | 10.2 |
| 93 | 93 | View Previous Vehicle | numpad `-` | E | watch the car placed behind | A | 10.2 |
| 94 | 94 | View Original Vehicle | numpad Enter | E | back to one's own car | A | 10.2 |
| 95 | 95 | Driving Cameras | Insert | E | cockpit → TV cockpit → nosecam | C | 10.1 |
| 96 | 96 | Onboard Cameras | Home | E | onboard cameras | C | 10.1 |
| 97 | 97 | Swingman Camera | Page Up | E | swingman | C | 10.1 |
| 98 | 98 | Spectator Cameras | End | E | spectator mode | P | 10.1 |
| 99 | 99 | Tracking Cameras | Page Down | E | track cameras | C | 10.1 |
| 100–106 | 100–106 | Swingman Up / Down / Left / Right / Zoom In / Zoom Out / Reset | numpad 8 / 2 / 4 / 6 / 9 / 7 / 5 | H | adjustment of the swingman | A | 10.3 |
| 107 | 107 | Camera Slow Move | — | H | slow free view (10 %) | A | 10.4 |
| 108–113 | 108–113 | Camera Move Forward / Backward / Left / Right / Up / Down | — | H | movement of the camera | A | 10.4 |
| 114–117 | 114–117 | Camera Tilt Up / Down / Left / Right | — | H | pitch / roll of the free view | A | 10.4 |
| 118–119 | 118–119 | Camera Turn Left / Right | — | H | heading of the free view | A | 10.4 |
| 120–121 | 120–121 | Camera Zoom In / Out | — | H | zoom | A | 10.4 |
| 122 | 122 | Toggle use of hardware plugins | G | E | hardware plugins on/off | NA | 15 |
| 123 | 123 | Push To Talk Control for Voice Chat | — | H | voice (network) | NA | 15 |
| 124 | 124 | Push To change camera view | — | E | Camera Change | A | 10.1 |
| 125 | 125 | Reset Force Feedback | — | E | resets the force feedback | NA | 16 |
| 126 | 126 | Standard Display | — | E | MFD page 0 | C | 5 |
| 127 | 127 | Pit Display | — | E | page 2 (pits) | C | 5 |
| 128 | 128 | Vehicle Status | — | E | **page 4 (aids)** | C | 5 |
| 129 | 129 | Driving Aids | — | E | **page 3 (state)** | C | 5 |
| 130 | 130 | Extra Info | — | E | page 5 | C | 5 |
| 131 | 131 | Race Info | — | E | page 6 | C | 5 |
| 132 | 132 | Standings Display | — | E | page 1 (standings) | C | 5 |

GSBH = `Gear Select Button Hold`.

---

## 3. Driving: Accelerate, Brake, Steer Left / Right, Handbrake, Clutch In

### 3.1 Pedals, steering, handbrake (H, already specified)

Axis curve, half-axes, digital ramps `Keyboard …`, weighted method, analogue filter, sampling thread, steering lock at low speed and speed sensitivity: `spec_reglages.md` B.2 to B.5. Reminders useful to the port:
- the steering is analogue only if **both** steering commands are on half-axes; otherwise both go through the digital ramp;
- the digital **handbrake** takes the `Keyboard Brake` rate; on an axis, its direct value (bit 4 of the analogue filter);
- in type 2 (axis), a pedal ignores any ramp.

**Port: complete** (`main.c` `digital_inputs` / `digital_linear` / `digital_weighted`, `controls.c` `stick_axis`). Only the `Analog Control Filter` filter is missing (§17).

### 3.2 Clutch In (H)

- Mode 2. Digital binding: **pressed → c = 1 at once**; released → c decreases by 10·`Keyboard Clutch` per second (0.2 → 0.5 s to come back), down to 0. Weighted method: the same rule as the other commands (stiffness 40·K, without instant disengagement). On a half-axis: the direct value (bit 16 of the filter).
- c is the **clutch pedal** of `spec_transmission_joueur.md` §4.4: without automatic clutch, c is the command; with automatic clutch, the target is the maximum of the pedal and of the automatic rule. It also counts for the starter ("neutral or clutch fully down", `spec_freins_moteur.md` §2.6) and for the message "Select neutral or disengage clutch to start engine".
- Read at each physics step, player's car in type 0.

**Port: absent.** `PhysInput` has no clutch; `trans_controls` (`physics.c`) keeps c = 0 without automatic clutch ("No pedal on the Vita"). `Keyboard Clutch` is read by `settings.c` but without effect.

---

## 4. Gears and gearbox

### 4.1 What the player's step receives (H, `sub_4AD200` → `sub_57BE30`)

At each step, the input layer returns: steering, throttle, brake, handbrake, clutch, **direct gear request** (−2 = none, −1 = reverse, 0 = neutral, 1 to 7), **Shift Up held**, **Shift Down held**, **Neutral held**, **TC Override held**, **Launch Control held**. With the sampling thread, these bytes are taken at the sample of the targeted instant (`spec_reglages.md` B.3.1).

### 4.2 Shift Up / Shift Down (H)

1. **Requested direction**: Shift Up alone → +1; Shift Down alone → −1; **both together** → nothing, unless `Alternate Neutral Activation` = 1: then a request for **neutral** (as Neutral) and the direction "2" (no sequential request).
2. **Edge at the step**: a sequential request goes only when this direction **changes** from one step to the next (a value kept in the player's object). Holding the paddle does not repeat; releasing then pressing again requests again. Without `Alternate Neutral Activation`, pressing both paddles gives the direction 0; releasing one of them then shifts the gear of the one that remains. With the option, the direction "2" is replaced by the next direction without a request: releasing a paddle after neutral shifts nothing.
3. Filters: launch control armed (§4.6: the requests are cancelled), `Repeat Shifts`, `Auto Shift Override Time`, `AllowManualOverride` (`spec_aides.md` §9, `spec_transmission_joueur.md` §4.2).
4. **Aimed gear**: the request starts from the **aimed** gear (`spec_transmission_joueur.md` §4.1):
   - **upshift**: refused beyond the last forward gear; **if Neutral is bound** (binding ≠ `(0, 89)`), refused also from reverse;
   - **downshift**: refused from reverse; **if Neutral is bound**, refused also from 1st.
   - Consequence: with a Neutral key, the sequence is R ← N → 1; neutral is reached from 1st or reverse only by Neutral. Without a Neutral key: R ↔ N ↔ 1 ↔ 2…

**Port: partial.** `main.c` gives `in.shift` on the edge of the press, Shift Up taking priority if both are pressed; `physics.c` `trans_controls` applies the filters of `spec_aides.md` §9. Missing: "both together = nothing", `Alternate Neutral Activation`, the rule "Neutral bound".

### 4.3 Reverse Gear, First … Seventh Gear (H)

- Reading: mode 2 if `Gear Select Button Hold` = 1 (default), mode 0 otherwise (§1.3).
- **Request** (if at least one of the eight is bound): the highest gear **pressed** in the order 7, 6, … 1, then reverse; if none is pressed and `Gear Select Button Hold` = 1: **neutral** (0); otherwise no request (−2). With none of the eight bound: never a direct request.
- **Application** at the step: a request ≥ −1 goes if it differs from the last requested gear (field of the player's object, meaning M) and, for neutral, only if the **last shift was a direct selection** (type 1) — releasing the H-pattern gate after a shift with the paddles does not put it in neutral. A gear beyond the last forward gear becomes neutral. Origin 1 (`spec_transmission_joueur.md` §4.1: direction and special case N → gear > 0 handled as a downshift).
- The game's aim (comment of the key): an H-pattern gate that **holds** one button per gear and releases them all in neutral (G25, G27).

**Port: Reverse Gear partial** (`main.c`: `select_gear = -1` on the edge; neither held mode, nor neutral on release, nor the "gears bound" flag); **First … Seventh absent**.

### 4.4 Neutral (H)

Mode 2; at the step, edge computed on the held byte; request for neutral, origin 1. Its **binding** changes the sequential gearbox (§4.2 point 4).

**Port: complete** (`select_gear = 0` on the edge). The rule "Neutral bound" is in §4.2.

### 4.5 TCOverride (H, `sub_57BE30`)

- Mode 2. **As long as it is held**, the step's traction control is not applied (the effective level is not changed; the HUD's aids page does not change, M). It also holds during the launch control, which forces the traction control to `LaunchVariables` & 3 (`spec_annexes_physique.md` §3.3).
- No message, no sound.
- Keyboard default O; present in the recent wheel files.

**Port: absent** (no input in `PhysInput`; the traction control is in `physics.c`).

### 4.6 Launch Control (H, `spec_annexes_physique.md` §3.2–§3.3)

Reminder of the new facts:
- mode 2 (held);
- the sound `VS_LAUNCH_CONTROL_TOGGLE` (55) plays **on arming** (state 0 → 1) **and on launch** (1 → 2), pitch 1 + 0.1·r₁, volume 1 − 0.15·r₂ (r₁, r₂ draws of the game's random generator, `sub_568AE0`);
- arming also requires the brake hold not to be in mode 2 already (stop in the pits);
- the message "Launch control is not available on this vehicle" is set again at each step as long as the command is held on a car without `LaunchEfficiency`.

**Port: partial.** `physics.c` has the state machine (`launch_step`, `phys_launch_control`) and `sound.c` the sound (`SOUND_EV_LAUNCH`); no `CTL_*` action calls it, the sound is not triggered, the condition "hold ≠ 2" is missing.

---

## 5. Pits, MFD and HUD: Pit Request, Pit Menu, Display Mode, HUD switches, direct pages

Behaviour: `spec_hud.md` §6, §8; `spec_lcd_tableau.md` §2.2; `spec_stands.md`. Additions and corrections:

- **Pit Request** (`sub_562EE0`, edge): stop state 0 or 4 → request (removes "Pitstop Unrequested" exactly, shows "Pitstop Requested"); state 1 → cancellation (the reverse); states 2 and 3 (in the lane, at the service) → nothing. Messages only if the car is in type 0. **Port: complete** (`race.c` `pit_update`).
- **Direct pages** (internal 126 to 132): confirmed **H** by the key objects: the key `Control - Vehicle Status` is binding 128, which opens **page 4 (aids)** and writes `HUD MFD` = 3; `Control - Driving Aids` is binding 129, **page 3 (state)**, `HUD MFD` = 4. In the game's menu, binding 128 is shown "Driving Aids" and 129 "Vehicle Status" (§1.1): the menu's label follows the effect, only the file's key is crossed. **Port: complete** (`hud.c` `hud_commands`, table `page_value`).
- **Display Mode** (edge + repeat): `spec_hud.md` §6. **Port: complete** (`step_page`).
- **Toggle HUD Stats Bar / Tachometer / Cycle HUD MFDs**: `spec_hud.md` §6. **Port: complete**.
- **Pit Menu Up / Down / Inc / Dec** (`sub_4B9B00`): page 2 → pit menu, **a single key per frame** in the order Up, Down, Inc, Dec; **pages 0 and 1**: Dec switches `Realtime Splits` (messages "Realtime Splits" / "Sector Splits") **independently** of the others; **page 1**: Up and Down shift the standings, **each on its own and even in automatic scrolling**; Inc cycles `Standings Func` 0 → 1 → 2 and sets the shift back to 0. In automatic scrolling (`Standings Func` = 2), beyond 5 cars, the shift moves on by one line when a timer of about 1 s runs out (it restarts at 1 s, at least 0.5 s); at 5 cars or fewer it stays at 0.
  - **Port**: Inc and Dec **complete** (with the port's addition: long press = page of the MFD); Up and Down **partial**: `hud.c` blocks Up / Down in automatic scrolling and handles only one key per frame on pages 0 and 1.

---

## 6. Settings in the car: bias, boost, limiter, ignition, starter

### 6.1 Bias Forward / Bias Rearward (H, `sub_461870`, `sub_56C040`, `sub_45FA00`)

- Mode 2, with a **repeat of the game's own**, counted in frame time: first step on the press, then, if held, a step after **0.5 s**, then a step every **0.06 s**. Each command has its timer, reset on release.
- **Bias Forward** = one notch **towards the front** (notch − 1 of the `RearBrake` setting, the rear share); **Bias Rearward** = one notch towards the rear (notch + 1). Bounds: first and last notch of `RearBrakeRange` (no wrap-around).
- **Both held together**: the setting goes back to a notch kept by the car, read as the **garage's notch** (M), at every frame as long as they are held; both timers are re-armed.
- Condition: the car allows the adjustment while driving (`OnboardBrakeBias` of `[CONTROLS]` of the HDV, read by `sub_5AB930`; 1 in the HDVs seen, 0 for the safety car; default when absent not read, M) **and** `RearBrakeRange` has at least 2 notches. Otherwise: "Onboard brake bias adjustment not available".
- Effect: the rear share r = min + step × notch is applied **at once** to the brake distribution (`spec_freins_moteur.md` §3). Message "Brake Bias (F:R) a:b" with a = 100 − 100·r and b = 100·r, one decimal, after removing the messages containing "Brake Bias (F:R)". No sound.
- The garage value is not rewritten (the garage's notch stays that of the loaded setup, M).

**Port: absent.** `physics.c` reads `RearBrake` (`set_val`), without a command; `garage.c` changes only the garage.

### 6.2 Increment / Decrement / Temporary Boost (H, `sub_56C1F0`, `sub_56C1B0`)

- **Increment / Decrement** (edge): if the car has an adjustable boost (at least 2 notches of `EngineBoostRange` and an availability flag of the car, M): chosen notch ± 1, bounded to [0; n − 1]; message "Engine Boost: k/n" (k = notch + 1), after removal by substring. Otherwise: "Engine boost adjustment not available".
- **Temporary Boost** (held): as long as it is held and the boost is available, the **applied** notch is the highest (n − 1); released, it goes back to the chosen notch. No message.
- At every frame, if the notch to apply differs from the applied notch, the game recomputes the boost's factors (torque × (1 + b·`BoostTorque`), power 8·b·`BoostPower`); limiter, fuel and wear follow b (`spec_annexes_physique.md` §3.4).
- Cars concerned among the installed ones: FBMW07 and Formula IS (`spec_physique_inventaire.md` §4.15.4).

**Port: absent.** `physics.c` takes `boost_step` at the garage's notch (`ENGINE.EngineBoost`); no command.

### 6.3 Speed Limiter (H, `sub_461870`, `sub_45F5F0`, `sub_56C000`)

- Edge. If the car has a limiter: switches **only if the ignition is on** and the car's Autopit aid is 0 (byte +0xA0, §23.2). Message: removal of the messages containing "Speed Limiter:", then "Speed Limiter: On" if the limiter is active, "Speed Limiter: Off" otherwise. Sound `VS_SPEED_LIMITER_TOGGLE` (54) when the state changes, pitch 1 + 0.1·r₁, volume 1 − 0.15·r₂.
- Without a limiter: "Pitlane speed limiter is not available on this vehicle".
- The message centre **is not cleared** (correction of `spec_controle_ia.md` §9.2, §19).

**Port: partial** (`race.c` `race_update`): switches without the ignition condition nor the test "car with a limiter", **clears the whole centre** (`hud_clear_messages`), no "not available" message, sound without a draw. The whole rule, the survey of the cars and the port of 23 November 2026: §23.

### 6.4 Ignition (H)

Edge; switches the ignition switch of the player's car (`byte_B1D6BE`), without condition, without message or sound. Effects: `spec_freins_moteur.md` §2.5–§2.6, `spec_lcd_tableau.md` §3.1. **Port: complete** (`phys_ignition_toggle`).

### 6.5 Starter (H)

Edge (one press runs the starter for the drawn duration, `spec_freins_moteur.md` §2.6); conditions: engine life, fuel, ignition, `OnboardStarter` or car in the lane below 1 m/s; the launch sets the ignition to 1. An assigned Starter binding turns off the automatic restart. **Port: complete** (`phys_starter`, `phys_set_starter_bound`).

---

## 7. Headlights, horn, mirror

### 7.1 Headlights (H, `sub_5A6500`)

- Edge; player's car in type 0 only; switches the state of the vehicle's headlights; removes the exact message "Headlights Are Now Required" and the messages containing "Turn On Headlights:" (night warnings of `sub_46B7D0`, `spec_meteo.md`).
- In type 1 / 2 (AI, network), the state comes from the AI or the network; AI headlights: `spec_meteo.md` §6.4.

**Port: partial**: `g_headlights` switched (`race.c`), without removal of the messages; the night warning itself is not ported.

### 7.2 Horn (H)

- Mode 2. As long as it is held (player's car in type 0, outside a dedicated server), the vehicle's "horn" flag is raised and the sound `VS_HORN` (57) is kept up at every frame (the sound plays as long as it is held). For the cars in type 1 / 2, the kept flag produces the same sound.
- Recording of the horn in the replay: not established (§19).

**Port: absent**; `sound.c` already has the voice `L_HORN` fed by `SoundCarState.horn`, never set to 1.

### 7.3 Toggle Mirror (H, `sub_4390B0`, `spec_perf.md` §1.3)

- Edge; only for the car's cameras of types 0 to 3 (nosecam, cockpit, TV cockpit, swingman) and if the mirror's view exists.
- In **cockpit without `Virtual Rearview In Cockpit`**: `Rearview` switches 0 ↔ 1; otherwise cycle 0 → 1 → 2 → 3 → 0 (1 centre and sides, 2 centre, 3 sides for the virtual mirrors).
- The mirror's view is turned on or off at once; when turned off, the mirror's texture is cleared once then no longer rendered.
- The value is written to the PLR (key `Rearview`).

**Port: absent** (`cockpit.c` and `race.c` read `Rearview` but no command changes it). Turning off the mirror **saves** its rendering (1 to 8 ms per frame measured on the console).

---

## 8. Seat and mirror: Adjust Seat Fore / Aft / Up / Down (H, `sub_461870`)

- Mode 2; only if the watched car is in **cockpit view**.
- **Without Shift**: adjustment of the **seat** (PLR keys `Seat Adjustment Aft` and `Seat Adjustment Up`, default 0, bounds **−0.1 to +0.1 m**). At every frame where the command is held: Fore → Aft − 0.02·dt, Aft → Aft + 0.02·dt, Up → Up + 0.02·dt, Down → Up − 0.02·dt (dt = frame time), bounded; that is **2 cm/s**.
- **With the keyboard's left Shift key held** (fixed key, not a command): adjustment of the **mirror** (`Mirror Adjustment Horizontal` / `Vertical`, same bounds and same speed): Fore → H −, Aft → H +, Up → V +, Down → V −.
- If a value changed: sound `VS_SEAT` (60) or `VS_MIRROR` (59) at every frame of the movement; message "Seat Position: x / y" or "Mirror Position: x / y" in rounded millimetres (x = −1000·Aft or −1000·H, y = 1000·Up or 1000·V), after removal by substring; the value is copied into the career's `[VEHICLE]` entry for the VEH of the watched car (`Seat=(Aft,Up)`, `Mirror=(H,V)` of the `.cch`).
- **Effect**: the cockpit's eye is moved by (0; Up; Aft) in the car's frame (`sub_58E2B0`: +y up, +z rear); the mirror's point of view by (H; V + Up; Aft) (`sub_58E350`). The options pages show these settings ("Default", "n cm Up / Down", "n cm Forward / Rearward", `sub_4DC180`).
- Values `10.000` of the player's `.cch` (out of bounds): meaning not established ("never set", M); the carrying of the career over to the PLR keys at a change of car is not followed (§19).

**Port: absent.** `career.c` reads and rewrites `Seat=` / `Mirror=` without connecting them; the PLR keys are not read; the sounds `SOUND_EV_SEAT` / `SOUND_EV_MIRROR` exist without a caller. On the Vita there is no Shift: the "mirror" branch can be reached only by a test word (without a binding, see §20).

---

## 9. Looks: Look Left / Right, Rear Look, Look Up / Down, Look Roll Left / Right

`spec_reglages.md` part C (angles, `Glance Rate`, cameras concerned). Additions (H, `sub_4390B0`):
- **Rear Look** is active if the command is held **or** if `Alternate Rearlook Activation` = 1 (default) and Look Left **and** Look Right are held together. It is forced to 0 for the internal cameras 5 and 6.
- The "Cam Tilt / Turn" terms count in the looks only **outside** the free view (§10.4).

**Port: complete** (`main.c`, `race.c` `glance_step`). `Alternate Rearlook Activation` is not read (§17).

---

## 10. Cameras and watched car

### 10.1 Driving, Onboard, Swingman, Spectator, Tracking, Push To change camera view

`spec_cameras.md` §1.1 to §1.10. Port: **Driving, Onboard, Swingman, Tracking complete** (`race.c` `press_driving` … `press_tracking`, buttons of the monitor); **Spectator partial** (no free view, §10.4); **Push To change camera view = Camera Change** (§1.9 of `spec_cameras.md`, own lock `byte_74EFE4`) **absent**.

### 10.2 View Next / Previous / Original Vehicle (H, `sub_43B830`, `sub_435E00`, `sub_43B8C0`)

- Edge. **View Next Vehicle**: the car whose **place** in the standings is the place of the watched car **minus 1** (the one ahead); **View Previous Vehicle**: place **plus 1** (the one behind). Wrap-around: before the 1st place it goes to the last (N = number of cars), after the last to the 1st; the empty slots are skipped; if there is no other car, nothing changes.
- **View Original Vehicle**: back to the player's car.
- Effect of the change of focus: `spec_cameras.md` §5.2.5 (no reload; onboard cameras of the new car reloaded; LOD; HUD of that car). The game also reads the onboard index again (`sub_436620`).
- Work in the car as at the monitor (camera handler). Each of the three first leaves the spectator mode and turns off the free view, like Driving / Onboard / Swingman / Tracking.

**Port: absent in the car.** The port follows an AI only at the monitor (`race.c` `follow_set`, `g_watch` chosen in the list); `race_watch_next` serves the replay's button and walks the order of the AIs, not the places.

### 10.3 Swingman Up / Down / Left / Right / Zoom In / Zoom Out / Reset

`spec_cameras.md` §1.6 (rates −0.5 / +0.5 rad/s, ±2 rad/s, ∓6 m/s, bounds `PitchLimits` / `RadiusLimits`, Reset = (−0.2; 0; 0)). Mode 2; only when the current camera is the swingman. **Port: absent.**

### 10.4 Toggle Free Move, Zero Free Move, Camera … (free view) (H, `sub_43B8E0`, `sub_439DD0`, `sub_436970`, `sub_436150`)

- **Toggle Free Move** (edge): turns on the free view if the session is running (state 5) and it is off; otherwise turns it off. Turning it on or off resets angles, angular speeds and offsets. During the playback of a replay, the game also captures or releases the mouse. **Spectator Cameras** turns on the free view; Driving, Onboard, Swingman and Tracking turn it off (`spec_cameras.md` §1.7).
- **Zero Free Move** (held): resets angles, angular speeds and position offsets as long as it is held.
- **Free view on** (at every frame, frame time dt):
  - **mouse**: heading += Δx × `Freelook Mouse Yaw Speed` × k, pitch −= Δy × `Freelook Mouse Pitch Speed` × k, with k = (vertical field of the current camera) / 1.309 rad (75°);
  - **keyboard, heading**: Camera Turn Left / Right (non-zero value) give an acceleration ∓`Freelook Keyboard Yaw Accel`; the heading speed is bounded to ±`Freelook Keyboard Yaw Speed`; without a key, it comes back towards 0 at `Freelook Keyboard Yaw Decel` per second;
  - **pitch**: Camera Tilt Up / Down, the same rule with `… Pitch Accel / Speed / Decel`; the pitch is bounded to ±π/2;
  - **roll**: Camera Tilt Left / Right, acceleration ∓4 rad/s², speed bounded to ±1.5 rad/s, return at 4 rad/s²;
  - **position**: Camera Move Forward / Backward / Left / Right / Up / Down shift the point of view along the camera's axes by value × speed × dt, speeds `Freemove Forward Speed`, `Freemove Right Speed`, `Freemove Down Speed` (2 m/s); **Camera Slow Move** multiplies them by 1 − 0.9 × its value (10 % when held); on the network, on one's own car, the offsets are bounded by the bounds of the keys `HMD … Range` (±0.35);
  - **zoom**: Camera Zoom In / Out change the camera's field (value × 0.9, `sub_43CCB0`, exact speed not read).
- **Free view off**: the Cam Move commands shift the rendered position for the frame only (`spec_cameras.md` §3.8), also for the mirror's point of view (`sub_58E350`); Cam Tilt / Turn add to the looks (§9).

**Port: absent** (the port has its own free look on the right stick, an addition of the port, to keep).

---

## 11. Replay, time, pause, restart

### 11.1 Instant Replay

`spec_replay.md` §5.1 (edge; only if the recorder is running; Escape or the command end it). Addition: ignored when the interface state `dword_AB8AE0` is 1, read as "exit menu open" (M). **Port: complete.**

### 11.2 Pause (H, `sub_48F620`, `sub_4634E0`)

- Edge, read in the main loop (menus included), except when `dword_AB8AE0` is 1 (exit menu open, M).
- In **multiplayer**: message "A multiplayer event can not be paused", nothing else.
- Otherwise, outside the monitor's delay (`Tape Delay`): switch of the **session's pause**; the sounds are paused or resumed. On resuming, the exact message "PAUSED" is removed.
- During the pause (and outside the exit menu): "PAUSED" is set again **at every frame** (so it stays shown); the frame's simulation time is 0 (physics, AI, clock frozen); the rendering and the cameras go on (the free view runs on the real time).
- The exit menu and the instant replay set the same pause in single player.

**Port: absent** (the port freezes the session only under the exit menu, `main.c` `g_drive_paused`).

### 11.3 Time Acceleration (H, `sub_48F620`, `sub_48E3B0`)

- Edge. Switches the game's time scale between **1** and **30**. The fixed key **Ctrl+T** does the same; **Ctrl+G** switches between 1 and **0.12** (slow motion); Ctrl+F cycles another display setting (0 to 3, not identified).
- Every frame: simulated time = real time × scale, **bounded to 0.5 s**; pause → 0. All the AI and the physics follow.
- In **multiplayer** or during the **playback of a replay file**, the scale is set back to 1 at every frame.
- No message; the scale stays until the next switch (persistence from one session to the next: M).

**Port: absent.** `main.c` advances the simulation at the real time, capped at 0.5 s per frame, with the port's catch-up cap (at most 4 steps per frame after 4 slow frames): at ×30, the console will not keep up (§20.6).

### 11.4 Restart Race (H, `sub_482F60`, `sub_463490`)

- Edge. Acts only if **all** these conditions are true: **race** session (type 7); phase **3** (formation) **or 5 to 8** (after the green, until the end); not on the network; no delay at the monitor; interface state `dword_AB8AE0` ≠ 1 and ≠ 2 (exit menu open, car removed: meaning M); no dedicated server.
- Effect: like the "Restart Race" choice of the exit menu (`spec_menus_seance_options.md` §2.9): end of the session (recording of the replay closed, results written), then restart flag (`byte_AB8AE7`) and the race starts again.
- Outside a race, or in phases 0 to 2 and 4: **nothing**.
- Keyboard default: unbound (the old `AZ Keyboard.ini` puts it on Y).

**Port: partial** (`race.c` `race_update`): in a race, `restart_race()` at any phase; **outside a race, sends the car back to the garage** (`to_start`), which the game does not do; conditions of phase and menu absent.

---

## 12. Display: labels, overlays, screenshot

### 12.1 Display Vehicle Labels (H, `sub_4BA630`)

- Edge. Switches the display of the labels and writes it to the PLR key `Display Vehicle Labels` (0 never, 1 single player, 2 network, 3 always; default 2): in single player bit 1 is set or cleared (bit 2 kept), on the network bit 2.
- **Drawing** (labels on; on the network also for the cars with a slow connection if the network option asks for it):
  - candidates: present cars whose control type is not 0 (the car driven by the local player therefore never has a label; under AI it has one), more than 3 m from the camera, except parked cars (less than 2 m from their place) apart from the watched car; range **400 m** for the track cameras (modes 1, 2, 4, 8, 9), **175 m** otherwise;
  - point: the car's position + (vehicle height + 0.25 m) along its up axis, projected on the screen; kept only inside the frame's margins;
  - sorted by distance, **3 at most**; under caution or in formation, the car to follow is placed first;
  - text: driver's name ("Safety Car" for the safety car); in a race after the first lap, if a flag not identified (`dword_75599C`) is raised, "number name (place)"; on the network, "[ping]" added;
  - size: 0.55 − 0.275 × distance / range, at the screen's scale.
- **Port: absent** (the key is not read).

### 12.2 Toggle Overlays (H, `sub_519BD0`)

Edge. Switches the PLR key `Broadcast Overlay` (0 / 1, default 1): the TV overlays (`spec_hud.md` §3, doubtful positions in this version, B). **Port: absent** (neither the key nor the overlays). The drawing of the overlays is specified nowhere: a note must be written before porting it.

### 12.3 Screenshot (H, `sub_48EFD0`, `sub_5CD000`; file name: `sub_604BD0`)

- Edge; read in the rendering and in the interface (menus included).
- File `GRAB_nnn.<ext>` (three digits) in `ScreenShotsDir` (default `UserData\ScreenShots\`); format `Screenshot File Type` of the PLR: 0 default (JPG), 1 BMP, 2 JPG, 3 PNG, 4 DDS. Numbering rule (first free number?) not read.
- Sound `<SoundDir>Ambient\screenshot.wav` played if the sound is loaded; otherwise, after a successful write, message "Screen Saved".
- Picture: the whole screen (HUD included, M).

**Port: absent** (`sound.c` has `SOUND_EV_SCREENSHOT`; no image encoder for writing).

---

## 13. The 11 aids (H, `spec_aides.md` §1.3)

Reminders: edge; one press goes to the next level, back to 0 beyond the smaller of the key's upper bound and the session's cap; **clears the message centre** then "<Aid>: Off / On / Low / Medium / High" (automatic gearbox: Off / Upshifts / Downshifts / On); aid not allowed: "<Aid> Disallowed" without clearing the centre; the label and the state (or "Disallowed") each go through the dictionary, joined by one space (`spec_aides.md` §1.3, read on 27 November 2026); the PLR key changes, then the copy in the car (`sub_5786A0`) is made again. Read in `sub_461870`: in the car, pause included, if there is a local car; not at the monitor (§22.2, which corrects what was written here).

**User's decision**: the aids are set in the options menu. The port does not offer them in the list and does not bind them (`controls.c` `k_aids`). **Port: absent** (the behaviour is not coded). See §20.3 batch 6 for the question asked. (Since 16 November 2026 the port has them, batch 6: `race.c` `aid_commands`, the commands in the list and bound by the player.)

---

## 14. Toggle AI Control

`spec_controle_ia.md` as a whole (edge; default I; player's car handed to the AI at once, back after `Driver Hotswap Delay`). Addition: its reading is mode 0 of `sub_4AB1D0` (edge, on the keyboard as on the buttons), which establishes the point left deduced in §2.2 of that note. **Port: absent**; plan in §9 of `spec_controle_ia.md`, taken up in batch 7.

---

## 15. Multiplayer and plugins (description; nothing useful offline unless stated)

| Command | Behaviour (H unless stated) | Offline |
|---|---|---|
| Driver Hot Swap | `sub_461870`: if the server allows the swaps (`Allow Hotswaps`), the car has more than one driver and it is driven by the player: choice of the next driver, deadline `Driver Hotswap Delay`, countdown "You Lose Control In: n seconds"; otherwise "HotSwapping Disallowed". The changes at the pit go through the `DRIVER:` line of the pit menu | a single person per car: nothing, or the message "HotSwapping Disallowed" if the permission flag is 0 offline (M) |
| Passenger Select | `sub_52D580` (network object): join a car as a passenger if the server allows it (`Allow Passengers`), otherwise "Passengers Disallowed"; also handles "You Gain Control In:" | nothing |
| Realtime Chat | `sub_52F7C0`: opens the "Chat:" line (typed on the keyboard, Enter sends, Escape cancels); "Chatting Disallowed" if the server forbids it | nothing |
| Quick Chat #1 to #12 | `sub_52F760`: sends the text `Quick Chat #n` of the PLR (first pressed), at most one every 0.667 s; label "Vote Yes / Vote No / Ping" for `/vote yes`, `/vote no`, `/ping` | nothing |
| External Signal Up … Cancel | no reader in the exe: values offered to the plugins under the names `SharedMemUp` … `SharedMemCancel` (boxes, external screens) | nothing |
| Toggle use of hardware plugins | `sub_539AF0`: turns the hardware plugins on / off, messages "Hardware Plugins Enabled" / "Hardware Plugins Disabled" (each removes the other, exact) | no plugins on the Vita: the messages only |
| Push To Talk Control for Voice Chat | `sub_54C4D0`: records the voice as long as it is held, plus 3 s, if the voice chat is active and the session running | nothing |

---

## 16. Reset Force Feedback (H, `sub_461870`)

Edge; message "Force Feedback Reset" and reset of the force feedback device (`sub_4B3C90`, `sub_4B3CD0`). The same reset is done every `Reset FFB Time` seconds if this key is > 0. **Not applicable** on the handheld Vita (no vibration motor); the message alone is possible.

---

## 17. Settings of the controller file that are not commands

Defaults and bounds: registration `sub_4A0310` (**H**). The column "Effect" refers to the notes when they already describe it.

| Key | Default | Bounds | Effect | Port |
|---|---|---|---|---|
| `Basic Controls` | 0 | 0–3 | preset (§1.5) | C (port choice: Custom / PS Vita) |
| `Analog Control Filter` | 0 | 0–31 | truncated mean of the axes (B.3.2) | A |
| `Filter Samples` | 3 | 3–10 | size of the filter | A |
| `Reset FFB Time` | 0.0 | 0–100 | periodic reset of the force feedback | NA |
| `Fixed Rate Inputs` | 1 | 0–1 | sampling thread at ~9 ms (B.3.1) | accepted difference: reading per frame (equivalent to 0) |
| `Auto Reverse` | 0 | 0–1 | `spec_aides.md` §8 | C |
| `Steer Ratio Speed` | 20.0 | 0–9999 | B.5.2 | C |
| `Speed Sensitive Steering` | 0.6 | 0–1 | B.5.3 | C |
| `Keyboard Layout Override` | 0 | 0–65535 | keyboard layout | NA |
| `Keyboard Weighted` | 0 | 0–1 | B.4.2 | C |
| `Keyboard Flags` | 1 | 0–7 | DirectInput mode of the keyboard | NA |
| `Keyboard Damping` | 1.6 | 0–16 | B.4.2 | C |
| `Keyboard Steering` | 0.2 | 0–1 | B.4.1 | C |
| `Keyboard Throttle` | 0.5 | 0–1 | B.4.1 | C |
| `Keyboard Brake` | 0.5 | 0–1 | B.4.1, also handbrake | C |
| `Keyboard Clutch` | 0.2 | 0–1 | §3.2 | A (no clutch) |
| `Mimic Steering` | 0 | 0–1 | force feedback imitating the aid (B.6) | NA |
| `Gear Select Button Hold` | 1 | 0–1 | mode of the direct gears and neutral on release (§4.3) | A |
| `Alternate Neutral Activation` | 0 | 0–1 | two paddles = neutral (§4.2) | A |
| `Alternate Rearlook Activation` | 1 | 0–1 | left + right = look back (§9) | A |
| `Steering Wheel Range` | 270 | 90–1440 | rotation of the drawn steering wheel | C |
| `Minimum Controller Buttons` | 2 | 0–32 | workaround for a DirectInput driver | NA |
| `HMD Pitch / Yaw / Roll Exponent` | 1.0 | free | head tracking | NA |
| `HMD Left/Right / Up/Down / Fore/Aft Range` | 0.15 | ±0.35 | head tracking; their **bounds** limit the free view on the network (§10.4) | NA |
| `Freelook Mouse Pitch / Yaw Speed` | 0.004 | free | mouse (§10.4) | NA (no mouse) |
| `Freelook Keyboard Pitch Speed` / `Accel` / `Decel` | 1.5 / 4.0 / 4.0 | free | §10.4 | A |
| `Freelook Keyboard Yaw Speed` / `Accel` / `Decel` | 1.5 / 4.0 / 4.0 | free | §10.4 | A |
| `Freemove Forward / Down / Right Speed` | 2.0 | ≥ 0 | §10.4 | A |
| `Axis [d, a] Dead Zone / Sensitivity / Center` | 0 / 0.5 / 0.5 | 0–1 | B.2 | C for X, Y, RX, RY of controller 0 (sticks); NA for the others |
| `[ Force Feedback ]` (`FFB Device Type`, `FFB Effects Level`, `FFB Gain`, `FFB Ignore Controllers`, effects of steering, throttle, brake, kerb, hit, springs per axis…) | defaults of `sub_4A0310`: type 0, level 0, gain 1.0, ignored 0… | bounds per key | DirectInput force feedback | NA on the handheld Vita; a PS TV with a DS3 / DS4 pad could vibrate (`FFB Device Type` 3 "rumble pad"): out of scope, to be decided |

Keys of the old files that the 1.255 exe does not register (ignored): `Options Num Controls` (99 in `AZ Keyboard.ini`).

Keys of the **PLR** tied to the commands: `Driver Hotswap Delay` (3.0 s, §14), `Seat Adjustment Aft` / `Up`, `Mirror Adjustment Horizontal` / `Vertical` (0, ±0.1, §8), `Rearview` (1, 0–3), `Virtual Rearview In Cockpit` (0), `Allow Rearview In Swingman` (0) (§7.3), `Broadcast Overlay` (1, §12.2), `Display Vehicle Labels` (2, 0–3, §12.1), `Screenshot File Type` (0, 0–4, §12.3), `Instant Replay Length` (20), `HUD`, `HUD Race Stats`, `HUD Tachometer`, `HUD MFD`, `LCD Display Modes`, `Standings Func`, `Realtime Splits`, `Automatic Pit Menu` (§5), `Exit Confirmation` (§11.4), looks (`Glance …`, `Look …`), aids (§13). Port: not read → `Seat …`, `Mirror …`, `Broadcast Overlay`, `Display Vehicle Labels`, `Screenshot File Type`; the others are read.

---

## 18. Errors or inaccuracies found in the other notes (without rewriting their section)

1. **`spec_controle_ia.md` §9.2 point 3**: "Do not clear the centre (the limiter clears it, not this command)". The limiter **does not clear** the centre: it only removes the messages containing "Speed Limiter:" (`sub_4B4A30` with a substring search). Only the switches of the aids clear the centre (`sub_4B57F0`). The port (`race.c`) has the same error.
2. **`spec_hud.md` §6, last point**: "A single key handled per frame (Up > Down > Inc > Dec)" holds only for **page 2**. On pages 0 and 1, Dec (Realtime Splits) is handled apart, and on page 1 Up, Down and Inc are each handled on their own; Up / Down also scroll in automatic scrolling.
3. **`spec_hud.md` §6** (labels 128 / 129 "swapped", M): established **H** by the key objects (§5). Clarification: the game's menu shows, for binding 128, "Driving Aids", and the menu's label therefore follows the effect; only the file's key is crossed. **§12** ("correspondence of the letters CC_ToggleMFDA..G ↔ controls 126..132"): A..G = 126..132 in order (names of the plugins).
4. **`spec_menus_seance_options.md` §6.3**: "one row per command, 133 commands (names of the controller file)". The game gives each binding its own **display name** (`sub_4A6EF0`: "Throttle", "Clutch", "LCD Mode", "Request Pit", "Look Behind", "Toggle HUD MFD", "Cam Move Slowly", "Vote Yes"…), which most likely serves as the label in the page (M); the order of the rows is not established (§19). **§12 points 8 and 9** and **§2.9** ("direct path of the command not traced"): Time Acceleration and Restart Race are established here (§11.3, §11.4); the Restart Race command acts only in a race, in phase 3 or 5 to 8.
5. **`spec_aides.md` §1.3**: "Handled only when the player drives". `sub_461870` runs during the whole real-time session as soon as there is a local car, pause included, but returns at the monitor (§22.2).
6. **`spec_cameras.md` §3.8** and uncertainty 11 ("Constants of the free view … not resolved"): resolved here (§10.4) by the keys `Freelook …` / `Freemove …` of the controller file. **§5.2.5**: the order of View Next / Previous (by places, Next = the car ahead) was not there.
7. **`spec_garage_moniteur.md` §8.1** ("steps and bounds not traced") and **`spec_annexes_physique.md` §3.4** ("Not followed"): established here (§6.1, §6.2).
8. **`PORTING.md` "Menus: commands"** says that the commands not served "stay in the list, without a default key; a key given to them is kept in the file, without effect": right for the port's state, nothing to correct; the list "Without a default key" of §13 will have to be completed as the batches go. (Corrected on 22 November 2026: neither quotation exists any more. The manual's section is "Menus: commands, presets, garage, replay", whose **List** gives the 133 commands, the 11 aids included, and says that a command the port does not serve yet stays in the list without a default key, its key kept in the file and read with the game's mode; the manual's §13 is the table of the Vita's bindings, with no list "Without a default key".)

---

## 19. Uncertainties

1. **Keyboard handler** not found: the exact meaning of the modes 0 / 1 / 2 for a key (one press, repeat, hold) is deduced from the table of the modes and from the uses. Without effect on the Vita (no keyboard), where the buttons follow the rule read (H).
2. **The game's commands page**: labels = display names (M); order of the rows (internal number, file order, or order of the calls of `sub_4A6EF0`) not established.
3. Flags not identified: ~~limiter (+0xA0 of the player's object must be zero)~~ (the Autopit aid, §23.2), availability of the boost (flag of the car next to `EngineBoostRange`), default of `OnboardBrakeBias` when the key is missing, field "last direct request" of the gears.
4. **Seat and mirror**: carrying of the values `Seat=` / `Mirror=` of the `.cch` over to the PLR keys at a change of car; meaning of `10.000`; exact unit of the mirror's adjustment (offset of the point of view in metres, M).
5. **Horn, labels, seat** in a replay: not followed.
6. `dword_75599C` (format of the labels, looks on other cameras): not identified, zero by default (M).
7. **Driver Hot Swap offline**: value of the permission flag in single player (M).
8. **Time Acceleration**: persistence of the scale from one session to the next; role of Ctrl+F.
9. **Screenshot**: rule of the number `nnn`, presence of the HUD.
10. ~~**Commands at the monitor** on the keyboard~~: resolved in §22 (the car's commands act in the car only; cameras, Instant Replay, Pause, Time Acceleration and the hardware plugins at the monitor too).
11. **TV overlays** (`Broadcast Overlay`): drawing not specified (`spec_hud.md` B).
12. Initial state of the labels on entering a session (derived from the bits of the PLR, M).
13. Values 2 and 3 of `Basic Controls`: DirectInput codes of the devices (not applicable on the Vita).

---

## 20. For the port (`game` read only, 14 November 2026)

### 20.1 Tally

| State | Number | Commands (file No.) |
|---|---|---|
| Complete | 34 | 0–3, 6, 19, 20, 23, 24, 33–36, 42, 43, 46–50, 69–71, 95–97, 99, 126–132 |
| Partial | 10 | 4, 5 (paddles), 7 (Reverse Gear), 21, 22 (Pit Menu Up / Down), 26 (Launch Control), 27 (Speed Limiter), 38 (Restart Race), 45 (Headlights), 98 (Spectator) |
| Absent, to port | 65 | 8–14, 15, 16, 25, 28–32, 37, 39, 40, 41, 44, 51–54, 55, 56, 57–67 (aids, decision), 68, 72, 92–94, 100–106, 107–121, 124 |
| Not applicable on the Vita | 24 | 17, 18, 73, 74–85, 86–91, 122, 123, 125 |

What the port already has: the list of the 133 names and their lines in `PS Vita.ini` (`controls.c` `k_cmds`, `read_bindings` / `write_bindings`), the waiting for an input and the duplicates (`controls_feed_capture`), 44 `CTL_*` actions read by `controls_read` (edge = value > 0.5 after ≤ 0.5, for the buttons **and** the axes), `main.c` `drive_frame` → `RaceInput` / `HudInput`, the digital ramps, the launch control machine (`physics.c`), the sound voices of the horn, the seat, the mirror, the screenshot (`sound.c`), `Seat=` / `Mirror=` in `career.c`.

### 20.2 Common principles (for all the batches)

- **No new default binding** (user's decision, 14 November: "no need to bind them to keys, we just need to have them"). Each ported command stays `(0, 89)`, is bound in the commands page as in the game; `defaults()` and the port's existing bindings do not change; `Basic Controls = PS Vita` binds nothing more.
- **Reading like the game** (§1.3): mode 2 = the held value; modes 0 and 1 = edge on a button; **half-axis: "pressed" at every frame beyond 0.5**, for all the modes (today the port makes an edge on the axes: to correct in batch 0; visible consequence, as on the PC: an edge command bound to a stick acts at every frame as long as it is pushed — without effect for the port's current defaults, Swingman Camera doing nothing when already in swingman).
- **Direct gears**: mode 2 or 0 according to `Gear Select Button Hold`, read again at each loading of the controller file; flag "a direct gear is bound".
- **Messages**: level 3 and exact removal / by substring / clearing as in §1.6; `hud.c` needs a removal function **by substring** (`hud_message_remove` is exact).
- **Sounds**: `VS_*` numbers of `spec_effets.md`; draws of pitch and volume of §4.6 / §6.3.
- **Cost**: each batch writes a `prof` line if it adds more than 0.05 ms per frame.
- **Harness**: any batch that touches `physics.c` runs `sim.exe wall` again; the reference of `AGENTS.md` must stay identical (default commands zero).

### 20.3 Batches (grouped by files)

**Batch 0 — Base of the commands and loop** (alone, first)
- Files: `controls.h`, `controls.c`, `main.c`, `race.h`, `hud.h` / `hud.c` (removal by substring only), `physics.h` (new fields of `PhysInput` and declarations), `physics.c` (only empty functions added at the end, filled in batch 1), `race.c` (the dispatcher of the commands in the car, after the order of `sub_461870`, which calls functions of the following batches), `glview.h` / `glview.c` and `race.c`: only empty call points for the screenshot, the labels, the free camera.
- Content:
  - an action for **each of the 133 commands** (enumeration in the file's order), with its internal number and its mode (§1.3); `controls_read` gives value, pressed (according to the mode) and edge; rule of the axes;
  - `Gear Select Button Hold`, the "gears bound" flag, direct gear request (§4.3), sequential direction with "both paddles" and `Alternate Neutral Activation` (§4.2), `Alternate Rearlook Activation` (§9), digital clutch `Keyboard Clutch` (in `digital_inputs`) or axis;
  - `RaceInput` carries all the commands in the car; `PhysInput` receives clutch, direct request, Neutral bound, TC Override, Launch Control;
  - **Pause** (§11.2) and **Time Acceleration** (§11.3, with Ctrl+T / Ctrl+G not applicable: no keyboard) in the loop of `main.c`; `race.c`: pause of the session and of the sound, "PAUSED";
  - commands not applicable that only show a message: Toggle use of hardware plugins, Reset Force Feedback, Driver Hot Swap ("HotSwapping Disallowed", M);
  - aids: action created, **not offered in the list and not bound** as long as the user has not decided (batch 6);
  - generic test word `cmd=` (§20.7).
- Depends on: nothing. Run-time cost: < 0.02 ms per frame (the unbound commands read nothing).

**Batch 1 — Gearbox, clutch, onboard settings** (`physics.c` only)
- Clutch pedal (§3.2) in `trans_controls` and the starter; direct gears and neutral on release (§4.3); sequential rules "Neutral bound" and bounds (§4.2); TC Override (§4.5); Launch Control: condition "hold ≠ 2", sound events on arming and on launch (§4.6); limiter: conditions (ignition, car with a limiter), "not available" message, drawn sound (§6.3); brake bias (§6.1) with its messages; boost: notches, Temporary Boost, factors k_T / k_P recomputed (§6.2).
- The messages go through the existing mechanism (`phys_take_message`); the repeat timers of the bias follow the **frame** time (called by the dispatcher of batch 0).
- Depends on: batch 0. Possible in parallel with batches 2 and 5. Cost: < 5 µs per step. Harness `sim.exe wall` unchanged; a harness mode that chains R, N, 1, 2 by direct gears and two notches of bias is advised.

**Batch 2 — Cabin** (`race.c`, `cockpit.c`, `career.c`)
- Seat and mirror (§8): cockpit's eye, mirror's point of view, PLR keys, sounds, messages, copy into the career; Toggle Mirror (§7.3); Horn (§7.2: `SoundCarState.horn`); Headlights: removal of the messages (§7.1); Restart Race: conditions of §11.4 and **no more return to the garage outside a race** (a change visible to the player, conforming to the game); Speed Limiter: no longer clear the centre.
- Depends on: batch 0. In parallel with batches 1 and 5. Cost: zero; Toggle Mirror at 0 **saves** the mirror's rendering.

**Batch 3 — Cameras** (`race.c` camera blocks, `spin.c`)
- View Next / Previous / Original in the car, by places (§10.2); Camera Change (`spec_cameras.md` §1.9); swingman settings (§10.3); complete free view: Toggle / Zero Free Move, Camera Move / Tilt / Turn / Zoom / Slow Move (§10.4), Spectator with free view.
- Depends on: batch 0; after batch 2 (same `race.c`). Cost: < 0.01 ms; watching another car **in cockpit** loads and draws its interior if it exists (`Load Opponent Cockpits`, `spec_cameras.md` §5.3): memory and triangles to watch on the console.

**Batch 4 — Labels and overlays** (`hud.c`, `race.c` for the projection)
- Display Vehicle Labels (§12.1); Toggle Overlays (§12.2: the switch; the drawing waits for a note on the overlays).
- Depends on: batch 0; after batch 3. Cost: ≈ 0.05 to 0.1 ms per frame when the labels are on (projection of all the cars, 3 texts).

**Batch 5 — Screenshot** (`glview.c` reading of the picture, a new module writing BMP / JPG / PNG / DDS pictures, `CMakeLists.txt`)
- §12.3; writing to the card in a thread (`thread.c`) so as not to freeze the frame; zlib is already in the chain for the PNG; a baseline JPEG encoder is to be written (original code).
- Depends on: batch 0 (call point). In parallel with everything. Cost: one-off; reading 960 × 544 (2 MiB) + encoding estimated at 0.1 to 0.4 s on the A9, writing at ~1.5 MB/s measured on the card (BMP 1.5 MB ≈ 1 s, JPG ~0.1 MB).

**Batch 6 — Aids** (`race.c`: the body of the 11 switches; `settings.c` if needed)
- §13: levels, caps, messages, clearing of the centre, PLR keys, copy into the car (already read again by `physics.c` at each step).
- **To be decided by the user**: show them in the commands page (unbound, like the game) or keep them hidden (the project's current rule). In both cases, no default key.
- Depends on: batch 0; after batch 4. Cost: zero.

**Batch 7 — Toggle AI Control** (`race.c`, `ai.c`, `physics.c`, `spin.c`, `hud.c`, `results.c`)
- Plan of §9.2 of `spec_controle_ia.md` (its steps 1 and 2 are already done by batch 0).
- Depends on: batches 0 and 1 (same `physics.c`); alone while it touches `race.c`. Cost: `spec_controle_ia.md` §9.5 (about −3.4 ms per step while the AI drives).

### 20.4 Advised order

1. **Batch 0** alone.
2. In parallel: **batch 1** (`physics.c`), **batch 2** (`race.c`, `cockpit.c`, `career.c`), **batch 5** (`glview.c`, new module).
3. **Batch 3** (after batch 2).
4. **Batch 4**, then **batch 6** (once the question is decided).
5. **Batch 7** (Toggle AI Control) when the user asks for it (after batch 1).

Reason: batch 1 and the pause / acceleration of batch 0 change the driving the most; batch 2 brings a performance gain (mirror turned off); cameras, labels and screenshot come next.

### 20.5 Bindings on the Vita

**No binding offered.** All the new commands stay `(0, 89)` and are set in the commands page; the port's current bindings (§13 of `PORTING.md`) do not change. Two consequences to know:
- the adjustment of the **mirror** by the seat commands needs the keyboard's Shift key (§8): without a keyboard on the Vita, it can be reached only by the test word `mirroradj` (or later by a user's decision);
- Ctrl+T and Ctrl+G (fixed keys of the PC) have no equivalent; Time Acceleration stays the command to bind.

### 20.6 Estimated cost

| Batch | Effort (agent) | Cost per frame on the console |
|---|---|---|
| 0 | medium | < 0.02 ms; Time Acceleration ×30 would ask up to 30 steps per frame: the port's catch-up cap (4 steps after 4 slow frames) will limit the real acceleration to about ×2 to ×4 on the console (to measure, line `cmd timeacc:`) |
| 1 | medium | < 5 µs per step |
| 2 | medium | zero; mirror turned off: −1 to −8 ms |
| 3 | large | < 0.01 ms; cockpit of a watched AI: memory and drawing to measure |
| 4 | medium (+ note on the overlays) | 0.05–0.1 ms with labels |
| 5 | medium (JPEG encoder) | one-off: 0.1–0.4 s of encoding, writing in a thread |
| 6 | small | zero |
| 7 | large | `spec_controle_ia.md` §9.5 |

### 20.7 Test words for Vita3K (`autotest.txt`)

Constraint: `autotest_read` looks for the words with `strstr`. No word below contains an existing word (`race`, `drive`, `log`, `fine`, `laps=`, `track=`, `veh=`, `rfm=`, `camtest`, `camview=`, `gartest`…) nor is contained in one of them. The names of commands are written with their case ("Race" with a capital does not trigger `race`).

- **Batch 0**:
  - `cmd=<Name>@<t>[+<d>]` (repeatable): simulates the command `<Name>` (name of the key without "Control - ", spaces replaced by `_`, or `#<n>` = file No.) t seconds after getting into the car, held d seconds (by default one frame), **by the same reading path** as the pad (mode, edge, axis). Journal: `cmd: t= name (file n, internal i, mode m) value pressed` at each change.
  - `cmdtest`: presses once each command bound to nothing, in the file's order, every 0.5 s; checks that none crashes and logs the visible effect (message, state).
  - `pausetest`: Pause at 20 s then at 25 s; expected: session clock frozen 5 s, "PAUSED" shown, sounds cut, then resuming and message removed.
  - `timeacc`: Time Acceleration at 20 s then at 40 s; journal `cmd timeacc:` real time, simulated time, steps per frame, catch-up cap.
- **Batch 1** (with `veh=` of a car that has boost and launch control, for example `veh=form06_01.veh` if the Vita3K copy has it, otherwise `rfm=OWChallenge06.rfm` for the bias):
  - `geartest`: direct gears 1, 2, 3, then none held (neutral with `Gear Select Button Hold` = 1), reverse, and an upshift with the paddles with and without Neutral bound; journal aimed gear, engaged gear, type of the last shift;
  - `clutchtest`: stopped in 1st, Clutch In held 3 s then released; expected: no stall as long as held, c comes back in 0.5 s;
  - `biastest`: Bias Forward ×3, then Bias Rearward held 1.2 s (1 + 12 notches expected, bounded), then both together (back to the garage's notch); journal of the notches and of the text "Brake Bias (F:R)";
  - `boosttest`: Increment ×2, Decrement ×1, Temporary Boost held 3 s; journal chosen / applied notch, k_T, k_P, text "Engine Boost:";
  - `tcotest`: TC Override held 2 s at full throttle with the traction control at level 3; journal slip of the driven wheels with and without;
  - `launchtest`: in neutral, stopped, Launch Control held 3 s then released; journal states 0 → 1 → 2 → 0, sound, computed clutch.
- **Batch 2**:
  - `seattest`: Adjust Seat Fore 3 s (−0.06 m expected, bounded to −0.1 with 6 s), Up 2 s; journal of the eye, of the message, of the career;
  - `mirroradj`: the same commands with a simulated Shift: adjustment of the mirror;
  - `horntest`: Horn held 2 s; journal of the voice `L_HORN`;
  - `mirrortest`: Toggle Mirror ×4 in cockpit then in TV cockpit; journal `Rearview`, mirror's view active, rendering time of the mirror;
  - `lighttest`: Headlights ×2 at night (`weather=` or late hour); journal headlights and removed messages;
  - `restarttest`: Restart Race in practice (nothing), in a race before the formation (nothing), after the green (race restarted, results written).
- **Batch 3**:
  - `viewtest`: View Next ×3, View Previous ×1, View Original, in a race; journal place, driver and camera of the watched car;
  - `freecam`: Toggle Free Move, Camera Turn Left 1 s, Tilt Up 0.5 s, Move Forward 2 s with then without Slow Move, Zero Free Move, Toggle Free Move; journal angles, speeds, offsets;
  - `swingadj`: in swingman, Up, Left, Zoom Out 1 s each then Reset; journal radius and offsets;
  - `camchange`: Push To change camera view ×5; expected nosecam → cockpit → TV cockpit → swingman → nosecam.
- **Batch 4**: `labeltest` (Display Vehicle Labels in a race, journal of the 3 labels: name, distance, size); `overlaytest` (switch of `Broadcast Overlay`).
- **Batch 5**: `shottest` (Screenshot for each `Screenshot File Type` 0 to 4; journal name, size, durations of reading, encoding, writing).
- **Batch 6**: `aidtest` (each aid once then until back to Off; journal messages, PLR keys, effective levels; a capped aid → "Disallowed").
- **Batch 7**: `aitoggle` (§9.4 of `spec_controle_ia.md`).

All these tests are made on `track=Brianza_JR`, with `race drive log`, without touching the profile (prefer `rfm=` / `veh=`). The real gains (Time Acceleration, mirror turned off, screenshot) are measured on the console, not in Vita3K.

### 20.8 Documentation to update by each batch

`PORTING.md`: §13 (the Vita's bindings; Corrected on 22 November 2026: there is no list "Without a default key" there, §18 point 8), "Menus: commands, presets…" (the commands served), the sections of the modules touched; test word line added to the list of the words.

---

## 21. Additions of 16 November 2026: read in the exe for batches 1 to 6

Working copy `p1_frmot/rf.i64` (outputs `p1_frmot/k3.txt` to `k23.txt`; `cmd.txt` put back as it was). Behaviour only; no code of the exe is reproduced. H unless stated.

### 21.1 Gearbox at the step (`sub_57BE30`, `sub_56C330`)

1. **Sequential direction**: Shift Up alone +1, Shift Down alone −1, both: 0, or with `Alternate Neutral Activation` a request for neutral and the direction 2. The filters (§4.2 point 3) **set the direction itself to 0** when they refuse; the `Repeat Shifts` filter acts only if the kept direction of the previous step was 0 (a new press). Then: if the kept direction was 2, it takes the step's direction; a request goes only if the direction differs from the kept direction and is not 2; the kept direction becomes the step's. Consequence: a request refused by a filter is requested again at the next step as long as the paddle is held.
2. **Neutral**: the request goes at the step where the byte (or the pair of direction 2) goes from 0 to 1 (the kept byte follows both ways).
3. **Launch control**: armed at the **start** of the step (state 1), the step's sequential request is dropped; the step that arms does not drop it.
4. **Order** after the automatic gearbox: the direct gear (if it is at least −1, differs from the **last requested gear** and, for neutral, if the **last shift was of type 1**); a gear beyond the last forward gear becomes neutral; origin 1. Otherwise the sequential request (rule "Neutral bound" of §4.2). Then, apart, the Neutral request (origin 1).
5. **Type of a request** (`sub_56C330`): origin 0 → 3 for an upshift, 2 otherwise (neutral counts as a downshift); origin 4 (automatic gearbox) → 6 or 5; any other origin (direct gear, Neutral) → **1**, whatever the direction. The last requested gear and its date are kept with it.
6. **TC Override**: the step's traction control is applied only if its level is non-zero **and** the byte is not raised. The cut (throttle before minus throttle after) is kept for sound 58.
7. The brake hold in mode 2 (which prevents arming the launch control) is set by no constant write found; the port does not have this mode (M).

### 21.2 Commands of a frame (`sub_461870`)

- **Speed Limiter** (`sub_45F5F0`, `sub_56C000`, `sub_568A70`): switches if the ignition is on, the byte +0xA0 of the player's object is zero (the car's Autopit aid, §23.2) and the car has a limiter; sound 54 (pitch 1 + 0.1·r₁, volume 1 − 0.15·r₂, draws from the game's tables) plays at the change. Then, on a car with a limiter, removal by substring of "Speed Limiter:" then "Speed Limiter: On" or "Speed Limiter: Off" (the state, changed or not); without a limiter, "Pitlane speed limiter is not available on this vehicle". In the step, Autopit in the pit lane sets the switch to 1 (with the sound): to be followed by the physics module.
- **Bias** (`sub_56C040`, `sub_45FA00`): the repeat is a timer per command (0: first step; positive: advance of the frame time, a step beyond 0.5 s then restarts at 0.5 − t; negative: goes back, a step beyond −0.06 s); both held: the garage's notch at every frame and both timers at 10⁻⁹. Available if `OnboardBrakeBias` of the HDV (**1 by default**, constructor `sub_5AA540`) **and** the bit 0x20 of the session's mask of allowed settings (`dword_B237B8`: everything allowed outside the network, otherwise the mask of the parc fermé, `sub_5BC880`) and at least 2 notches. Message "Brake Bias (F:R) %4.1f:%4.1f" (front, rear in %), removal by "Brake Bias (F:R)".
- **Boost** (`sub_56C1F0`, `sub_56C1B0`): available with the bit 0x80 of the same mask and at least 2 notches of `EngineBoostRange`; "Engine Boost: k/n". Applying a notch b: torque × (1 + b·`BoostTorque`), power term 8·b·`BoostPower`. Temporary Boost held: the last notch if available (otherwise nothing); released: the chosen notch; applied only when it differs.
- **Seat and mirror**: 0.02 m per second of frame time (`dbl_9D5C70`), bounds of the PLR key, nothing at a bound; left Shift (key 42) held: the mirror; the text is "%s %d / %d" on "Seat Position: " (with its space: two spaces in the message), x = rounding of −1000·Aft, y = rounding of 1000·Up; sound 60 (seat) or 59 (mirror); copy into the career's `[VEHICLE]` entry of the watched car.
- The 11 aids: `sub_4610D0` with the labels "Steering Help:" … "Auto Clutch:".

### 21.3 Cameras (`sub_43B8E0`, `sub_4390B0`, `sub_433A30`, `sub_43A270`, `sub_43B830`, `sub_435E00`, `sub_439DD0`, `sub_43CCB0`)

- **Order per frame**: Push To change camera view (its lock is re-armed when the byte falls back), Driving, Onboard, Swingman, View Previous (place + 1), View Next (place − 1), View Original, Spectator, Tracking, then Toggle Free Move (turns on if the session is running, state 5, and it is off; otherwise turns off), Zero Free Move held (everything at zero, the rest skipped), otherwise the free view, when on, advances. After a change of watched car: the onboard index bounded again.
- **Free view** (speeds on the frame time): mouse (Δx·`Freelook Mouse Yaw Speed`·k on the heading, −Δy·`Freelook Mouse Pitch Speed`·k on the pitch, k = vertical field of the camera / 1.309); Cam Turn Left / Right give ∓`Freelook Keyboard Yaw Accel`·dt (non-zero value, without proportion), Tilt Up / Down ±`… Pitch Accel`·dt, Tilt Left / Right ∓4·dt; without acceleration the speed comes back towards 0 by `… Decel`·dt (4 for the roll) without going past it, otherwise it is bounded to ±`… Speed` (1.5 for the roll); angles + dt·speed; heading brought back into ]0; 2π], pitch bounded to ±π/2. Movements (`sub_439DD0`, over 2·dt for a car camera, 5·dt for a track camera): forward / backward at `Freemove Forward Speed`, right / left at `… Right Speed`, down / up at `… Down Speed`, × (1 − 0.9·Camera Slow Move), along the camera's axes, kept; zoom: field × (1 ∓ 0.9·value·dt'), refused if the horizontal field exceeds 170° or if the vertical one falls to 3°; on the network on one's own car, offsets bounded by the bounds of the keys `HMD … Range`.
- **Free view off**: Cam Move shifts the drawn position for the frame only by (right − left)·`HMD Left/Right Range`, (down − up)·`HMD Up/Down Range`, (forward − backward)·`HMD Fore/Aft Range` along the camera's axes (car and track cameras); Cam Tilt / Turn add to the looks.
- **Looks** (`sub_4390B0`): the **values** of the commands (not the byte): pitch = (Look Up − Look Down [+ Tilt Up − Tilt Down]) × `Look Up/Down Angle`, heading = (Look Right − Look Left [+ Turn Right − Turn Left]) × `Glance Angle` + `Lookahead Angle`·steering + drift gap, roll = `Leanahead Angle`·steering + (Roll Right − Roll Left [+ Tilt Right − Tilt Left]) × `Look Roll Angle`.
- **Toggle Mirror**: types 0 to 3 with a mirror view; outside the cockpit or with `Virtual Rearview In Cockpit`, (Rearview + 1) mod 4, otherwise 0 ↔ 1; the mirror's view turned on, or turned off and its target cleared once.
- **Swingman** (type 3): Up, Down (pitch), Left, Right (heading), Zoom In / Out (radius ±6 m/s, `sub_4408B0`) per held frame; Reset: offset (−0.2; 0; 0).
- **Camera Change** (`sub_43A270`): as §1.9 of `spec_cameras.md`.

### 21.4 Labels, overlays (`sub_4BA630`, `sub_519BD0`)

- Display Vehicle Labels: in single player bit 1 switched (bit 2 kept), on the network bit 2. The game's font at the screen's scale (800 × 600) × (0.55 − 0.275 × distance / range); margins of the frame (M on their values); "%d %s (%d)" (number, name, place) in a race after the first lap if `dword_75599C`, otherwise the name; "[ping]" on the network.
- Toggle Overlays: `Broadcast Overlay` 0 / 1. `sub_519BD0` then plays the sequences of TV overlays (three queues, `sub_519AC0`): their drawing is not a command (module of the HUD).

### 21.5 Fixed keys of the main loop (`sub_48F620`, `sub_48E3B0`, `sub_48D990`)

**Left** Ctrl (29) held and F (33) pressed: a display counter 0 → 3 (`sub_48D990`: a text at the top right at 900/1024 or 992/1024 of the width, and a flag of the rendering engine in 2 and 3; a debugging display, M); Ctrl + G (34): scale 1 ↔ 0.12; Ctrl + T (20): 1 ↔ 30; on the network or in replay playback, the scale set back to 1.

### 21.6 Screenshot (port)

The game writes `GRAB_nnn`; the rule of the number was not read (the port takes the first free one, M); quality of the JPG not read (the port: 90, M).

---

## 22. Additions of 23 November 2026: where each command acts (car, pause, monitor, instant replay)

Behaviour only; no code of the exe is reproduced. H unless stated.

### 22.1 The two times of a frame (`sub_48F620`)

The game keeps two times a frame: the frame's real time (`dbl_9D5C70`) and its simulated time (`dbl_9D5C78`): the real time multiplied by the Time Acceleration scale (`dbl_9D5C54`), bounded to 0.5 s, and **zero in the pause**. The brake bias's repeat (`sub_45FA00`) and the seat's and mirror's adjustment count on the real time: they move during the pause. The periodic reset of the force feedback (`Reset FFB Time`) counts on the simulated time.

### 22.2 The car's commands: in the car only, pause included (corrects §1.4, §13, §18 point 5 and uncertainty 13 of `spec_controle_ia.md`)

- The flag `byte_AB8ADC` is 1 while the interface (the monitor) is shown: the session's loop (`sub_463F90`) runs the camera manager and another rendering there, but not the reading of the HUD's commands (`sub_4BAE20`).
- `sub_461870` (Reset Force Feedback, the 11 aids, Pit Request, Speed Limiter, the bias, the boost, Ignition, Starter, the seat and the mirror, Toggle AI Control, Driver Hot Swap) **returns at once at the monitor**, as when there is no local car (`byte_73476D`). These commands therefore act in the car only: at the monitor, I (Toggle AI Control), F1 (an aid) or S (Pit Request) do nothing. The table of §1.4, the reminder of §13, point 5 of §18 and uncertainty 13 of `spec_controle_ia.md` said the opposite.
- The world loop (`sub_4625A0`), which calls `sub_461870` at its head, runs on the other hand **at every frame, pause included**: it is skipped only in playback mode (`dword_7508EC` = 2: an instant replay or a file played back). **In the pause all these commands act** as when the session runs, on a zero simulated time: an aid changes level, the pit stop is requested, the limiter toggles, the bias changes (and repeats on the real time), the seat moves, Toggle AI Control arms its switch (which happens at the resumption, the session's clock being frozen).
- Toggle Mirror, read by the camera manager, acts in the pause too.
- Restart Race (`sub_482F60`, called at every frame by `sub_48B630`): in the car only (`byte_AB8ADC` zero), with the conditions of §11.4; the pause does not stop it.
- Toggle use of hardware plugins (`sub_539CC0`, at every frame of the session): in the car and at the monitor.

### 22.3 The camera manager: in the car, at the monitor and during an instant replay (completes §10)

- `sub_43C7B0` is called at every frame of the session in both branches of `sub_463F90`, in the car as at the monitor, instant replay included. It reads its commands (`sub_43B8E0`) except while the automatic director is armed (it then calls `sub_43C210` in their place) or while the Replay Studio locks them (`byte_74EF6C`, set by the studio, and its states 2 and 3).
- At the monitor, therefore: the five camera commands, View Next / Previous / Original Vehicle (on the car the monitor watches), Push To change camera view, Toggle / Zero Free Move and the free view, the swingman's adjustments, the looks. During an instant replay in the car, all these commands too: View Next changes the car the replay follows.
- At the end of an instant replay in the car (`sub_44AD50`, `byte_AB8ADC` zero), the watched car, the camera, the spectator mode's flag and the free view's switch take back the value they had at its start (`sub_44AB70` keeps them); setting the switch again puts the free view back to zero. At the monitor, nothing is given back.

### 22.4 Instant Replay (completes §11.1 and `spec_replay.md` §5.1)

- Read by `sub_4527B0` at every frame of the real-time session, in the car as at the monitor, **only while the session records** (mode 1). `sub_4524D0` decides it at the session's start: `Record Replays` **or** `Record Hotlaps` of the PLR (outside a dedicated server and the demo mode). Both at 0: the command does nothing, anywhere.
- A press, the exit menu closed (`dword_AB8AE0` other than 1), raises a request; `sub_44DDE0` starts the instant replay if the session is single-player or the monitor is shown, and if the recorder has data. In the car in single player the session is paused (the black bands close); at the monitor no pause: it is the monitor's tape delay; in the car in multiplayer, nothing: the one case where the command does not work.
- During the instant replay, the command, or Escape, ends it.
- The profile of these checks (as the game wrote it on 23 November 2026) holds `Record Replays="0"` and `Record Hotlaps="0"`: by the exe, the game shows no instant replay there either (to be checked in the real game, §22.7).

### 22.5 Pause and Time Acceleration (completes §11.2, §11.3)

- Pause (`sub_48F620`), the exit menu closed: in multiplayer, the message; otherwise the toggle happens only if (the session is not a race, **or** its phase is before the green, 0 to 4, **or** the player is in the car) **and** (no tape delay at the monitor, or the monitor shown). **At the monitor, a race therefore cannot be paused from the green to the end.** The loss of the focus pauses by another path, without this condition.
- Read again on 27 November 2026 (copy `p2_rg2`) after the user's check (the monitor can be paused after the green and before it, the session's time reading "Suspendu", his picture of a practice): the condition is the one above. The flag of "the monitor shown" (`byte_AB8ADC`) is the interface object's (`unk_AB8AD4` + 8, written only by `sub_4BB990`): set when the monitor's page opens with the session (`sub_4BC330`) and on each way back to it (`sub_4BC7C0`), cleared when the player gets in (`sub_4BC3B0`). The phase (`dword_9C8150`) and the session's type (7 the race) are those of `sub_48EB50` and `sub_4C9790`. The monitor's session time says "Paused" only outside a race (`sub_4C9790`, `spec_menus_seance_options.md` §2.7): the "Suspendu" seen is a practice's, where the pause is allowed before and after the green, as in the port. The user's check agrees with the reading; a race paused at the monitor after its green is left to check (§22.7 point 4: in a race, the text keeps its laps).
- Time Acceleration and the keys Ctrl+T / Ctrl+G: neither in multiplayer nor in playback mode (the scale is set back to 1 there). Pause stays read in playback mode.

### 22.6 A defect of the port found while checking (not a rule of the game)

The port keeps the commands of a frame without a step for the next frame that has one (`PORTING.md`, "Commands of a frame without a step"). Those its commands' loop already takes at every frame (the 11 aids, Push To change camera view, View Next / Previous / Original Vehicle, Toggle Free Move) were kept too: a press read on a frame without a step acted twice. On a PC beyond 60 frames per second (at 165 frames per second two frames in three have no step), an aid went two levels up, Toggle Free Move did nothing and View Next skipped a car. The game acts once a press.

### 22.7 To be checked in the real game

1. RECORD REPLAYS and Record Hotlaps Off, in the car: R shows nothing; RECORD REPLAYS On: R shows the instant replay, in the car and at the monitor.
2. At the monitor: Insert, Home, Page Up, End, Page Down change the monitor's camera; keypad + / − / Enter the watched car.
3. In the pause, in the car: F1 changes an aid, S requests the stop, L toggles the limiter. Seen on 27 November 2026: the aids change in the pause, the headlights switch, the horn is silent (§22.9).
4. At the monitor, during a race after the green: P does not pause. Seen on 27 November 2026 in a practice: P pauses at the monitor after the green and before it, "Suspendu" in place of the time, as read (§22.5); a race after its green is still to check.
5. Restart Race bound to a key and pressed in the pause during a race: the race starts again (not ported).

### 22.8 The 133 commands, where they act, and the port checked key by key (23 November 2026)

Key: the game's keyboard preset (§1.5, the test profile's `Controller.ini`). C = in the car, P = in the pause (in the car), M = at the monitor, IR = during an instant replay in the car. Each key was sent to the PC port (rfpc, the simulated keyboard of `window.txt`, test word `bindwatch`): the 133 commands are read, each on its key.

| Commands | Key | Where the game reads them | Port's difference fixed on 23 November |
|---|---|---|---|
| Accelerate, Brake, Steer Left / Right, Handbrake, Clutch In | A, Z, `,`, `.`, —, Q | the player's step (C) | none |
| Shift Up / Down, Neutral, Reverse, First … Seventh Gear, TCOverride, Launch Control | left Alt, right Alt, —, O, `/` | the player's step (C) | none |
| the 11 aids | F1 … F11 | C, P | P; a press acted twice beyond 60 frames/s (§22.6) |
| Pit Request, Speed Limiter, Bias Forward / Rearward, Increment / Decrement / Temporary Boost, Ignition, Starter, Adjust Seat ×4, Toggle AI Control, Driver Hot Swap, Reset Force Feedback | S, L, `[`, `]`, —, I, W | C, P | P |
| Toggle use of hardware plugins | G | C, P, M | P, M |
| Toggle Mirror | `3` | C, P (the camera manager) | P |
| Driving / Onboard / Swingman / Spectator / Tracking Cameras | Insert, Home, Page Up, End, Page Down | C, P, M, IR | M (IR and P were already) |
| View Next / Previous / Original Vehicle, Push To change camera view, Toggle Free Move | keypad +, keypad −, keypad Enter, —, U | C, P, M, IR | M, IR; a press acted twice beyond 60 frames/s |
| Zero Free Move, Swingman ×7, Camera Slow Move, Camera Move ×6, Tilt ×4, Turn ×2, Zoom ×2, Look Left / Right / Up / Down / Roll ×2 | —, keypad 8 / 2 / 4 / 6 / 9 / 7 / 5, V, N | C, P, M, IR | M, IR (Rear Look was already read at the monitor) |
| Rear Look | B | C, P, M | none |
| Instant Replay | R | C, M, while the session records | M |
| Pause | P | C, M (not at the monitor in a race from the green to the end) | M after the green |
| Time Acceleration (and Ctrl+T, Ctrl+G) | — | everywhere but in playback | IR: the scale set back to 1 |
| Restart Race | — | C, P (§11.4) | P stays open |
| Display Mode, Pit Menu ×4, the 7 pages, Toggle HUD ×3, Toggle Overlays, Display Vehicle Labels | Enter, arrows, —, `4` `5` `6` `7`, Tab | C (HUD) | none |
| Horn, Headlights | —, H | C, P (the vehicle's frame `sub_5A6500`; the horn silent in the pause, §22.9) | P for Headlights (27 November 2026) |
| Screenshot | F12 | everywhere | none |
| Passenger Select, Realtime Chat, Quick Chat ×12, Push To Talk, External Signal ×6 | P, T, `1` `0` `2` (10 to 12) | network, plugins | nothing offline, as the game |

### 22.9 The real game's checks of 27 November 2026: the pause and the box of Escape (copy `p2_rg2`)

The user's checks (27 November 2026, `docs/ROADMAP.md`; his picture of the box of Escape on a race's grid): in the pause
(P, or Escape in a session, which opens the box) the aids change and the headlights switch on and off, the horn does not
sound; the box holds "Exit To Monitor, Instant Replay, Cancel". Read again to see where each comes from [H]:

- **Under the box the world loop runs.** The session's loop (`sub_463F90`) calls, at every frame and in this order, the
  box (`sub_4BD440`), the vehicles' pass of the frame (`sub_4420A0`, which calls each vehicle's frame, `sub_5A6500`) and
  the world loop (`sub_4625A0`, whose head is `sub_461870`, §22.2); none of them tests the box's state
  (`dword_AB8AE0`). Opening the box pauses a single-player session (`sub_4634E0(1)`, its sounds paused by
  `sub_54A5E0`): the box is a pause like P's, and the car's commands of `sub_461870` (the 11 aids, Pit Request, Speed
  Limiter, the bias, Ignition, Toggle AI Control...) act under it as in the pause; the camera manager (`sub_43C7B0`)
  runs too. The box reads only the mouse (`sub_4BB8D0`); only Pause (`sub_48F620`), Instant Replay (`sub_4527B0`) and
  Restart Race (`sub_482F60`, §11.4) test the box's state and are not read while it is open.
- **Headlights and Horn** are read by the vehicle's frame (`sub_5A6500`, the player's car of type 0, in the car:
  `byte_AB8ADC` zero), not by the world loop: the Headlights command turns the car's switch over (the night messages
  "Headlights Are Now Required" and "Turn On Headlights:" removed), the Horn command held raises the horn's flag and asks
  for sound 57. Both run at every frame, pause and box included: the switch turns over in the pause; the horn's request
  goes to a voice pool the pause has paused, so nothing sounds. This settles uncertainty "Horn and Headlights in the
  pause" of §22.8 by the user's check.
- **The box's lines** (`sub_4BBF70`, §2.9 of `spec_menus_seance_options.md`): Exit To Monitor always; Restart Race in a
  single-player race in phase 3 (the formation) or 5 to 8 (from the green to the end), not under the start's lights
  (phase 4) nor before; Instant Replay while the session records; Cancel always. On a standing start's grid, before the
  green, the box therefore holds the three lines of the user's picture (his profile recorded replays). Each line goes
  through the game's dictionary (`sub_4BC010` looks the English name of `sub_4BB6D0` up with `sub_51EA10` on the
  dictionary `byte_AB9A10`, the one `sub_41A5E0` reads) and is drawn in `RFACTORFTHUD`: with `FRENCH.DIC` the lines read
  "Exit To Monitor" (not in the dictionary), "Reprise Instantanée", "Annuler". The user's picture shows the English
  lines in a French game (the same session's monitor in French, 27 November 2026): an observation that beats the
  reading; what makes the lookup miss there is not found, and the port draws the English names.

The port (27 November 2026, `race.c` `paused_car_commands`, `race_commands_frame`, `exit_items`; `main.c` `car_input`,
`exit_menu_frame`): the Headlights command acts in the pause; the frames of the box read the controls and run the
commands as a paused frame does (with the port's choice `~Exit Box Keys`, the Vita's, the pad is the box's and its frames
read none); Restart Race is offered in phases 3 and 5 to 8 (the port offered it under the lights and not in the formation).
The horn was already silent in the port's pause (its flag waits for the next step, its sounds paused).

## 23. The pit speed limiter: what makes it available, the command, Autopit, the messages (23 November 2026)

Behaviour only; no code of the exe is reproduced. H unless stated. Corrects §6.3 (the flag +0xA0), point 3 of §19 and §21.2; `spec_hud.md` §8 (the lane's entry) and §14.8; `spec_drapeaux_joueur.md` (the lane's entry); `spec_aides.md` §12 point 2.

### 23.1 What makes the limiter available

- **One thing only: the key `SpeedLimiter` of the car's engine.** The string is read at one place of the exe, by the engine's reader (`sub_5AAD90`), which stores it in the byte +0x2304 of the engine's data. No key of the series (RFM), of the track (GDB), of the profile (PLR) or of the multiplayer options adds a condition.
- **Default 1**: the constructor of the engine's data (`sub_5AA540`) sets the byte to 1. A car whose files never write the key therefore has a limiter.
- **Where the key is read**: the lines of the HDV's `[ENGINE]` sections, in file order, the engine file being read at the place of its `Normal=` line (or `RestrictorPlate=`), then the `HDV=` lines of the upgrades (`spec_freins_moteur.md` §2.1). The last line read wins: a `SpeedLimiter=0` written in the HDV before `Normal=` is overwritten by an engine file that writes the key, and kept otherwise. A key outside an `[ENGINE]` section is not read.
- **Reading the value** (`sub_60B110`, `sub_60B240`): the key's name is compared without regard to case (`Speedlimiter=0` counts); the value is the first word after the equals sign (up to a space), read as an integer, first in parentheses, then bare. Any non-zero integer gives a limiter, 0 none ("0.5" reads 0). A value that does not read as an integer leaves the byte at 1. Every installed file writes 0 or 1.
- At the preparation of the player's car's physics (`sub_57F6F0`), the byte is copied into the physics object (+0x278C; `byte_B1D6BC` for the player); the limiter's switch (+0x278D) and the ignition (+0x278E) start again at 0 there. The AI's controller copies the same byte of the engine (`sub_5A1630`) for the forced rain light (`spec_phares.md` §3.4).

### 23.2 The command "Speed Limiter" (`sub_461870` → `sub_45F5F0` → `sub_56C000`)

- Edge of the command, at every frame in the car, pause included (§22.2). Any press first puts out, for the rest of the process, the hint of the limiter left on (`byte_73476C`, §23.5).
- **The switch turns over when three conditions hold**: the ignition is on (+0x278E), **the Autopit aid is 0** (+0xA0: the byte of the car's aid number 10, `spec_aides.md` §1.1; it is the "flag not identified" of §6.3) and the car has a limiter (+0x278C).
- When the state changes (`sub_56C000` called not silent on a car with a limiter): sound 54 `SPEED_LIMITER_TOGGLE` (`sub_568A70`: pitch 1 + 0.1·r₁, volume 1 − 0.15·r₂, two draws from the game's tables).
- **Message, whether the switch changed or not:**
  - car **with a limiter**: the messages that contain the translation of "Speed Limiter:" are removed (substring search, `sub_4B4A30`), then comes "Speed Limiter: On" or "Speed Limiter: Off": the translation of "Speed Limiter:", a space, the translation of "On" or of "Off" ("On" if the car has a limiter and the switch is on). Level 3, the level's colour;
  - car **without a limiter**: "Pitlane speed limiter is not available on this vehicle" (translated), level 3, nothing removed. Nothing turns over, no sound, whatever the ignition and Autopit.
- With the ignition off, or Autopit on, the command therefore says the state again without changing it.

### 23.3 At each step of the player's car (`sub_57BE30`)

At the start of the step, with the car's aid levels (the Autopit aid is taken as 0 there when the car has no inputs, byte +0x94 zero):
- **Autopit on**: in the pit lane (the vehicle's flag +0x27A8), the switch is put on, with the forced aids of the crossing (`spec_aides.md` §7.2); **out of the lane, it is put off, on any car**, with a limiter or not.
- **Autopit 0**: put off on a car without a limiter; left to the command on a car that has one.
- These calls are not silent: sound 54 plays when the state changes, on a car with a limiter. No message ("Speed Limiter:" comes only from the command).
- Correction of `spec_hud.md` §14.8: with Autopit, a car with a limiter does **not** leave the lane with the limiter on; it is put off at the first step out of the lane (the jump to the "off" call is taken when the lane's flag is zero).

### 23.4 The limit (`sub_577170`, `spec_freins_moteur.md` §2.5 step 9)

- Switch on and a gear engaged: γ ← min(γ; max(0; (Vp − v_m)/k)), v_m the speed the engine's revs give in the gear engaged, k = 0.5 m/s on a car with a limiter, 1 m/s otherwise (Autopit in the lane).
- **Vp** (`flt_9D4B6C`) is a float: `RacePitKPH` (sessions 0, 6 and 7) or `NormalPitKPH` (the others), read with `atof`, multiplied in double by 0.2777777777777778, then stored as a float (`sub_489470`); default 22.222221 m/s (the float of 80/3.6). At 80 km/h Vp is 22.222221374511719, one float under 80/3.6f (22.222223281860352).
- **Every reader takes that one float** (26 November 2026, copy `p2_code7`; the references to `flt_9D4B6C` and to the rules' object's +252, which is the same place): the player's limiter (`sub_577170`) and its messages (`sub_560290`, `sub_4BC3B0`); the steward's speeding judge of the player, |v| − Vp (`sub_46B7D0`); the commissioner's incidents, whose threshold in the pit lane is 0.5 × Vp (`sub_48A870`); the player's step under Autopit (`sub_57BE30`, its state 4); and the AI: the line speed set to Vp when the lane's speed event is met (`sub_422B20`, event 18), the `wp_wpse` point's speed in the braking walk (`sub_41CFE0` sets the point's pointer to it, `sub_429D50` compares the pointer), the caps' floor 0.9 × Vp of state 8 (`sub_42C020`) and the waypoint step's reference speed 0.75 × Vp on the pit branch (`sub_425CC0`). No reader divides km/h by 3.6 again.
- **Vf** (`flt_9D4B70`, the rules' object's +256), the formation's speed, is made by `sub_489470` beside Vp in the same way: `FormationSpeedKPH` read with `atof`, times 0.2777777777777778 in double, stored as a float, default 22.222221 m/s. At Brianza_JR's 100 km/h it is 27.777777671813965, one float under 100/3.6f (27.777778625488281). Its readers (the formation, the caution's files and queue law, the lane's braking mark of `sub_425CC0`, the waypoint step's reference speed 0.9 × Vf in state 10 or in the formation's phase 3) take that float.
- No other limit of the limiter's own, no rule of the series.

### 23.5 The messages around the limiter

- **"Pit Speed Limit: N kph"** ("mph" when `Speed Units` is 0) is said to the car **without a limiter** (+0x278C zero), not according to the switch. Two places:
  - at the lane's entry (`sub_560290`, the player's car of type 0, after the closed pits' test);
  - when the player gets in the car (`sub_4BC3B0`), outside a race's phases 2 to 4, if the car is in the lane (its garage spot) and driven by the player (type 0, not by the AI of `AI Controls Driver`), just after the AI's starter.
  - Text: the translation of "Pit Speed Limit:", a space, N, a space, the translation of "kph" or "mph". Level 3, the level's colour.
  - **N = Vp × 3.6** (× 2.236936292054402 in mph) **rounded to the nearest integer** (`sub_481B70`; corrected on 27 November 2026: it is an x87 `FISTP`, which converts in the unit's rounding mode, to the nearest, ties to even; Direct3D 9 sets the precision, not the rounding; the reading of 23 November took it for a truncation). At 80 km/h, 79.99999695 → **80 kph** (50 mph) at the lane's entry and getting in alike, whatever the x87's precision; 100 km/h gives 100, 60 km/h 60. The real game shows 80 entering the lane at Brianza_JR in practice (the user's check of 27 November 2026, §23.9 point 6).
- **The hint of the limiter left on** (`sub_577170`, `spec_hud.md` §14.8) is unchanged; with Autopit it no longer comes (put off out of the lane).
- **Nothing puts the switch off at the lane's exit.** `sub_56C000` is called only by the command, the player's step (§23.3) and the AI's hand-overs (`sub_5961F0`, `sub_59F670`, silent, `spec_controle_ia.md` §3.2); the switch is written elsewhere only by the car's preparation. Without Autopit, a car with a limiter leaves the lane with the limiter on, hence the hint.

### 23.6 The light

- The limiter's only light is the car's rain light, forced when the car has a limiter and the switch is on (`spec_phares.md` §5.5): it follows the command and Autopit.
- Neither the HUD nor the LCD has a light or an icon of the limiter (the LED `LEDSL` is the overheating one, `spec_hud.md`).

### 23.7 The installed cars (survey of 23 November 2026)

Every VEH of `GameData/Vehicles` (2,608; 2,589 loaded, the others left out by the game's rule: HDV or file not found, a name twice): the rule of §23.1 applied by a script independent of the port, compared with the port before the correction (the harness loads each VEH and reads the port's availability): **no difference** on the 2,589. The series by their RFM's class filter:

| Series (RFM) | VEH | with a limiter | without | where the absence comes from |
|---|---|---|---|---|
| AE86CLUB (AE86_N2) | 72 | 0 | 72 | `SpeedLimiter=0` in the HDV's `[ENGINE]`, engine file without the key |
| NSCRS06 (NationalStockCar 2006) | 34 | 0 | 34 | the same, all three HDV |
| F1_2000_RVR (F1 2000 mod) | 23 | 23 | 0 | — (the mod's safety car writes 0 before `Normal=`, its engine 1: a limiter) |
| OWChallenge06 (Formula IS, rF3, rTrainer) | 63 | 63 | 0 | — |
| SRGrandPrix05 (Rhez, ZR, Howston, Hammer) | 119 | 119 | 0 | — |
| Panoz | 72 | 72 | 0 | — |
| Lienz2006 | 169 | 169 | 0 | — |
| RALLYWORLD4 | 2,177 | 1,906 | 271 | the engine file writes 0: GrA8 (86, all but the M3 group), S1600 (100), ROC and ROC3 (48: HGT engine, 962C, trucks), KartCross (21), Hillclimb BT52 and F3000 (9), GrB Mazda (3), ROC2 787B, 905 EVO and C9 (3), N2 Seat León SC (2) |
| ANY_DEV_ONLY (all) | 2,589 | 2,211 | 378 | — |

### 23.8 The port (23 November 2026)

The availability already was the game's (§23.7). Differences corrected (`race.c`: `car_commands`, `limiter_autopit`, `pit_vp`, `say_pit_speed_limit`, `pit_lane_in`, `race_start_drive`, `timing`; `physics.c`: `load_engine`):
1. the command also turned the switch over with Autopit;
2. with Autopit, the switch stayed on out of the lane on a car with a limiter, and Autopit's changes were silent;
3. the port put the switch off at the lane's exit (a rule of the first port, without a source; it also prevented the hint);
4. "Pit Speed Limit:" was said according to the switch instead of the availability, untranslated, rounded from km/h (50 mph instead of 49 at 80 km/h), and never when getting in;
5. the limiter's law took km/h / 3.6f (one float above Vp at 80 km/h);
6. the key's value was read as a float ("0.5" gave a limiter; no installed file).

Left outside this work: the lane's speed of the other uses (steward, AI, safety car, formation) in km/h / 3.6f, and the sound's draws (`sound.c`).

### 23.9 To be checked in the real game

1. NSC (NSCRS06) or AE86 (AE86CLUB), in the car, in the lane then on the track: the command gives "Pitlane speed limiter is not available on this vehicle" and nothing changes (no sound, no rain light).
2. Hammer (SRGrandPrix05), Autopit 0, ignition on: the command gives "Speed Limiter: On", the sound, the rear rain light flashing; again: "Speed Limiter: Off".
3. The same car, ignition off: "Speed Limiter: Off" without a sound, nothing turns over.
4. The same car, Autopit 1: the command does not turn it over ("Off" on the track); in the lane the limiter goes on by itself; at the lane's exit it goes off (sound, light out). Seen on 27 November 2026: with Autopit the car is driven in the pit lane only and given back at its exit with the limiter off (§23.3, the port's `limiter_autopit`).
5. The same car, Autopit 0, limiter on at the lane's exit: it stays on; "Turn off speed limiter:" followed by the key, once. Seen on 27 November 2026: the limiter never switches off by itself (§23.5).
6. ~~NSC at Brianza_JR in practice (`NormalPitKPH` 80): getting in at the garage, "Pit Speed Limit: 80 kph"; entering the lane from the track, "Pit Speed Limit: 79 kph" or "80 kph"? (reading of the exe: 79). In a race (`RacePitKPH` 100): 100 at both.~~ Seen on 27 November 2026: 80 entering the lane; §23.5 corrected (the conversion rounds to the nearest).
7. In the pause, in the car: the command gives its message as when running.
8. **The speed the limiter holds** (the user's check of 27 November 2026: about 76 km/h and a little more under Brianza_JR's 80 km/h in practice). The law of §23.4 read again on 27 November 2026 (`sub_577170`, copy `p2_rg1127`): the same, and the port's: the cap (Vp − v_m) / k on the throttle, v_m = |r̄ ω / ρ| with r̄ the mean `Radius` of the driven wheels (+0x244 of the wheels, at +1676 + 1536 k of the physics object, ½ of the two rear ones for a rear drive, ¼ of the four, ½ of the front ones), ω the engine's revs (+10128) and ρ the gear's overall ratio (+11096 + 8 g), k 0.5 m/s with a limiter, 1 m/s without. Measured in the port (test word `limitdrive`, the car put on the grid in practice, full throttle, the limiter on): the rF3 (`rF305.veh`) holds 78.4 to 78.5 km/h in 2nd to 5th gear (the throttle control aid at 3 or 0 alike; in 1st it sits at its rev limit, 70.4 km/h), the rTrainer 78.1, the Formula IS 78.2, the Hammer 77.1: at 22.09 m/s from its revs, the rF3's throttle is held at about 0.26, and its body runs 1.3 % slower than its revs give. The 2 to 2.5 km/h left are not in the limiter's rule: they would be in the speed a car's body keeps at given revs (its tyres' rolling radius and slip) or in the car the real game was driven with. To settle: the car, the gear, and a recording of the telemetry plugin in the lane with the limiter on (rpm, gear, the rear wheels' rotation, the speed).
