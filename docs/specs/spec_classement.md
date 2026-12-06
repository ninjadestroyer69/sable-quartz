# Clean-room specification — Standings, lap distance and start (rFactor 1)

Source: `rFactor.exe`, working copy `classement/rFactor.i64` and dump `pits/all_dec.txt`, read for the behaviour only. The addresses `sub_XXXXXX` are landmarks. Written on 12 November 2026, complements `spec_safetycar.md` §3.5.2 and `spec_commissaire.md` §3.

---

## 1. The three lap distances of a car

All start from the nearest AIW waypoint W (kept as long as the car has not moved by more than 0.25 m): `wp_score` of W (distance, counter of the finish line), plus the projection of (P − `wp_pos` W) on the direction `wp_pos`(next) − `wp_pos`(previous), in 3D. The AIW sector of W (first value of `wp_score`) and the timing sector of the car (0 after the line, 1 after split 1, 2 after split 2) then make the difference.

1. **Raw distance** (`sub_595920`): the sum above, brought back into [0; L] (negative: + L, floor 0; beyond L: − L, cap L). Without the timing sector. Used for the blue flag (§5) and the exit of the safety car.
2. **Adjusted distance** (`sub_595A30`): the sum, then **+ L** if the car is in sector 2 on a waypoint of AIW sector 0, **− L** if it is in sector 0 on a waypoint of AIW sector 2. No bounds: it is continuous across the line (a car on a cell before the line, in sector 0, has s − L, negative). Used for: queue position n·L + s, frozen order of the yellow (laps × L + s), white and chequered icons (L − 100 m), local yellow zones of the steward, `mLapDist` of the plugin interface.
3. **Standings distance** (`sub_4840F0`, field of the record +15620): same cases, but **held** instead of shifted: sector 2 on an AIW waypoint 0 → **L**; sector 0 on an AIW waypoint 2 → **0**; otherwise the sum. A retired car (status 2) whose distance was kept keeps the kept value. Recomputed for all the cars at each frame, and before each sort. Used for the sort of the places (§2) and the Automap (§4).

## 2. The places (`sub_486E90`, comparators `sub_482B80`, `sub_482BC0`, `sub_482A10`)

Every **0.25 s** (at each frame during state 1 of the yellow, "Pending"), the game recomputes the standings distance of all the cars then sorts the field; the order obtained gives the places (broadcast as a message, applied by `sub_4682F0`). Between two sorts, the places do not move.

**Race, before the green** (phase < 5: grid, formation, lights): order of the **grid** (number of the cell given at the gridding, `sub_470B20`).

**Race, from the green** (phase ≥ 5, including under yellow and after the chequered flag) — for two cars A and B, in order:
1. A **disqualified** car (status 3) goes after all the others; two disqualified cars keep their previous place.
2. **More laps** ahead.
3. Same number of laps: if only one of the two has **finished** (status 1, chequered flag), it is **the other** that goes ahead; if both have finished, the one that arrived **earlier** (total time) ahead, tie → previous place.
4. Same number of laps, **0 laps**: a car whose "lap open" indicator (record +15716, §3) is 0 goes behind a car whose indicator is non-zero.
5. Greatest **timing sector** ahead.
6. Greatest **standings distance** ahead.
7. Previous place.

A **retired** car (status 2) gets no particular handling: it is classified by its laps, its sector and its kept distance. Only the disqualification sends to the back.

**Other sessions**: disqualified at the back; a car with a best lap goes ahead of a car without a time; shortest best lap ahead; tie or two without a time → previous place.

## 3. Timing sector and "lap open" indicator at the start

- The timing triggers count only in order (`sub_46C6F0`): the line only from sector 2, split 1 only from 0, split 2 only from 1. A crossing out of order is ignored entirely.
- "Lap open" indicator (+15716): 0 at the start of a race, 1 in the other sessions (`sub_46A390`). In a race, split 1 sets it to 1 if it is 0 (except during the formation, phase 3, which raises another indicator); the line sets it to 2 (except in phase 3). The line counts a lap only if it is non-zero.
- Sector at the start of a race (`sub_46A390`): 2 for a standing start without formation (type 0, without reconnaissance laps); 0 otherwise.
- **Standing start** (types 0 and 1): when the sequence of the lights is programmed (`sub_4844A0` → message → `sub_484560`, entry into phase 4), **all** the cars get: start of the lap = time of the green, **sector 0**, **indicator 2**. Consequences:
  - a car on a cell **before the line** has an adjusted distance s − L (negative) and a standings distance **0**; its crossing of the line from the cell is ignored (sector 0, the line requires sector 2); it scores lap 1 at the next crossing;
  - in the standings (§2, rules 5 to 7), all the cars still before the line are tied (sector 0, distance 0) and keep their previous place, so the **order of the grid**, until they cross the line; a car on a cell after the line has its real distance and goes ahead of them;
  - the indicator is 2 for everybody: rule 4 does not apply.
- **Rolling start** (type 2): nothing is reset at the green; the sectors come from the triggers of the formation and the indicator is 0 until the first crossing of the line after the green. Rule 4 therefore puts ahead of the cars that crossed the line (sector 0) those that have not yet crossed it (sector 2, greater).

## 4. Automap (`sub_4B9E70`)

Position of a car = standings distance / L, bounded to [0; 1]. With the adjusted distance bounded to [0; 1], the result is the same (s − L negative → 0; s + L → 1). A car on a cell before the line is therefore at the start of the bar. The safety car is on it (glyph 91, colour 0x909090); a retired car stays on it only 5 s.

## 5. Blue flag of the player (`sub_46B7D0`)

Gap taken on the **raw** distances (§1.1): that of the other, minus L if it exceeds mine; gap = mine (minus a length linked to the car, not identified) − its, under 100 m (105 if shown). In a race, the other must be **better placed** than me, and not "laps ≤ mine and same timing sector" (a car on the same lap in the same sector does not raise the blue; a car on the same lap in another sector, just behind me, is one lap ahead in distance).

## 6. Gaps (`sub_4B8A60`)

Gap between two cars: same number of laps → time gap (interpolation of a reference time per waypoint, `sub_595B50`, adjusted by ± the lap time with the sector); otherwise in laps. A car at **0 laps with the indicator at 0** counts as **−1 lap**.

## 7. Uncertainties

- The exact moment when the distance of a retirement is kept (+15616) was not found: it is −FLT_MAX at the reset and a real value later; "at the moment of the retirement" is assumed.
- The global tested with the start type in `sub_46A390` (`dword_9D4B78`) is not identified (probably the reconnaissance laps).
- The length subtracted in the gap of the blue flag (fields +2856 / +2844 of the car) is not identified.

## 8. Gaps of the HUD, from the exe (16 November 2026)

§6 is detailed in `spec_hud.md` §14.6: reference time of the AIW per waypoint (+0xD8) and reference lap (+0x1B8) with `Realtime Splits`; recorded crossings of each lap (start, splits 1 and 2) without it. The gap shown at the monitor (column GAP) is not that one.