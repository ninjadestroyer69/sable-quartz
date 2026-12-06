# Clean-room specification: formation AI behind a stopped car (standing start, states 24 and 25)

Source: `rFactor.exe` (32-bit PE), read in IDA on a working copy. This note describes a **behaviour**. The addresses `sub_XXXXXX` and the offsets `0xNNNN` (in the vehicle/AI object, stride of 24,392 bytes) are only landmarks for checking. It completes `spec_formation.md` (§3.3, §3.5, §3.6.5), `spec_drapeaux.md` (§3.4.6, §3.5) and `spec_tick.md` (§3.3), and **corrects** two points of these notes (§1 and §2.4 below).

Case studied: formation of type 1 (formation then standing start), human player on pole, head of file A, who touches nothing.

## 0. Short answers

1. **Nothing, in the AI, holds back the car behind.** The floor of 5 m/s does apply in 24 and 25. No test bears on the speed or on the alignment of the followed car. The pack is cut in 24 and 25. In state 24, the planner does not look ahead at low speed. No full-width mark is set, and the full brake serves only in the states 0 to 4.
   - The only thing that stops the AI is the **physical contact**: the collisions stay active during the formation, and only the AI's damage is cut.
   - The AI does not go round the stopped car: its line is set again at each step, its lateral offset is 0, the pack gives it no bounds and its recovery modes are cleared.
   - It **never becomes head of the queue**. Without a safety car, rank 1 keeps the head as its followed car.
2. **Yes.** There is no start condition: neither a distance to the followed car, nor a delay per rank. All the AIs leave their cell together, at the 2nd step of 40 Hz after t_F. The cap of an AI whose followed car is motionless is then the floor, that is about 4.85 m/s.
3. **The game does not treat this case separately.** The test of the lights stays the same.
   - As all the AIs leave their cell, the case "everyone aligned at t_F + 20 s" does not happen.
   - There is no maximum delay.
   - The formation ends when the player drives, when he presses SPACE (lights scheduled at once, teleport onto the cells), or, with a small field, when at most ⌊N/4⌋ badly placed cars stay motionless for 10 s.
4. **Yes, the head of file B leaves alone, at Vf**, and it reaches Vf from its first step in state 24, without a smoothing ramp.
   - It stays tied to the player, however, its row partner. It drives at Vf as long as it is at most 5·Vf + 5 m ahead of him.
   - Beyond, its aimed speed is 2·Vf + 1 − 0.2·D. It reaches the floor at D = 10·Vf − 20 m, that is **116 m then 202 m at 80 km/h**.
   - It then crawls at about 4.85 m/s until it is half a lap ahead, then takes Vf back.

---

## 1. What really happens at t_F (correction of `spec_formation` §3.2)

The switch to phase 3 (`sub_464AE0`) handles **all** the cars, player included, in two successive passes:

1. **Reset of the AI** (`sub_42D560` without a placement index). In type 1, the state becomes 25 and the aimed cell is set.
2. **Replacement** (`sub_47FA60`). A badly aligned car is teleported onto its cell. Then, **without condition**, the AI is reset entirely (`sub_4304B0`). This second pass erases the effect of the first:
   - the state goes back to **0**;
   - the aimed cell (`0x57BC`) is cleared;
   - the smoothed output of the queue law o (`0x3F04`) is **99,999.9** and not 2·Vf;
   - t_boost (`0x3E74`) is **0**: there is therefore no bonus of 2·(t_boost − t);
   - t_ok (`0x57E4`), the last instant when v/v_attendue > 0.8, is 0;
   - the expected speed `0x5AAC` is 0.

The state 25 set by the first pass is therefore transient. What follows, at the AI's step (Δt = 0.025 s), is:

| Step | What the AI does |
|---|---|
| 1 | State 0 in phase 3 (`sub_430FC0`): brake 1, throttle 0, and the state becomes **20** |
| 2 | State 20 (`sub_42C020`): the parity line is set, and the state becomes **24** (17 in type 2). The rest of the step runs with A = 500, and the car receives throttle |
| 3 and following | State 24: A follows the queue law (§2.1) |

