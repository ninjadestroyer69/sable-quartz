# Clean-room specification: queue rules applied to the player, red flag, "Adjust Frozen Order" (rFactor 1.255)

Source: `rFactor.exe` 1.255, private copy `p2_3b/rf.i64`, read for the behaviour only. The `sub_XXXXXX`, `dword_XXXXXX` and displacements `+0xNNN` are landmarks for checking, not a code plan. Written on 15 November 2026. Completes `spec_drapeaux.md` (§3.2, §3.8), `spec_commissaire.md` (§1.4), `spec_safetycar.md` (§3.5) and `spec_formation.md` without repeating them.

Certainty of each point: **[H]** read directly and cross-checked, **[M]** read but a part is deduced, **[B]** deduction or partial reading.

---

## 0. What to remember

1. **A single function judges the player in the queue** (`sub_468690`). It runs at 40 Hz during the rolling formation, the full-course yellow (states 2 to 7) and between the rolling green and the line. It is also called once, as a **judgement**, at four moments: at the rolling green, at the restart, at the chequered flag and at the entry of the pit lane. It concerns only the **local human player**. The AI is never judged nor penalised by it. [H]
2. **All the rules are measured against "the car to follow"** of the player (the previous one in his file, or the safety car for the head). Nothing compares the player with the other cars, except the "slow car" exemption of the pass before the line. [H]
3. **Consequences**: stop-and-go of 10 s (too slow in formation, forbidden passes, laps made up), drive-through of 0 s (accelerating too early), back to the end of the queue (without a penalty), disqualification (laps made up several times). "Lapped Field Under Yellow" also removes the laps gained. [H]
4. **The red flag (yellow state 7, phase 7) is dead code in 1.255.** The code can show it ("Red Flag Detected", red flag, pits closed), but no rule, no administration command and no server message sets it, and nothing allows leaving it. [H]
5. **"Entering / Exiting Pits Under Red" do not speak of the red flag**: they judge the **red light of the pit entry or exit**. The entry light is never red in single player. The exit light is red at the start of the race: leaving through it disqualifies the player **and the AI**. [H]
6. **"Adjust Frozen Order"** acts only if the frozen order exists (`FreezeOrder` of the RFM, between state 1 and the opening of the pits). A car out of the queue whose incident severity exceeds `Adjust Frozen Order × T` goes down in the frozen order by as many places as there are cars that passed it. The port has neither the frozen order nor this option. [H, edge details M/B]
7. **The port has almost none of this.** It has only a rule of passing before the line, different from the game (any car instead of the car to follow, drive-through instead of a 10 s stop-and-go), and a simplified "Stay behind" message. §6 tabulates the differences and §7 gives the porting plan.

---

## 1. Notations and fields

### 1.1 Notations

- t: clock of the session. dt: step of the call, 0.025 s at 40 Hz, 0 for a judgement.
- Vf = `FormationSpeedKPH` / 3.6 (`flt_9D4B70`, read by the queue law and by the safety car) [H]: the km/h times 0.2777777777777778 in double, stored as a float (`sub_489470`, as Vp: `spec_commandes.md` §23.4). L = length of the AIW lap (`flt_74B64C`) [H].
- s(X): **adjusted distance** of X (`sub_595A30`, `spec_safetycar.md` §3.5.2). r(X): **raw distance** (`sub_595920`, `spec_classement.md` §1.1). For the safety car, s is computed with its own sector (`sub_5B2A20`).
- J: the player. F: **his car to follow**, that is the "followed" value of his queue entry (`sub_4822F0`, queue +0x348 first, then +4). F is −2 for the head of the queue. In that case, if the safety car is active, F is the safety car.
- n(X): **queue counter** (record +0x10C, vehicle +0x3DF8, `spec_safetycar.md` §3.5.1). That of the safety car does not move during the yellow and is 0. Δn = n(J) − n(F).
- **Position of F seen from J**, written ŝ_F. Take e = s(F) − s(J) brought back into [−L/2, L/2]. If |e| < 20 m and J has a timing point, ŝ_F = s(F) − e + p, with p the projection of (position of F − position of J) on the direction of that point (+0xF0). Otherwise ŝ_F = s(F). [H]
- **J ahead of F**: Δn > 0, or Δn = 0 and ŝ_F < s(J). **J behind F**: Δn < 0, or Δn = 0 and ŝ_F ≥ s(J). The comparison is made from one centre to the other, without tolerance. [H]
- **G, "green given, line not passed yet"**: yellow state = 6, or (phase 5 and status of J equal to 9 or 10). [H]
- **Mode** m (2nd argument of `sub_468690`): 0 continuous watch, 1 green, 2 chequered flag, 3 pit entry. [H]

### 1.2 Score record (object at +0x3CEC in the vehicle, invented names)

| Index (word) | Record | Vehicle | Name | Role |
|---|---|---|---|---|
| 0 | +0x00 | — | `vehicle` | pointer to the car |
| 1 | +0x04 | +0x3CF0 | `id` | slot (0 to 103) |
| 2 | +0x08 | +0x3CF4 | `status` | 3 grid, 5 racing, 9 green given before the line, 10 in the queue |
| 3 | +0x0C | +0x3CF8 | `laps` | official laps |
| 4 | +0x10 | +0x3CFC | `sector` | timing sector |
| 13 | +0x34 | +0x3D20 | `place` | |
| 14 | +0x38 | +0x3D24 | `finish` | 0 racing, 1 finished, 2 retired, 3 disqualified |
| 16 | +0x40 | +0x3D2C | `lane_passes` | +1 at each exit from the pit lane |
| 17 | +0x44 | +0x3D30 | `n_penalties` | |
| 18… | +0x48… | +0x3D34… | `penalties[]` | 8 bytes per penalty: type; laps left to serve it (16 bits); seconds (16 bits) |
| 30 | +0x78 | +0x3D64 | `lap_open` | `spec_classement.md` §3 |
| 56 | +0xE0 | | `lane_excess` | accumulated speeding in the lane |
| 67 | +0x10C | +0x3DF8 | `queue_counter` | n |
| byte | +0x110 | +0x3DFC | `already_judged` | a judgement (m ≠ 0) has already taken place since the entry into the queue |
| byte | +0x111 | +0x3DFD | `followable` | the others may take J as the car to follow (§3.8) |
| 69 | +0x114 | | `t_head` | timer of the head of the queue without a safety car |
| 70 | +0x118 | | `t_slow` | "too slow" timer |
| 71 | +0x11C | | `gap_ref` | reference gap g₀ |
| 72 | +0x120 | | `gap_prev` | gap at the previous step |
| 73 | +0x124 | | `t_reminder` | instant of the last "Stay Behind" reminder |
| 74 | +0x128 | | `followed` | F remembered |
| 75 | +0x12C | | `t_followed` | instant when F changed |
| 76 | +0x130 | | `announced` | last F announced by "Stay Behind" |
| 77 | +0x134 | | `t_pass` | instant of the last pass judgement (penalty or allowed pass) |

