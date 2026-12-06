# Clean-room specification — The player's driving aids that rely on the AI (rFactor 1)

12 November 2026. Behaviour note for rfvita. Read in the exe (private copy `aids_replay/rf.i64`, never the master) and in the player's files (`UserData/xfg/xfg.PLR`, `Controller.ini`, shipped HDVs). The `sub_XXXXXX`, addresses and displacements are **search landmarks**; no code of the exe is reproduced.

Already described elsewhere, not repeated here: axes, ramps, `Steer Ratio Speed`, `Speed Sensitive Steering`, *Opposite Lock* and a first reading of *Steering Help* (`spec_reglages.md` B §5); HUD, aids page, format of the aid message (`spec_hud.md` §7.5, §10); ABS, traction control, automatic clutch and gearbox (ported in `physics.c`).

---

## 0. Vocabulary and landmarks

- **Player's control**: `sub_57BE30`, called at each physics step of the player's car (single physics object `dbl_B1AF30`). All the aids of this note are computed there, except the weight penalty (§2) and the push of the mechanics (§10).
- u: steering command in [−1; 1] (after axes, filters, ramps). T: throttle, B: brake, in [0; 1]. C: clutch (1 = disengaged).
- **V**: speed of the body (world), v = |V| (3D norm). V_x, V_z: components in the body frame (x lateral, z to the rear; the nose is towards −z). ω: angular velocity, r = ω·up (yaw).
- L(v), L_max, φ(v), φ′: effective lock, top of `SteerLockRange`, speed sensitivity factor, factor kept after *Opposite Lock* (`spec_reglages.md` B §5.2 to 5.4).
- **Waypoints**: those of the AIW (the AI's line). Fields (`spec_steer.md` §0): line point E (+0xE0), direction dir (+0xF0, from E towards the next one), perpendicular perp (+0x40), length of the segment towards the next one len (+0x7C), centre wp_pos (+0x14), left / right road widths counted from wp_pos (+0x58 / +0x5C), previous (+0x194), next (+0x198), **braking speed** of the profile (+0xD0, backward pass of `spec_speed.md` §3.2).
- **Nearest waypoint**: `sub_41AEE0`, result kept in a cache and computed again only when the car has moved by more than 0.1 m (separate caches for the braking / steering aid and for the spin recovery).
- **Interpolation on the line**: with p = (E − position)·dir, if p ≥ 0 the car is before E and the neighbour is the **previous** one, fraction f = p / len(previous); if p < 0 the neighbour is the **next** one, f = −p / len(E). An interpolated quantity is a + f·(a_neighbour − a), f bounded to [0; 1].
- **"In the pit lane" flag** of the vehicle (byte +10152 of the vehicle object; bit 0x20000 of the state sent over the network and recorded in the replays, see `spec_replay.md`).
- **PitPos / GarPos**: the team's stall and garage place (AIW, `sub_482E30` → stall, `sub_482E80` → garage). **GarageDepth** (`flt_9D4B74`) and **Vp** (`flt_9D4B6C`, speed limit of the lane): see `spec_stands.md`.
- **Pit state of the player** (team object, +2020): 2 and 3 = on the way to the stall / at the stall, 4 = service finished (exit). Probable reading (Uncertainty 4).

---

## 1. Keys, caps and aid bytes of the car

### 1.1 Keys of the PLR (`[ DRIVING AIDS ]`)

Recording values (default when the key is missing, bounds applied at the reading). The PLR of the player `xfg` has everything at 0 except `No AI Control` 1, `Pitcrew Push` 1, `Auto Blip` 1, `Hold Clutch On Start` 1, `Manual Shift Override Time` 0.6, `Auto Shift Override Time` 0.55.

| Key | Default | Bounds | Aid no. | Car byte |
|---|---|---|---|---|
| `Throttle Control` (traction control) | 1 | 0–3 | 0 | +0x96 |
| `Antilock Brakes` | 1 | 0–2 | 1 | +0x97 |
| `Stability Control` | 1 | 0–2 | 2 | +0x98 |
| `Shift Mode` (automatic gearbox: 1 upshifts, 2 downshifts, 3 both) | 3 | 0–3 | 3 | +0x99 |
| `Auto Clutch` | 1 | 0–1 | 4 | +0x9A |
| `Invulnerability` | 1 | 0–1 | 5 | +0x9B |
| `Opposite Lock` | 1 | 0–1 | 6 | +0x9C |
| `Steering Help` | 1 | 0–3 | 7 | +0x9D |
| `Brake Help` | 1 | 0–2 | 8 | +0x9E |
| `Spin Recovery` | 1 | 0–1 | 9 | +0x9F |
| `Autopit` | 1 | 0–1 | 10 | +0xA0 |
| `Auto Lift` | 0 | boolean | 11 | +0xA1 |
| `Auto Blip` | 1 | boolean | 12 | +0xA2 |
| `No AI Control` | 1 | 0–1 | — | — |
| `Pitcrew Push` | 1 | boolean | — | — |
| `Repeat Shifts` | 0 | **0–4** | — | — |
| `Manual Shift Override Time` | 0.6 s | 0–9999 | — | — |
| `Auto Shift Override Time` | 0.55 s | 0–9999 | — | — |
| `Hold Clutch On Start` | 1 | boolean | — | — |

In the controller file: `Auto Reverse` (0/1, default 0, `dword_AAE4E0`).

Beware of the names: the PLR key `Traction Control` is a **sound volume** ("Volume multiplier", 1.75 for `xfg`); the traction control aid is `Throttle Control`. Likewise the automatic gearbox is `Shift Mode` (the label "Auto Shifting" is only the text of a message and of a command).

### 1.2 Copy into the car (`sub_5786A0`)

At the initialisation of the player's car (`sub_581220`) and after each switch of an aid in the car (§1.3), the game copies the 13 levels into the bytes +0x96 to +0xA2 of the physics object, then applies, in this order:

1. **Session cap**: each level is brought back to the maximum allowed for the aid (`sub_459520`). As a multiplayer client (network mode 5), these are the values sent by the server; otherwise, the **upper bound** of the matching `Allowed …` key of `Multiplayer.ini`: 3, 2, 2, 3, 1, 1, 1, 3, 2, 1, 1, 1, 1 in the order of the aids no. 0 to 12. In single player, nothing is therefore limited beyond the bounds of the PLR.
2. **Stability Control ≠ 0 or Brake Help ≠ 0** → ABS forced to level 2 (high), whatever the ABS key.
3. **Automatic gearbox ≠ 0** → automatic clutch forced to 1.
4. **With the automatic clutch**: automatic upshifts (bit 1 of the gearbox) → Auto Lift = 1; automatic downshifts (bit 2) → Auto Blip = 1; otherwise the values of the PLR. **Without the automatic clutch**: Auto Lift = Auto Blip = 0.
5. Lift / blip mode of the car (+580) = Lift + 2 × Blip.
6. S = 0.95 × `Speed Sensitive Steering` (already in `spec_reglages.md`).

These **effective** levels are the ones that the physics, the weight penalty (§2) and the HUD's aids page read.

### 1.3 Switches in the car (`sub_461870` → `sub_4610D0`)

Commands of the controller file: `Steering Help`, `Opposite Lock`, `Braking Help`, `Stability Control`, `Spin Recovery`, `Invulnerability`, `Auto Shifting`, `Traction Control`, `Anti-lock Brakes`, `Auto Pit Lane`, `Auto Clutch`. No command for Lift, Blip, No AI Control, Pitcrew Push, Repeat Shifts, the override times, Hold Clutch or Auto Reverse. Handled during the whole real-time session as soon as there is a local car, monitor included (Corrected on 22 November 2026: this said "only when the player drives"; `spec_commandes.md` §18 point 5: `sub_461870` runs at every frame of the session, with the reservation of uncertainty 13 of `spec_controle_ia.md`).

On the press:
- **Aid disallowed** (cap 0): message "<label> Disallowed", level 3, without emptying the message centre; the level does not change.
- **Otherwise**: first the PLR's `Difficulty` is set to 0, Custom (`sub_457C50` on the key's object, `unk_755568`, the one registered with "Difficulty" at `00456A8A`), as a change of one of the options' aid spinners does (`sub_4D6200`, classes `APP_SPINBOX_DRIVINGAIDS_*`); read on 27 November 2026. Then level + 1, back to 0 beyond min(upper bound of the key, cap). The message centre is emptied, then the message "<label> <state>" is shown (level 3). The value of the PLR itself changes, then §1.2 is applied again to the car.
- Labels: `Steering Help:`, `Opposite Lock:`, `Braking Help:`, `Stability Control:`, `Spin Recovery:`, `Invulnerability:`, `Auto Shifting:`, `Traction Control:`, `Anti-lock Brakes:`, `Auto Pit Lane:`, `Auto Clutch:`.
- States: 0 → "Off". Automatic gearbox: 1 "Upshifts", 2 "Downshifts", 3 "On". Other aids: 1 → "On" if the key goes from 0 to 1, otherwise "Low"; 2 → "High" if the key goes from 0 to 2, otherwise "Medium"; 3 → "High". The choice depends on the bound of the **key**, not on the cap.
- **Language** (read on 27 November 2026): the label goes through the game's dictionary (`004610FF`, `00461246`) and is copied into a buffer of 128 bytes, a space follows, then "Disallowed" (`0046113E`) or the state (`0046127F`) through the dictionary is appended; nothing else is added. With `FRENCH.DIC`: "Antipatinage: Faible", "Boite auto.: Monter rapports", "Ligne des puits auto.: Non en fonction" (manual, "Language of the game (the game's rule)").