**24 → 25** at the first crossing of the start line (event 1, `sub_4292C0`):
- the aimed cell becomes grid + `pitlanes`, with an approach distance of 40 m;
- this crossing happens in the first metres for a cell placed before the line, and only at the end of the lap for a cell placed beyond it.

Example, Barcelona_GP.AIW:
- waypoint 0 (distance 0 of the lap) is at x = 471.2 and the direction of travel goes towards decreasing x;
- cell 1 (x = 458.3) and cell 2 (x = 464.5) are **beyond** the line: P1 and P2 stay in state 24 the whole lap;
- cell 3 (x = 474.5) is 3.3 m before it: P3 switches to state 25 almost at once, if it can move forward.

## 2. Question 1: what holds back, or not, an AI behind a stopped car of its file

### 2.1 Longitudinal command in 24 and 25 (exact reminder)

At each step, the handling of the states 17, 24 and 25 sets the lateral offset `0x3EA0` to 0 and **sets directly** the parity line, 7 or 9, without a fade. It then writes **A = queue law** (`sub_423C40`). No other speed instruction is written in this state.

Law of a follower, with the followed car L and the row partner P:
- Ṽ_L = v_L + 2·a_L if a_L > 0, otherwise v_L + a_L. Here a_L = 0.2·(‖v + acceleration·1 s‖ − v). For a stopped car, **Ṽ_L = 0**.
- d is the **signed and cumulative** gap x_L − x, with x = laps × L + s (`sub_468500`). If |Δs| < 20 m, a 3D projection corrects it.
  - If it is between 0 and 50 m, it is replaced by the 3D distance between the centres.
  - **A negative gap (followed car behind) is kept as it is.**
- If Ṽ_L ≤ V, which is always the case behind a stopped car: **V₁ = Ṽ_L + 0.4·(d − (ℓ_L + 2 + 2·(V − Ṽ_L)))**. Otherwise: V₁ = Ṽ_L + 0.2·(d − (ℓ_L + 2)).
- V₂ is the same law applied to the car that P follows, with d₂ = 3D distance + 3 m when the gap along the lap (brought into ±L/2) is below 50 m, negative values included.
- c = min(V₁, V₂, 2·Vf), then **c = max(c, 5)**. This floor is unconditional: it holds in all the states and for all the cars.
- Smoothing with S = 0.005·Ṽ_L + (a_L if a_L > 0, otherwise 0.1):
  - if c > o + S: o ← o + S;
  - otherwise, if c ≤ o − 0.1: o ← c;
  - otherwise: o ← o − 0.1.
- A = o, plus 2·(t_boost − t) as long as t < t_boost. In formation, t_boost is 0 (§1).

Behind a stopped car, V₁ is at least 5 only if d ≥ ℓ_L + 14.5 + 2V, that is about 28.7 m at 4.85 m/s for ℓ_L = 4.5 m. On a grid, the cars of the same column are 16.2 m apart between centres (Barcelona). One therefore has **c = 5 from the start** and until the contact.

- At the first step, o is 99,999.9, hence o takes the value c.
- Then, with S = 0.1, o alternates between about 4.8 and 4.9 m/s, to the float rounding.
- Without the floor, the law would have a stopping point at d = ℓ_L + 2. The floor erases it.

### 2.2 Mechanisms examined and verdict

