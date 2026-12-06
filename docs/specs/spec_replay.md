# Clean-room specification — Replay recorder, `.Vcr` file and playback (rFactor 1)

12 November 2026. Behaviour note for rfvita. Read in the exe (private copy `aids_replay/rf.i64`, never the master; source module `Replay.cpp`) and in the player's files (`UserData/xfg/xfg.PLR`, `Controller.ini`, `Config.ini`, `UIData/UI.OSC`). No `.Vcr` is installed (`ReplayFridge\Replays` is empty): the format comes from the exe alone. The `sub_XXXXXX`, addresses and offsets are **search landmarks**; no code of the exe is reproduced.

---

## 0. Vocabulary and landmarks

- **Replay manager**: global object `unk_7508E8`. Its **mode** (`dword_7508EC`) is 0 (nothing), 1 (**recording**) or 2 (**playback** of a file). The instant replay (§5) is a playback done during mode 1.
- **Replay Studio** ("ReplayFridge"): object `unk_ADDEF8`; timeline made of **clips**, bookmarks, effects, video export. The pages `REPLAY STUDIO PAGE`, `RPLAY STUDIO 2`, `REPLAY STUDIO MAXIMIZED` drive it.
- t: session clock (`dbl_9D5C80`, s). Δt_frame: real duration of the frame (`dbl_9D5C70`).
- **Vehicle slots**: 105 at most (0 to 104), one vehicle object of 24,392 bytes each. Control type of the vehicle (+0x1FB4): 0 player, 1 AI, 2 remote, **3 replay**, −1 empty.
- **Event message**: record of the game's event system, the same as on the network. A header word of 32 bits:
  - bits 0 to 7: slot of the vehicle concerned;
  - bits 8 to 17: size of the payload in bytes (0 to 1023);
  - bits 18 to 23: subtype (0 to 63);
  - bits 24 to 28: session type at the time of the event;
  - bits 29 to 31: **class** (0 to 7).
  In memory, a message takes at most 431 bytes (float time, header, payload, origin).

---

## 1. Keys and folders

### 1.1 Keys of the PLR (`[ Game Options ]`, registered at 0x4568B2…0x4569EA)

| Key | Default | Bounds | Effect (sections) |
|---|---|---|---|
| `Record Replays` | computed at the launch (true or false according to the installation) | 0–1 | activates the recorder (§2) and the saving of the race (§4.1) |
| `Save All Replay Sessions` | 0 | boolean | also saves the sessions other than the race, with a suffix (§4.1) |
| `Record To Memory` | 0 | boolean | temporary stream in memory instead of a file (§4.8, §7) |
| `Compress Replay` | 1 | boolean | `.Vcr` written in gzip level 9 (§4.2) |
| `Replay Wraparound` | 0 | boolean | wraparound of the playback in the Replay Studio (§6.2) |
| `Auto Monitor Replay` | 1 | boolean | raises a replay flag at the return to the monitor (§5.3) |
| `Record Hotlaps` | like `Record Replays` | 0–1 | also activates the recorder; saves the best lap separately (§4.1) |
| `Instant Replay Length` | 20 | 10–180 s | duration of the instant replay (§5) |
| `Replay Fidelity` | 4 | 0–4 | sampling rate and decimation tolerance (§3.1, §3.2) |
| `Super Player Replay` | 1 | boolean | the player's car is never decimated (§3.3) |
| `Number Track Replays` | 5 | 1–5000 | number of replays kept per name (§4.1) |

Player `xfg`: `Record Replays` 0, `Record Hotlaps` 0, so **no recording**, so neither instant replay nor replay at the monitor. Fidelity 4, Super Player Replay 1, Instant Replay Length 20, Compress 1.

Menu (`REPLAY MINIMIZED`): `APP_TOGGLEBUTTON_REPLAY` ("RECORD REPLAYS"), `APP_SPINBOX_REPLAY_INSTANTREPLAY_LENGTH` (step of 1, text "%d Seconds"), `APP_SPINBOX_REPLAY_REPLAYFIDELITY` ("Minimum", "Low", "Medium", "High", "Full"), `APP_SPINBOX_REPLAY_RECORDHOTLAPS` ("Off", "On"), list of the `*.Vcr` files of the folder (`APP_UNIQUE_SELBOX_REPLAYFILELIST`), description, playback, deletion, renaming.

### 1.2 Folders