Initial values [H]:
- **Reset of the session** (`sub_46A390`): timers and gaps at 0, `queue_counter` at 0, `already_judged` at 0, `followable` at 1, `followed` = 2³¹ − 1, `t_reminder`, `t_followed` and `t_pass` at −∞, `announced` at −2. The status is 3 in a race, 5 elsewhere.
- **Entry into the queue** (`sub_468350`, status → 10): the same values, except `announced` = −99. The queue counter is unchanged. AI event 7 is sent.

### 1.3 Globals

| Landmark | Meaning |
|---|---|
| `dword_9C8150` | session phase (0 to 8; 7 = session stopped) |
| `dword_9D4C54` (steward `0x9D4A70` +0x1E4) | yellow state (0 to 7) |
| `byte_B21C94` (+0x14 = `flt_B21CA8`) | safety car active; time of its last outing |
| `byte_9D4B56` | ≠ 0: road course; 0: oval |
| `dword_7536D4` | current `Flag Rules` (0, 1, 2) |
| `dword_9D4B3C` | type of start (2 = rolling) |
| `dword_9D4B20` | number of laps of the race |
| `flt_7536B0` | `Adjust Frozen Order` |
| steward +0x1D8 | severity threshold T = `Safety Car Thresh` × `SafetyCar…Mult` |
| steward +0xEB, +0x1F3 | frozen order requested (`FreezeOrder`), pits closed (`ClosePits`) |
| steward +0x1F8 / +0x1FC | number of entries / entries (id, double position) of the frozen order |
| steward +0x180 / +0x190 / +0x1A0 | start lights / pit entry light / pit exit light (§3.13) |

---

## 2. Triggering

| Moment | Condition | Mode | Landmark |
|---|---|---|---|
| The player's steward, at 40 Hz (dt = 0.025) | §2.1 | 0 | end of `sub_46B7D0` |
| Green of the rolling start | All the cars have just received status 9; the phase is still 3 | 1 | `sub_488900`, phase 3 |
| Restart (entry into state 6) | During the call, the phase is still 6 and the state 5 | 1 | `sub_488180` |
| Chequered flag (the car finishes) | Player at status 10, not disqualified; call made before the finish status goes to 1 | 2 | `sub_46A350` |
| Entry into the pit lane | Player at status 10, first entry | 3 | `sub_560290` |

The four judgements aim at the **local player**, whoever his driver is. But if the car is driven by the AI, the function stops after the preamble (§3.1). The 40 Hz call takes place only if the player's car is driven by a human (`spec_drapeaux.md` §0.1). [H]

At the judgement moments, G is always false: at the rolling green, the phase is still 3; at the restart, the yellow state is still 5 and the phase 6. Exception: a pit entry or a chequered flag that fall between the restart and the line see G true. It is then the rule of §3.6 that applies. [H]

### 2.1 Conditions of the 40 Hz call [H]

1. **Under yellow**: `Flag Rules` ≥ 2 and the common test `sub_469EA0(2)` succeeds. This test requires a finish status other than 1 (finished) and 3, the game in session and a phase equal to 3, 5, 6 or 8. The yellow state must also be **between 2 and 7**, J must be at **status 10** and he must be **in a file**.
2. **Otherwise**, with `Flag Rules` ≥ 1:
   - in **phase 3 with a rolling start** (formation behind the safety car);
   - or in phase 5, 6 or 7, with **0 laps** and **status 9** (between the rolling green and the first crossing of the line).
3. In all the other cases, nothing.

Consequences:
- no check in state 1 (yellow pending);
- no queue check in phase 7;
- with `Flag Rules` = 1, only the rolling formation and the first rolling lap are watched (in any case, the full-course yellow needs `Flag Rules` = 2).

## 3. Behaviour of `sub_468690`

The order below is that of the function.

### 3.1 Preamble [H]

1. The four warnings are **removed** from the screen:
   - "Warning: Driving Too Slow", by prefix, which also removes the variant with "(-x.x Laps)";
   - "Warning: Driving Too Slow Under Yellow", "Warning: Accelerating Too Early" and "Warning: You Are Ahead Of The Car You Should Be Following", by exact text.

   A warning is therefore visible only as long as its condition shows it again at each call. It disappears at the first step where the condition ends.
2. `followable` is remembered then set to 1. `t_slow` is read then set to 0: it survives from one step to the next only if §3.4, point 4, rewrites it.
3. **Immediate exits**:
   - if J is in the pit lane and the phase is ≥ 5, or if the session is not a race, or if his finish status is not 0: J is **removed from his file**, `t_head` = 0, end. This holds also for a car of the player driven by the AI. A car driven by the AI that does not meet this condition also leaves, without doing anything.
   - if J is in the pit lane before the green: `t_head` = 0, end.
4. F is read. If it differs from `followed`, then `followed` = F and `t_followed` = t.

### 3.2 Choice of the branch [H]

- **F = −2 (head of the queue) and safety car inactive**: §3.3.
- **Otherwise**, F is the followed car or the safety car. (In multiplayer only, if the data of F are more than 0.8 s old, the call stops there.)
  - If **Δn > 2**, or **Δn = 2 and ŝ_F < s(J)**: §3.7 (disqualification).
  - Otherwise, J behind F: §3.4; J ahead of F: §3.5 if G is false, §3.6 if G is true.

### 3.3 Head of the queue without a safety car

**Judgement (m ≠ 0)**: if n(J) > 0, penalty "**Lapped Field Under Yellow**": stop-and-go of 10 s with **n(J) laps removed** (§3.10). `t_head` = 0. [H]

**Watch (m = 0)**: let v be the norm of J's 3D speed.

1. If **v ≥ 0.3·Vf** (or if the phase is < 3):
   - **v ≤ 2·Vf**: the acceleration warning is removed and `t_head` = 0. [H]
   - **v > 2·Vf**, G false and yellow state other than 1 and 2: the **overall head** H is looked for, that is the head of the queue +0x348, or of the queue +4 if the first one is empty.
     - J is concerned if J = H, or if H exists and r(H) − r(J), brought back into [−L/2, L/2], is **less than 1 m**. In other words, J is less than a metre behind the overall head, level with it or ahead.
     - In that case: warning "**Warning: Accelerating Too Early**" (level 3), then `t_head` += dt.
     - If `t_head` > **5 s**, or if `t_head` > **1.5 s** with v > **2.5·Vf**: `t_head` = **−5** and penalty **drive-through "Accelerated Too Early", 0 s**. So 10 s (6.5 s beyond 2.5·Vf) are then needed before another penalty. [H]
     - If J is not concerned, or if one of the conditions is missing, nothing happens and `t_head` keeps its value. [H]