| Mechanism | In the binary | Effect behind a stopped car |
|---|---|---|
| Floor of 5 m/s of the queue law | At the end of `sub_423C40`, without a state condition | **Present in 24 and 25**: A ≥ 5 before smoothing |
| Floor of the caps `0x3E70` | 5 m/s at the start of each driving step (0.9·Vp in state 8); used by the primitives that lower A and B | None: nothing lowers A or B in 24 and 25 |
| Test "followed car motionless", zero speed, alignment | None. The law reads only Ṽ_L, d and ℓ_L. The choice of the followed car (`sub_481D70`) reads only the positions, the chain, the mark "has overtaken" and the active state | None |
| Pack (`sub_430A90`, then `sub_42D9D0` per neighbour) | States 24 and 25: the handling per neighbour is skipped entirely. States 14, 17, 21 and 22: only the anti-contact `sub_428A00` applies | **No gap following, no avoidance** in 24 and 25. In a rolling formation (17), the anti-contact exists; its gap keeping is also floored at 5 m/s |
| Planner: braking walk | The walk is **skipped if v ≤ v_seuil**, with v_seuil = max(0.9·V_min − d_hors, 0). It is 0 only if a cell is aimed at (state 25), on a pit branch or during the approach to the stall. V_min (`0x5874`) is the speed of the slowest corner | In state 24, below 0.9·V_min (typically 13 to 18 m/s), nothing of what is ahead is read. The planner returns a margin H = max(v, 10): throttle |
| Marks "slow car" of the player (§2.3) | They are set from t_F, but only the braking walk reads them | Ignored in state 24. In state 25: slowing down to less than 2 m/s, never a stop |
| Full-width mark | Only as long as t < t* (entry into the caution queue, t* = t + 2) and in state 21 beyond 1.5·Vf. t* is −1 in formation | None |
| Approach to the cell (`sub_429D50`) | It requires an aimed cell, the byte "1st split crossed in formation" (§6) and phase 3 | Concerns only **its own** cell, at the end of the lap |
| Full brake | States 0 to 4 only (`sub_430FC0`): grid, cell reached (state 1), garage | None in 24 and 25 |
| Recovery (stuck < 1 m in 4 s → reverse, slide) | It writes the line mode `0x58F0`. In 17, 24 and 25, the parity line is rewritten there at the next step | Erased. It can act for one step at most |
| Collisions | The only global deactivation (`byte_9D4B59`, field +0xE9 of the steward) comes from `PrivateQualifying`. AI damage cut in phases 1 and 3 (`spec_contact` §11.1) | **The contact is the only restraint** |

### 2.3 The marks set by a slow human car (for the record)

At each pass, for a car whose controller is **human** (`0x1FB4` = 0), the following of the waypoint (`sub_425CC0`) sets an obstacle mark if all these conditions are met:
- the car was on the track at the previous pass;
- its timing waypoint exists and is on the main loop;
- t − t_ok > 3 s, or |heading − heading of the waypoint| > 0.7 rad;
- v_e > v_proj, with v_proj the speed projected on the track's axis and v_e an expected speed which:
  - rises by 0.7·a_m·Δt per pass, a_m being the available acceleration evaluated at max(v_e, v);
  - is at least 0.8·v;
  - is at most 0.7 × the corner speed of the point.

As t_ok is 0 since t_F, a stopped player sets a mark **from the formation**. The mark has these characteristics:
- **Place**: two waypoints **before** its timing waypoint (`0x3354`). The pointer +0x194 of a waypoint designates the previous one, and +0x198 the next one (AIW links, `sub_41ACB0`). The mark is therefore set **behind** the car, and not on the next waypoint as `spec_erreurs` §3.6 writes.
- **Lateral interval**: its latitude ± max(length, width).
- **Speed**: its own, that is 0.
- **Validity**: 0.25 s, renewed at each pass.

Reading by the braking walk of any AI other than the safety car:
- if v > v_m + 1.1, the limit at the marked waypoint is max(0; v − (v − v_m − 1)²/v);
- with v_m = 0, this gives **2 − 1/v**, between 1.09 and 2 m/s, **whatever the lateral offset**, since 0 multiplied by the out-of-band factor stays 0;
- below 1.1 m/s, the limit disappears.

An AI in state 25 therefore drives at about 1.1 to 2 m/s up to the marked waypoint, then rises back towards A. This mechanism can reduce the speed of the contact depending on the geometry of the grid. It cannot stop the car.

### 2.4 Followed car: rank 1 always keeps the head (implicit correction of §3.6.5)

In `sub_481D70`, without an active safety car:
- the "rank −1" of the chain is the head itself: the chain is therefore **always intact at rank 0**;
- the head is never marked "has overtaken", since the test is made against its own position.

The head therefore stays a valid candidate for any rank k, as long as it is active: at the start, neither removed from the file nor in the garage.