- **`ReplayDir`** of `Config.ini` (`REPLAYFRIDGE\REPLAYS\` for the player), overridable by the `ConfigOverrides` of the rFm like the other folders of `[COMPONENTS]` (`spec_reglages.md` E.4). The game creates the folder (and its parents) before writing into it.
- `ReplayPluginsDir`: video export plugins of the Replay Studio (Windows DLLs: out of scope).

---

## 2. When the game records

- **Start of a session** (`sub_4524D0`): mode 1 if `Record Replays` **or** `Record Hotlaps` (except game mode 6, `dword_755B88`, probably the dedicated server, and a particular network state). The name of the final file is prepared (§4.1), the old recording is closed without saving, a temporary stream is opened (§4.8), the fidelity is read.
- **At each frame** (`sub_4527B0`, mode 1, game not paused): samples of cars and events (§3) with the session clock. A second pass (`sub_452210`) records another queue of events of the game, without samples.
- **Every 0.15 s**: identity table of the cars (§3.5).
- **End of a session** (`sub_452860`): saving and rotation (§4.1).

---

## 3. What is recorded

### 3.1 Car samples (`sub_451F50`, `sub_480530`)

- A recording pass takes place only if the clock has advanced by more than 0.01 s since the previous one; the elapsed time δ is added to a **counter per slot**.
- When the counter exceeds the **interval** of the fidelity, it is reset to **0** (not decreased by the interval) and a sample is taken at the instant t:

| Fidelity | Label | Interval | Real rate at 60 frames/s | at 30 frames/s |
|---|---|---|---|---|
| 0 | Minimum | 1/6 s | ≈ 5.5 to 6 Hz | ≈ 5 to 6 Hz |
| 1 | Low | 1/8 s | 7.5 Hz | 7.5 Hz |
| 2 | Medium | 1/10 s | ≈ 8.6 to 10 Hz | ≈ 7.5 to 10 Hz |
| 3 | High | 1/12 s | ≈ 10 to 12 Hz | 10 Hz |
| 4 | Full | 1/24 s | **20 Hz** | 15 Hz |

  The real rate is 1 / (whole number of frames whose sum exceeds the interval); the ranges come from the cases where the interval falls exactly on a whole number of frames (float rounding).
- All the cars present (105 slots); same interval for everyone, player included.
- Remote car (network) without news for more than 4 s: its position is recorded at 10¹⁸ (hidden).
- **Content of a sample**: the same compact state as the one sent on the network. Message of class 0, subtype 8 + variant (range 7 to 15), **50 bytes** of payload:
  - two words of flags: headlights, brake (> 0.025), **in the pit lane** (bit 0x20000), and other vehicle flags;
  - quantised quantities: speed (x and z in 1/32 m/s up to ±256, y in 1/20 up to ±102), angular speed (in 1/64 rad/s, ranges ±1, ±4, ±2), accelerations (x and z in 1/32 up to ±64), for each wheel the suspension travel (7 non-linear bits, step of 1/256 m up to 0.12 m then 1/64 m) and the rotation speed (9 non-linear bits: 1/16 rad/s up to 4, then 1/4, 1, 4 rad/s, up to ≈ 340 rad/s), engine rpm (× 7, 14 bits), one control in 1/31 and one in 1/63 (pedals or steering, attribution not checked), one level in 1/3, **presence of 18 parts** (4 wheels and 14 detachable parts, one bit each);
  - position (3 floats) and orientation (3 floats).

### 3.2 Decimation (`sub_44EFD0`, `sub_44D870`)

The samples wait in the buffer (§3.6). At each pass, one car slot out of 12 (round robin) is examined: its 12 most recent samples still waiting are taken; if there are at least 9 of them, those in the middle that the **playback interpolation** (§6.5) between two kept neighbours reproduces within the tolerance are removed. A sample stays if:
- it is not a car state (class ≠ 0 or subtype outside 7 to 15);
- `Super Player Replay` and car of the local player (§3.3);
- fidelity 3 or 4 and a presence bit of a part changes between the two bounds;
- the position error exceeds the tolerance, with the vertical gap counted **× 2.5**: √(dx² + (2.5·dy)² + dz²);
- or the orientation error (angle of the relative rotation) exceeds the tolerance.

| Fidelity | Position | Orientation |
|---|---|---|
| 0 | 0.26 m | 0.078 rad |
| 1 | 0.19 m | 0.057 rad |
| 2 | 0.13 m | 0.039 rad |
| 3 | 0.08 m | 0.024 rad |
| 4 | 0.04 m | 0.012 rad |

### 3.3 Super Player Replay

The comment says "record player at higher frequency". In the code, the sampling rate of the player is the same as that of the others; the difference is that his samples are **never decimated** (as long as two samples are more than 0.02 s apart, which is always the case). The player therefore keeps the whole rate of §3.1, the others only the useful points.

### 3.4 Events

Read in the game's event queues at each pass and recorded as they are (time-stamped):
- **recorded**: class 0 subtypes 0 to 6 and 49 to 63; classes **1, 2, 3, 5** in full;
- **not recorded**: class 0 subtypes 7 to 48 (car states come from the network: the sampler replaces them), classes 4, 6, 7.

Meaning established by the local dispatcher (`sub_491C60`), partial:
- **class 0, 0 to 5**: events handled live by the object `dword_74EFF8` (the cameras' director, probably); read again from a separate buffer during the playback;
- **class 1**: vehicle effects: change of visual state with noise, update of the state of a part, sparks or smoke at a point with a direction, one-off effect, mark or flash on the ground (position, direction, intensity), a global value from 0 to 1 (track), an event read only in replay playback;
- **class 2**: **contacts** (hit with a cone, post, sign, wheel, wing, part, car, track, fixed object: impact noise and "Incident" journal), sounds, penalty mass, chat, **penalties** given and served;
- **class 3**: race control: laps and sectors, flags, pit lane, **lights of the safety car** (subtypes 25 / 26), and subtype 6, handled separately by the replay (ignored in normal playback, counted at the cuts of clips);
- **class 5**: vehicle and pit crew, session state.

Damage: the **detached parts** are in each sample (§3.1); the deformations and the hits go through the class 2 contacts. No event of engine sound, of tyres or of wind was found: these sounds are probably recomputed from the recorded states (rpm, wheels) at the playback (deduced, not followed).

### 3.5 Identity of the cars (`sub_450060`, every 0.15 s)

For each slot, an **entry** describes who drives what. If the driver or the VEH file changes (driver change, car replaced), the current entry is closed (end time) and a new one is opened (start time). The game also notes the slot of the player's car. Content in §4.4.

### 3.6 Buffer and writing (`sub_450110`, `sub_451330`, `sub_4505D0`, `sub_44EDB0`)

- Circular buffer of **256 slices**, a new slice per sampling interval. Each slice receives the samples and events of its interval.
- When the 256 slices are full, the oldest is written into the temporary stream: the writing therefore has a delay of 256 intervals (≈ 10.7 s in Full, ≈ 42.7 s in Minimum), the time of the decimation.
- Writing of a slice: the smallest time among its waiting elements is taken; all those within ±0.02 s of this time form a **frame**: header (float time, number of elements on 16 bits), then for each element its header word, **one byte of time offset** (time of the element − time of the frame, × 4000, so to the quarter of a millisecond, 255 beyond 63.75 ms) and its payload. This starts again until the slice is empty.
- Cost on disk: **6 bytes per frame**, **4 + 1 + size** per element, that is **55 bytes per car sample**.

### 3.7 Size per second (estimate from the format)

Without decimation, n cars, real rate f: rate ≈ 55·n·f + 6·f bytes/s.

| Case (60 frames/s) | Raw rate | 10 cars × 20 min |
|---|---|---|
| Full (20 Hz) | 1.1 kB/s per car | ≈ 13.4 MB |
| High (≈ 10 Hz) | 0.56 kB/s per car | ≈ 6.7 MB |
| Low (7.5 Hz) | 0.41 kB/s per car | ≈ 5.0 MB |
| Minimum (≈ 5.5 Hz) | 0.30 kB/s per car | ≈ 3.7 MB |

At 30 frames/s, Full gives 15 Hz, that is ≈ 10 MB for the same case. The decimation removes a share of the samples of the opponents (more on a straight); the player stays full with Super Player Replay. The events are rare (a few tens of bytes per contact). The gain of gzip on these quantised data has not been measured. These figures are computed **upper bounds**, not measurements.

---

## 4. The `.Vcr` file

### 4.1 Name, sessions, rotation, hotlap

- **Working name** (`sub_4524D0`): `<ReplayDir><track name><suffix>.Vcr`. The name of the track is the key **`TrackName`** of the GDB (`sub_476D40`), translated if a translation exists, cut at the first comma, 127 characters at most. Suffix only with `Save All Replay Sessions`: "ST" test day, "S1" to "S4" practice 1 to 4, "SQ" qualifying, "SW" warm-up, "SR" race, "NA" other, preceded by a space.
- **End of a session** (`sub_452860`):
  1. If `Record Hotlaps` and recording under way: saving of the hotlap (below).
  2. If the session is a **race**, or `Save All Replay Sessions`, or a forced saving, **and** the session lasted at least 5 s: writing of the `.Vcr` (only if `Record Replays`, and if the recorded range is not empty), then **rotation**; otherwise the recording is thrown away.
  3. Rotation: the files `<name><…>.Vcr` of `ReplayDir` whose part that follows the name (after a separator character) begins with a **digit** are listed; this number is read. If there are already `Number Track Replays` of them or more, the one with the smallest number is **deleted**. The file just written is renamed `<name> <N>.Vcr`, N = largest number found + 1. Example: `Brianza Junior SR 3.Vcr` (real name according to the track).
- **Hotlap** (`sub_44DBA0`): if the player has a best lap, a file `<working name without extension> HOT LAP.Vcr` covers from 3 s before the start of this lap to 1.5 s after its end. It does not enter the rotation (the character that follows the name is not a digit). Message "Saving Hotlap". Deleted if the writing fails.
- Messages: "Saving Replay", "Saving Hotlap", "Prepping Replay".

### 4.2 Compression

`Compress Replay` = 1: the file is written with zlib's gzip stream at **level 9** (open mode "wb9"): a standard gzip file whose decompressed content is the format below. With 0: the same content in clear. The reading goes through the same file layer, which accepts both.

### 4.3 Header (`sub_44C020` at the writing, `sub_4501D0` at the reading)

Little-endian, IEEE 32-bit floats, in this order:

1. 4 bytes: **`IRSR`** (without a final zero).
2. Float: **version 1.05**. A file whose version is not exactly 1.05 is refused.
3. Four strings, each preceded by its length on 32 bits, without a final zero: **name of the rFm** (`Game Description`), **season**, **base name of the `.SCN`** of the track, **base name of the `.AIW`**. The order rFm, season, SCN, AIW is deduced from the uses (Uncertainty 2). At the reading, the game applies the `ConfigOverrides` of this rFm and of this season.
4. Byte: slot of the player's car.
5. Byte: session type (7 bits); bit 7 copies a session flag not identified.
6. Signed 16-bit integer: session value not identified (`dword_753ADC`).
7. 32-bit integer: number of car entries, then the entries (§4.4).
8. Block of the Replay Studio (§4.5).
9. 32-bit integer: number of frames; 32-bit integer: total number of elements (samples and events).
10. Float −10 (format marker), then floats **start**, **end**, **duration** (end − start) of the recorded range. An old format put the duration (value ≥ −5) directly at this place.
11. The frames (§4.6).

### 4.4 Car entry (`sub_44A170`)

- Byte: slot (0 to 104).
- Byte: length, then the **name of the driver** (31 characters at most), then a byte 0.
- 32 bytes: **name of the VEH file** (without folder), padded with zeros.
- 32 bytes: a second file name or text of the vehicle, reduced to its base name if it exceeds 31 characters (probably the livery; Uncertainty 3).
- 8 bytes: **upgrade code** ("Vehicle Upgrade Code" of the studio's page).
- Floats: start time and end time of the entry.

### 4.5 Block of the Replay Studio (`sub_5430D0`, `sub_545490`)

- Float: current time of the timeline. 4 bytes: setting of the studio (probably the export rate).
- 32-bit integer: number of **tracks**; for each: two values of 4 bytes, a number of **clips**, then the clips.
- A clip: start time, name (32-bit length + text), a time, four values of 4 bytes (bounds and offsets), list of **bookmarks** (time + name), list of **effects** (plugin name + parameters of 4 bytes), list of **sub-clips** (same format, recursive), a **camera** identifier and a binary block of camera state (length + data).
- The content of a new recording (number of tracks and of clips) has not been established. To read a `.Vcr` of the PC, one must know how to skip this block: its format must be followed to the end.

### 4.6 Frames and elements

Each frame: time (float), number of elements (16 bits), then the elements (header word, offset byte in 1/4000 s, payload of the size given by the header). The frames are in increasing time order.

### 4.7 Opening for playback (`sub_452240`, `sub_451CB0`, `sub_4501D0`)

1. "Loading VCR File for playback", then "Prepping Replay": the whole `.Vcr` is **copied decompressed** into the temporary stream (§4.8).
2. Reading of the header, of the entries and of the studio's block; then **index** of all the frames: for each its time, its position in the stream and its number of elements, skipping the elements (only the elements of class 3 subtype 6 are read and passed to the manager).
3. Mode 2, command "pause" (§6.1), time at the start of the range, `ConfigOverrides` of the rFm and of the season of the header.

### 4.8 Temporary files

- Working stream (recording as well as playback): `<ReplayDir>_vcr<n>.tmp` (n: counter of the game), or, with `Record To Memory`, the memory file `?|vcr.tmp` (same content, in RAM).
- Saving: the header is written into the final `.Vcr`, then the temporary stream is copied into it in blocks of 1024 bytes, then the stream is closed.
- At the launch of the game, the `_vcr*.tmp` of `ReplayDir` older than 2 days (172,800 s) are deleted.

---

## 5. Instant replay and replay at the monitor

### 5.1 Instant replay (command `Instant Replay` of the controller file)

- Only in **mode 1** (recording active) and outside multiplayer for some parts (below).
- Start (`sub_44AB70`): starting time = max(t − `Instant Replay Length`; start of the recording). The game remembers the camera, the watched car and two view settings to give them back at the end. In **single player**, the session is **paused** and the black bands (letterbox, if `Allow Letterboxing`) close in 0.75 s; in multiplayer, the session goes on and the camera switches to a track camera (mode 10). All the cars are set to the recorded state of the starting time, their control type goes to 3 (§6.4).
- During: same speeds as the playback (§6.1), but the time is **bounded** to [start; t] (no wraparound). Esc key or `Instant Replay` again: end.
- End: when the time catches up with t (or on the command), the bands open in 1.125 s, then return of the camera, of the watched car, of the flags and lights, the game resumes (`sub_44AD50`, `sub_44ACA0`).
- **Help strip** (`sub_4371A0`, black bands closed, replay at the monitor or instant replay): white progress bar from 5 % to 95 % of the width, at 92 % of the height, 7 px high, filled in orange (240, 64, 0) by the fraction 1 − (t − time of the replay) / `Instant Replay Length`; texts in the font `RFACTORFTHUD`: on the left "Left Arrow: Rewind", "Control + Left Arrow: Rewind Fast", "Down Arrow + Left Arrow: Rewind Slow", on the right "Up Arrow: Stop", "Right Arrow: Fast Forward", "Down Arrow: Slow Motion". Read again on 24 November 2026: the bar is a white **frame** of one-pixel lines (four segments), its top at 0.92 H − 3.5 rounded to the nearest (H, W: the screen's size), 7 px high; the orange fill is four lines, 2 px inside the frame, as long as the fraction × (the frame's width − 3). Each piece of text goes **separately** through the dictionary: the keys ("Left Arrow:", "Control + Left Arrow:", "Down Arrow + Left Arrow:", "Up Arrow:", "Right Arrow:", "Down Arrow:") right-justified, ending at 29 % (left) or 70 % (right) of the area's width, the actions ("Rewind", "Rewind Fast", "Rewind Slow", "Stop", "Fast Forward", "Slow Motion") left-justified from 30 % or 71 %; three rows centred vertically on 94, 96 and 98 % of the height; scale W / 1024 both ways (the menus' text, `spec_pc_video` §9.1, justifications 7 and 6).
- On getting into the car (once per session), message "Instant Replay: <key>" recalling the key.

### 5.2 Monitor

`APP_PICTURE_REPLAYDISPLAY` ("Use instant replay controls to view action") and `APP_TEXTVALUE_INSTANTREPLAYSTATUS`: at the monitor, the replay keys (§6.3, arrows) shift the picture into the past, while the session goes on ("tape delay", flag `byte_752592`, time of the replay `dbl_752530`). The text is "*LIVE*" live, otherwise "Tape Delay: <n> s" (delay in whole seconds). The help strip of §5.1 is shown. `APP_BUTTON_REPLAYCHANGEVEHICLE` goes to the next car (§6.3). The way the display shows the recorded states while the simulation goes on has not been read (Uncertainty 12).

### 5.3 Auto Monitor Replay

At the return to the monitor (`sub_4BC7C0`), the key at 1 raises a global flag (`byte_752593`); its reader has not been found (Uncertainty 5). Behaviour expected from the comment: a replay starts by itself at the return to the monitor.

---

## 6. Playback

### 6.1 Speeds

Internal commands of the manager (`sub_44B060`); the time advances by:

| Command | Effect on the time |
|---|---|
| 0 fast rewind | −4·Δt_frame |
| 1 rewind | −Δt_frame |
| 2 slow rewind | −Δt_frame / 8 |
| 3 pause | 0 |
| 4 slow motion | +Δt_frame / 8 |
| 5 play | +Δt_frame |
| 6 fast forward | +4·Δt_frame |

The Replay Studio has its own states (`sub_543810`): 0 back ×8, 1 back ×4, 2 backward playback ×1, 3 slow back ×1/8, 4 pause, 5 play, 6 slow forward ×1/8, 7 forward ×4, 8 forward ×8, 9 frame by frame at the export rate. Its timeline is converted into replay time through the clips.

### 6.2 Window, wraparound, Replay Wraparound

- Playback of a file outside the studio: on leaving [start; end], the time is brought back by the length of the range: the playback **loops**.
- Instant replay: bounded, no wraparound.
- Replay Studio: on leaving the timeline in playback, back to the other end if `Replay Wraparound`, otherwise stop at the end and switch to pause.

### 6.3 Commands of the pages

**Buttons of the studio** (`APP_BUTTON_RF_*`, the only ones present in `UI.OSC` for the playback; identifiers 0x30A to 0x314, `sub_50A990`):
- `RF_PLAY` play; `RF_PLAYBACKWARD` backward playback ×1; `RF_PAUSE` pause; `RF_FF` forward ×4; `RF_RR` back ×4; `RF_SLOWFWD` / `RF_SLOWBACK` ×1/8; `RF_TOSTART` / `RF_TOEND`: pause and jump to the start / to the end; `RF_NEXT` / `RF_PREV`: next / previous clip. Pause, start and end have no effect in two states of the studio (Uncertainty 13).
- Editing: `RF_CUT` ("Split"), `RF_COPY`, `RF_DELETE`, `RF_MOVEFORWARD` / `RF_MOVEBACKWARD`, `RF_TIMELINE` and its pointer (move in time).
- Bookmarks (`RPLAY STUDIO 2`): `RF_ADDBOOKMARK`, `RF_REMOVEBOOKMARK`, `RF_REMOVEALLBOOKMARKS`, `RF_NEXTBOOKMARK`, `RF_PREVBOOKMARK`; bookmarks stored in the clips (§4.5).
- Saving: `RF_SAVE_BUTTON`, "Save As…" (page `REPLAY_SAVE_OVERWRITE_CONFIRMATION`), video export (`RF_EXPORT`, resolution, quality, frames per second: Windows plugins, out of scope).
- **Keyboard** (fixed keys, not commands of the controller file; `sub_44AEC0` outside the studio, `sub_546330` in the studio): up arrow → pause ("Stop"); left arrow → back ×1, with Ctrl → back ×4, with the down arrow held → back ×1/8; right arrow → forward ×4; down arrow → slow motion ×1/8; no key → play ×1 (outside the studio, `sub_44AEC0` reads in this order: up, left (Ctrl first, then down), down, right: down wins over right; the keyboard alone, a gamepad's d-pad does nothing there) (in the studio, back to playing only after one of these keys has been used). In the studio too: Space (play / pause), Ctrl+Z and Ctrl+Y (undo / redo), Enter (hide the interface in full screen).

**Old buttons** `APP_BUTTON_REPLAY*` (identifiers 0xC1 to 0xD1, `sub_4C2F30`) still in the exe; `UI.OSC` uses only `REPLAYCHANGEVEHICLE`, `REPLAYMINIMIZE`, `REPLAYRENAMESELECT` / `CONFIRM`:
- `REPLAYMINIMIZE`: switch of the reduced display; `REPLAYCHANGEVEHICLE`: next car for the camera, then update of the driver's text;
- `REPLAYTOBEGINNING`, `REPLAYSTOP`, `REPLAYTOEND` → pause; `REPLAYREWIND` → back ×4; `REPLAYPLAY` → play; `REPLAYFASTFORWARD` → forward ×4;
- the bookmark commands of these buttons (`DROP`, `REMOVE`, `REMOVEALL`, `SAVE`, `NEXT`, `PREV`) are **rejected** by the manager (numbers out of its range): without effect in this version;
- `APP_SLIDER_REPLAY_POSITION` and `APP_BUTTON_REPLAYCHANGECAMERA`: no handling found, and absent from `UI.OSC`.

**Texts**: `APP_TEXT_RF_REPLAYTIME` ("Current Time: m:ss"), current driver, speed, rpm, gear, lap and lap time, sector and sector time, upgrade code (`APP_TEXTVALUE_REPLAY*`). Filling not detailed.

### 6.4 Application to the cars (`sub_450CC0`, `sub_450710`, `sub_44D1D0`, `sub_44CDC0`)

- During the playback, all the cars have **control type 3** (neither physics nor AI: the state comes from the replay).
- When the time changes: for each car, if its pair of samples (before / after t) no longer covers t, the reader searches the index, going back then forward **at most 64 frames**, for the state sample preceding t and the one following it.
- The **events** of the frames between the old and the new time are sent back into the game's event queue (at most 1023 per frame), limited to the **last 1.667 seconds** of the interval (a far jump does not replay everything). They produce their effects as live (hit sounds, sparks, messages, lights of the safety car…).
- The cars are set to their interpolated state only when the index of the step at 40 Hz (⌊40·t⌋) changes.

### 6.5 Interpolation (`sub_5C0520`)

- Fraction f = (t − t₀)/(t₁ − t₀), bounded to [0; 1].
- **Position**: linear interpolation.
- **Orientation**: quaternions; the rotation takes into account the angular speeds recorded at both ends (rotation propagated from the previous sample with the mean of the angular speeds over the interval, then snapped onto the next sample). The detail of the snapping is not established (Uncertainty 6).
- The other quantities (rpm, wheels, suspensions, parts) come from the samples; their interpolation has not been read.
- It is the same interpolation that serves for the decimation (§3.2): a removed point is a point that this interpolation finds again within the tolerance.

### 6.6 Cameras

- The ordinary camera groups (`spec_cameras.md`) are used in playback, with the watched car chosen by `REPLAYCHANGEVEHICLE` or the camera commands.
- The instant replay in multiplayer and the finish (§5.1) impose the track camera (mode 10).
- Each **clip** of the studio records a camera (identifier + state) that it gives back.
- `Allow Letterboxing` (PLR, "during replays"): black bands in replay, not studied here.

---

## 7. What is reasonable on a PS Vita

- **Where the game allows memory**: `Record To Memory` puts the working stream in RAM (`?|vcr.tmp`) for the recording and for the playback (the decompressed `.Vcr` is copied there). The final file is always written to disk at the saving. Without the key, the stream is a file `_vcr<n>.tmp` in `ReplayDir`.
- **Cost for 10 cars and 20 minutes** (§3.7): at most ≈ 13 MB in Full at 60 frames/s (≈ 10 MB at 30 frames/s), ≈ 4 MB in Minimum, before decimation and compression. The buffer of 256 slices also keeps the last ≈ 10 to 43 seconds in memory. In playback, the index of the frames costs on the order of 20 to 30 bytes per frame: ≈ 24,000 frames, ≈ 0.5 to 0.7 MB.
- Disk rate: ≈ 11 kB/s at worst: negligible for the memory card.
- The port's newlib heap is 160 MB: a stream in RAM of 10 to 15 MB is bearable; the most costly will be to **load the models** of all the cars of the replay, as for a race.
- Compression: zlib is already in the port (MAS); writing a gzip at level 9 of 13 MB at the end of a session takes CPU time on a Cortex-A9 (to be measured; show "Saving Replay").
- What precedes describes the game; the choice of a rate or of a format of the port's own would be a decision to note as a difference.

---

## Uncertainties

1. **Meaning of the event classes**: only the classes 0 (states, race control), 2 (contacts, penalties) and part of 1, 3, 5 have been identified; several subtypes remain without a name.
2. **Order of the four strings of the header** (rFm, season, SCN, AIW): deduced from the order of the fields and from the call of the `ConfigOverrides` at the reading, not from a direct reading of the assignments.
3. **Second name of the car entry** (field of the vehicle +2888): probably the livery, not checked.
4. **Fields of the 50-byte sample**: quantisations read, exact attribution of three quantities (in 1/31, in 1/63, in 1/3) and of several flags not checked. The subtypes 8 to 15 (variants) have not been told apart.
5. **Auto Monitor Replay**: reader of the flag not found.
6. **Orientation interpolation**: the correction by the angular speeds is read in broad outline only.
7. **Block of the Replay Studio**: format of the clips noted in broad outline; content of a new recording unknown.
8. **Default of `Record Replays` / `Record Hotlaps`**: depends on a check of the installation at the launch; not applicable to the port, which reads the key.
9. **Header values not identified**: bit 7 of the session byte, 16-bit integer.
10. **Real size**: no `.Vcr` installed; the sizes are computed, not measured. The decimation rate and the gain of gzip are unknown.
11. **Exact real rates** for High, Medium and Minimum: depend on the float rounding when the interval falls exactly on a number of frames.
12. **Replay at the monitor ("tape delay")**: text, strip and keys read; the display of the cars (recorded states) while the session goes on has not been followed, nor what makes one enter and leave this mode apart from the keys.
13. **States 2 and 3 of the studio** where pause, start and end are ignored: meaning not established (export probably).

---

## What already exists in the port (reading of `game`, nothing modified)

(Corrected on 22 November 2026: the port of 12 November 2026, kept as history. The recorder, the reader, the game's `.Vcr` files and the studio were ported on 16 November 2026 (`replay.c`, `studio.c`; manual "Replay Studio and the game's files (the game's rule)", §15 of this spec), and the manual's sentence quoted below, "Replay: page open, no recorder", no longer exists.)

- **No recorder, no reader, no `.Vcr` file** (the manual says so: "Replay: page open, no recorder").
- **`settings.c`**: three settings of `REPLAY MINIMIZED` tied to the game's keys: `Instant Replay Length` (10 to 180 s, but in steps of 10; the game goes in steps of 1 with "%d Seconds"), `Replay Fidelity` (labels "Off|Low|Normal|High|Full"; the game shows "Minimum, Low, Medium, High, Full"), `Record Hotlaps` ("No/Yes"; the game shows "Off/On"). `APP_TOGGLEBUTTON_REPLAY` (`Record Replays`) is not connected.
- **`main.c`**: "Check, then goto replay" opens `REPLAY STUDIO PAGE` (page alone); `APP_PICTURE_REPLAYDISPLAY` shows the race **live** (`race_draw`) with the camera buttons added by the port.
- **`apps.c`**: `APP_TEXTVALUE_REPLAYCURRENTDRIVER` always shows "(1) <player>".
- **`race.h` / `race.c`**: slow orbit of the monitor's camera, camera and watched car of the monitor (useful for `REPLAYCHANGEVEHICLE`).
- **`rfm.c`**: `ReplayDir` and `ReplayPluginsDir` are among the accepted keys of `ConfigOverrides`.
- **`spin.c`**: `replay_damage()` applies again the damage of a session to a reloaded model: it is not a replay.
- **Reusable**: the states per car (position, orientation, wheels, rpm, detached parts) already exist in `physics.c` / `ai.c` / `spin.c`; zlib is linked for the MAS; the control types (player / AI) exist in `race.c` / `ai.c`, but no "replay" type.


---

# Part 2 (16 November 2026): the real file, the studio, the events, the delay

Read in the copy `p2_1/rf.i64` (never the master), then checked on **a real `.Vcr` of rFactor 1.255**: `Dakar SS10 STIVI.Vcr` (2,148,716 bytes in gzip, 3,778,129 decompressed), taken read only from the archive `Rallyworld\Downloads\03_Speciales_et_TrackPacks\RWDakar_2016_SS10_STIVI.rar` (copied into the agent's working folder, never into a repository). The 301 `.Vcr` of `<F1 Challenge folder>` are replays of F1 Challenge (`IRSR` version **1.01**): the game refuses them (§8.4). Check reader outside the repository: `replay\tools\vcrparse.py`. Degrees of certainty: **H** read and checked on the real file, **L** read in the exe alone, **D** deduced.

## 8. The `.Vcr` file as the game writes it (corrects §4)

### 8.1 The file layer of the engine (`sub_609A00`, `sub_60A720`, `sub_60A110`, `sub_60A1E0`, `sub_60A000`) — H

- Every file opened **for writing** by the file layer of the engine begins with a header line of 45 bytes, before the data: `//[[gM`, a mode letter (`a` text, `b` binary), the version of the layer (`1.002`), a letter (`f`, or `b` when a flag of the file is raised; never raised for a replay), ` (c)2007    ]] [[`, three words of 4 bytes written **each + 0x20202020** (so four spaces when they are 0), then `]]` and a line feed. The third word is the **open mode** when the caller asks for it (the replay asks for it): 0 clear file, 2 to 4 gzip (levels 4, 7, 9), 5 file in memory (`?|…`), 1 gzip level 1. The first two words are 0 for a replay.
  - Real file: `//[[gMb1.002f (c)2007    ]] [[        $   ]]\n` (`$` = 0x20 + 4: gzip level 9).
- **Opening for writing** (`sub_60A720(name, mode, text, …)`): mode 0 → `fopen` "wb+" ("wt+" in text); 2, 3, 4 → gzip "wb4", "wb7", "wb9" ("wt…" in text); a name that begins with `?|` → file in memory. Then the header is written and its length remembered (start of the data).
- **Opening for reading** (`sub_60A1E0`): always through zlib's gzip layer ("rb": a clear file is read too), except `?|` (memory). The first 7 bytes are compared with `//[[gM`: present, the header is read (mode, version, letter, three words decreased by 0x20202020 if the version is not `1.000`) and the data begin after it; **absent, the data begin at byte 0**. The game therefore reads a `.Vcr` with or without this line.
- Before reading or writing the header of the replay, the game goes back to the start of the data (method +0x2C).

### 8.2 Header of the replay (`sub_44C020` writing, `sub_4501D0` reading, `sub_451CB0` values) — H

After the line of §8.1, in order:
1. `IRSR`, float 1.05 (refused if different, `sub_44A9A0`: exact comparison of the 4 bytes and of the float).
2. Four strings (32-bit length + text without a zero): **name of the rFm file** (`RALLYWORLD4.rfm`), **season** (empty outside a championship), **name of the SCN file with its extension** (`MEXICOOFFROAD.SCN`, the part after the last `\` of the path of the loaded SCN), **name of the AIW file with its extension** (`MEXICOOFFROAD.AIW`). Uncertainty 2 is resolved: the order rFm, season, SCN, AIW is that of the real file. Corrects the port, which wrote the name of the GDB twice without extension.
3. Byte: slot of the player's car (`+0x5D2C` of the player's vehicle); byte: session type (7 bits) | `byte_9D4B59` × 0x80; signed 16-bit integer: `dword_753ADC` (840 in the real file; see §8.7).
4. 32-bit integer: number of car entries, then the entries (§8.3).
5. Block of the studio (§9.4).
6. Number of frames, number of elements, −10, start, end, end − start, then the frames (§4.6, unchanged). An older file puts the duration (≥ −5) in place of the −10; the start is then the time of the first frame (L).

### 8.3 Car entry (`sub_44A170`, `sub_44A230`) — H

Slot byte, length byte + name of the driver, length byte (0) + second text (empty), 32 bytes of the name of the VEH, 32 bytes of the **name of the livery** (`MAN_Stivi.dds`: Uncertainty 3 resolved, it is the livery's file; empty for the safety car), 8 bytes of the upgrade code (the vehicle's levels, `spec_physique_inventaire` §3.5: written by `sub_44A3D0` through `sub_47FB50`, read back at the replay's load by `sub_44E5B0` → `sub_480A90`, which gives the replayed vehicle those levels), start time, end time (−10³²: without an end). The game does not clear the end of the two fields of 32 bytes after the zero (leftovers of memory): a reader takes only up to the first zero. The **safety car** has its entry (slot 104, "Safety Marshal", `SAFETYCAR_FIAGT.VEH`) and its samples: it is recorded like the others.

### 8.4 What the reader accepts — H
- Version exactly 1.05: the `.Vcr` of F1 Challenge (1.01) are refused.
- Header line of the engine present or not.
- gzip or clear.

### 8.5 Writing at the end of a session and by the studio (`sub_44C470`) — L

The `.Vcr` is always rewritten in full from the working stream:
- **End of a session**: mode 4 (gzip 9) with `Compress Replay`, otherwise 0; all the frames.
- **Save of the studio** (`sub_44C470(0, 0)`, button `APP_RF_SAVE_BUTTON`): the loaded file is erased (`chmod` then `remove`) and rewritten under the same name, **gzip 9 whatever `Compress Replay`**.
- **Save As** (`sub_44C470(name, 0)`, button `APP_RF_SAVEAS_BUTTON`): `<ReplayDir><typed name>.Vcr`, written only if it does not exist; otherwise the page `REPLAY OVERWRITE CONFIRM`; its "Yes" (`sub_50CA70`, class `APP_RF_SaveAsAndOverWrite_Button`, absent from `UI.OSC`) erases then writes. The name of the loaded replay becomes the new name.
- **What the studio's writing keeps**: if the studio is active (state ≠ 0) and its track of clips has some, the written range goes from the smallest start to the largest end of the clips, and a frame is kept only if its time falls in **]start − 3 s; end + 3 s[ of a clip**; in a kept frame, all the elements; in a frame outside the windows, only the elements of **class 3, subtype 6** (crossings, §10.3). Without a clip, a single window ]−1.7·10³⁸; 1.7·10³⁸[ and the recorded range. The numbers of frames and of elements of the header count what is written.
- After Save and Save As, the "modified" flag `byte_AEDFD4` goes back to 0.

### 8.6 The working stream and the replay playback (`sub_452240`) — L
"Loading VCR File for playback", "Prepping Replay"; a temporary name is drawn, the temporary file erased then reopened in mode 0 (with its own header line), the `.Vcr` is copied into it **decompressed, without its header line** (the reading in blocks of 1,024 bytes begins after it), then read again (`sub_451CB0` → `sub_4501D0`). At the reading, the four strings become the rFm and the season whose `ConfigOverrides` the game applies (`sub_4654D0`); the block of the studio replaces the timeline and a first undo snapshot is taken (§9.6).

### 8.7 Remaining header values
- `dword_753ADC` (16 bits): see §12 (Uncertainty 9).
- `byte_9D4B59` (bit 7 of the session byte): see §12.

## 9. The Replay Studio (`ReplayFridge`, object `unk_AEDFC0`, project `unk_ADDEF8`)

### 9.1 How the game leads to it — H

- `APP_BUTTON_PLAYREPLAY` of `REPLAY MINIMIZED` is the class of index **141** of the factory `sub_4F0170` (the `switch` takes the index of the name in `off_73C5F0`; IDA numbers its cases from −1, hence the "case 140" shown). Its table `off_6CC180`: the release (+0x9C, `sub_4C1A70`) raises a byte; **each frame** (+0xB0, `sub_4D8880`), if the byte is raised and the game is at the menus (`dword_9C8144` = 2): the byte is lowered, the name chosen in widget 57 of the page (the list `APP_UNIQUE_SELBOX_REPLAYFILELIST`) gives `<ReplayDir><name>.Vcr`; if it exists and its header is an `IRSR` 1.05 (`sub_44B550`), it becomes the replay to play, the manager goes to mode 2 (playback), the loading of the track is requested (`byte_756C24`), the game mode goes to 6, and the page **`REPLAY STUDIO PAGE`** opens. The button is greyed without a chosen name. The action `Run_Code="Check, then goto replay"` of the same release (`sub_4BE390` case 13) only reopens `REPLAY MINIMIZED` at the menus (mode 6).
- The session loaded, `sub_53FE80` (called by `sub_463B40`) puts the studio in state **1** as soon as the manager is in playback: every playback of a file is done **in the studio**.
- From the monitor of a replay session, "Check, then goto replay" opens `REPLAY STUDIO PAGE` (session loaded, mode 6).
- The previous note (`spec_interface_restante` uncertainty 1, "single box") took `sub_4D8880` for a single box: it is the frame method of `APP_BUTTON_PLAYREPLAY`. **The entry is established and the studio is reachable with `UI.OSC`.** The port already leads to it (PLAY REPLAY → `REPLAY STUDIO PAGE`).

### 9.2 States of the studio (`sub_53F8C0`, stack at +65,628) — L
0 no studio; **1** studio active (playback of a file); **2** video export, pass of the pictures (§13); **3** export, pass of the sound (`audout.wav`). In states 2 and 3, the strip, the editing, the buttons of the video recorder and the bookmarks have no effect (Uncertainty 13 resolved).

### 9.3 The model — L
- **Timeline** (project + 4): current time (double), `FramesPerSecond` (4 bytes, the export rate; 0 in a new recording), a "modified" byte, a list of **tracks**. Start = start of the first clip of the track, end = end of the last. Only the track of **type 1** serves (clips of the replay); "Layer" is stored, without any other effect read.
- **Track**: its clips, sorted by increasing start, without overlap (an addition that overlaps is refused, `sub_541930`: bounds [start; end[).
- **Clip** (0x74 bytes): start and end on the timeline ("InOutTime"), start and end in the replay ("SourceInOutTime"), camera (`CameraGroup`: the camera group, `CameraName`: the name of the camera, `CameraTarget`: the slot of the watched car), bookmarks (time **relative to the start of the clip** + name), effects ("modifiers": video plugins, §13), sub-clips (same format), identifier and state block of a camera (−1 and 0 byte in the real file), a "modified" byte (thumbnail to redo), a thumbnail (§9.8).
- **Replay time for an instant t of the timeline** (`sub_5434A0`): the clip that contains t (the first or the last if it is before or after); replay = start_source + (t − start) / (end − start) × (end_source − start_source).
- **New timeline** (`sub_5455E0`, called by the frame of the studio when the timeline has no track of type 1): a track of type 1, layer 0, with **one clip from the start to the end of the replay** (`flt_752528`, `flt_75252C`); the camera of the clip is **the one active at its creation** (group, name, watched car); current time at the start; an undo snapshot. The real file has exactly one: `TRACKING9`, group 9, car 1, 0 to 1,797.216 s.
- **Camera of a clip** (`sub_541C80`, called by the change of camera or of watched car during the playback, `sub_44B5F0`): if the active camera (group, name, or watched car) differs from that of the clip at the current instant, it becomes that of the clip (+ undo snapshot). That is how one edits a replay: cut, then change the camera on each piece.

### 9.4 The block of the studio in the `.Vcr` (`sub_5430D0`, `sub_542CE0`, `sub_542510`; reading `sub_545490`, `sub_545290`, `sub_544B70`) — H
Little-endian:
- float: current time of the timeline; 4 bytes `FramesPerSecond`; integer: number of tracks;
- track: integer `Type`, integer `Layer`, integer number of clips, clips;
- clip: integer `CameraGroup`; string (32 bits + text) `CameraName`; integer `CameraTarget`; floats start, end, source start, source end; integer number of bookmarks, each a float time (relative) + a string name; integer number of effects, each a string name + an integer k + k words of 4 bytes; integer number of sub-clips, each a clip; integer camera identifier, integer size, then the camera state.
Real file: current time 27.645, `FramesPerSecond` 0, 1 track (type 1, layer 0), 1 clip (9, `TRACKING9`, 1, 0, 1,797.216, 0, 1,797.216, no bookmark, no effect, no sub-clip, camera −1, 0 byte).

### 9.5 Text format of the undo snapshots (`sub_543150`, `sub_542D50`, `sub_542800`; reading `sub_53F4C0`, `sub_5456A0`, `sub_545360`, `sub_544F50`) — L
Each edit takes a **snapshot** of the timeline into a text stream in memory, in the format of the engine's text files: blocks `RFTIMELINE` (`CurrentTime`, `FramesPerSecond`), `RFTRACK` (`Type`, `Layer`), `RFREPLAYCLIP` (`CameraGroup`, `CameraName`, `CameraTarget`, `InOutTime` = two values, `SourceInOutTime`), `RFBOOKMARK` (`Time` **absolute** = start of the clip + relative time, `Name`), `RFMODIFIER` (`FullName`), a sub-clip being a nested `RFREPLAYCLIP`, each block closed by `}`. This text is never written to disk: it is the **undo** stack. At the reading back, `INOUTTIME` is looked for in capitals (the reader of the keys ignores the case: L).

### 9.6 Undo, redo (`sub_53FDB0`, `sub_53F730`, `sub_53F790`) — L
A list of snapshots and an index. Taking a snapshot: the index advances, the snapshots beyond are thrown away, the snapshot is added. Ctrl+Z (once per press): the index goes back and the snapshot is read again; Ctrl+Y: the index advances and the snapshot is read again (if it exists). A snapshot is taken at the loading of the replay, at the new timeline, at each Split, Copy, Delete, Move, bookmark added, removed, all removed (one snapshot per emptied clip), change of camera of a clip, setting of an effect.

### 9.7 The operations (`unk_AEDFC0`), at the current instant t of the timeline — L
Each raises the "edited" byte (+20) and acts only if there is a track of type 1.
- **Split** (`sub_545CF0`, `sub_543EB0`, `sub_5442F0`): the clip that contains t (start ≤ t < end); nothing if none or if t is its start. The clip keeps [start; t] (source end = t, literally, the source is not rescaled onto its own scale), a copy takes [t; end] and the source [t; source end]; the bookmarks before t stay, those after go to the copy (shifted onto its start); the sub-clips are shared likewise. Undo snapshot.
- **Copy** (`sub_545D50`): the clip at t (at the end of the timeline: the last) is duplicated (bounds, sources, camera group, watched car, effects, sub-clips, bookmarks; the name of the camera is that of the active camera) and inserted at the **end of this clip**: the following clips move back by its length.
- **Delete** (`sub_545DE0`): the clip at t is removed, the following ones move forward by its length; t becomes min(t; end − length of the clip).
- **Move Right** / **Move Left** (`sub_545EB0`, `sub_545FE0`): t is brought back to the start of the clip; the clip is removed (the following ones move forward), then reinserted at the next boundary (after the clip that took its place) or the previous one; t follows, at the same offset in the clip.
- **Next / previous clip** (`sub_5459A0`, `sub_545A60`): according to the speed: t goes to the next boundary (end of the clip, or start of the next), twice in back ×4; previous: to the previous boundary, twice in play or in forward ×4; without effect when stopped outside the pause, in back ×1, slow, ×8.
- **Bookmarks** (`sub_546110`, `sub_546180`, `sub_5461F0`, `sub_546290`, `sub_5462E0`): add to the clip at t (name "n", n = number of bookmarks of the clip + 1; no duplicate with the same time and the same name); remove those less than 0.1 s from t; remove all (all the clips); next: the first bookmark > t + 0.1 in this clip then the following ones, otherwise the end of the timeline; previous: the last < t − 0.1, otherwise the start.
- **Placing t** (`sub_541FE0`): accepted only within [start; end] of the timeline; the replay follows (§9.3).

### 9.8 Playback in the studio (`sub_543810`, each frame) — L
Speeds (state of the timeline, `sub_541F90`): 0 back ×8, 1 back ×4, 2 back ×1, 3 back ×1/8, 4 pause, 5 play, 6 forward ×1/8, 7 forward ×4, 8 forward ×8, 9 one export frame (1/`FramesPerSecond`). Outside [start; end]: with `Replay Wraparound` (and state 1) the other end, otherwise the end and the pause. Then the replay time is that of §9.3. The buttons: Play 5, PlayBackward 2, Pause 4, FF 7, RR 1, SlowFwd 6, SlowBack 3, ToStart / ToEnd: pause then t at the start / at the end. Keyboard (`sub_546330`): up arrow pause; left back ×1, with Ctrl ×4, with the down arrow ×1/8; right forward ×4; down forward ×1/8; when none is held any more after one of them, play. Space (`sub_540010`): play ↔ pause; Enter: hides or shows the widgets `TO_START`, `RAPID_REWIND`, `REWIND`, `SLOW_REWIND`, `PAUSE`, `SLOW_FORWARD`, `FORWARD`, `RAPID_FORWARD`, `TO_END`, `EXIT_BUTTON`, `MINIMIZE`, `NEXT_CLIP`, `PREV_CLIP`, `TOP_BAR`, `BOTTOM_BAR`, `VIEW`, `REPLAYCURRENTDRIVER`, `REPLAYSPEED`, `REPLAYRPM`, `REPLAYGEAR`, `REPLAYUPGRADECODE`, `REPLAYLAPNUMBER`, `REPLAYLAPTIME`, `REPLAYSECTORNUMBER`, `REPLAYSECTORTIME`, `REPLAYENTERFULLSCREEN` (names of widgets of an OSC, `sub_510ED0`; none in `UI.OSC`, which names none of them: without a visible effect with the installed files). Ctrl+1 to Ctrl+0: strength 0.1 to 1.0 of the effect "Fisheye" or "Pinch - Video Filter" of the clip (plugins).

### 9.9 The strip and its pointer (`sub_50B0B0`, `sub_50B470`, `sub_50B2D0`, `sub_50B380`, `sub_50B5A0`, `sub_50B670`) — L
- Rectangle of the widget: left l, right r (width W = r − l), top y₀, bottom y₁ (height H = y₁ − y₀ + 1). Duration D = end − start.
- Each clip i (n clips): x = l + round(start_i / D × W) + (i ≠ 0), width round(length_i / D × W) − (i ≠ 0) − (i < n − 1); the **current clip** (that of t, the last at the end) takes the whole height, the others are set in by 4 at the top and at the bottom (height H − 8). The start of the clip is not decreased by the start of the timeline (literal).
- Each clip shows its **thumbnail**: a render target of the size of its rectangle, where the scene is rendered with the camera of the clip (at the current time of the replay: the time of the thumbnail is not applied, `nullsub_7`), redone when the clip is marked modified or its size changes by more than half; white quad, texture coordinates bounded to 1.
- Pointer: `TIMELINE_SLIDER_KNOB.bmp` 11 × 18 at x = l + round(t / D × (W − 11)), y = y₀; `TIMELINE_SLIDER_LINE.bmp` 1 × (H − 18) at (x + 5, y₀ + 18).
- Left release on the strip: t = D × (x_mouse − l) / W; on the pointer: t = D × (x_mouse − l − 5) / (W − 11), and the "instant requested" byte `byte_AEDFD5`. Right button: the same thing, then **Split**; answer 1 (no sound). Nothing in states 2 and 3.

## 10. The events in the file (corrects §3.4, closes `spec_effets` §17.9)

The game applies its own events through the same queue as the network, live as in playback (dispatcher `sub_491C60`). An event is **produced** by the system concerned and **recorded** as it is; in playback, the dispatcher does only those that have an effect without a network or a live session (the others are guarded by `dword_7508EC != 2` or by the cars of type 2). The header word: bits 24 to 26 the **session type**, bits 27 and 28 a value of the event's own (for the objects, their state, §10.2): §0, which gave 5 bits of session, is corrected thus (H: values 5, 13, 21, 29 of the real file).

### 10.1 What acts during a playback — L, H for the formats checked on the real file

| Class, subtype | Payload | Effect in playback |
|---|---|---|
| 0, 0 to 5 | 24 bytes (§10.2), slot 255 | free object set to the recorded state (`sub_445660`) |
| 1, 0 | none | backfire of the car (flame, sound 30 to 32 at random) |
| 1, 2 | 16 bytes, or 6 (short form: without disc glow or sparks) | compact state of the effects of the car (`sub_490840`): per wheel A (bits 3 to 5), B (0 to 2), bits 6 and 7 the mark integer (0x80 wheel on the ground in the real file), then the engine (white smoke 2 bits, black smoke and flames 3 bits) |
| 1, 4 and 1, 5 | 14 bytes, then names | state of the sky and of the weather (`sub_5C2470`, `sub_5C1BB0`) |
| 1, 6 | 1 byte /255 | a global value of the track (`flt_B24544`) |
| 1, 7 | 10 bytes | sparks (`sub_58FB40`): a point of the car (3 signed bytes /127 × 2, × 1.5, × 3.5), a direction (3 bytes /127), an intensity (float) |
| 1, 8 | 4 bytes (float) | a car reset in its garage (`sub_590210` with 0: the return to the monitor, the getting in): the float is the reset's clock, the time `sub_58FEB0` gives the **full repair** of the body (type 2) and the eight dents of the HUD set to 0, live as in playback (identified on 28 November 2026, `spec_deformation` §12) |
| 1, 9 | 28 bytes | wall mark (`sub_499A90`): position like an object (§10.2, 8 bytes), normal (3 bytes /127, `sub_592630`), quantity × 255; the last 16 bytes are not written by the producer (`sub_5A7BD0`): leftovers of the queue |
| 1, 10 | 2 bytes | playback only (`sub_488100`, not followed) |
| 2, 0 | 3 or 4 bytes | contact (`sub_491270` / `sub_491320`): 16-bit word (bits 0 to 8: (height − 0.25) × 136.27; 9 to 13: volume × 31; 14 and 15: the type), a byte the **sound** (index of the table of sounds), an optional byte the other party (slot of a car, or 105 to 115: cone, post, sign, wheel, wing, part, vehicle ?, score ?, track, fixed, false); in playback, the sound of the hit |
| 2, 1 | 1 byte /255 | a sound (`sub_54AA40`, sound 5 to 7 at random) |
| 2, 2 | none | `sub_54A920` (not identified) |
| 3, 5 | 12 + n bytes | **standings**: three floats of the leader (−1 unknown), then the slots of the n cars in order; each car takes its place (text "(P) name") |
| 3, 6 | 11 bytes (14 with 3 more bytes) | **crossing of a line** (§10.3), read at the opening of the file |
| 3, 7 | n bytes | one value /255 per car (+15572, not identified) |
| 3, 8 and 3, 9 | 0 to 6 bytes | `sub_483B40` (flags, not followed) |
| 3, 20 and 3, 21 | none | `byte_9D4B80` raised / lowered |
| 5, 0 and 5, 1 | 4 bytes | **repair of the car** (`sub_59B3C0`: wheels put back, state of the tyres and of the engine taken back, complete car) and the **trim** of the body (`sub_58FDC0`: each body element, `sub_58CFC0`, every vertex brought within 7.5 cm of its rest place; the float read past the header is that operation's time, not a quantity: corrected on 28 November 2026, `spec_deformation` §12), then eight counters brought back to 1 at most; what the pit crew repaired. The header gives no payload (§16.4): the float is what an earlier message left in the queue's memory |

The others (class 2, 4 to 11: penalties, chat; class 3: flags of the steward, pit lane, safety car 25 and 26; class 5, 2 to 4) are applied only live or on the network.

### 10.2 A free object (`sub_441C90` writing, `sub_445660` reading) — H

Number (16 bits); position: x and z in 1/64 m on 22 signed bits, y in 1/128 m on 20 bits whose low 10 are in the top of the first word and the high 10 in the top of the second (`sub_490870`, bounds ± 32,767.98 and ± 4,095.99); orientation: quaternion (w, x, y, z of the game's matrix, `sub_60BF70`) without its largest component (its index on 2 bits, the three others × 722.66315 + 511 on 10 bits, made positive, `sub_4909E0`); rotation: x and z on 11 bits, y on 10 (1/8 rad/s up to 63.875 / 31.875, beyond 1/4 rad/s from 63.75 / 31.75 with a range bit, `sub_490C90`); speed: three 16-bit integers in 1/128 m/s (`sub_4412F0`). All the roundings to the nearest (`fistp`). Bits 27 and 28 of the header carry the **state of the object before the writing** (+12 of the object): 2 thrown (torn-off part), 0 moved since its last event, 1 already written; the writing sets it to 1. **Rate** (`sub_441F00`, each frame of a recording): all the awake objects every 0.25 s, otherwise those that moved; plus the two events of the waking and that of the leaving of the list (§4.8 of `spec_circuits`, unchanged). The real file has 496 of them for a torn-off wing: one every 0.025 s (40 Hz) while it rolls (corrects `spec_circuits` §4.8, which knew only the waking and the stop). A removed object (at 10⁹ m) is written at y = 4,096 m (bound).

### 10.3 Crossings of the lines and texts of the studio (`sub_44A520`, `sub_44A730`, `sub_4E06B0`) — H on the format, L on the use

A crossing: float **time in the lap** at this line (−1 unknown), float **time of the crossing**, 16-bit word: lap (bits 0 to 13, 0x3FFF none) and line (bits 14 and 15: 1 end of sector 1, 2 end of sector 2, 0 end of the lap), a byte of the car (0xFF at the start, then decreasing: 0xD9, 0xBC… in the real file; its producer has not been read: Uncertainty 14); the form of 14 bytes adds 3 bytes copied into the vehicle (+23583). At the opening, these crossings make per car a list sorted by time (a new crossing erases those of equal or greater time). The texts at the time t: the first crossing with a time > t gives the **line towards which the car is driving** ("Sector 1", "Sector 2", 0 shown "Sector 3"), when the sector began less than one second after t; its **time** (time in the lap at this line, minus that of the line before in the same lap); the **lap** (number + 1) when the lap has begun; and, among this crossing and the three following ones, the first end of a lap gives the lap time. Formats: "Sector %d", "Lap %d" ("N/A" without a value), "m:ss / m:ss.mmm" (the time elapsed in the sector or the lap / its final time), empty when one of them is missing; speed "%d kph" (× 3.6) or "%d mph" (× 2.236936292054402) **rounded** (`sub_481B70` = `fistp`), rpm "%d RPM" (× 9.549296585513721, rounded), "Gear: %c", upgrade code "%02x…  %02x…". Driver: "(P) name" with the place of the recorded standings, the name of the current driver of the car (bits 18 and 19 of the second word of the sample: his index among the drivers of the car).

### 10.4 Effects
The backfire (1, 0), the compact state (1, 2) and the wall mark (1, 9) of the port are now written in the game's form; the compact state is the game's, 6 or 16 bytes (`vfx_compact`, `spec_effets_restants` 2.3: the mark integer in bits 6 and 7), written and read back as it is.

### 10.5 The standings
An event (3, 5) at each change of order (D: the producer `sub_48A870` has not been followed up to the trigger; the real file has 438 of them for 1,797 s).

## 11. Instant replay at the monitor, `Auto Monitor Replay`, "Tape Delay" (corrects §5.2, §5.3) — L

- **Getting in** (`sub_4BC3B0`, the monitor's DRIVE button) first ends an instant replay under way (`sub_44AD50`: the camera and the free view kept at its start come back, the session goes on), then puts the black bars back to 0 at once (`sub_437960` with 0): the car always comes out live, never in the monitor's replay (read on 24 November 2026).
- `byte_752592` is the "instant replay under way" byte of the manager (+7338), and `byte_752593` (+7339) the **request** of an instant replay: the command `Instant Replay`, the choice "Instant Replay" of the Esc box (`sub_4BD440`, choice 3), and **the return to the monitor** (`sub_4BC7C0`, at its end) when `Auto Monitor Replay` is 1 (`byte_755420`). Uncertainty 5 resolved.
- At the next frame of the recording (`sub_44DDE0`): outside multiplayer and with the stream open, the instant replay starts at t − `Instant Replay Length`, session paused (single player). At the monitor, it plays in the picture of the monitor with the same keys (§5.1) and the same strip.
- The text of the monitor (`sub_4C96A0`, `APP_TEXTVALUE_INSTANTREPLAYSTATUS`): during an instant replay "Tape Delay: n s" ("Tape Delay:" and "s" passed through the dictionary), n = round(session clock − replay time); otherwise "*LIVE*". There is no delay distinct from the instant replay: the "tape delay" is the instant replay seen from the monitor (Uncertainty 12 resolved).

## 12. Header values (Uncertainty 9 resolved) — L
- The 16-bit integer (`dword_753ADC`) is the **start time of the session** in minutes after midnight (first field of the record of the session settings, read by `sub_4DAFD0` for "AM / PM" and by `sub_489470` for the time of day): 840 = 14:00 in the real file.
- Bit 7 of the session byte is `byte_9D4B59`, which is 1 only on a network client (read also by `sub_445660` to accept objects only from the watched car): 0 offline.

## 13. Video export (AVI) — L, not ported (the user's decision, `INVENTAIRE` §17)
- Buttons `APP_BUTTON_RF_EXPORT`, spinners of resolution, quality and frames per second (`dword_75685C`, `dword_756880`, `flt_7568A4`, `flt_7568C8`), page `RF PROGRESS BAR`. The export **plugins** are DLLs of the folder `ReplayPluginsDir` (`sub_53A7E0` their number, `sub_53A860` their list); the first provides the exporter.
- `sub_5408C0`: bounds brought back to the timeline; the exporter receives quality, rate, width, height, then opens `<folder><replay name>`; `FramesPerSecond` of the timeline takes the rate; state **2** (pictures) with speed 9 (one export frame per frame, 1/`FramesPerSecond`), a render target of the requested size, each frame rendered by the current clip with its camera and its **video effects** (plugins "Fisheye", "Pinch - Video Filter", strength set by Ctrl+1 to Ctrl+0), then given to the exporter; at the end of the range, state **3** (`sub_540600`): the same range played again in real time to record the sound into `audout.wav`; then back to state 1 and to `Replay Studio Page`. The X key stops an export (`sub_53FCB0`).
- None of this exists without the Windows DLLs of the plugins: the port has neither plugin nor export.

## 14. Drag and drop of the setups (T8 of `spec_pages_osc`) — L
- A press held on the list of setups (`APP_UNIQUE_SELBOX_GARAGESETTINGSFOLDERCONTENTDISPLAY`): at the **first frame held** (`sub_514260`, states 5 and 8 → method +0x3C, `sub_4C2D70`), if the pointer is in the widget, the text of the chosen row up to its tab leaves as a "Garage Setting File" object, with the icon `G_File0000.bmp`.
- At the release, the widget under the pointer accepts it if it knows this type (+0x6C) and receives it (+0x70): the list of folders (`sub_4CFD90`) **copies** the chosen setup under its name into the folder of the row under the pointer (the target file is deleted first; nothing if it is the same file); Load (`sub_4CF9B0`) loads it; Delete (`sub_4D0010`) **deletes the chosen file without a question** and forgets it from the `.gal`; Assign (`sub_4D01F0`) assigns it. The hover of a target that accepts the mark (+472).
- Mouse only (the PC); the Vita scrolls the lists with the finger.

## 15. What the port does (16 November 2026)
See `docs/PORTING.md`, "Replay Studio and the game's files (the game's rule)". Reader of the format outside the repository: `replay\tools\vcrparse.py`; check on the host: `replay\host\host_test.c`.

## 16. What remained (17-18 November 2026, copies `p2_1` and `p2_4`)

Degrees: **H** read in the exe and checked by a second path (caller and reader, or real file); **L** read in the exe alone.

### 16.1 The 11th byte of the line crossings (Uncertainty 14 resolved) — H
- The producer is `sub_46C6F0` (crossing of a line by a car, called by `sub_482790`): the event (3, 6) is made at
  each line crossed in the expected order (end of sector 1, of sector 2, then the line), before the update of the
  timing of the car (`sub_46A5C0`).
- Payload: time in the lap (−1 without), time of the crossing, word lap | line << 14 (0x3FFF without a lap), then the byte
  **round(fuel × (1 / tank) × 255)**: the fields +12636 and +12644 of the vehicle, that is +0x3158 (the fuel)
  and +0x3160 (the inverse of the tank, `FuelRange`: base + step × (number − 1), set by `sub_5A1630`) of its physics.
- Header: bits 27 and 28 = 3 − (line ≠ 0): 3 at the line, 2 at a sector line (values 21 and 29 of the real file
  with session 5).
- The dispatcher (`sub_491C60`, 0x492777) keeps the **smallest** of these bytes in the entry of the lap (+0x12 of the entry of
  24 bytes, list +0x3D90 of the vehicle); the results write it as `fuel="%.3f"` (byte / 255, `sub_48C600`). The 0xFF then
  0xD9, 0xBC… of the real file is therefore the tank going down.
- The form of 14 bytes (3 bytes copied from the vehicle +23580) is written only by a network client (`dword_9C8148` == 2):
  never offline (the game alone is 3, `sub_463B40`).

### 16.2 The sounds of the vehicles (class 2, subtype 0; Uncertainty 17 resolved) — H
- It is not only a "contact": it is **a sound of the vehicle by its number** in the table of sounds of the `.sfx` (the
  numbers of `spec_son`), with its priority (bits 14 and 15), its volume (bits 9 to 13, × 31) and its pitch (bits 0 to 8,
  (p − 0.25) × 136.27); `sub_491270` stores them, `sub_491320` reads them back.
- Producers: `sub_5AFE80` (upshift: 24, 25 or 26 by `rand()`), `sub_5AFFF0` (downshift: 27 to 29),
  `sub_5A7BD0` (hits: 40 and following, with a 4th byte, the other party); each also requests the sound for its own car
  (`sub_5AFDA0`). Header: bits 27 and 28 at 1.
- In playback (`sub_491C60` case 2 / 0): for a replayed vehicle (type 3), `sub_5AFDA0(number, priority, volume, pitch)` on
  this vehicle, that is the same request as that of the live car; a replayed vehicle runs neither gearbox nor
  hits: **its gear changes and its hits are heard only through these events**. The journal "reported contact"
  is written only for a network vehicle (type 2).
- (2, 1): the thunder (`sub_54AA40(rand() % 3 + 5, byte / 255)`, the sounds `ambient\thunder_*.wav` of the table of the system
  sounds); (1, 6): the value of the lightning (`flt_B24544`, without a reader).

### 16.3 The sky and the weather (1, 4 and 1, 5) — H
- Producer: `sub_5C3C80`, at each update of the weather (the countdown of 1 s gone below 0), only when the game
  does the weather itself (`dword_9C8148 & 1`: the game alone is 3) and outside playback: first, if the flag +76 of the weather
  object is raised (set at each start of a session by `sub_5C6860`), (1, 5) with the two names of the cloud maps
  (`sub_5C1AF0`: the names drawn for `WCCLOUDS` and `WCCLOUDR`, each with its zero), and the time of the last state written
  set back very far; then the update; then (1, 4) when the state differs from the last one written or 2.5 s after it.
- (1, 4), 14 bytes (`sub_5C1D20`): clouds, rain, wetness on and off the racing line × 65,535 truncated (16 bits each), air and
  track × 128 rounded (16 signed bits), a byte: bit 7 the flag of the parc fermé (+22, `sub_5C1F80`), bits 0 to 6 the starting
  time of the day in quarters of an hour (H₀ / 900 rounded), a byte: the time scale × 4.
- Reading (`sub_5C2470`, only from a file, not from an instant replay): the state, the flag, H₀ and the scale are taken back;
  the lateral table of wetness redone (`sub_5C1E80`); the countdown set to 2 s if the smoothed clouds are within 0.5 or
  less of the clouds (they slide), otherwise to 0 (they jump). During the playback, `sub_5C3C80` does not do the update: the
  countdown follows the time of the replay (it goes up when the replay goes back), the time of day is H₀ + scale × time of the
  replay. Corrects the previous §15 ("the playback never writes the time"): the time of day of a file comes from its
  events (1, 4). (Note of 22 November 2026: §15 is now a pointer to the manual and no longer has these words; the
  sentence corrected was in its earlier text.)
- (1, 5) in playback (`sub_5C1BB0`, file only): names other than those of the scene become its maps and the
  materials `WCCLOUD*` take them at once (`sub_5C19F0`, `sub_5C18A0`).

### 16.4 Repairs (5, 0 and 5, 1) and deformation (1, 7) (Uncertainty 18 resolved) — H
- **The deformation exists**: each body element (list +4264 of the body object, 748 bytes each) keeps
  an ordered list of at most 20 operations (`sub_58CD40`): a hit (mode 0: key, point, vector) or a repair
  (mode 1: key = the quantity); an operation already present is not added twice (comparison of the 9 values); the
  full list loses the least important one; the vertices are redone by `sub_58A830`.
- (1, 7) is **this deformation**, not sparks alone: producer `sub_5A5250` (corrected on 23 November 2026, `spec_deformation` §5: every car, no test of the player in that branch; ~~hit of the player only~~: the car
  of the local player): the point / (2; 1.5; 3.5) and the vector of the deformation, each in three bytes / 127 (`sub_592630`),
  then the key: the time of the physics of the car (+10348, double). Reader `sub_58FB40` (live as in playback):
  each deformed element, then (if the pointer +4304 = +0x10D0 of the body is not null) a shower of sparks at the point
  (`sub_4995A0`, 20 sparks), then the dent of its place (the eight places of the HUD). **The shower never happens** (read again on
  18 November 2026, H by a search of all the bytes 0x000010D0 of the exe): this pointer is written only to zero (the
  constructor `sub_590AF0`, the reset `sub_590450` which frees it if it is not), no `lea` takes its address; it
  stays null. It is not the key `BodySparks` of the `cockpitinfo.ini` (byte +0x55 of the object read by `sub_5641F0`, sparks
  between cars, `spec_contact` 17.4).
- (5, x): producer `sub_560670` at the start of the pit service when a repair is requested: subtype 1 for the
  complete repair (level 2), 0 otherwise, **header alone, no payload**: the dispatcher reads the float it passes to
  `sub_58FDC0` in the memory of the message beyond the header (what a previous message left there: undefined). Reading
  (`sub_491C60` case 5 / 0 and 1): `sub_59B3C0` (wheels, tyres, engine put back; missing wheels put back with subtype 1),
  then `sub_58FDC0` (each element's trim to 7.5 cm, an operation of type 1 at that float's time, the eight dents brought
  back to 1 at most; corrected on 28 November 2026: the float is a time, not a quantity, `spec_deformation` §12).

### 16.5 The thumbnails of the clips (Uncertainty 16) — L
- `sub_543690(clip, target, effects)`: the camera of the clip becomes the active one (`sub_541DE0`), the time of the clip is not applied
  (`nullsub_7`), the camera manager does its pass (`sub_43C7B0`) and the scene is drawn into the target
  (`sub_497010`); the camera of the clip that contains the current time becomes the active one again (`sub_541C80`); with the effects, the
  video plugins are applied before and after (`sub_541ED0`, `sub_53F0F0`).

## Uncertainties (continued)
14. Resolved (§16.1): the fuel over the tank × 255.
15. **Meaning of `sub_4FE660`** (row under the pointer for the drop of a setup, `> 0`): taken as "a row".
16. Resolved for the rendering (§16.5).
17. Resolved (§16.2): a number of the table of sounds of the `.sfx`.
18. Resolved (§16.4): the deformation exists, its operations and the undefined quantity of the repairs.