2. If **v < 0.3·Vf** and the phase is ≥ 3:
   - warning "**Warning: Driving Too Slow Under Yellow**" and `t_head` += dt;
   - beyond **5 s**: `t_head` = 0. If J is **not the last of his file**, message "**Driving Too Slow: Moved To End Of Line**" and **back to the end of the queue** (§3.10).
   - The last of his file suffers nothing else: the warning goes on and the timer restarts from 0. [H]

In practice, this case covers three situations:
- the head in a rolling formation, once the safety car has come in;
- the head of the queue before the safety car comes out (states 3 and 4 for the acceleration; state 2 is excluded);
- the head in state 5, after the safety car has come in.

Up to 2·Vf, J can follow the AI's queue law, which aims at 2·Vf (`spec_formation.md` §3.5).

### 3.4 Behind the car to follow: "too slow" [H]

Nothing if m ≠ 0 or if G is true.

Let d = ŝ_F − s(J), brought back into [0, L]: L is added if the gap is negative, L is subtracted if it exceeds L. **The queue counter does not enter d.**

1. **d ≤ 50 m**: nothing. `gap_prev` = d.
2. **d > 50 m**: "Stay Behind" reminder (§3.9, at most every 15 s).
3. Nothing more if one of these conditions is true: d ≤ **75 m**; |speed of F| ≥ **Vf + 15 m/s**; F changed **3 s** ago at most; F is the safety car, out **10 s** ago at most. In that case `gap_prev` = d and `t_slow` stays at 0.
4. **Otherwise**, the timer advances:
   - if the old value of `t_slow` was 0, then `gap_ref` g₀ = d;
   - `t_slow` = old value + dt. It therefore measures the **continuous** time spent in the conditions of this point.
   - **`t_slow` > 0.5 s and d > g₀**: warning "**Warning: Driving Too Slow**". Compute x = (accumulated gap of `sub_468500`, that is ŝ_F − s(J) − L·Δn) / max(L, 1). If x > 0.5, the text receives the suffix "(-x.x Laps)" (`" (-%.1f %s)"`, with "Laps" translated).
   - **`t_slow` > 9.5 s**:
     - **d < g₀** (J gets closer): g₀ = d and `t_slow` = 0, the timer restarts;
     - **J last of his file**: if the **phase is ≤ 3** (rolling formation only), if J has **no penalty pending** and if **d > L/2**, penalty **stop-and-go 10 s "Driving Too Slow"** and `t_slow` = −5. Otherwise nothing: the timer goes on;
     - **J not last**: message "**Driving Too Slow: Moved To End Of Line**", back to the end of the queue, `t_slow` = 0.
   - Then `followable` takes back its value from before the call. It goes to **0** if d > 100 m, d > g₀, d > `gap_prev` and `t_slow` > 4.5 s: J has been dropping back for more than 4.5 s.
   - `gap_prev` = d.

Under the yellow (phase 6), the "too slow" therefore never gives a penalty. It only sends the car back to the end of the queue.

### 3.5 Ahead of the car to follow, without a green: warning and judgements [H]

1. `followable` takes back its value from before the call. It goes to **0** in two cases:
   - Δn > 0;
   - J is ahead of a second landmark R. R is r(F₂) + 5 m if F₂, the car that F follows, exists; r(safety car) + 5 m if F has no car to follow and the safety car is active; ŝ_F + 15 m otherwise (F is the safety car, or there is no safety car). R is brought back into s(J) ± L/2, and the condition is R < s(J).
2. **m = 0, or `already_judged` already set**: "Stay Behind" reminder (§3.9) and warning "**Warning: You Are Ahead Of The Car You Should Be Following**", shown again at each step as long as J is ahead.
3. **Judgement (m ≠ 0) with `already_judged` at 0**: `already_judged` = 1, then:
   - **Δn ≤ 0**:
     - m = 1: "**Illegally Passed Before Green**";
     - m = 2: "**Illegally Passed Before Finish**";
     - m = 3, only if ŝ_F + **15 m** < s(J): "**Illegally Passed Before Pit Entrance**";
     - each is a **stop-and-go of 10 s**, subject to the 100 s rule (§3.10);
   - **Δn > 0**: "**Lapped Field Under Yellow**", stop-and-go of 10 s with **Δn laps removed**, without the 100 s rule.

`already_judged` is set back to 0 only at the entry into the queue and at the reset of the session. There is therefore only one judgement per passage through the queue: the following judgements only show the warning. [H]

### 3.6 Ahead of the car to follow, green given before the line: "PassingBeforeLine" [H]

This rule applies at 40 Hz as long as G is true and J is ahead of F. It also covers the case Δn > 0 that does not come under §3.7. The work is done in the frame of the **timing point of J** (+0x3354):
- p₀ = `wp_pos` of the point, n̂ = `wp_perp`, û = direction of the point (+0xF0);
- λ_F = (P_F − p₀)·n̂ and λ_J = (P_J − p₀)·n̂;
- μ_F = (P_F − p₀)·û and μ_J = (P_J − p₀)·û.

1. **Window**: −w_g < λ_F < w_d, where w_g and w_d are the first two values of `wp_width` of the point (left road, right road, +0x58 and +0x5C), and |μ_F − μ_J| < **30 m**. Outside the window, nothing.
2. **"Slow car" exemption**: the mean of the speeds of the other cars projected on û is computed, weighted by 1 / max(1 m, 3D distance to J). All the cars of the session list count, except F and J. If the sum of the weights is not zero and the speed of F projected on û is **≤ 0.75 ×** this mean, nothing: passing a slow car is allowed.
3. **Rule**: `PassingBeforeLineRoad` on a road course, `PassingBeforeLineOval` on an oval. The value comes from the series rules read by the steward (`sub_484650`). It is 0 if the key is absent.
   - 0, and any value outside 1 to 3: forbidden;
   - 1: allowed if λ_J > λ_F (J to the right of F, positive side of `wp_perp`) [side: M];
   - 2: allowed if λ_J < λ_F (J to the left);
   - 3: always allowed.
4. **Forbidden**: stop-and-go of 10 s "**Illegally Passed Before Start/Finish**", under the 100 s rule. **Allowed**: `t_pass` = t. An allowed pass therefore blocks for 100 s any passing penalty, including those of §3.5.

### 3.7 "Lapped Field Multiple Times" [H]

At any call, whatever the mode: if Δn > 2, or if Δn = 2 with ŝ_F < s(J), J is **disqualified** for "Lapped Field Multiple Times" (§3.10).