The choice takes the largest valid rank. It follows that:
- **Rank 1: it follows the head whatever happens**, even if it is ahead of it. If a hit puts it in front of the player, d becomes negative, c = 5 and **A ≈ 4.85 m/s indefinitely**. It never takes the head's law, which is Vf.
- **Rank k ≥ 2**:
  - it follows rank k − 1 as long as that one is valid;
  - a follower placed more than 40 m ahead of its own followed car is marked "has overtaken", and the ranks behind it fall back on the stopped head;
  - they are then at the floor too.

### 2.5 Exact rule that results, in the order of the step (state 24, followed car stopped)

1. **Reset of the caps**: A = 500, B = 999,999 and line speed = 500.
2. **State machine**: the floor `0x3E70` is 5, then the parity line is set, the offset is 0 and A = queue law ≈ 4.8 to 4.9 m/s.
3. **Planner**: as v ≤ v_seuil and no cell is aimed at, the walk is skipped and H is max(v, 10). The first pedal pass gives full throttle. The approach to the cell is inactive.
4. **Pack**: without effect.
5. **Pedals**:
   - B = min(B, line speed) = 500;
   - the pass on A sets the throttle to hold v ≈ A.
6. **Recovery**: erased at the next step.

**Result.** The AI starts at the 2nd step and reaches about 4.85 m/s in less than 1 s.
- It **hits the rear** of the stopped car on the same line, after covering d₀ − ℓ, that is about 11.7 m at Barcelona, which takes about 2.5 to 3 s.
- It then goes on accelerating to aim at A: **it pushes**.
- If the player brakes, it stays stuck. Otherwise, it pushes him along the track.
- The following AIs of the file pile up in the same way, since they have no avoidance and are at the floor on the car in front.
- An overtaking is possible only through a physical deflection at the contact. Then, the rule of §2.4 applies.

## 3. Question 2: departure of an AI in state 24

- **No start condition.** Nothing compares the position or the speed of the followed car with a threshold. No delay depends on the rank or on the grid number; the throttle blips staggered by the grid number concern only phase 4.
- All the AIs go through 0 → 20 → 24 and receive throttle from step 2 (§1), that is 25 to 50 ms after t_F. The only difference between them is their cap A:
  - **Vf** for a head of a queue (§5);
  - **the floor, about 4.85 m/s**, for a follower whose followed car is motionless or close (d < ℓ_L + 14.5 + 2V);
  - V₁ for a follower whose followed car moves away.
- There is no waiting for a "stable file" either: the timestamp T_s + 2 s serves only the rolling green.

## 4. Question 3: the lights when the head of a file never moves

- **No special case.** In phase 3, outside a skip, `sub_484270` is evaluated at each frame. The lights are launched as soon as t ≥ t_F + 20 s and one of these conditions is met:
  - all the cars are aligned;
  - at most ⌊N/4⌋ are badly aligned, none of them has a horizontal speed > 1 m/s, and this for more than 10 s accumulated. The counter is reset to zero at each frame that fails.
- The player stopped on his cell is aligned. He blocks nothing **by himself**, but the AIs have all left their cell at t_F (§3). At t_F + 20 s:
  - the AIs of his file are piled up behind him or push him (§2.5);
  - those of the other file are driving (§5).

  The test therefore fails. The case "complete alignment, lights at t_F + 20 s" **does not exist** in the binary.
- **No maximum delay.** The decisions of phase 3 (`sub_48B200`) contain only three elements: the test of the lights, the upkeep of the files and SPACE.
  - With SPACE (steward +228), the lights are scheduled at once (`sub_4844A0`). At the switch to phase 4, every badly aligned car, player included, is teleported onto its cell.
  - In type 1, there is no automatic skip: the automatic skip holds only in fast rolling.
- **Computed consequence**, not observed in the game: if the player does not drive and does not press SPACE, the lights start only if the badly placed AIs are at most ⌊N/4⌋ and all motionless for 10 s.
  - First, file B must have finished its lap and parked, which takes half a lap at the floor then half a lap at Vf (§5), that is about 9 min at Barcelona at 80 km/h.
  - The player must also brake, so that file A stays motionless.
  - With N = 4, only P3 stays badly placed and 1 ≤ ⌊4/4⌋: the lights can start. With N = 8, 3 AIs of file A are badly placed and 3 > 2: the lights never start.