### 1.4 The HUD's aids page (addition to `spec_hud.md` §7.5)

The page reads the **effective bytes** of the player's car (after the cap and the couplings of §1.2), plus `Auto Reverse` of the controller file for the "Reverse" icon. Example: with Stability Control 1 and ABS 0 in the PLR, the ABS icon is at the maximum. The levels forced by Autopit in the lane (§7.2) are not written into these bytes: the page does not show them.

---

## 2. Weight penalty (`[AIDPENALTIES]` of the HDV)

### 2.1 Reading (`sub_5AB930`) and defaults (`sub_5AA540`)

One value per level, as a **fraction of the mass** of the vehicle. Keys and number of values: `TC` 3, `ABS` 3, `Stability` 3, `Autoshift` 4, `Clutch` 2, `Invulnerable` 2, `Opposite` 2, `Steering` 4, `Braking` 3, `SpinRecovery` 2, `AutoPit` 2, `AutoLift` 2, `AutoBlip` 2.

- `TC`: the three values go to the levels 0, 1 and **3**; level 2 receives the mean of the levels 1 and 3 (only if the line has been read).
- `Clutch` is read by the exe but appears in no shipped HDV.
- **Defaults** (no section, or key absent): everything at 0, except **`Steering` level 3 = 0.02**. This is the "full level now comes with a weight penalty by default" of the PLR's comment.
- The 25 shipped HDVs that have the section (out of 32) give for example `Steering=(0, 0,005, 0,008, 0,020)`, `ABS=(0, 0,005, 0,010)`, `Stability=(0, 0,005, 0,010)`, the rest at 0; Panoz: `TC=(0, 0,004, 0,003)`, `Steering=(0, 0,003, 0,004, 0,010)`.

