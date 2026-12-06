# Clean-room specification — Steward (incident severity) and the monitor's list (rFactor 1)

Source: `rFactor.exe` (working copy `flags_1112/rFactor.i64`, decompilation read for the behaviour only). The addresses `sub_XXXXXX` are landmarks. Written on 12 November 2026, completes and corrects `spec_drapeaux.md` §3.3.

---

## 1. Incident severity and full-course yellow (`sub_48A870`, threshold set by `sub_489470`)

### 1.1 Rate

Every 0.07 s of session clock (absolute gap to the last evaluation ≥ 0.07 s). At each evaluation, the local yellow zones are first all set back to "green", then each car is examined. The severity **is not accumulated over time**: each evaluation starts from zero.

### 1.2 Contribution of a car

A car with finish status 2 (retirement, DNF) does not count. For the others:

**Speed threshold `s` and weight `w`** (all speeds in **m/s**):
- on a waypoint of the main loop: `s = max(0,21·V ; V − 60)`, where V is the speed of the line's profile (the speed profile computed when the AIW is loaded, field of the car's current waypoint, in m/s); `w = 1`.
  - Remark: the note `spec_drapeaux.md` wrote "min"; the comparison keeps the larger of the two values. Below 76 m/s of profile, it is `0,21·V`.
- on a waypoint of a pit branch (branch ≠ 0):
  - car at its slot / in the garage: `s = −1`, `w = 0,05`;
  - otherwise (pit lane): `s = 0,5·Vp` (Vp = limit of the lane, `RacePitKPH` or `NormalPitKPH` ÷ 3.6), `w = 0,3`.
- In a race, green flag, during the 20 s that follow the time of the green: `s = min(s ; 4·(t − t_green) − 10)`.

**Judged speed** `v`: the car's speed projected on the direction of the current waypoint (m/s, negative in reverse).

**If `v < s`** (slow car):
- local yellow: if `LocalYellows…` is active, the track zone that holds the car (zone index = distance in the lap × number of zones per metre, minus one, wrapped) goes yellow for this evaluation;
- `r = v / max(1 ; s)`, bounded to [0; 1] (0 if `v` is negative); `b = 1 − r²`;
- car **off the road** (more than 2 m beyond the road edge of the nearest waypoint: positive latitude compared with the right road width, negative with the left width): contribution `0,1·w·b`, possible extra `0,05·w`;
- otherwise: contribution `0,3·w·b`, possible extra `0,1·b + 0,05·w`;
- the extra is added if the car is **turned over** (vertical component of its up axis < 0.5), if the **engine turns at less than 10 rad/s** (≈ 95 rpm, engine stalled or dead) or if a **wheel is missing**.

**Spin** (independent of the slowness): if the car's local speed towards the **rear** (component of the speed on the car's rear axis) exceeds **5 m/s**, `Spin…Severity × w` is added, multiplied by 0.67 if the car is off the road.

### 1.3 Triggering

- `S` = sum of the contributions of all the cars for this evaluation.
- Global threshold `T = "Safety Car Thresh" (PLR, current mode, default 1.0) × SafetyCarRoadMult` (or `SafetyCarOvalMult` on an oval; default 1). **No factor 10.**
- In a race only, with `Flag Rules` = 2: full-course yellow (state 0 → 1) if `S > T`, unless the leader is in his last lap (leader's laps ≥ race laps − 1) or the session is less than 2 s from its end.
- Consequence: with the default values, a car stopped on the track weighs 0.3 (0.45 engine stalled, wheel torn off or turned over): several are needed at once to bring out the safety car. NSCRS (road 0.6, oval 0.2, spin 0.15 / 0.30): on an oval, a single stopped car is enough.

### 1.4 "Adjust Frozen Order"

A car whose contribution exceeds `Adjust Frozen Order × T` and which is not in the queue (status ≠ 10) is moved towards the back of the frozen order. Not ported.

---

## 2. The monitor's list (`APP_Unique_SelBox_RaceGrid`, line `sub_4E3400`)

Eight columns separated by tabs, in the order of the tab stops of the `Caption2` (headers of the UI file: PLAYER, TEAM, CLASS, LAPS, TIME, GAP). The lines are sorted by place.

| Col | Content |
|---|---|
| 0 | place (`%d`) |
| 1 | driver's name |
| 2 | team (header TEAM) |
| 3 | place in the class: 1 + number of cars of the same class placed better |
| 4 | name of the class |
| 5 | laps; in a race and in qualifying: `laps/limit` (limit "--" if the session has none), laps bounded to the limit |
| 6 | **TIME** (`sub_45F810`) |
| 7 | **GAP** (`sub_4D7830`) |

In narrow display, only the columns 0, 1 and 6 are shown.

### 2.1 Column TIME

- In a race: total race time `h:mm:ss.sss` (`%d:%02d:%06.3f`) for a car that **finished** with at least one lap; otherwise `--:--.---`.
- Outside a race: best lap `m:ss.sss` (`%d:%06.3f`), `--:--.---` if there is none.
- Then:
  - **disqualified** car (status 3), any session: the localised text of **`DQ`** replaces the column;
  - **retired** car (status 2), in a race: the localised text of the **reason for retirement** replaces the column.
- Reasons for retirement (code recorded at the first damage, cleared when the team repairs it): 1 `Engine`, 2 `Gearbox`, 3 and 7 `Clutch`, 4 `Suspension`, 5 `Brakes`, 6 `Accident` (wheel torn off / hit), 8 `Electronics`, 9 `Fuel` (out of fuel; cleared if the team puts fuel back in), other or 0: **`DNF`**.
- A retired or disqualified line receives the grey icon (`FTIM14GreyOutlined.bmp`).

### 2.2 Column GAP

Default value `--:--.---`. Reference: the car **placed first** (not the previous one).
- Outside a race (except a disqualified car): gap of best lap to the leader, ` 00:00.000` if it is zero, otherwise `+mm:ss.sss` (`+%02d:%06.3f`).
- In a race:
  - finished car: gap in laps to the leader; if it is zero, gap of total time (` 00:00.000` or `+mm:ss.sss`); otherwise `+n Lap` / `+n Laps` (localised texts `Lap` / `Laps`).
  - car racing, race started: the same format on the gap to the leader on the track (laps or time); the leader himself keeps `--:--.---`.
  - **retired or disqualified car: `--:--.---`.**

### 2.3 The exact words

Texts of the executable (before localisation): `DNF`, `DQ`, `Engine`, `Gearbox`, `Clutch`, `Suspension`, `Brakes`, `Accident`, `Electronics`, `Fuel`, `Lap`, `Laps`, `--:--.---`. The same status code gives `<FinishStatus>` = `None` / `Finished Normally` / `DNF` / `DQ` in the results file.

---

## 3. Lap counted at the line (`sub_46A5C0`, lap scoring)

- Each car keeps a "sector 1 seen" indicator set back to 0 at the start of the session. Crossing the line of sector 1 sets it to 1, except during the formation phase of a race (it then sets another indicator).
- On crossing the finish line, the lap is **counted** (laps = laps + 1, lap time, end-of-race tests, addition of laps under yellow) only if the indicator is non-zero. In every case, the start time of the next lap is taken at this crossing and the indicator goes to 2.
- Consequence: a car that starts from a grid cell **before** the line does not score a lap at the first crossing (it opens lap 1); a car that starts **after** the line passes sector 1 then scores lap 1 at the line. The same at a rolling start: the first crossing after the green opens the lap.
- Standings of the finished cars: not read again in the binary; the port sorts them by laps then time of crossing under the chequered flag (port choice).