## 5. Question 4: the head of file B, player on pole of file A

- **Departure**: in state 24, at the same step as the others. It has no followed car and applies the head's law of type 1:
  - c = min(2·Vf + 0.2·(g − 10), Vf);
  - g is 50, unless it is on the main loop: **g = min(50, ŝ + 15)**, where ŝ is the gap along the lap to its row partner, the player;
  - ŝ is computed on the lap distances of the current waypoints (`0x5974`) and brought back into ±L/2 (`sub_421F10`). It is positive when the partner is ahead.
- **Hard cap**: if g < 20, B ≤ 2·Vf − 4 + 0.1·max(g, 0). As this cap is at least 2·Vf − 4, it never has an effect in type 1.
- **Smoothing**: o is 99,999.9 since t_F, hence **A = Vf from the first step in state 24**. There is **no** rise at 0.1 m/s per step: the car accelerates flat out up to Vf. Then A oscillates between Vf − 0.2 and Vf − 0.1.
- **Leash to the motionless partner.** D denotes the advance of the head of B on the player along the lap (ŝ = −D):
  - if D ≤ 5·Vf + 5: c = Vf;
  - if 5·Vf + 5 < D < 10·Vf − 20: c = 2·Vf + 1 − 0.2·D;
  - if D ≥ 10·Vf − 20: c = 5 (floor), that is A ≈ 4.85 m/s.

  At Vf = 80 km/h (22.22 m/s), the thresholds are **116.1 m** and **202.2 m**. At the start, it is about 6 m behind the player: g = min(50, 21) = 21, and c = Vf.
- **Then**: it crawls without stopping, since the gap keeps growing and the aimed speed stays at the floor.
  - When D exceeds L/2, ŝ changes sign: g = 50 and c = Vf. It finishes the lap at Vf.
  - It has crossed the 1st split during phase 3. At the line, it switches to state 25 and its cell is aimed at. The approach (§6) stops it on its cell.
  - Its followers apply V₁ on it and therefore crawl with it.

## 6. Complement: arming of the approach to the cell

The planner's approach requires three conditions:
- an aimed cell, set in state 25;
- phase 3;
- the **byte `0x3DD9`**. It is the byte +0xED of the score record, a sub-object built at `0x3CEC`.

This byte is reset to 0 at each reset of the record (`sub_46A390`). It goes to 1 in `sub_46A5C0`, in this precise case: a **race session**, in **phase 3**, when crossing the **1st split** (end of sector 1), and provided that an indicator of the record (+0x78) is at 0. In a race, this indicator is zero until the first split; outside the formation, it is this same crossing that sets it to 1.

This is what prevents a car that started before the line, and switched to state 25 in the first metres, from stopping at once: its cell is then less than 10 m behind it, and the remaining advance is below 0.5 m.

As soon as a cell is aimed at, and even before the byte goes to 1:
- v_seuil is 0: the braking walk runs at any speed;
- the walk treats the waypoint of the cell as a limit of 0 m/s. This limit acts only within braking range, that is at the end of the lap.

## 7. Differences of the port (`game\ai.c`)

| Point | Port | Binary |
|---|---|---|
| Pack in formation | `traffic_step` also runs for the cars in formation (line 4508): avoidance and overtaking possible | Cut in 24 and 25; in 17, only the anti-contact applies. **It is the source of the "overtakes the player".** |
| Recovery | `recover_step` acts in formation (line 4528): reverse, unsticking | Erased by the parity line set again at each step |
| Initialisation of the law | `fout = 2·Vf`, `fboost = t + 1` (lines 3039-3040): up to +2 m/s for 1 s | o = 99,999.9 and no bonus (§1). The first output is c in both cases; only the bonus differs |
| Arming of the cell | 24 → 25 and approach armed at the first crossing of the line (lines 3066-3069) | The approach also requires the byte "1st split crossed in formation" (§6); the walk runs at any speed as soon as the cell is aimed at |
| Walk skipped below 0.9·V_min in 24 | Not checked in `plan_speed` | To be reproduced: it is what makes the AI blind to the marks at low speed |
| Followed car of rank 1 | `form_follow` also keeps the head intact without a leader (lines 2824-2825) | Identical. If the port switches rank 1 to the head, check `ent_ok(FORM_PLAYER)` (line 2693) |