### 2.2 Conversion into kilograms (`sub_57F6F0`, preparation of the player's physics)

For each aid a and each level n: **m[a][n] = bound(value, 0; 0.1) × `Mass`** of the HDV (`[GENERAL] Mass`, "All mass except fuel"). A value beyond 10 % is brought back to 10 %; a negative value to 0.

### 2.3 Application (`sub_572E80`, at each step, as long as there is fuel left)

The mass of the tank (the car's "fuel" body) is:

**M_tank = M_admin + Σ_a m[a][effective level of a] + 0.74 × fuel (L) + 0.5 kg**

- M_admin: penalty mass imposed by an administrator over the network (0 in single player).
- The sum takes the **13** effective levels: Stability Control or Brake Help therefore add the penalty of ABS level 2; the automatic gearbox adds `Clutch` level 1 and, depending on the bits, `AutoLift` / `AutoBlip` level 1.
- Computation made again at each step: a switch of an aid in the car changes the mass at once.
- Out of fuel: the block is no longer executed when the fuel is at 0 at the start of the step; the last mass stays.
- Only the player's car goes through these functions (the AI physics is separate, `spec_ai_physics.md`).

Example AE86_N2 (`Mass` 815 kg): Steering Help 3 → 16.3 kg; Stability Control 2 → 8.15 kg plus ABS forced to 2 → 8.15 kg; both together: 32.6 kg in the tank.

---

## 3. Steering Help (0 to 3)

The formulas of `spec_reglages.md` B §5.5 are confirmed. Additions:

### 3.1 Aimed point

- **Distance**: D = 3 + 0.29 × max(0; V·dir), dir being the direction of the line at the nearest waypoint (V·dir: speed along the line, in m/s; 30 m/s give D = 11.7 m).
- **Walk**: from the nearest waypoint, at the distance p = (E − position)·dir. If p ≥ D, the aimed point is E. Otherwise the game advances from waypoint to waypoint adding the lengths, then extends in a straight line along dir of the last waypoint reached, until the total makes D. Faithful flaw: the stop test adds the length of the segment **just left** instead of the next one; the loop can therefore stop one waypoint too early, and the straight extension compensates (the point stays at D along the line, without following its curvature on the last segment).
- **Lateral offset**: half of the car's current lateral gap is added to the point, ½·((position − E)·perp)·perp, computed at the nearest waypoint and at its neighbour then interpolated (see "Interpolation on the line", §0). The car converges to the line by halves.
- With Autopit in the lane, this offset is replaced by the offset towards the stall (§7.5).

### 3.2 Command of the line

- ψ = heading of the nose − heading of (aimed point − position), brought back to [−π; π]. **h = bound(ψ / L(v); −1; 1)**.
- Low speed or reverse: with w = V·(rear axis of the body), if w > −1: h ← −h·w when w ≤ 1, otherwise h ← −h. The aid fades out below 1 m/s going forwards and reverses when backing up.

### 3.3 Levels 1 and 2

a = min(θ / L(v); φ′), θ = 9.5° (level 1) or 6.5° (level 2). If u and h have the same strict sign: u₁ = u × max(|h|; a); otherwise u₁ = u × a. The player can only steer by θ by himself; turning in the direction of the line allows going as far as it asks.

### 3.4 Level 3 on the track

u₁ = h + u·ρ, with ρ = max(φ′; h + 0.15) if u < 0, ρ = max(φ′; 0.15 − h) otherwise; u₁ bounded to [−1; 1].

### 3.5 Level 3 in the pit lane (with or without Autopit)

When the "in the lane" flag is raised, the player's command is **ignored**: u₁ = h × bound(d_G − GarageDepth + 0.5; 0; 1), d_G being the 3D distance between the car and its garage place (GarPos). The steering wheel stays straight as long as the car is less than GarageDepth − 0.5 m from its place, like the AI leaving the garage (`spec_stands.md`, state 11), then the steering follows the line entirely. This resolves Uncertainty 2 of `spec_reglages.md` ("distance factor").

### 3.6 Interactions

- φ′ comes from the speed sensitivity and from *Opposite Lock* (computed just before).
- The final command u₁ is the one that Stability Control reads (§5) and that the rack applies.
- Weight penalty: `Steering`, 2 % of the mass at level 3 by default (§2).
- `Mimic Steering` (controller file, force feedback) reproduces this steering on the wheel; without effect on the command (not ported, out of scope).

---

## 4. Brake Help / "braking point" (0 to 2)

### 4.1 Reference speed

- **V_ref** = braking speed of the profile (+0xD0) interpolated between the nearest waypoint and its neighbour (§0). It is the speed not to exceed so as to be still able to brake before the following corners, computed for the dry line.
- **Wet track**: w = mean of the two wetnesses of the track (`flt_B2455C`, `flt_B24560`). If w > 0: k = 1 + w·(g − 1), g being a wet / dry grip ratio of the car (+608, set when a compound is fitted, `sub_57AC20`); if k > 0: V_ref ← V_ref × ½(k + √k).
- **Brakes**: with the aid (level ≥ 1), the temperature of the four discs is capped at **1,148.16 K** (875 °C) at each step: no overheating.

### 4.2 Levels 1 and 2

v = |V|. If v ≤ V_ref − 3: nothing. Otherwise b = 1 if v ≥ V_ref, otherwise b = 1 + (v − V_ref)/3 (from 0 at 3 m/s under V_ref up to 1 at V_ref).

- **Level 1**: if b > B, B ← (b + B)/2. The throttle is not touched.
- **Level 2**: B ← max(B; b); T ← max(0; min(T; 1 − b)).

### 4.3 Level 2: guard against leaving the road (beyond 14 m/s)

Evaluated at each step when v > 14 m/s, even if the speed is under V_ref:

1. Ray cast from the position along the nose's axis. For each of the 25 waypoints that follow the nearest one: edge point = wp_pos + perp × right width if the nose points to the +perp side, wp_pos − perp × left width otherwise; plane through this point, perpendicular to the direction of the waypoint. If the ray cuts this plane in front of the car (t > 0) less than 20 m from the edge point, t is kept; the smallest is kept (500 m at the start).
2. Allowed speed **V_r** = 14 m/s, + 3.1667 × (3 − |λ|) if the car's lateral gap |λ| to the line (at the nearest waypoint) is under 3 m, + 270 × (|c| − 0.95) if |c| > 0.95 (c = cosine between the nose and the direction of the line), + 0.8 × t_min.
3. If v > V_r: T = 0, B ← max(B; min(1; (v − V_r)/13)). If V_r − 13 < v ≤ V_r: T ← min(T; (V_r − v)/13). Otherwise nothing.

### 4.4 Interactions

- Forces the ABS to level 2 (§1.2) and adds its penalty.
- Acts before the traction control, Stability Control and the ABS, which work on T and B so modified.
- Forced to level 2 by Autopit in the lane (§7.2).

---

## 5. Stability Control (0 to 2)

After the brake split (brake × pressure × front / rear split), before the handbrake and the ABS:

- Parameters: level 1: dead zone 0.08 rad, gain 0.45, cap 0.15; level 2: 0.04 rad, 0.9, 0.3.
- Only if V_z < 0 (the car moves forwards) and V_x² + V_z² > 9.
- Error: **e = β + 0.5·L_max·u₁ − 0.1·r**, with β = atan2(−V_x; −V_z) (drift of the body) and u₁ the final command (after Steering Help). The game therefore tolerates a drift equal to half the maximum wheel angle times the command, damped by the yaw.
- If |e| ≤ dead zone: nothing. Otherwise e′ = e − zone × sign(e), **k = bound(gain × e′; −cap; +cap)**.
- Brakes per wheel: front left − k, front right + k, rear left − k, rear right + k, each bounded to [0; 1] in the unit of the wheel's brake command. One side brakes more, the other less: correcting yaw torque.
- Throttle: **T ← max(T; min(1.75|k|; 0.175))**. The aid adds a little throttle (17.5 % at most) during the correction; it does not cut the throttle.
- Forces the ABS to level 2 (§1.2) and adds the penalties `Stability` and `ABS`.

The left/right direction of k (which wheel receives + k) depends on the sign conventions of V_x and of u (Uncertainty 1).

---

## 6. Spin Recovery (0 to 1)

Applied by forces on the body, computed at each step (set back to 0 at the start of the block):

- **Conditions**: v < 2 m/s, car upright (vertical component of the up axis > 0.5), no end status yet (not finished, not retired), and more than 3 m from its garage place.
- **Aimed heading**: at the nearest waypoint of the car (own cache); if the lateral gap to wp_pos leaves the road (less than −left width or more than +right width), heading towards the wp_pos of the next waypoint; otherwise the direction of the line.
- Δ = aimed heading − heading of the car, brought back to ±π.
- **If |Δ| > 0.1π (18°)**: yaw torque around the car's up axis **τ = ±19,000 − 1100·r** N·m (sign of Δ). In the lane with Autopit, in addition: T = 0, B = 1.
- **If |Δ| ≤ 18°**: nothing at level 1. At level 2 (only reached internally, the key stops at 1), off the road and outside the lane with Autopit: push of 2000 N forwards.
- Penalty `SpinRecovery` (0 in all the shipped HDVs).

Different from `CrashRecovery` (PLR `QUICK CrashRecovery`, "keep cars on track / flip cars upright") which acts on all the cars (`spec_tick.md` §4.8).

---

## 7. Autopit / Auto Pit Lane (0 to 1)

### 7.1 Short answer

It is **not** the AI that takes the car: the control stays the player's (control type 0), but `sub_57BE30` drives it **automatically during the whole crossing of the lane**, from the moment the "in the lane" flag is raised (entry) until the one where it falls (exit). The PLR's comment ranks this mode among the "AI" controls ("AI never has control over car (except autopit)").

### 7.2 In the lane, at each step

- Speed limiter **forced on**, even if the car does not have one.
- Aids forced for this step (without touching the car's bytes): traction control 2, ABS 2, Stability 2, automatic gearbox 3, automatic clutch 1, Steering Help **3**, Brake Help 2, Spin Recovery 2, lift and blip.
- **Throttle = 1 − brake** of the player: the car advances by itself, capped by the limiter; the player can slow down by braking. The player's sequential shift requests and Auto Reverse are ignored (the direct selection of a gear is not neutralised in this block); an engaged reverse is replaced by neutral.
- Automatic steering (§3.5).

### 7.3 Stop at the stall (states 2 and 3)

d = distance remaining to PitPos, measured along the stall's heading (positive before the stall); v_s = max(0; speed along this heading).

- e = (d + 0.5)/2 − v_s (aimed speed (d + 0.5)/2).
- e ≥ 5: nothing (throttle of §7.2).
- d ≥ 0 and e ≥ −5: if e < 0, T = 0, B ← max(B; −0.2·e); otherwise **T = 0.2·e** (the game takes over the throttle).
- Otherwise (stall passed, or more than 5 m/s too fast): T = 0, B = 1. Beyond 10 m/s too fast, the offset towards the stall (§7.5) is cut.
- Stall missed (`sub_562FD0`): passed by more than 5 m, or passed with more than 1.5 m of lateral gap → the stop is **cancelled** (state 4) if Autopit is active. Without Autopit, the state does not change.

### 7.4 After the service (state 4)

- If the speed along the stall exceeds Vp, the offset towards the stall is cut.
- As long as the crew of the pit box has not finished its animation, a car less than 1 m from its garage place stays braked (T = 0, B = 1).
- **Exit closed at red** (`dword_9D4C10` = 2, "Exiting Pits Under Red"): the distance δ to the reference point of the exit (track objects `dword_9D4C18` / `dword_9D5934`, taken if they are less than 100 m away, measured along the line; 100 m otherwise) gives a = (δ + 10)/5 − v. a ≥ 5: nothing; δ ≤ 10 m or a < −5: T = 0, B = 1; a < 0: T = 0, B ← max(B; −0.2a); otherwise T = 0.2a. The car stops about ten metres before the exit.

### 7.5 Offset towards the stall

- b = lateral gap of PitPos to the line (at the waypoint nearest to the stall), computed once.
- Λ = 2|b| + 11.5 m. Factor: 1 if 0 < d < 7.5; cos(π(d − 7.5) / (2(Λ − 7.5))) if 7.5 ≤ d < Λ; cos(π·d / (2(Λ − 7.5))) if 7.5 − Λ < d ≤ 0; 0 elsewhere.
- The aimed point of §3.1 is offset by factor × b × perp instead of half the car's gap: the car slides towards its stall over the 2|b| + 4 m that precede the last 7.5 metres.

### 7.6 Traffic in the lane

For each other car (AI, safety car included) less than 3 m away laterally and between 0 and 25 m in front (along the nose's axis):
- ρ = speed of the other along my nose − my speed, **+ 9 m/s** (except exit at red: + 0).
- ρ < 5: if ρ < −5, T = 0, B = 1; if ρ ≥ 0, T ← min(T; 0.2ρ); otherwise T = 0, B ← max(B; −0.2ρ).

### 7.7 Interactions

- The whole logic is conditioned on the "in the lane" flag: on the track, Autopit has no effect.
- Spin Recovery in the lane stops the car while it turns it (§6).
- Penalty `AutoPit` (0 in all the shipped HDVs).
- `No AI Control` does not block Autopit.

---

## 8. Auto Reverse (controller file)

Active only if `Auto Reverse` = 1 **and** automatic gearbox at level 3 (upshifts and downshifts).

- **Neutral → reverse**: gear 0, no shift in progress, brake > 0.1 and v < 1 m/s: brake × dt is integrated (set back to 0 as soon as a condition is missing); beyond 1 (1 s at full, 2 s at half travel) the reverse is engaged.
- **In reverse, pedals swapped**: throttle ← brake input, brake ← throttle input.
- **Reverse → neutral**: the **throttle** input (which brakes) × dt is integrated, set back to 0 as soon as it is released; beyond 1, neutral. Then the normal automatic gearbox engages 1st (throttle ≥ 0.2 and revs above the stall threshold).
- Ignored during Autopit in the lane.
- "Reverse" icon of the aids page (reads the controller's key).

---

## 9. Gearbox: what is not ported

### 9.1 Repeat Shifts (0 to 4)

Filter on a **sequential** shift request (upshift / downshift), on the edge of the press (the button was not already held):
- n from 1 to 4: if the last shift was a **manual request in the same direction**, a new request arriving less than (n + 1) × 0.05 s later is ignored (0.10 / 0.15 / 0.20 / 0.25 s), and the reference time is carried over to now (a burst stays ignored as long as it goes on).
- The value 5 of the comment ("prevent shifting again before previous shift is completed") exists in the code (rejection as long as a shift is in progress) but the key is bounded to 4: unreachable through the PLR.

### 9.2 Override times

- **Auto Shift Override Time** (0.55 s): after an **automatic** upshift, a manual upshift request is ignored during this time; the same downwards.
- **Manual Shift Override Time** (0.6 s): the automatic gearbox decides nothing during this time after a **manual** shift (sequential or direct gear). After an automatic shift, it can shift again at once.
- **`AllowManualOverride` = 0** (key `[DRIVELINE]` of the HDV, "whether to allow manual shift overrides when using auto shifting"; 13 shipped HDVs at 0, 19 at 1): a manual upshift is refused if the upshifts are automatic (gear ≥ 0), a manual downshift if the downshifts are (gear ≥ 1). With 1, the manual requests go through, subject to the two times above.

### 9.3 Auto Lift and Auto Blip

During a shift, with r* = revs that the new gear will give (rotation of the driven wheels × aimed ratio):
- **Semi-automatic gearbox** (`SemiAutomatic` = 1): always, regardless of the aids: on an upshift, T ← min(T; `UpshiftLiftThrottle`) as long as r* < revs; on a downshift, T ← max(T; `DownshiftBlipThrottle`) as long as r* > revs.
- **Other gearboxes**: nothing without the automatic clutch; with it, the same thing only if Auto Lift (upshift) or Auto Blip (downshift) is active (bits of the mode +580, §1.2).
- Clutch during the shift (automatic clutch or semi-automatic): after the gear is engaged, the clutch comes back in `UpshiftClutchTime` / `DownshiftClutchTime` (C ← max(C; 1 − elapsed time / duration)).

### 9.4 Hold Clutch On Start

With the automatic clutch, automatic gearbox ≠ 0, key = 1, in a **race**: during the lights sequence (phase 4), and during the 0.33 s that follow the green (phase 5) if the start is not rolling (type ≠ 2), the clutch is held fully (C = 1): the player can raise the revs without moving. Then the automatic clutch takes over again.

A second mechanism (global flag `dword_756800`, meaning not worked out) holds the brake **and** the clutch fully during the phases 0, 2 and 4 and the 0.33 s after the green, standing starts only (Uncertainty 6).

---

## 10. Pitcrew Push

`sub_57B810`, called at each physics step of the player **when the fuel is at 0**:
- Conditions: in the pit lane, not being serviced (pit state ≠ 3), key at 1.
- Force on the body, along its longitudinal axis: **F = (8 − v) × 93.75 N × throttle** (750 N at rest, zero at 8 m/s), forwards, or backwards if the reverse is engaged. The throttle taken is the player's after the ramps and the possible swap of Auto Reverse or of Autopit, before the other aids. The chosen gear therefore gives the direction.

---

## 11. No AI Control

Does not act in the physics. Readers found (landmarks), with 1 (default, `xfg`):
- **After the finish** (`sub_51BF50`, `sub_4BD950`, `sub_4BCF20`): with 0, the AI takes over the driving of the player's car (`sub_59F670`), the camera switches to a track camera (mode 10) and the game goes back to the monitor after a delay (black bands in 0.2 or 0.5 s, return after 2 or 5 s); with 1, the player keeps the car.
- **Car immobilised** (`sub_5A0DA0`, speed < 2 m/s during the recovery delay): with 1, no automatic recovery of the player's car.
- **Pit stop** (`sub_562CA0`, `sub_563750`): with 0, a view is imposed at the start of the service and the arrival at the stall without a planned stop sets an interface state (`dword_AB8AE0` = 2); with 1, nothing.
- **Qualifying** (`sub_46A5C0`): with 1 only, the messages "Enter Pits To Avoid Exceeding Lap Allowance" (last allowed lap) and "n Laps".
- Autopit stays allowed (§7.7).

---

## 12. Order in the player's step (`sub_57BE30`)

1. Inputs (axes, ramps) and gear requests.
2. Autopit in the lane (§7.2); Autopit out of the lane: limiter off, on any car; without Autopit: limiter off if the car does not have one (`spec_commandes.md` §23.3). The command "Speed Limiter" does not turn it over with Autopit (§23.2).
3. Swap of the pedals in reverse (Auto Reverse, §8).
4. Filters of the manual requests (§9.1, §9.2, `AllowManualOverride`).
5. Copy of the raw inputs; engine braking map (`spec_reglages.md` A.2); launch control.
6. L(v), φ(v), Opposite Lock.
7. Cap of the brakes' temperature and Brake Help (§4).
8. Autopit: stall, exit, offset, traffic (§7.3 to 7.6).
9. Steering Help (§3).
10. Spin Recovery (§6).
11. Automatic gearbox (including Auto Reverse and the return to neutral, §8), gear requests.
12. Rack.
13. Traction control on the throttle.
14. Launch control, automatic clutch, Hold Clutch On Start (§9.4).
15. Brake split, Stability Control (§5), handbrake, ABS.
16. Transmission: lift / blip and clutch during the shifts (§9.3).

---

## 13. Messages and icons (addition to `spec_hud.md`)

- Switches: §1.3 (labels, states, "Disallowed").
- No message of its own for Autopit, Spin Recovery, Stability Control or Brake Help during their action.
- Aids page: effective levels (§1.4).
- Limiter: Autopit turns it on by its own call (without going through the command "Speed Limiter"); the message "Speed Limiter:" comes only from the command.

---

## Uncertainties

1. **Signs**: which wheel receives + k in Stability Control, and the left/right orientation of β relative to u (same reservation as `spec_reglages.md` B, Uncertainty 1). The structure of the formulas is certain.
2. **Wet ratio g** (+608): setting formula read (maximum taken over the table of the compounds, relative to the wet / dry grips of the fitted compound) but exact meaning not cross-checked; without effect in dry weather.
3. **Reference points of the exit at red** (`dword_9D4C18`, `dword_9D5934`): track objects not identified (probably the exit light).
4. **Pit states** 2, 3, 4: meaning deduced from the uses (4 set when the service ends or when the stall is missed, 3 during the service); not cross-checked with `spec_stands.md` for the player.
5. **Holding near the garage place** in state 4 (§7.4): animation condition of the crew read, exact use not seen in the game.
6. **`dword_756800`** (holding brake + clutch at the start): meaning not worked out.
7. **No AI Control**: the interface's readers (`sub_4D8370`, `sub_4E3400`) were not detailed; the view imposed at the service (`pfnAPC` 0x12 / 0x13) is not identified.
8. **Spin Recovery level 2** and push of 2000 N: code present, level unreachable from the PLR.
9. **Penalty and AI**: only the player's car was seen; the AIs have no aids.
10. **Allowed … in single player**: the cap is the upper bound of the key; the case of a modified `Multiplayer.ini` (the bounds do not change) has no effect.

---

## What already exists in the port (reading of `game`, nothing modified)

- **`physics.c`**:
  - ABS (`Antilock Brakes`, levels of the HDV) and traction control (`Throttle Control`) in `step()`;
  - automatic clutch (`Auto Clutch`, default 1) with a gradual return after a shift;
  - automatic gearbox (`Shift Mode`) in `gear_input()`: grip thresholds `AutoUp/DownshiftGripThresh`; rev thresholds of the port's own (upshift at the limiter minus `rev_logic`, downshift at 0.82 / 0.55 of the maximum revs), not those of the exe;
  - throttle blip on a downshift with the automatic clutch, at `DownshiftBlipThrottle`, always (neither `Auto Blip` nor `SemiAutomatic`); no throttle lift on an upshift (`UpshiftLiftThrottle` not read);
  - Opposite Lock and steering in `player_steer()`;
  - Invulnerability (damage multiplier).
- **`race.c`**: limiter on the command "Speed Limiter" and message.
- **`settings.c`**: menu widgets for the 12 aids of the PLR and `Auto Reverse`.
- **`hud.c`** (`page_aids`): reads the keys of the **PLR**, not the effective levels; reads `Traction Control` (the sound volume, 1.75 for `xfg`: icon shown at level 1) instead of `Throttle Control`, and `Auto Shifting` (key that does not exist) instead of `Shift Mode`.
- **Absent**: Steering Help, Brake Help, Stability Control, Spin Recovery, Autopit, Auto Reverse, Pitcrew Push, No AI Control, Auto Lift, Repeat Shifts, override times, Hold Clutch On Start, refusal of the manual shifts with the automatic gearbox (`AllowManualOverride`), couplings of §1.2, session caps, weight penalty (`c->mass` = mass + fuel × density), switches of the aids in the car and their messages (the commands `Steering Help` … `Auto Clutch` are not in the list of `controls.c`), cap of the brakes' temperature.
- **Reusable**: the AIW line and the AI's speed profile are in `ai.c` / `track.c` (`spec_speed.md`); GarPos / PitPos, GarageDepth and the lane's limit are already read for the AI's pits.

### 7.4 bis Additions (16 November 2026, `spec_stands` §8.4 to §8.6) [H]

- **Uncertainty 5 resolved.** The animated object is the lane agent (`PitDirLeft` / `PitDirRight`). It is not an animated crew. Its animation length is 0. The car stays held near the garage as long as the agent has not signalled for 0.1 s (`spec_stands` §8.5).
- **Uncertainty 3 resolved.** The two objects of the exit at red are:
  - the instance of the light `PitLightOut` (field +8 of the state object of the exit light; its state 2 is the red);
  - the instance `XPITOUT`.

### 6 bis Spin Recovery level 2: the push of 2,000 N never happens (16 November 2026, evening, work item 10) [H]

In `sub_57BE30`, the levels of the pass are copied from the bytes +0x96 to +0xA2 of the car (`v408`, `v409`, `v410`: byte 1 of `v410` is Spin Recovery, byte 2 Autopit). Level 2 is set in one place only: when Autopit ≠ 0 and the "in the lane" flag is raised (`LOWORD(v410) = 0x0202`). The push (−2,000 N along the car's z axis, |Δ| ≤ 18°, off the road) requires level > 1 **and** (Autopit = 0 or outside the lane): the negation of the condition that sets level 2. The car's byte comes from the PLR bounded to [0; 1], from the cap `Allowed Spin Recovery` (1) and from the switches (at most min(1; cap)). The code is therefore dead. Certainty: strong.

### 7.8 Nearest waypoint of the aids (`sub_41AEE0`) [H]

From the waypoint of the previous pass: advances through the next one (+408) as long as the squared horizontal distance goes down, then goes back through the previous one (+404) likewise. `sub_4322E0` measures by how much the point leaves the "box" of the waypoint found (lateral overflow beyond the road widths + 88 / + 92, or the collision widths + 152 / + 156, and overflow along the segments towards the next and the previous one beyond 0.51 of their length). If it leaves it (≥ 0), all the waypoints of the kept paths (+440 < 2, or 2 when the track has more than one pit lane) are walked with a 3D distance where the height counts four times; a waypoint nearer than (overflow + 30)² and whose box contains the point better replaces the result. Without a starting waypoint, the full walk is done at once. The port looks for the nearest one by a local descent and a periodic full search (`race.c`).

### 7.9 States 2 and 3 of the stop [H]

The port tells them apart since the pits (work item 4): `race.c` gives `PIT_APPROACH` (2) before the service and `PIT_SERVICE` (3) during it; the law of the stop at the stall holds for both, the push of the mechanics is excluded in state 3 (`physics.c`, `g_ctx.pit_state`). Uncertainty 4 resolved.

### 7.10 Nearest waypoint: additions and port (16 November 2026, night, end of work item 10) [H]

- **Width parameter**: all the callers of `sub_41AEE0` pass 0: the box of the waypoint is always measured with
  the **collision widths** (`wp_dwidth`, + 152 / + 156), never with those of the road.
- **Box** (`sub_4322E0`): lateral overflow (gap along `wp_perp` beyond the width of the side), overflow along the
  segments towards the next and the previous one beyond 0.51 of their length, overflow out of the plane beyond 3 m along
  `wp_normal`; the largest of the overflows, the lateral one and the largest of the two along the segments combined as a distance
  when they are both positive; a neighbour that coincides with the waypoint (or is absent) gives 50.
- **Paths walked**: those whose `wp_branchID` is < 2 (the lap and the first pit lane), and 2 (the second
  lane) when the key `pitlanes` of the AIW's header (+ 0x1DC) exceeds 1; never the lead-ins of the stalls and of the grid.
- **Port**: `track.c` `track_nearest_wp(point, start, 0)` does this search (walk through the next then through the
  previous one, box, full walk weighted in height); the aids (`race.c` `aid_line_nearest`), the pits
  worker and the free objects (`objects.c` `wp_nearest`) call it; the port's local descent and periodic search
  are removed.