### 3.8 The indicator `followable` and the chain of the files

- It is 1 by default: at the reset, at the entry into the queue and for any car driven by the AI (`sub_59F670`). Only §3.4 point 4 and §3.5 point 1 set it to 0, and only for the player. It goes back to 1 as soon as a step goes through an early exit: J gets closer than 75 m, or J is no longer ahead. [H]
- The choice of the cars to follow (`sub_481D70`, every second, `spec_formation.md` §3.3) **accepts as a car to follow only a car whose `followable` is 1**, in addition to the conditions already known. The car behind a player out of place (too far ahead or dropping back) therefore follows the one ahead: the player leaves the chain. [H for the test; M for the effect on the pack]

### 3.9 The "Stay Behind" message (`sub_467F50`) [H]

- **Announcement at the change**: every second, the upkeep of the files (`sub_486690` → `sub_482490`) calls the announcement if J is in a file. It is made only if F differs from `announced`.
- **Forced reminder** (`sub_4683F0`): at most once every **15 s** (`t_reminder`), from §3.4 (d > 50 m) and §3.5.
- **Display**: only if the leader still has laps to do (race laps − leader's laps > 0), if the phase is not 8, and if F is a car or the safety car is active. `announced` = F is remembered even without a display.
- **Text**:
  - prefix "**Formation Lap:**" in phase ≤ 3, "**Caution Lap:**" beyond;
  - then "**Stay Behind**" followed by the name of F's driver, or "**Stay Behind The Safety Car**";
  - if the queue +4 is **not empty** (formation, or double file after the split), a suffix: "(In Right Line)" on a road course or "(In Outside Line)" on an oval for a car of the queue +0x348; "(In Left Line)" or "(In Inside Line)" otherwise. In a single file of yellow, there is no suffix.
  - The old "Stay Behind…" are removed first. The message is of **level 2**; the other messages of this note are of level 3.
  - Read again on 27 November 2026 (the messages' language): once the leader has laps to do, the messages holding "Stay Behind" and then those holding "Stay Behind The Safety Car" (each through the dictionary) are taken out by substring **before** the checks of the phase and of F, so also when nothing is shown after; each piece of the text goes through the dictionary (the lap's word and "Stay Behind" are used as the formats of their `sprintf`), and the composed text is looked up whole once more before it is posted (`004681E5`).
- **Consequence of the initial values**: in a rolling formation, the head of the queue (F = −2) **is not announced** at the start, since `announced` is already −2. It is announced only by a reminder. Under yellow, `announced` = −99 at the entry into the queue, but if the safety car has not come out yet, −2 is remembered without a display. The safety car coming out is therefore not announced either, except by a reminder. [H]

### 3.10 Consequences

**Penalty** (`sub_4673F0`, arguments: reason, type, seconds, laps removed) [H]:
- Nothing if the driver's finish status is not 0.
- For a human, message of level 3 "<prefix> <reason>":
  - type 0: "**Stop/Go Penalty:**";
  - type 1: "**Drive-Thru Penalty:**";
  - type 2: "**Longest Line Penalty:**".
- The penalty event carries the type, the seconds on 6 bits and, if there are any, the laps removed. On reception (`sub_467600`), the **laps are subtracted from the official laps**. The penalty is then added with `LapsToServePenalty` laps to serve it (3 by default), or merged with `AdditivePenalties` or from 6 penalties on (`spec_drapeaux.md` §3.8).
- "Lapped Field Under Yellow" also shows "**1 Lap Also Deducted**" or "**%d Laps Also Deducted**".

| Reason (text of the exe) | Type | Seconds | Laps removed | 100 s rule |
|---|---|---|---|---|
| Accelerated Too Early | 1 drive-through | 0 | 0 | no |
| Driving Too Slow | 0 stop-and-go | 10 | 0 | no |
| Illegally Passed Before Green / Before Finish / Before Pit Entrance / Before Start/Finish | 0 | 10 | 0 | **yes** |
| Lapped Field Under Yellow | 0 | 10 | Δn, or n(J) for the head | no |

**100 s rule** (`sub_4684C0`): the penalty is given only if |t − `t_pass`| > 100 s, then `t_pass` = t. [H]

**Disqualification** (`sub_467D60`) [H]:
- finish status = 3, unless it already is;
- for a human, message "**Disqualified:** <reason> (-<N> **credits**)";
- car removed from its file, network event.

N is the amount removed from the account, that is 2 % of max(a sum, 5,000). The sum is not identified [B].

**Back to the end of the queue** (`sub_484F80`, player only): the car is removed from its file then inserted again with a position key +∞, so last. [H]
- In single file, it goes to the end of the queue +0x348.
- In double file, the ordinary insertion rule applies: a car that carries a "longest line" penalty is put last and one of these penalties is served; otherwise, sorted insertion, so last [M].
- If a frozen order still exists (§3.14), the queue is then rebuilt in that order [M].
- Status 10 is kept.

**"Longest line" penalty (type 2)**, for the record [M]:
- at the change from state 4 to 5, the cars that carry one are put back at the end of the longest file (`sub_4851E0`, `spec_safetycar.md` §3.2.3);
- in state 0, **all the remaining type 2 penalties are served** (`sub_488180`, state 0).

### 3.11 Messages of the yellow cycle (`sub_488180`, called at each change of state) [H]

Each change is logged ("Yellow flag state %d->%d"). All the messages are of level 3.

| State | Message (text of the exe) | Comment | Condition / effects useful to the player |
|---|---|---|---|
| 0 | "Green Flag!" | `GreenFlag` | Message only if the phase is not already 5. All the cars go back to the "racing" status; the "longest line" penalties are served; the phase goes to 5 |
| 1 | "Full-Course Yellow Pending (Track Order Frozen): Pits Closed", "Full-Course Yellow Pending: Pits Closed", "Full-Course Yellow Pending (Track Order Frozen)", "Full-Course Yellow Pending" | `PendingFrozenClosed`, `PendingClosed`, `PendingFrozen`, `Pending` | According to `FreezeOrder` and `ClosePits`. Queue counters at 0, files emptied, frozen order built (§3.14). With `ClosePits`, all the AIs cancel their pit request. Phase 6 |
| 2 | "Full-Course Yellow: Pits Closed" or "Full-Course Yellow" | `CautionClosed`, `Caution` | According to `ClosePits`. Phase 6 |
| 3 | "Pits Open To Lead Lap Vehicles" | `PitsOpenLead` | Only with `ClosePits` |
| 4 | "Pits Open" | `PitsOpen` | Only with `ClosePits` |
| 5 | "Full-Course Yellow: Green Flag Next Time Around (Double File Restart)" or "Full-Course Yellow: Green Flag Next Time Around" | `CautionEndDouble`, `CautionEnd` | The safety car is called back. Message only if **no car** has reached race laps − 1 |
| 6 | "Green Flag!" | `GreenFlag` | "Cannot Wave Green Yet" is removed; judgement m = 1 of the player; phase 5 |
| 7 | "Red Flag Detected" | — | Phase 7 (§3.12) |

When the pits are closed, the entry into the lane gives "**Warning: Entered Closed Pitlane (Cannot Make Pitstop)**" (prefix "Warning:" of `sub_467320`) [H].

### 3.12 Red flag (state 7, phase 7)

**What the code can do if state 7 comes** [H]:
- `sub_488180(7)` shows "Red Flag Detected" and sets the **phase to 7**.
- The steward's track flag (`sub_487D30`) turns **red** in phase 7 or in state 7. It is green in states 0 and 6, yellow in states 1 to 5.
- With `ClosePits`, the pits are **closed** in state 7, as in 1 and 2 (`sub_55E1C0`).
- The cars that cross the line in state 7 **enter the queue** (status 10, `spec_safetycar.md` §3.5.1).
- **AI**: at the reset of the change of phase, phase 7 gives mode 6, free racing, like phases 5 and 8 (`sub_427E40`). Nothing slows it down or stops it.
- **Player**: the 40 Hz watch requires a phase equal to 3, 5, 6 or 8. In phase 7, there is **no queue check**, except the window of the first rolling lap (status 9, 0 laps).
- **Clock**: outside a race, the end of the session is pushed back by the duration of each frame, which freezes the clock. In a race, phase 7 is handled like phases 5 and 6 (lights out 10 s after the green, "Time Remaining"), without freezing.

**Who sets it**: nobody, in single player as on the network. [H]
- The yellow state is written only by `sub_488180`, by the constructor and by the reload of the session (which set 0).
- `sub_488180` has only two callers. The first is `sub_48A340`, which applies and broadcasts the state; it is called only by the yellow machine `sub_48A3B0`, with the values 0 to 6 only. The second is the network handler `sub_491C60`, on a client, which applies the state sent by the server in phases 5 to 7. The server sends only what `sub_48A340` produces.
- Phase 7 is set only by `sub_488180(7)`.
- The administration commands (`sub_52DD70`) contain nothing for the red flag:
  - "/throwyellow" goes to state 1 if `Flag Rules` = 2, and takes a number of laps of yellow if it is greater than 1;
  - "/clearyellow" brings the number of laps of yellow back to 2.
- The public documentation of rFactor's plugins moreover calls this state "unused". The conclusion does not depend on it.

**Exit**: none. The yellow machine has no case 7, and the incident steward does not touch it. Only a reload of the session would set the state back to 0. [H]

**For the port**: nothing to do. If needed, the correspondence "state 7 → red flag" can be kept in the display.

### 3.13 Entry into and exit from the pit lane (`sub_560290`, `sub_560490`)

"Under Red" designates the **light of the pit lane**, not the red flag. [H]
- The steward has three lights, loaded from the track objects: start (+0x180, `STARTLIGHT` / `STARTGLOW`), **pit entry** (+0x190, `PITLIGHTIN` / `PITGLOWIN`) and **pit exit** (+0x1A0, `PITLIGHTOUT` / `PITGLOWOUT`). The value 2 means red.
- **Value of a light** (`sub_487B50`, read again on 16 November 2026, copy `p2_3b`): it is also the image set on the instances of the light and of its glow; 0 off (instances hidden), 1 image 1, 2 image 2. Only the value 2 closes: the sanctions and Autopit look only at "is 2". [H]
- **Entry light** (+0x190, `dword_9D4C00`): 1 at the restart of the session (`sub_489470`, "Steward::Restart"). In single player, nothing else writes it: only the copies of the network (`sub_469940`, `sub_488100`) and of the replay playback (`sub_44ACA0`, `sub_4517E0`) change it. "Entering Pits Under Red" **never** happens **in single player**. [H]
- **Exit light** (+0x1A0, `dword_9D4C10`). In single player, two writers: the restart `sub_489470` and the phase machine `sub_488900`, at each frame. [H]
  - Restart: test day (type 0) open (0), the session goes at once to phase 5; practice, qualifying, warm-up (types 1 to 6) red, phase 0, start planned 30 s later; race red, with or without reconnaissance.
  - Outside a race (types 1 to 6): it goes to 0 at the change from phase 0 to phase 5 (start time reached); it goes back to red at the change to phase 8 (end time reached) and stays so until the restart.
  - Race, phase 0: with the reconnaissance (`dword_7531F4`), the phase goes to 1 and the light to 0; in phase 1, when the closing delay has run out (`dword_75314C` s after the start of the phase; message "Time until pit closes:"), it goes back to red. Without reconnaissance, it stays red.
  - Race, phases 5 to 7, as long as it is red: it goes to 0 as soon as **all** the cars of the list are in the pit lane (byte +0x27A8 of the vehicle); otherwise, once 2.5 + 0.4·N s have passed since the time of the green (steward +0xB4; N = `Value`, all the cars of the list, player included), as soon as **one** car has at least one official lap (+0x3CF8), or has its lap field +0x3D64 non-zero with a timing sector (+0x3CFC) non-zero. Example: 20 cars, 10.5 s after the green, at the first crossing of `XSECTOR1` by a car. [M] on the meaning of +0x3D64 (field +0x78 of the record, that of "Lap Will Not Count").
  - In a race, it is never set back to red: neither under yellow (phase 6), nor at the chequered flag (the race's phase 8 touches only the start lights).
  - At each frame, all sessions, when it is not red: 0, or flashing 1/0 (image 1 during the second half of each second) if the steward's byte +0x110 is raised. This byte is written only by the network (`sub_491C60`): in single player, 0.
  - It does not depend on `Flag Rules`: only the sanctions of the exit depend on it.
- **AI** [H]: no function of the AI reads this light, nor the permission to leave the garage (`sub_55D530`), nor the planner of the lane. Its only readers are the exit check `sub_560490`, the player's Autopit (`sub_57BE30`, `spec_aides.md` §7.4) and the copies of the network and of the replay playback. An AI therefore never waits at this light; if it crosses the exit on red, it suffers the exit rule below.

**Entry into the lane** (`sub_560290`), for any car whose driver is a local human or an AI. Only at the first entry:
1. The indicators "can stop" and "entered under green" go to 1.
2. Human player, true entry:
   - "can stop" = pits open for him. Without `ClosePits`, it is always true. With it, the pits are closed in states 1, 2 and 7. In state 3, they are open only if he is at most one lap down on the leader, and, with exactly one lap down, if he is not behind him in distance. Closed: "Warning: Entered Closed Pitlane (Cannot Make Pitstop)";
   - "entered under green" = (yellow state = 0);
   - if the car has no limiter (`SpeedLimiter` 0; corrected on 23 November 2026: not according to the switch), message "Pit Speed Limit: N kph" (or "mph"), N truncated (`spec_commandes.md` §23.5).
3. Local player at status 10: judgement m = 3 (§3.5).
4. "In the lane" = 1, "stop made" = 0, the car is **removed from the queue**.
5. Entry light red, `Flag Rules` ≥ 1 and driver a local human or an AI: disqualification "**Entering Pits Under Red**" in a race, fine of 100 credits elsewhere (message "Fined …").

**Exit from the lane** (`sub_560490`), only if the car was in it:
1. "In the lane" = 0 and `lane_passes` + 1.
2. Exit light red, `Flag Rules` ≠ 0 and car of type 0 or 1 (local human or AI): in a race, **disqualification "Exiting Pits Under Red"** (`sub_467D60`: status 3 and event; message "Disqualified: Exiting Pits Under Red (-N credits)", N = 2 % of max(money of the career; 5,000) in the game's format, **for type 0 only**: the AI is disqualified without a message); outside a race, fine of 100 credits (`sub_467030`: only for type 0 still classified; message made of "Fined", the amount, "Credits:" and the reason, exact order M; nothing for the AI). Otherwise, in phase 5 without a yellow, the status goes back to 5. The check also takes place at a "not true" exit (argument 0): when the car marked in the lane finds itself on a point outside branch 1 (`sub_563750`).
3. True exit: if the car did not stop, it entered under green and it has a drive-through pending, a **drive-through is served**.
4. Under yellow (state ≥ 2 and ≠ 6), car racing: it joins the **end of the queue**. Its counter is **−1 only if it was at status 10**, the safety car is active and it comes out more than 200 m ahead of it (0 m if the indicator "stop made" is set [M]). Otherwise it is 0. This clarifies `spec_safetycar.md` §3.5.1, which did not set the condition of status 10.

**Current port (16 November 2026)**:
- `race.c:3960–3963` (`pit_exit_open`) and `race.c:5404–5409` (`push_signals`): red = (no green yet and `Flag Rules` > 0) or (outside a race, after the chequered flag). Differences: the light depends on `Flag Rules`; in a race it opens at the green, instead of 2.5 + 0.4·N s later with a car beyond the first sector (or all the cars in the lane); no reconnaissance phase; test day conforming.
- `race.c:2585–2587` (`pit_lane_out`): the sanction looks at "no green", not at the state of the light; texts "Disqualified: pit exit closed" and "Pit exit closed: fine 100 credits" instead of "Disqualified: Exiting Pits Under Red (-N credits)" and of the message "Fined …"; no sanction after the chequered flag outside a race, where the game has the red light.
- `ai.c:7854` (exit from the garage) and `ai.c:7879` (end of a stop): the AI waits for the open light; the game does not hold it. The port never disqualifies an AI that leaves on red (the game: status 3 in a race).
- Entry light: absent from the port, conforming (never red in single player).
- Drawing (`track.c:491–515`): 2 red, 0 off, conforming; the value 1 serves only on the network.

### 3.14 "Adjust Frozen Order" and the frozen order

**The option** [H]: PLR "**Adjust Frozen Order**", real, default **1.0**, bounds **0 to 2.0**. Help text: "Moves vehicles down the frozen track order under the safety car if they are causing the yellow and being passed. 0.0=off, 0.1-0.9=apply liberally, 1.0+=apply conservatively". It is registered with the other global options of the PLR; the section was not noted [B].

**The frozen order** [M]:
- **Build**: at the entry into state 1, if `FreezeOrder` (series rules) is active, in single player or on the server. All the cars are sorted by raw lap distance (physical order on the track; the comparator `sub_482CC0` was not read). The list starts at the leader (place 1, or place 2 if it cannot be found). Each entry keeps a frozen position x₀ = laps × L + s.
- **Upkeep**: at each step of the yellow machine, a car that has left the session or that is in the pit lane is removed. The list is **emptied at the opening of the pits** (change from state 2 to 3 or 4).
- **Use**: at each insertion into the single file, the queue +0x348 is rebuilt in the frozen order, and the cars whose lap relation with the frozen leader does not match the frozen order receive a correction of ±1 on their queue counter.

**The adjustment** (`sub_48A870`, every 0.07 s, during the evaluation of the incidents; inactive in private qualifying) [H]:
- **Conditions**: the list is not empty, `Adjust Frozen Order` = A > 0, the **own contribution** c of the car satisfies **c > A × T** (T, severity threshold, `spec_commissaire.md` §1.3), and the car is **not at status 10**. If it is not in the list, nothing.
- **Loop**: take x = laps × L + s, its current position. At most N − 1 times:
  - B is the next entry of the list (behind it in the frozen order, cyclic list);
  - **stop** if ⌊(x_B − x)/L⌋ ≤ ⌊(x₀_B − x₀)/L⌋, that is if B has not gained a lap rank on the car compared with the frozen order, so has not passed it;
  - **otherwise**, the frozen position of the car moves back to the **middle**, modulo L, of the frozen positions of B and of the entry that follows B. It is the largest value ≤ x₀ that has this remainder modulo L. Then the car **swaps its place with B**, and the loop goes on with the new next one.
  - At both ends of the list (car at the head of the list or in last place), a particular cyclic handling moves the entries otherwise; it is not detailed here [B].
- **Effect**: the car that causes the yellow and that the others pass loses one place in the frozen order per car that passed it. A low value of A brings more cars into the rule; A ≥ 1 brings in only a car that, on its own, weighs more than the threshold of the yellow.

---

## 4. Outputs

- Warnings of level 3, shown again at each step and removed as soon as the condition ends.
- Messages: "Moved To End Of Line", "Stay Behind" (level 2), messages of the yellow.
- Penalties: type 0 or 1, seconds, laps removed.
- Disqualifications, with a fine in credits.
- Back to the end of the queue.
- Indicator `followable`, read by the chain of the files.
- Frozen order changed by "Adjust Frozen Order".

## 5. Summary of the certainties

| Rule | Certainty |
|---|---|
| Conditions of the call (40 Hz and judgements) | H |
| Preamble, removal of the warnings, early exits | H |
| Accelerating Too Early (2·Vf, 1 m, 5 s / 1.5 s and 2.5·Vf, −5, drive-through of 0 s) | H |
| Driving Too Slow Under Yellow (0.3·Vf, 5 s, back to the end) | H |
| Lapped Field Under Yellow (head: n(J); ahead of F: Δn; laps removed) | H |
| Driving Too Slow (50 / 75 m, Vf + 15, 3 s, 10 s, 0.5 s, 9.5 s, L/2, phase ≤ 3, stop-and-go 10 s) | H |
| Ahead of the car to follow (warning) | H |
| Illegally Passed Before Green / Finish / Pit Entrance (15 m), one judgement per passage through the queue, 100 s rule | H |
| PassingBeforeLine (window of ±30 m and road, exemption at 0.75, rules 0 to 3) | H; "right" direction of `wp_perp`: M |
| Lapped Field Multiple Times (disqualification) | H |
| `followable` set, read by the chain | H; effect on the pack: M |
| Stay Behind (texts, 15 s, conditions, suffix) | H |
| Format of the penalties and of the disqualifications | H; amount of the fine: B |
| Messages of the yellow | H |
| Red flag: dead code, no exit | H |
| Pit lights: disqualification or fine, AI included | H; moment when the lights change: M |
| Adjust Frozen Order: conditions, threshold, direction | H; detail of the list ends: B; initial sort: M |

---

## 6. Comparison with the port

| Rule | Game | Current port (file:line) | Difference |
|---|---|---|---|
| 40 Hz watch of the player's place in the queue | `sub_468690` (§2, §3) | `steward_update` (race.c:2414-2435) calls only `line_passes` and `follow_message` | **Missing**: nothing judges the player's place |
| Accelerating Too Early | §3.3: drive-through of 0 s | absent | **Missing** |
| Driving Too Slow Under Yellow, then back to the end | §3.3 | absent | **Missing** |
| Driving Too Slow: warning (+ "(-x.x Laps)"), back to the end, stop-and-go 10 s in a rolling formation | §3.4 | absent; `ai_yellow_to_tail` (ai.c:5729) serves only the closed pits | **Missing** |
| Warning: You Are Ahead Of The Car You Should Be Following | §3.5 | absent | **Missing** |
| Illegally Passed Before Green / Finish / Pit Entrance | §3.5: judgement at the rolling green, at the restart, at the chequered flag, at the pit entry | absent: `go_green` (race.c:1871), chequered flag (race.c:4145-4148), `pit_lane_in` (race.c:2552) judge nothing | **Missing** |
| Lapped Field Under Yellow with laps removed | §3.3, §3.5 | absent; `give_penalty` (race.c:1776) cannot remove laps | **Missing** |
| Lapped Field Multiple Times (disqualification) | §3.7 | absent | **Missing** |
| Pass before the line | §3.6: F only, road window and ±30 m, exemption at 0.75, stop-and-go 10 s "Illegally Passed Before Start/Finish", 100 s rule, `t_pass` on an allowed pass | `line_passes` (race.c:2391-2397); detection ai.c:5521, 5627-5639 and 7669-7677: **any** car ahead of the player at the green, without window nor exemption, **drive-through** "Passing before the start/finish line" | **Different** (target, sanction, text, tolerances). The rule bits are conforming |
| Files at the restart | Kept until the next state 1; the 40 Hz watch goes on in state 6 with G | `yel_change` empties the files in state 6 (ai.c:5535-5536) | **Different**: prevents the rules of §3.6 under yellow |
| `followable` (player out of place excluded from the chain) | §3.8 | `form_follow` (ai.c:4763-4802) knows only `ent_ok` and "has passed" | **Missing** |
| Stay Behind | §3.9: "Formation Lap:" / "Caution Lap:", "Stay Behind <name>" / "Stay Behind The Safety Car", suffix if the queue +4 is not empty, reminders of 15 s, level 2, conditions of remaining laps and of phase 8, head of the formation not announced | `follow_message` (race.c:2365-2387): prefix only before the green, "Stay behind" / "the safety car", suffix before the green or in double file, at the change only, level 3 | **Different** |
| Text of the penalties | "Stop/Go Penalty: <reason>", "Drive-Thru Penalty: <reason>"; nothing if the finish status is not 0 | race.c:1782 "<why>: Stop/Go 10s / Drive-through" | **Different** |
| Text of the disqualifications | "Disqualified: <reason> (-N credits)", car removed from the queue | `take_flag` (race.c:1806-1818) without credits | **Different** (amount not identified) |
| Messages of the yellow | §3.11 | race.c:2053 "Full course caution[ - pits closed]" from state 1; 2191 and 2200 "Pits open[ to lead lap cars]"; 2214 "[Double-file restart: ]Green flag next lap", without the end-of-race condition; 2222 "Green flag!" | **Different** (texts; state 1 and state 2 distinct in the game; condition of state 5) |
| Pits closed | "Warning: Entered Closed Pitlane (Cannot Make Pitstop)" | race.c:2562, without "Warning:" | Small difference of text |
| Red flag | Dead code | none | **Conforming** |
| Pit exit under red light | Red light until 2.5 + 0.4·N s after the green **and** a car launched into its lap; disqualification "Exiting Pits Under Red" of the player **and of the AI**; fine outside a race | `pit_lane_out` (race.c:2577-2580): red = "no green yet", player only, texts "pit exit closed" | **Different** (opening rule, AI, texts). To handle with the pits spec |
| Pit entry under red light | Never in single player | none | **Conforming** |
| "Longest line" penalty | Type 2 served by the place in the queue (change 4 → 5, insertion), served in state 0 | race.c:2408-2410: immediate return to the end, without a penalty | Different (out of scope, M) |
| Frozen order and Adjust Frozen Order | §3.14 | `FreezeOrder` only forbids the passes of the AI in state 1 (race.c:2046, ai.c:6714); no list, no option | **Missing** |

## 7. Porting plan (without code)

1. **Queue data for the player** (ai.c → race.c). Complete `AiYellowInfo` (`yellow_fill`, ai.c:5701), or add a dedicated query, with:
   - F, Δn, s(J) and ŝ_F (3D correction under 20 m);
   - the overall head H and r(H) − r(J);
   - "last of his file";
   - the safety car active and the time of its outing, the speed of F, the instant of its change;
   - the car that F follows (F₂);
   - λ and μ in the frame of J's point, the road widths;
   - the weighted mean of the speeds of the others.

   These computations are made in O(1), except the mean (O(N), only when J is ahead of F with G).
2. **Fields of the player's record** in race.c: `t_head`, `t_slow`, `gap_ref`, `gap_prev`, `t_reminder`, `followed`, `t_followed`, `announced`, `t_pass`, `already_judged`, `followable`. Reset them as in §1.2, at the start of the session and at the entry into the queue (`yel_join` of the player with status 10, ai.c:5276).
3. **40 Hz watch**: an accumulator of 0.025 s, like `dark_check` (race.c:2356-2362), with the conditions of §2.1 and the sequence of §3 in order. Warnings through `hud_message` of level 3, removed at each step (`hud_message_remove`, and `_containing` for "Warning: Driving Too Slow").
4. **Judgements m = 1, 2, 3**:
   - at the rolling green, when the AI releases the formation (ai.c:7660-7680), before the port empties the files;
   - at the restart (`caution_cycle`, change to state 6, race.c:2219-2223);
   - at the chequered flag under status 10 (race.c:4145-4148);
   - in `pit_lane_in` (race.c:2552).
5. **Files kept until the next state 1**, as in the game: no longer empty the files in state 6 (ai.c:5535-5536). Otherwise, make the restart judgement and the rule of §3.6 before emptying them; check the effect on the AI (driving state 7 and mark `yahead`).
6. **Replace `line_passes`** with the rule of §3.6: F only, window, exemption, stop-and-go of 10 s, 100 s rule, `t_pass`.
7. **Penalty API**: extend `give_penalty` with the seconds and the laps removed. Texts "Stop/Go Penalty:", "Drive-Thru Penalty:", "Longest Line Penalty:" and "N Laps Also Deducted". Guard on the finish status. Disqualification with removal from the queue; the amount in credits remains an uncertainty.
8. **Back to the end**: reuse `ai_yellow_to_tail` (ai.c:5729) keeping status 10. Check the double file rule (§3.10).
9. **`followable`**: pass it to `form_follow` (ai.c:4763); a player at 0 is no longer a candidate car to follow.
10. **Stay Behind**: redo `follow_message` according to §3.9. Announcement at the change by the upkeep of every second, reminders of 15 s by the watch, prefixes, suffix according to the queue +4, level 2, conditions of remaining laps and of phase 8.
11. **Messages of the yellow**: align `caution_start` and `caution_cycle` on §3.11 (text of state 1 then of state 2, condition of state 5).
12. **Frozen order and Adjust Frozen Order**: last. Build the list in state 1 if `FreezeOrder`, empty it at the opening of the pits, rebuild the queue and correct the counters at the insertion. Add the adjustment in `incidents()` (race.c:2058), which already computes the contribution of each car (`g_sev`). Read the PLR option "Adjust Frozen Order" (1.0; 0 to 2).
13. **Red flag**: nothing.
14. **Pit lights**: to hand over to the pits spec (opening rule of the exit, disqualification of the AI, texts).

Advised order: 1 to 4 and 6 first (the penalties at the restart are the most visible), then 5, 7 to 10, then 11, finally 12. Cost per frame: negligible (O(1) at 40 Hz, plus O(N) only in the case of §3.6). To test on Brianza_JR with the emulator's forced yellow and a rolling start.

## 8. Uncertainties

- **Comparator of the sort of the frozen order** (`sub_482CC0`) not read. The physical order on the track is assumed, decreasing raw distance, after the name "Track Order Frozen" and the rotation that starts at the leader. [M]
- **List ends of "Adjust Frozen Order"**: the handling of the car at the head of the list, or of B at the head when the car is last, is read but not interpreted. [B]
- **Amount of the credits** of the disqualification and of the fine: the base sum of the 2 % (`dword_7569B0`) is not identified. [B]
- **Indicator "stop made"** (+2035 of the pit object): the meaning is deduced from its use (serving of the drive-through, 0 m instead of 200 m). [M]
- **Direction of `wp_perp`** (positive to the right): taken from `spec_commissaire.md` and `spec_safetycar.md`. If it is wrong, rules 1 and 2 swap. [M]
- **Moments when the exit light changes** outside a race, and writes `sub_4517E0` of the lights (probably the replay playback): not detailed. [M]
- **Insertion in double file** of the return to the end (choice of the file): not traced. [M]
- **Message levels**: a message is shown only if its level is less than or equal to the player's message level setting (`dword_755870`); it lasts 5 s. The name of the setting was not noted. [M]

### Binary landmarks (checking only)

- **Judge of the player**: `sub_468690`. Helpers: `sub_468430` (Lapped Field Under Yellow), `sub_4684C0` (100 s rule), `sub_4683F0` (15 s reminder), `sub_467F50` (Stay Behind), `sub_468500` (accumulated gap), `sub_466E70` (norm of the speed), `sub_595A30` and `sub_595920` (distances), `sub_469EA0` (common test).
- **Calls**: `sub_46B7D0` (40 Hz), `sub_488900` (rolling green), `sub_488180` (restart), `sub_46A350` (chequered flag), `sub_560290` (pit entry).
- **Files** (`0x9D51C8`, files +4 and +0x348):
  - car to follow `sub_4822F0`, head `sub_4823C0`, membership `sub_4823F0`, last of his file `sub_482430`;
  - removal `sub_482250`, end `sub_484F80` → `sub_484B70`;
  - insertion `sub_484A30`, chain `sub_481D70` (reads `followable`, vehicle +0x3DFD), upkeep `sub_486690` → `sub_482490`, longest line `sub_4851E0`.
- **Penalties**: setting `sub_4673F0`, reception `sub_467600`, disqualification `sub_467D60`, warning "Warning:" `sub_467320`, fine `sub_467030`, serving of a type `sub_4678E0`, number of penalties of a type `sub_481B80` (type 2) and `sub_4B5DE0` (type 1).
- **Status**: `sub_468350`; reset of the record `sub_46A390`.
- **Yellow**: machine `sub_48A3B0`, broadcast `sub_48A340`, state entries `sub_488180`, track flag `sub_487D30`, pits open `sub_55E1C0`, administration `sub_52DD70` → `sub_48A810`.
- **Pits**: entry `sub_560290`, exit `sub_560490`, speeding `sub_46A250`; lights `sub_487B50` (objects +0x180, +0x190, +0x1A0, loaded by `sub_48BD00`).
- **Frozen order and Adjust Frozen Order**: build in `sub_488180` (state 1), upkeep in `sub_48A3B0`, adjustment in `sub_48A870`. Option registered towards `0x454EF0` (PLR variable +0x10C4, copy `flt_7536B0`, upper bound `flt_673E70` = 2.0).


## 9. Ported (16 November 2026, branch worktree-agent-a5727481f9fc052b1 of rfvita)

Points 1 to 12 of §7 are ported (`race.c` `queue_judge`, `queue_watch`, `stay_behind`; `ai.c` `ai_queue_view`, `ai_player_followable`, frozen order `frz_*` and `ai_frozen_adjust`; pit lights `pit_exit_open`). Structural choice: the port empties its files at the restart; the car to follow is kept from the judgement of the green as long as it has not passed the line. List ends of Adjust Frozen Order read again in `sub_48A870`: car at the head (index 0) and B whose frozen place goes below its own: B goes to the end of the list, the car stays at the head; last car (B = the head): the car goes just behind the head; otherwise swap [H].