A faithful port must therefore let the AI run into the stopped player and push him, at the floor, without going round him. Preventing it would be a product choice that departs from the original. Such a rule would have to be flagged as such.

## 8. Uncertainties

- **Outcome of the contact**: depending on whether the player brakes or not, the AI stays stuck or pushes his car. This belongs to the physics and to the player's brakes, which the AI does not drive. Not observed in the game.
- **Timing waypoint `0x3354`**: it is kept by the lap module and read by the setting of the mark. Its exact meaning (point behind or in front of the car) is not established. It changes only the position of the mark, by one waypoint.
- **Start line = waypoint 0**: a deduction drawn from the AIW (distance 0 of the lap). It serves only the example of §1.
- **Exact step of the switch 24 → 25**: event 1 is assumed to be handled in the same frame.
- **Long evolution** (§4 and §5: crawl of file B, return to the cells): computed from the laws, without a test in the game.
- **Oscillation of the smoothing**: the values 4.8 and 4.9 assume that 4.9 + 0.1 does give 5 in floating point. A rounding difference shifts the oscillation by a step of 0.1.

### Binary landmarks (checking only)

- **Phase 3**:
  - switch to phase 3 `sub_464AE0`, with the pass `sub_42D560(−1)` then the pass `sub_47FA60` → `sub_4304B0`;
  - states 0 → 20 in phase 3: `sub_430FC0`;
  - 20 → 24/17 and handling of 17/24/25: `sub_42C020`;
  - event 1 (24 → 25): `sub_4292C0`.
- **Queue law and files**:
  - queue law and floor: `sub_423C40`;
  - cumulative signed gap: `sub_468500`;
  - lap gap brought back into ±L/2: `sub_421F10`;
  - chain and followed car: `sub_481D70`.
- **Planner and approach**:
  - planner: `sub_429D50` (v_seuil, walk, limit of the cell, approach, reading of the marks);
  - approach byte `0x3DD9`: written by `sub_46A5C0`, reset to 0 by `sub_46A390`, score record built by `sub_46C4F0` at `0x3CEC`.
- **Marks**:
  - setting by the human player: `sub_425CC0` → `sub_4237E0(1)`;
  - memory of the mark: `sub_4325A0`;
  - reading: `sub_432660`, floor `flt_74B4F4` = 0;
  - AIW links +0x194 (previous) and +0x198 (next): `sub_41ACB0`.
- **Pack**: handling per neighbour `sub_42D9D0`, which skips the states 24 and 25; anti-contact `sub_428A00`.
- **Lights and steward**:
  - lights: `sub_484270`;
  - decisions of phase 3: `sub_48B200`;
  - `PrivateQualifying` → +0xE9: `sub_489470`.

## 9. Complement of 21 November 2026: the cell's waypoint (copy `p2_3`) [H]

- The cell aimed at in state 25 (`0x57BC`) is the last waypoint of the AIW's branch grid number + `pitlanes`
  (`sub_41B270`): a branch of one waypoint on the cell, hung from a point of the main loop whose third pointer names it,
  and its own next. The car's wanted branch (`0x5904`) is set to it with the cell; the car's waypoint step and the
  braking walk take a third pointer whose branch is the wanted one (`sub_4215B0`). The walk's zero limit of §2.2 and §6
  is therefore met only from the main point before the cell, through that branch; a car standing on its cell (past that
  point) does not see it before its next pass.
- The cell stays aimed after the pit exit's line turns a 25 into a 6 (`sub_4292C0` event 5); only the end of the
  approach and the placement clear it.
- An AIW without these branches (Brianza_JR) gives no cell (`0x57BC` = 0): neither the walk's zero nor the approach.
  The AIW's reader is the only writer of the waypoints' branch. Detail and port: `spec_formation.md` §9; the real game
  there (recording 042: the field drives on until Space) and the port's choice `~AI Parks On Its Grid Slot`:
  `spec_formation.md` §9.7.
