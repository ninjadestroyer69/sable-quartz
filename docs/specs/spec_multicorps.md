# Clean-room specification — Multibody model of the player's car (phase 3, rFactor 1.255)

12 November 2026. Detailed spec planned in §7.2 of `spec_physique_inventaire.md`: §2.3 to §2.5, §4.1, §4.4, §4.10, §4.12, §6.2 phase 3 points 1 to 6, §7.1 points 2, 3, 6 and 7.

**Sources.**
- `rFactor.exe` 1.255, private copy `p1_pneu/rf.i64`. Queries `p1_pneu/q.py` (I added the command `nm` to it, a search by name), raw outputs `p1_pneu/m1.txt` to `m17.txt`.
- Decompilations already extracted for the inventory, read again for the behaviour: `physinv/dec/pm.txt`, `susp_setup.txt`, `step.txt`, `eval.txt`, `tire_force.txt`.
- The doubtful points were settled in the disassembly: residual inertia (0x57A772–0x57A7FC), creation flags of the Direct3D device (0x5F10A8–0x5F10DE), rack (0x57E009–0x57E03C), force feedback (0x581683–0x581703).
- The player's files read without modification: the 21 PM of `GameData/Vehicles` (and those of RALLYWORLD4.0), HDV and TBC of the NSC06 (Centennial), of the AE86_N2 and of the FBMW07.
- Check scripts (they read the player's files again, nothing is copied): `p1_pneu/controle/mb_order.py` (rows, order, fill-in, operations), `mb_match.py` (specialised solvers), `mb_static.py` (pose, struts, kinematics, roll), `mb_eq.py` (starting equilibrium), `mb_cond.py` (conditioning, float/double).
- Port: `game/physics.c` (10,029 lines), read without modification. Functions cited by their name.

Everything is described in my own words. The `sub_XXXXXX`, addresses and offsets are **landmarks**.

**Conventions.**
- The game's frame of reference: x to the left, y up, z towards the rear (nose towards −z). Wheels 0 FL, 1 FR, 2 RL, 3 RR.
- "Car" = the player's physics object. "Wheel" = wheel block (car + 0x448 + 0x600·i). "Body" = rigid body of the system (580 bytes in the game).
- "Carrier" of a wheel = its upright, or the rigid axle for a rear wheel that has no upright.
- "Stage" = one half of the midpoint (`spec_integrateur.md` §3). "Evaluation" = one call of `sub_57B8C0`.
- ω₀ = 288 s⁻¹; K_p = ω₀² = 82,944; K_d = 2ω₀ = 576.

**Related notes.** `spec_integrateur.md` (step, stages, criterion), `spec_suspension_coins.md` (laws of the struts, bars, third elements, wedge, `SpringRubber`), `spec_pneu_joueur.md` (§3, §6: tyre and lens), `spec_transmission_joueur.md` §5.8 (reactions), `spec_placement.md` (pose on the AIW), `spec_reglages.md` B §5 (steering control).

---

## 0. What to remember

1. **The system.** A body, 4 wheels, 2 or 4 uprights, a rigid axle if there is a `rear_axle` body, a tank body, the head. The joints of the PM (ball joint, hinge, bar) are **exact** constraints, solved at each stage by Lagrange multipliers at the level of the accelerations, with a Baumgarte correction at critical damping (ω₀ = 288 s⁻¹).
2. **Size.** All the installed PM give **34 rows** (rigid axle: 4 ball joints, 4 hinges, 14 bars) or **40 rows** (4 independent wheels: 4 ball joints, 4 hinges, 20 bars). 720 solutions per second without reduction of the step.
3. **Solver.** Matrix A = J M⁻¹ Jᵀ, symmetric, assembled body by body. The rows are reordered once (a local search that minimises Σ(rank gap)² between neighbouring joints). With this order, the LDLᵀ factorisation **creates no fill-in** for the 21 installed PM. The game even has three unrolled solvers for these three patterns; my order reproduces exactly their coded patterns (§5.4).
4. **Cost.** About 15,000 operations per stage for the NSC, 19,500 for the FBMW07, of which the factorisation: 2,660 and 4,190. On a Cortex-A9 at 444 MHz: **1.6 to 2.2 ms per frame of 1/60 s in double, 1.1 to 1.4 ms in float, 0.8 to 1 ms in NEON float** for the NSC (FBMW07: 2.1 to 2.8 / 1.4 to 1.8 / 1 to 1.2 ms). Estimate, to be measured on the Vita (§12).
5. **The game's precision.** The game stores everything in double, but it very probably computes with a **24-bit mantissa**: Direct3D 9 is created without `D3DCREATE_FPU_PRESERVE`, so the x87 FPU of the main thread switches to single precision, and the physics runs in this thread (§12.4). **Recommendation: float** for the whole multibody, without reassociation, with a switchable real type to compare in double in the PC harness. (Corrected in §19: the simulation computes at 53 bits; §20: what is stored in float and in double; the port's PC is in double.)
6. **Wheels.** The wheel body is integrated in translation, but its orientation and angular velocity are **set back** at each stage on those of the carrier, plus the scalar own rotation. The tyre's torque on the wheel's axis is removed from the body and goes to the drivetrain.
7. **Placement (`sub_578840`).** Static pose without fuel: corner loads, deflection of the tyre, wheel centres at R − δp − RH − `CGHeight` from the body's CG, base roll, toe and camber, axle oriented by its two wheels, Panhard placed above the ground, inner points, caster, bar lengths, free lengths. The PM is read **in the frame of the body's CG**.
8. **Residual inertia of the body**: I_HDV − Σ(I_PM + m·d), with **d and not d²** (disassembly 0x57A79F–0x57A7ED). Uncertainty §7.1 point 2 of the inventory resolved.
9. **Differences of the port of 12 November 2026** (Corrected on 22 November 2026: this said "of the current port"; the multibody was ported on 13 November 2026, manual "Phase 3: multibody (13 November 2026, `spec_multicorps.md` §2–§10, §14, §15; `spec_placement.md` §3.4, §3.5)", and the player's car runs it today, `physics.c` `mb_step`; §19 to §21 speak of the port's multibody) (§15): real motion ratios of 0.82 to 1.04 times c; roll stiffness of the port too high by 14 % (NSC front) to **121 %** (NSC axle); the starting car is not quite in equilibrium in the game (the NSC sinks by about 3 mm at the front in the first steps).
10. **The AI does not change.** The multibody is for the player alone.

---

## 1. Landmark functions

| Landmark | Role | Rate |
|---|---|---|
| `sub_636BF0` | reading of the PM, counting, attachments, order of the rows, choice of the solver | loading |
| `sub_5697F0` | linking of the body and bar names, `track_bar` | loading |
| `sub_6358D0` | reordering of the joints, ranks of the rows | loading |
| `sub_635D80`, `sub_622D70` | sparse pattern of A (1 wherever two rows share a body) | loading |
| `sub_633406` | three specialised solvers (objects 0xB2C1B8, 0xB2C1B0, 0xB2C1B4) | loading |
| `sub_634F80` | symbolic analysis for the general solver (index lists, fill-in) | loading |
| `sub_578840` | static placement | loading, garage |
| `sub_569A90` | caster | within the placement |
| `sub_571F60` | rack gains | within the placement |
| `sub_6356D0`, `sub_635620`, `sub_636690`, `sub_6357A0` | bar length; update of a ball joint, of a hinge, of a bar | placement; each stage |
| `sub_636A50` | solution of the joints (assembly + solver) | each stage |
| `sub_6258C0` | free accelerations of a body, right-hand side and blocks of A | each stage |
| `sub_624AE0`, `sub_624CC0`, `sub_624FA0` | right-hand side: ball joints, hinges, bars | each stage |
| `sub_623A60`, `sub_625170`, `sub_625670` | blocks of A of a body | each stage |
| `sub_6347A0` | sparse LDLᵀ factorisation and solution | each stage |
| `sub_635FC0` | reactions of the joints on the bodies | each stage |
| `sub_636170` → `sub_623410` | stage 1 of each body | each step |
| `sub_6361E0` → `sub_623640` | stage 2 of each body, criterion | each step |
| `sub_634B20`, `sub_6349D0` | rotation by a rotation vector, on the left (world) or on the right (local) | — |
| `sub_633D80` | angles (a, b, c) → matrix Ry(b)·Rx(a)·Rz(c) | — |
| `sub_622FD0`, `sub_557620`, `sub_623100` | inverse world inertia, ω = I⁻¹L, L = Iω | — |
| `sub_56BA40` → `sub_569640` | setting the wheels back on their carriers | end of each stage |
| `sub_5695E0` | own rotation torque removed from the wheel body | each stage (drivetrain) |
| `sub_576000` | struts, anti-roll bars, third elements | each evaluation |
| `sub_575720` | spring of the tank | each evaluation |
| `sub_624920`, `sub_6249C0`, `sub_624A50` | force at a point (world); force at an attachment point, + or − | — |
| `sub_57BE30` (0x57E009) | rack | once per step |
| `sub_581500` (0x581683) | rack force, average of the front lateral force | once per step |

---

## 2. Bodies

### 2.1 Inventory and masses

| Body (PM name, ignoring case) | Mass | Inertia | Remark |
|---|---|---|---|
| `body` | `Mass` − Σ PM masses of the other bodies, except `driver_head`; the tank counts in it for **0.5 kg** | `Inertia` of the HDV − Σ (PM inertia + **m·d**) of the other bodies, except tank and head (§2.3) | PM mass and inertia of `body` ignored |
| `fl_wheel` … `rr_wheel` | PM | PM, except the x axis (wheel axis) = `SpinInertia` of the wheel block at the placement | orientation slaved to the carrier (§6.5); around the axis, the drivetrain adds the disc at each step |
| `fl_spindle` … `rr_spindle` | PM | PM | missing at the rear if `rear_axle` exists |
| `rear_axle` | PM | PM | its presence decides the rigid axle |
| `fuel_tank` | 0.5 kg during the placement; 0.5 + 0.74·litres at the preparation (`sub_57F6F0`); + penalties, after each step | PM (without effect) | linked to the body by a 3D spring (§10) |
| `driver_head` | HeadPhysics file | the same | integrated with the others, without effect on the car (`spec_reglages` C §3.2) |

The unsprung masses of a corner are: wheel + upright, or wheel + ½ axle.

### 2.2 State of a body

- Position of the centre of gravity, orientation matrix R (columns = axes of the body in world; a local point p is at x + R·p), velocity v, **angular momentum L** in world.
- Quantities deduced after each update: inverse world inertia I_w⁻¹ = R·diag(1/I)·Rᵀ, then ω = I_w⁻¹·L.
- Mass, 1/mass, principal inertia (3 values), their inverses.
- Accumulators F and τ (world), reset at each evaluation.
- Copy of the state and of the efforts at the start of the stage, for the midpoint and the criterion (`spec_integrateur` §2.2, §3.3).

### 2.3 Residual inertia of the body (§7.1 point 2, resolved)

For each body other than the body itself, the tank and the head, with its position (x, y, z) relative to the body's CG **after** the placement:
- I_x −= I_PM,x + m·√(y² + z²);
- I_y −= I_PM,y + m·√(x² + z²);
- I_z −= I_PM,z + m·√(x² + y²).

It is indeed the distance, not its square: the code takes the root of the sum of the squares and multiplies it by the mass (0x57A79F–0x57A7ED). The formula is not homogeneous, but it is the game. If a moment becomes ≤ 0, the game writes "Vehicle has zero or negative inertia in at least one direction" and continues.

Values in §15.

---

## 3. Reading the PM (`sub_636BF0`, `sub_5697F0`)

### 3.1 Sections and keys

- Two passes: counting, then reading. Common line reader (`spec_physique_inventaire` §3.1). Errors written in `pmodel_error.txt`; an error stops the reading.
- `[BODY]`: `name` (required, kept in capitals; two names equal ignoring case = error), `mass` (default 1), `inertia` (3 values, default (1; 1; 1)), `pos` (default 0), `ori` (angles a, b, c, default 0), `vel`, `rot` (initial velocity and angular velocity, default 0).
- `[JOINT]`: ball joint. `[HINGE]`: hinge. `[BAR]`: bar. `[JOINT&HINGE]`: a ball joint **and** a hinge, with the same bodies.
- Keys of the joints: `name`, `posbody`, `negbody` (body names, required), `pos` (point, or **name of a body** whose position is copied), `neg` (second point, for the bars), `axis` (hinge axis).
- Initial orientation: R = Ry(b)·Rx(a)·Rz(c) (`sub_633D80`), the same convention as `spec_placement.md` §3.0. All the installed PM have a zero `ori`.

### 3.2 Attachments

Created at the end of the reading, in the order of the types (ball joints, hinges, bars), then of the files:
- **Ball joint**: a single world point `pos`. Each body receives this point in local coordinates (Rᵀ·(pos − x)). The `posbody` side marked "positive".
- **Hinge**: the axis `axis` normalised. Each body keeps the axis h in local and two perpendicular local vectors: u = h × e, with e = x if |h_x| < 0.7, otherwise e = y; then w = h × u; u and w normalised.
- **Bar**: `pos` on `posbody`, `neg` on `negbody`, and the length L = |pos − neg| of the file (recomputed at the placement).

### 3.3 Linked names

- Bodies: `body`, `fl_wheel`, `fl_spindle`, `fr_wheel`, `fr_spindle`, `rl_wheel`, `rl_spindle`, `rr_wheel`, `rr_spindle`, `rear_axle`, `fuel_tank`, `driver_head`.
- Bars: `fl_steering`, `fr_steering` (required: their end on the body's side is the rack), `fl_fore_upper`, `fl_fore_lower`, `fr_fore_upper`, `fr_fore_lower` (steering geometry, §9).
- `track_bar`: if the axle exists and **a single** bar links body and axle, it receives this name. Otherwise the file's name counts. NSC, Hammer and AE86 name it.
- Each front upright must have 4 bars towards the body not named "steering" (otherwise the message "only support independent 5-link front suspensions", and the caster is wrong).

### 3.4 System and solver

After the attachments: order of the rows (§5.3), pattern of A, trial of the three specialised solvers, otherwise symbolic analysis for the general solver (§5.4). Each body receives the pointers to A and to the right-hand side.

---

## 4. Joints

Notations for a joint between P (`posbody`) and N (`negbody`):
- attachment point x_P = x_P,cg + R_P·p_P (world); r_P = R_P·p_P;
- velocity of the point v_P + ω_P × r_P;
- **free acceleration** of the point: a_P + α_P × r_P + ω_P × (ω_P × r_P), with a_P = F_P/m_P and α_P = I_w⁻¹·(τ_P − ω_P × L_P), F and τ being **all the efforts of the evaluation, drivetrain reactions included, without the reactions of the joints**;
- S_P(point) = free acceleration + K_d·velocity + K_p·position, for a point;
- the reactions are + on P, − on N.

### 4.1 Ball joint (3 rows)

- Constraint: x_P − x_N = 0.
- Right-hand side of the 3 rows: S_N − S_P (world components).
- Row k: linear part e_k, angular part r × e_k on each body.
- Reaction: force λ (3 components) at the point, + on P, − on N.

### 4.2 Hinge (2 rows)

- Frame: the axis h_N of N and two vectors p, q perpendicular to h_N, carried by N. At each stage, the vector u of P is expressed in the frame of N (ref), then q = h × ref and p = q × h, without renormalisation: they stay unit vectors as long as the axes of the two bodies stay aligned (`sub_636690`). Row 1: p; row 2: q; h = p × q.
- Constraint in velocity: (ω_P − ω_N)·p = 0 and (ω_P − ω_N)·q = 0.
- Position error: rotation vector e that brings the axis of P onto that of N, of axis h_P × h_N normalised and of angle arccos(h_P·h_N) (zero if the dot product exceeds 1).
- Right-hand side, row p: −[p·(α_P − α_N) + K_d·p·(ω_P − ω_N) + K_p·p·e] minus the rotation terms of p, q with N: for each body B, −(q·ω_B)(h·ω_B) on row p and +(p·ω_B)(h·ω_B) on row q, with the sign of the side. It is the exact derivative when p and q are carried by N.
- Reaction: torque λ₁·p + λ₂·q, + on P, − on N.

### 4.3 Bar (1 row)

- n = (x_P − x_N)/|x_P − x_N|, recomputed at each stage (`sub_6357A0`).
- Constraint: n·(x_P − x_N) − L = 0.
- Right-hand side: n·S_N − n·S_P + K_p·L.
- The velocity term of n (|ḋ|² − (n·ḋ)²)/|d| **does not exist**: only the stabilisation catches up this approximation. To be reproduced as it is.
- Reaction: λ·n at the point of P, −λ·n at that of N.

### 4.4 Disabled joint

- A bit (rank field reused as a flag after the reading) disables a joint, for example when a wheel is torn off (`spec_physique_inventaire` §7.1 point 13).
- Its rows stay in A, but become identity rows with a zero right-hand side (`sub_635F60`): λ = 0, no reaction.

---

## 5. Solver

### 5.1 Assembly (at each stage, `sub_636A50`)

1. Zero in A and b.
2. Update of the geometry of each joint (`sub_6369E0`): world points, n of the bars, p and q of the hinges.
3. For each body: a = F/m, α = I_w⁻¹(τ − ω × L); addition of the right-hand side of each attachment (§4); addition of the blocks of A.
4. Block of A for two rows r and s carried by the same body B:
   σ_r·σ_s·[(1/m_B)·l_r·l_s + g_rᵀ·I_w,B⁻¹·g_s],
   where l is the linear part (e_k or n, 0 for a hinge), g the angular part (r × l, or p, q for a hinge), σ = ±1 according to the side. A is the sum over the bodies. Only the lower triangle is filled (A is symmetric).
5. Rows of the disabled joints (§4.4).
6. Solution of A·λ = b.

The constants K_p and K_d are two globals set by the initialisation of the player's physics (`sub_581220`, 0x581277–0x581289: 82,944 and 576). Their default values are 16,384 and 256 (ω₀ = 128).

### 5.2 Size

| PM | Ball joints | Hinges | Bars | Rows N | The game's solver |
|---|---|---|---|---|---|
| NSC06, Hammer, Hammer_PC, AE86_N2, Panoz GTS, A6_SUSP_ER, FREIGHTLINER, KENWORTH | 4 | 4 | 14 | **34** | B (0x62F93D) |
| base Rhez 2005 (ball joint of a torque tube) | 5 | 4 | 11 | **34** | A (0x62B453) |
| all the others (FBMW07, Formula IS, Panoz, rF3, Rhez 2006, `doublewishbone.pm`…) | 4 | 4 | 20 | **40** | C (0x6259BE) |

Bodies: 10 with an axle (of which 8 linked), 11 without (of which 9 linked).

### 5.3 Order of the rows (`sub_6358D0`)

It does not change the exact solution. It fixes the pattern of A, hence the fill-in, the roundings and the choice of the specialised solver. To reproduce it, it is short:
1. List of the joints: ball joints, then hinges, then bars, each in the order of the file. Size 3, 2 or 1.
2. Neighbouring pairs: two joints that share at least one body.
3. Initial position = rank in the list; row rank = sum of the sizes that come before; cost = Σ over the pairs (rank₁ − rank₂)².
4. Local search, repeated as long as a pass improves: for each joint, move it up by one place as long as the cost **goes strictly down**; otherwise go back and move it down by one place as long as the cost goes down. An attempt that does not lower it is cancelled.
5. The final ranks are stored in the joints. N = Σ sizes.

Check: my implementation (`mb_order.py`) reproduces **exactly** the pattern coded in the three specialised solvers (§5.4), for the 21 PM of the game and the PM of RALLYWORLD4.0. Order obtained for the NSC: ball joints RL, RR, hinges RL, RR, ball joint and hinge FL, ball joint and hinge FR, 3 axle arms, `track_bar`, 5 bars FL, 5 bars FR.

### 5.4 Factorisation and solution

- **Pattern.** A(r, s) ≠ 0 if r and s belong to joints that share a body.
- **General solver** (`sub_634F80` at the loading, `sub_6347A0` at each stage): LDLᵀ factorisation without pivoting, in the order of §5.3, on the non-zero and fill-in positions only, then forward and back substitution. For each row i: D_i = A_ii − Σ_k L_ik²·D_k; for each non-zero j > i: L_ji·D_i = A_ji − Σ_k L_jk·D_k·L_ik; then L_ji = (L_ji·D_i)/D_i. The indices are stored on one byte: N ≤ 255.
- **Specialised solvers**: three objects built at the start (0x6721F6–0x67220F). Each tests the strictly upper pattern of A, row by row, coded in run lengths (non-zeros, zeros, non-zeros…), and accepts it if it is identical (N = 34, 34 or 40). They do the same computation, unrolled. They bring only speed: the port can make do with the general solver.
- **Zero fill-in.** With the order of §5.3, none of the 21 PM creates fill-in: the profile of the rows is enough ("skyline" storage or by lists).

| | Rows | Non-zeros (lower triangle, diagonal included) | Bandwidth | Factorisation | Forward + back substitution |
|---|---|---|---|---|---|
| Axle (NSC, AE86) | 34 | 246 | 23 | 1,436 mul + 1,190 add + 34 div | 526 mul + 492 add |
| Independent (FBMW07) | 40 | 330 | 26 | 2,240 mul + 1,910 add + 40 div | 700 mul + 660 add |

### 5.5 Reactions (`sub_635FC0`)

After the solution, at each stage: ball joint → force λ at the point; hinge → torque λ₁p + λ₂q; bar → λ·n at both points. They are added to the efforts of the bodies before the integration (§6). The signed λ of a bar also serves for the force feedback (§9.3).

---

## 6. A stage, and the integration of each body

### 6.1 Order of a stage

After the evaluation of the efforts (`sub_57B8C0`, `spec_integrateur` §3.2):
1. stage 1: saving of the scalars (rotations of the wheels, anchors, engine, shaft); stage 2: their restoring (`sub_56B5A0`);
2. drivetrain (`sub_573720`): the own rotation torque is removed from each wheel body (§6.4), the locks are solved, the own rotations advance, the reactions go onto the bodies (§8.5);
3. joints (§5), then reactions;
4. integration of each body, in the order of the file (§6.2, §6.3);
5. setting the wheels back on their carriers (§6.5).

### 6.2 Stage 1 (`sub_623410`, duration h/2)

For each body: saving of x, R, v, L and of the efforts F, τ; then
- x += v·(h/2) (old velocity);
- v += (F/m)·(h/2);
- R ← Q(ω·h/2)·R, Q(θ) being the exact rotation of axis θ/|θ| and of angle |θ| (Rodrigues; nothing if θ = 0);
- L += τ·(h/2);
- I_w⁻¹, then ω = I_w⁻¹·L.

### 6.3 Stage 2 (`sub_623640`, duration h)

- Criterion of the body, with the saved F₀, τ₀ and the F, τ of the middle (`spec_integrateur` §2.2; 128·m and 128·I_min).
- From the saved state: x = x₀ + v_m·h; v = v₀ + (F_m/m)·h; R = Q(ω_m·h)·R₀; L = L₀ + τ_m·h; then I_w⁻¹ and ω.
- No reorthonormalisation of R, neither in the game nor here.

### 6.4 Own rotation torque (`sub_5695E0`)

T = a·τ, a being the wheel's axis (first column of R of the wheel body). τ −= a·T. T becomes the tyre torque τ_i of the drivetrain (`spec_transmission_joueur` §5.1).

### 6.5 Setting the wheels back (`sub_56BA40` → `sub_569640`)

At the end of each stage, for each wheel present, carrier = upright, or axle:
- R_wheel = R_carrier [· Q(buckle) if the wheel is buckled] · Rx(φ), φ = own rotation angle (wheel+0xC4), Rx = rotation on the right around the local x axis; Q(buckle) = the rotation of the wheel's vector (+0x1F0, +0x1F8, +0x200) in the carrier's axes, the same for the four wheels (`sub_6349D0`, 23 November 2026; `spec_annexes_physique` §7.5);
- ω_wheel = ω_carrier + Ω·a, Ω = own rotation speed (wheel+0xD4);
- L_wheel = I_w·ω_wheel;
- the position and the velocity of the wheel body are not touched: the ball joint holds them.

Torn-off wheel (byte wheel+0x1EC): its body and a second linked body (probably the carrier) are put at the origin, at rest. The rest belongs to `spec_degats_joueur`.

---

## 7. Static placement (`sub_578840`)

It is called at the loading, after the reading of the HDV, of the setup and of the PM (`spec_physique_inventaire` §2.6), and at each change of setup in the garage. All the positions of the PM are read **in the frame of the body's CG**: the body stays at the origin, with identity orientation; only the other bodies and the points of the joints move. Order:

1. **Positions of the wheels** (model's frame): x and z of the tyre centres of the 3D model, then `AlignWheels`, `CenterWheelsOnBodyX`, `FrontWheelTrack`, `RearWheelTrack`, `LeftWheelBase`, `RightWheelBase` (`spec_physique_inventaire` §4.3, `spec_placement` §3.1). The game also computes a weighted sum of the 8 coordinates (field car+0x2BB0), with no physical use found.
2. **Reference plane**: y = Y₀ − `GraphicalOffset.y`, Y₀ = 0.
3. **Tyres**: radius R and stiffness k_p of the fitted compound, **at the setup's pressure** (`sub_583D50`). Without a compound: R = 0.325 m and k_p = 275,000 N/m. Provisional centres: y = plane + R − RH.
4. **Masses**: tank forced to 0.5 kg; mass of the body (§2.1).
5. **Aimed CG T** (everything except the fuel):
   - x_T = x_G + `CGRight`·(x_D − x_G) and z_T = z_AV + `CGRear`·(z_AR − z_AV), x_G, x_D, z_AV, z_AR being the averages of the wheels;
   - y_T = plane + [m_u·(U_y − plane) + M_caisse·`CGHeight`]/(M_caisse + m_u), with m_u and U the mass and the CG of the unsprung bodies (wheels and uprights at their wheels, axle at the PM + average displacement of the rear wheels) **and** of the tank at 0.5 kg, placed at the middle of the rear wheels + `FuelTankPos`, plane + `FuelTankPos.y` − g/`FuelTankMotion`₀.
6. **The body's CG** B = T − (m_u/M_caisse)·(U − T), so B_y = plane + `CGHeight` exactly. Vector body → origin of the model: d = (GO.x − B.x; −B.y; GO.z − B.z). Positions of the wheels relative to the body's CG: model + d.
7. **Corner loads**: W = (M_caisse + 0.5)·g. Shares estimated with an approximate sprung CG, z_s = 0.5·z_tank/(M_caisse + 0.5) − d_z (likewise in x): rear = (z_AV − z_s)/(z_AV − z_AR), right = (x_G − x_s)/(x_G − x_D). Then W_FL = W(1 − rear)(1 − right), W_FR = W(1 − rear)right, W_RL = W·rear(1 − right), W_RR = W·rear·right. The gap with the true sprung CG is of the order of 0.1 % (`spec_suspension_coins` §2).
8. **Deflected tyre and wheel centres**: δp_i = (g·m_ns,i + W_i)/k_p,i; wheel centre at y = R_i − δp_i − RH_i − `CGHeight` from the body's CG. Ground under the corner: −`CGHeight` − RH_i.
9. **Rigid axle** (if it exists):
   - position = PM + average of the displacements of the two rear wheels;
   - orientation: x axis = (RL − RR) normalised; reference point = the body point of a body–axle ball joint, if there is one (shifted by the same displacement), otherwise 1 m in front of the axle; f = axle − reference, y = f × x normalised, z = x × y; R = (x, y, z);
   - the axle point of this ball joint is put back on its body point;
   - the body points of the body–axle bars are shifted by the average displacement (in height too; `CorrectedInnerSuspHeight` does not apply to them);
   - `track_bar`: ground interpolated linearly in x between the RL and RR contacts (wheel centre − loaded radius); body point at ground(x) + value of **`RightTrackBar`**, axle point at ground(x) + value of **`LeftTrackBar`**. The height of the body point minus the value is kept for the settings in the pits (`sub_56A030`: new height = this base + new value, then length and direction of the bar recomputed).
10. **Wheels and uprights**, for each corner:
    - base orientation: that of the axle for a rear wheel of an axle; otherwise a **base roll** ρ = −½[atan2(RH_FL − RH_FR, x_FL − x_FR) + atan2(RH_RL − RH_RR, x_RL − x_RR)] around z;
    - then a **local** rotation by the rotation vector (0; ±½·toe; ∓camber): + for the left wheels on y, − for the right ones; −camber on the left, +camber on the right (`sub_6349D0`, applied on the right of the matrix). `ToeIn` is the total toe of the axle. Negative camber = top of the wheel towards the car;
    - displacement Δ = new centre − PM centre. Its vertical component is replaced, **for the inner points only**, by `FixInnerSuspHeight` (if it is anything other than −1), then by `CorrectedInnerSuspHeight` − `CGHeight` (if it is anything other than −1; it wins);
    - upright: same orientation as the wheel; position = new centre + R_wheel·(PM offset upright − wheel). Its points (ball joints, steering arms) thus follow the wheel in rotation and in translation;
    - body points of the body–upright bars (arms **and** steering link): + Δ (vertical possibly replaced);
    - wheel of an axle: the frame of the hinge on the axle's side is rewritten so that the turned wheel satisfies it, and the axle point of the ball joint is placed at the wheel centre. The angles stay in the wheel.
11. **Inertias**: x axis of each wheel = `SpinInertia`; residual body (§2.3).
12. **Caster** (`sub_569A90`, front only): among the 8 ends of the 4 body–upright bars not "steering", the two closest pairs of points give the ball joints (upper = the higher). The upper point is moved back and the lower point forward by v = ½[tan(caster)·(y_h − y_b) − (z_h − z_b)]. The wheel centre and the steering arm do not move.
13. **Rack gains** (`sub_571F60`, §9.1).
14. **Lengths** of all the bars = current distance; update of all the joints. The configuration is compatible with the joints.
15. **Struts** (§8.1): points, c, δ, L₀ (`spec_suspension_coins` §5).
16. **Wedge**: previous value = 0, factor −c_RL·`WedgePushrod`, then application of the setup's value (`spec_suspension_coins` §5).

The starting pose assumes that the strut carries W_i through its vertical component c. As the true motion ratio is not c, the car is **not exactly in equilibrium** at the first step (§15, row "equilibrium gap"). It is the game's behaviour.

The placement on the track (`spec_placement.md`) comes next: it translates and turns the whole.

---

## 8. Efforts on the bodies

### 8.1 Struts (`sub_576000`)

- Points: P_s = wheel centre + `PushrodSpindle`, stored in the frame of the **carrier**; P_b = wheel centre + `PushrodBody`, stored in the frame of the **body**. The offsets are added in the car's axes, without rotation.
- At each evaluation, corner attached (byte wheel+0x228): n = (P_s − P_b)/|P_s − P_b|, L = |P_s − P_b|, extension speed = n·(v(P_s) − v(P_b)) with the point velocities of the two bodies.
- x = L₀ − L, v = −dL/dt. Effort F of `spec_suspension_coins` §0.1 and §2 (spring, continuous damper, bump stops).
- Anti-roll bar: F_G += K·(L_D − L_G), F_D −= K·(L_D − L_G), if both corners are attached.
- Third element (if active): x₃ = ½(x_G + x_D), v₃ = ½(v_G + v_D), ½·F₃ added to each strut.
- Application: +F·n to the carrier at P_s, −F·n to the body at P_b.

All the laws and coefficients of phase 1 are kept; only the inputs change (true length, true speed) and the point of application.

### 8.2 Tyre on the wheel body

The tyre stays that of `spec_pneu_joueur.md` §3, with:
- C, v_C: centre and velocity of the **wheel body**; ω_b its complete angular velocity (carrier + own rotation); a its x axis;
- contact by lens and ground grid (§8.3): d, P, n;
- normal force n·Fz at the centre C, with Fz = k·d − `Damper`·(v_C·n) + rim (the tyre's `Damper` is finally used);
- slip forces at the point P + L·t, t = √g·`PneumaticTrail`·Fz (`sub_624920`): the self-aligning torque **emerges** from the arm t, through the upright and the steering link;
- rolling resistance torque on the wheel body; its component on the axis goes to the own rotation (§6.4), the rest to the carrier through the hinge.

### 8.3 Lens and ground grid

> **Correction of 16 November 2026** (`spec_sol_hat.md` §4.3): the diagonal of each cell goes from the corner (column + 1, row) to the corner (column, row + 1); the twelve conditional halves and their six exact tests are listed there, and these tests are not always conservative (the port therefore applies them instead of testing the 18); the probes (corners, points, contact) and their previous triangles are described there.

Lens: `spec_pneu_joueur.md` §6 (sphere of radius r(ω), cut on the side where the axis goes down by a second sphere). Grid, specified here (`sub_56DD80`):
- step p = max(√2·h_w; 0.22 m), h_w = 0.45·`Width`;
- mesh of 3p aligned on the world: X₀ = ⌊x_low/3p⌋·3p, X₁ = X₀ + 3p, likewise in z, (x_low, z_low) being the lowest point of the sphere;
- 4 probes at the corners of the mesh, from C.y + 0.1 m downwards: they give "hint" triangles for the following probes;
- the 4 columns of the grid: {X₀ − p, X₀, X₀ + p, X₁ − p} if x_low < X₀ + p; {X₀ + p, X₁ − p, X₁, X₁ + p} if x_low ≥ X₁ − p; otherwise {X₀, X₀ + p, X₁ − p, X₁}. Same rule in z. The low point is therefore always in the central cell;
- height of each point: vertical probe from C.y + 0.1 m, plus the material's relief (A/4)(sin kx + sin kz); without ground: C.y + 0.1 − 100 m;
- 9 cells, 18 triangles. 6 are always tested; 12 only if a test in x + z or in x − z (thresholds 2.414·p and 1.414·p) says that the lens can reach them. The tests are very probably conservative: testing the 18 gives the same contact;
- the deepest gives d, P, n = (C − P)/|C − P|; the material is that of the triangle under P.

### 8.4 Brake and drivetrain: reactions on the carriers

Taken from `spec_transmission_joueur.md` §5.8, now applied to the true bodies, weighted by s/R of the segments:

| Body | Torque received |
|---|---|
| wheel body | +(τ_i + B_i + δ_i·q·T_g) on its axis |
| carrier (upright, or axle at the rear) | −B_i on the wheel's axis: the brake loads the carrier, hence the **anti-dive** through the geometry of the arms |
| axle (or body without an axle) | −Σ δ_i·q·T_g on the axes of the driven wheels |
| drive shaft | (ρ·T_g/final drive)·z removed from the axle in rear-wheel drive (or from the body) and added to the body: the axle turns around z and loads the RL wheel under traction |
| body | (T_e + F) on z at the start of the stage, −T_g·z per segment |

### 8.5 Other efforts

Aerodynamics, body–ground and body–scenery contacts, hits of the 40 Hz pass, aids: on the body, as today. Gravity on each body (9.81 m/s²).

---

## 9. Steering

### 9.1 Gains (`sub_571F60`, at the placement)

- u = (upper ball joint − lower ball joint)/|…|, taken at the upright ends of `f?_fore_upper` and `f?_fore_lower`, after the caster.
- P = upright end of `f?_steering`, in the frame of the body.
- G_i = |sin L_max|·[u_y·(P_z − upper_z) − u_z·(P_y − upper_y)], the x component of u × (P − upper).
- L_max = top of `SteerLockRange` (rad); x_rest,i = local x of the body end of the steering link.

### 9.2 Rack (`sub_57BE30`, once per step)

- f = u₁·L(v)/L_max (`spec_reglages` B §5).
- Local x of the body end of each steering link = x_rest,i + G_i·f. Only x changes; the length of the steering link does not change.
- The angle of each wheel **results from the joints**: Ackermann, bump steer, caster, camber in steering. At small angles, angle ≈ (sin L_max/L_max)·u₁·L(v).

### 9.3 Force feedback (`sub_581500`, once per step)

- Rack force = signed λ of `fl_steering` − signed λ of `fr_steering` (car+0x1E94).
- Moving average over 4 steps of (final lateral force FL + FR) × 0.25 (car+0x1EC0).
- The Vita has no force feedback: these two quantities serve only for a possible display.

---

## 10. Tank and head

- Tank (`sub_575720`): anchor = middle of the rear wheels + `FuelTankPos`, at the reference plane, in the frame of the body. Force = k·(anchor − tank) + c·(v_anchor − v_tank), k = `FuelTankMotion`₀·m, c = 2·`FuelTankMotion`₁·√(k·m). Reaction on the body at its anchor point. Mass updated after each step (`spec_freins_moteur` §5).
- Starting position: anchor − g/`FuelTankMotion`₀ in height (static sag).
- Head: unchanged (the port's `head_step`), it does not react on the car.

---

## 11. Structure landmarks (for the debugging)

| Data | Where |
|---|---|
| body (580 bytes): name +0, position +4, orientation +28 (rows), velocity +100, ω +124, L +148, mass +172, 1/m +180, inertia +188, inverses +212, I_w⁻¹ +236, F +308, τ +332, saves +356…+544 | `sub_624610`, `sub_623410` |
| attachments per body: ball joints +556/+560 (56 bytes), hinges +564/+568 (132 bytes), bars +572/+576 (88 bytes); A +552, b +548 | `sub_6232C0`, `sub_623310`, `sub_6233C0` |
| system: bodies +0/+4, ball joints +8/+12, hinges +16/+20, bars +24/+28, N +32, A +36/+40, b +44, specialised solver +48 | `sub_636BF0` |
| in the car: system at +0x1DE0; body +0x1E24; axle +0x1C48; tank +0x390; head +0x3A4 | `sub_5697F0` |

---

## 12. Cost on the Vita and choice of the precision

### 12.1 Operations per stage

Count made from the structures of §4–§6 (assembly and right-hand side estimated per block; factorisation and solution exact, `mb_order.py`). "flops" = additions and multiplications.

| Item | NSC (34 rows, 10 bodies) | FBMW07 (40 rows, 11 bodies) |
|---|---|---|
| geometry of the joints | 1,100 + 14 √ + 14 ÷ | 1,400 + 20 √ + 20 ÷ |
| free accelerations | 300 | 330 |
| right-hand side | 2,300 + 4 arccos | 2,900 + 4 arccos |
| assembly of A | 4,000 | 5,500 |
| LDLᵀ factorisation | 2,626 + 34 ÷ | 4,150 + 40 ÷ |
| forward and back substitution | 1,018 | 1,360 |
| reactions | 700 | 900 |
| integration of the bodies and criterion | 1,950 + 10 × (√, ÷, sin, cos) | 2,150 + 11 × (√, ÷, sin, cos) |
| setting the wheels back | 240 + 4 × (sin, cos) | 240 + 4 × (sin, cos) |
| struts in 3D | 520 + 4 √ + 4 ÷ | 520 + 4 √ + 4 ÷ |
| **total** | **≈ 14,800 flops**, 42 √, 66 ÷, 28 sin/cos, 4 arccos | **≈ 19,500 flops**, 52 √, 80 ÷, 30 sin/cos, 4 arccos |

720 stages per second (2 per step of 1/360 s), plus the stages of the step reductions (kerbs, hits: up to +50 % locally). Tyres, aero, drivetrain: already in the port, not counted.

### 12.2 Estimated time on a Cortex-A9 at 444 MHz

Assumptions (VFPv3 and NEON of the Cortex-A9; the double is **hardware** in VFP, not emulated; NEON does only float):
- scalar double: about 4 cycles per flop in this irregular code (VMUL.F64 issued every 2 cycles, dependent chains, indirect indices); √ 32, ÷ 29, libm sin/cos 150 to 250 cycles;
- scalar float: about 3 cycles per flop (same chain latencies, multiplication issued at each cycle); √ and ÷ 15 to 17; sinf/cosf 60 to 100;
- NEON float: about 1.5 cycles per flop on the vectorisable ¾ (3×3 blocks, dot products of the rows, geometry).

| | NSC: per second | NSC: per frame of 1/60 s | FBMW07: per second | FBMW07: per frame |
|---|---|---|---|---|
| double | ≈ 50 M cycles (11 % of a core) | **1.6 to 2.2 ms** | ≈ 64 M (14 %) | **2.1 to 2.8 ms** |
| scalar float | ≈ 35 M (8 %) | **1.1 to 1.4 ms** | ≈ 46 M (10 %) | **1.4 to 1.8 ms** |
| NEON float | ≈ 23 M (5 %) | **0.8 to 1 ms** | ≈ 30 M (7 %) | **1 to 1.2 ms** |

- Memory: less than 10 KB of state and matrix per car (sparse A: 246 or 330 values). Everything fits in the L1 cache.
- These are estimates. Vita3K does not measure time. **To be measured on the Vita** with a bench: the NSC at rest on 4 wedges, 7,200 stages in float then in double, timed by `sceKernelGetProcessTimeWide`.

### 12.3 What the float risks

| Risk | Order of magnitude | Consequence |
|---|---|---|
| World positions (track up to ±2 km) | step of 6·10⁻⁵ m around 1,000 m; × K_p = 5 m/s² of noise on the constraint acceleration | the game has the same noise (§12.4); local to the contact point, without drift |
| Drift of the orientation | R is never reorthonormalised; 720 products per second, relative error 6·10⁻⁸ each | the game drifts the same way; to be watched in the harness (‖RᵀR − I‖) |
| Arccos of the hinge error | angle step 3.5·10⁻⁴ rad near 0; × K_p = 29 rad/s² | same quantisation in the game; a form atan2(|h_P×h_N|; h_P·h_N) would be more accurate but would move away from the game |
| Conditioning of A | κ = 1.1·10⁴ (NSC), 3.6·10⁴ (FBMW07); 8.3·10² and 2.9·10³ after scaling of the diagonal | λ in float to within 2 to 9·10⁻⁵ (`mb_cond.py`, 20 right-hand sides): 0.5 N out of 5,000 N |
| Stability at ω₀ = 288 | ω₀·h = 0.8; the midpoint damps the constraint error by a factor of 0.52 per step | a property of the gains, independent of the precision; a reduction of the step strengthens it |
| Slow quantities | thermal equilibria that stall at 360 Hz | already in double in the port; outside the multibody |

Do not compile the multibody with `-ffast-math`: the reassociation changes the order of the sums of the LDLᵀ and of the criterion. Flushing the denormals to zero has no effect here.

### 12.4 What the game really computed

- The C library sets the x87 FPU to 53 bits at the start (`_controlfp_s`, 0x64C0C7).
- The creation of the Direct3D 9 device passes the flags 0x20, 0x40, 0x50 or 0x80, **never `D3DCREATE_FPU_PRESERVE` (0x2)** (0x5F10A8–0x5F10DE). Without this flag, Direct3D 9 puts the calling thread in single precision and does not give it back.
- The simulation (`sub_4625A0`) runs in the main loop (`sub_463F90`), the same thread as the rendering and `Present` (`spec_perf.md` §2.1).
- So, very probably, each x87 addition, multiplication, division and root of the game is rounded to **24 bits of mantissa**, with the extended exponent; the stored doubles have only 24 significant bits. The library's sin, cos, arccos stay precise.
- **The Vita's float is therefore closer to the game than the double.** The remaining differences: intermediate roundings (x87 double rounding), maths library, exponent range. A bit-for-bit reproduction is impossible anyway.
- To be confirmed, outside this work: read the FPU control word in the game's `sub_581500` while it runs, with a debugger.

### 12.5 Recommendation

**Float (32 bits) for the whole multibody**: state of the bodies, joints, A, λ, struts, contact.
1. Faithfulness: it is, very probably, the real precision of the game (§12.4). The double does not bring closer to the game.
2. Sufficient precision: error of λ of the order of 10⁻⁴ in relative terms; the stabilisation at ω₀ = 288 does not depend on the precision.
3. Cost: about 35 % less in scalar, half with NEON; the double would cost 1.6 to 2.8 ms per frame.
4. Precautions: no reassociation; no reorthonormalisation (the game does none), but a measurement of ‖RᵀR − I‖ in the harness; a switchable type `mb_real` to compile the PC harness in double and compare the two.
5. Keep in double what already is in the port for other reasons (oil, water, tyre temperatures, wear), noting the corollary of §16 point 1.

---

## 13. The port today and the move to the multibody

(Corrected on 22 November 2026: "today" is 12 November 2026, before the porting of the next day, manual "Phase 3: multibody (13 November 2026, `spec_multicorps.md` §2–§10, §14, §15; `spec_placement.md` §3.4, §3.5)"; the vertical model of §13.1 is gone, the player's car runs the multibody, `physics.c` `mb_step`. Kept as the history of the plan.)

### 13.1 What `physics.c` does (read on 12 November 2026)

- A `Car` body (position of the model's origin, `rot`, `vel`, `avel`, diagonal inertia in body axes), semi-implicit Euler at 360 Hz in `step`, `R += h·[ω]×R` then `orthonormalize`.
- Scalar wheels without mass: `Wheel.omega`, `roll`.
- Strut brought back to vertical at the hub (`Leg`, field `w->leg`): x = `x_ref` + c·`xs`, `xs` being the spring's share of the travel, tyre **in series** (`tyre_series`), speed by finite difference; load = `rest_load` + `spring`·`xs` + c·(damper + bump stops + bar + ½ third element); the effort is vertical at the hub.
- Contact: a vertical ray under the hub (`track_surface`, `GROUND_REACH`); frame of the tyre taken from the front of the body, from the steering `c->steer` and from the toe.
- Camber: setup + `camber_gain`·`xs` + caster/kingpin inclination when steering, `pm_wishbone` estimating gain, kingpin and roll centre on the raw PM.
- Lateral force applied at the roll centre, longitudinal at the contact; pneumatic trail as an offset.
- Rigid axle: ± shaft torque/track added to the load (`live_axle`).
- Tank: point mass at the anchor (`tank_apply`).
- `geometry()` imposes the dimensions only if `AlignWheels`.
- `place_core` raises the body by the average of (radius − hub).

### 13.2 What disappears (player only)

| Today | Replaced by |
|---|---|
| `tyre_series`, `w->xs`, `x_ref`, `preload`, `sag`, `rest_load`, `d_ref`, `leg_x`/`leg_v` by finite difference | true strut length L₀ − L and instantaneous speed (§8.1); the tyre has its own deflection on the wheel body |
| load `w->load` taken from the strut | Fz of the tyre (k·d − `Damper`·v + rim) |
| Euler integration of the body at the end of `step`, `orthonormalize` | integration of all the bodies (§6), within the midpoint of phase 2 |
| `pm_wishbone`, `camber_gain`, `kpi`, `roll_center`, caster in `step` | real orientation of the wheel body, γ = arcsin(a·n) |
| steering `c->steer` applied to the tyre's frame, toe added | rack (§9); the angle comes out of the joints |
| lateral force at the roll centre, ± torque/track of the axle | forces at the point P + L·t of the wheel body; reaction of the shaft on `rear_axle` |
| `tank_apply` (point mass, inertia μd²) | tank body on a spring (§10) |
| `geometry()`, raising of `place_core` | rules §4.3 of the inventory, placement §7, then `spec_placement` |
| `w->motion_ratio`, `w->spring` of the player | emergent motion ratios (§15) |

### 13.3 What plugs in where

| Law of phase 1 | Place in the multibody |
|---|---|
| `Leg`, `leg_damper`, `leg_stops`, `bar_k`, `third[]`, wedge, `SpringRubber` | equivalent of `sub_576000`, at each evaluation, between carrier and body |
| tyre: `tyre_eval`, slips, anchor, `tyre_deflection`, `tyre_growth` | equivalent of `sub_56DD80`, inputs taken from the wheel body and from the lens |
| `tyre_after`, `brake_disc`, `after_pass` | unchanged; speed of the carrier for the cooling of the brakes, 3D velocity of the wheel body for the tyre |
| `trans_pass` | torque τ_i extracted from the wheel body (§6.4); reactions of §8.4 |
| brake control, aids, `player_steer` | unchanged; `player_steer` gives u₁·L(v), the rack does the rest |
| `aero_heights`, `body_ground`, `player_aero`, `coll_pass` | efforts on the body |
| `head_step` | unchanged |

The multibody state must live **outside** `Car` (a static structure of the player alone): `phys_state_save`/`phys_state_load` copy `Car` at each switch to an AI (`ai.c`), and the AI does not need it. `phys_pose`, `phys_body` and `phys_wheels` read the body and the wheel bodies (steering, camber, travel relative to the body).

### 13.4 What the AI keeps

Its whole model: `step_ai`, `integrate_ai`, `ai_tyre`, `ai_driveline`, its fields of `Wheel` (`spring`, `bump`, `rebound`, `motion_ratio`, `toe`, `ai_*`), `geometry()` if the AI still depends on it, and the common reading of the files. Neither bodies nor joints. `aicap` must stay identical byte for byte.

---

## 14. Advised porting order

1. **Complete reading of the PM and placement, without dynamics.** Structures of bodies and joints, `pos=<body>`, names, order of §5.3, placement §7. Check without driving against §15 (loads, deflections, heights, c, L₀, inertia, Panhard).
2. **Isolated dynamic core** in the harness: bodies, joints, assembly, LDLᵀ in profile, reactions, integration. Tests: pendulum on a bar (energy, length drift), NSC car on wedges (static λ = loads), float against double.
3. **Midpoint of phase 2** extended to all the bodies; reduction criterion on all the bodies; setting the wheels back.
4. **Struts, bars, third elements, wedge** on the true geometry; car placed on a provisional contact (the current ray, applied to the wheel body). Check: initial sinking and fuel (§15).
5. **Tyre on the wheel body**: frame, Fz with `Damper`, forces at P + L·t, rolling torque, extraction of the own torque, brake and drivetrain reactions on the carriers.
6. **Lens and 4×4 grid.**
7. **Rack**, force feedback (display only), tank body, residual inertia.
8. Driving validation: NSC at Brianza_JR (level 0), then AE86 and FBMW07. `sim.exe wall` will change: a new reference to be accepted by the user. `aicap` unchanged.

---

## 15. Check values

The player's files, default setup of the HDV, pose **without fuel**. NSC: `NSC06_Centennial.hdv`; its level 0 (Brianza_JR) adds only the front wing. Positions of the wheels: those of the PM with the dimensions imposed by the HDV (the three cars impose tracks and wheelbases; only the ratios count here). `mb_static.py`, `mb_eq.py`.

### 15.1 Masses and loads

| | NSC06 | AE86_N2 | FBMW07 |
|---|---|---|---|
| `Mass`; other bodies (tank 0.5 included); body | 1,573.86; 226.50; **1,347.36 kg** | 815.0; 117.30; **697.70 kg** | 603.0; 99.30; **503.70 kg** |
| HDV inertia (pitch, yaw, roll) | 2,507.7; 3,000.0; 474.6 | 1,068.9; 1,159.2; 208.5 | 665; 761; 130 |
| **Inertia of the body (m·d, game)** | **2,165.5; 2,636.9; 339.4** | **911.2; 989.7; 147.7** | **508.4; 590.4; 56.5** |
| (if it were m·d²) | 2,025.9; 2,446.8; 377.6 | 858.7; 920.7; 168.9 | 421.7; 470.3; 76.6 |
| Sprung weight W; rear, right shares | 13,222.5 N; 0.46826; 0.44159 | 6,849.3 N; 0.38379; 0.5 | 4,946.2 N; 0.56543; 0.5 |
| W_i FL / FR / RL / RR (N) | 3,926.1 / 3,104.8 / 3,457.4 / 2,734.2 | 2,110.3 ×2 / 1,314.3 ×2 | 1,074.7 ×2 / 1,398.4 ×2 |
| Unsprung per corner front / rear (kg) | 43.0 / 70.0 | 20.9 / 37.5 | 23.1 / 26.3 |

### 15.2 Static pose

| | NSC06 | AE86_N2 | FBMW07 |
|---|---|---|---|
| Radius R; k_p (N/m) | L 0.3535; 284,467 — R 0.3583; 428,903 | front 0.2620; 152,530 — rear 0.2650; 165,869 | 0.3270; front 231,180 — rear 236,081 |
| Deflection δp (mm) FL / FR / RL / RR | 15.28 / 8.22 / 14.57 / 7.98 | 15.18 ×2 / 10.14 ×2 | 5.63 ×2 / 7.02 ×2 |
| RH (m) FL / FR / RL / RR | 0.1270 / 0.2159 / 0.2032 / 0.2286 | 0.162 ×2 / 0.1665 ×2 | 0.038 ×2 / 0.062 ×2 |
| Wheel centre y / body's CG (m) | −0.0548 / −0.1318 / −0.1303 / −0.1443 | −0.1806 ×2 / −0.1771 ×2 | +0.1114 ×2 / +0.0860 ×2 |
| Base roll (independent wheels) | 0.03716 rad (2.13°) | 0 | 0 |
| Camber FL / FR / RL / RR | +6.0° / −2.0° / +2.0° / −2.0° (rear: in the axle's wheels) | −1.5° ×2 / 0 | −3.4° ×2 / −1.8° ×2 |
| Total toe front; rear (per wheel: half) | −0.256°; 0 | +0.106°; 0 | −0.100°; +0.050° |
| Caster L / R; displacement of the ball joints | 2.5° / 3.5°; ±10.9 / ±15.1 mm | 3.4°; −0.06 mm (the PM already has it) | 1.5°; ±2.95 mm |
| `CorrectedInnerSuspHeight`; vertical offset of the inner points (body–upright bars) | 0.185; −0.081 m (front only: the rear is an axle) | −1; that of each front wheel | 0.245; +0.073 m at the four corners |
| `track_bar`: body point; axle point (y / CG, ground + value) | x +0.410: −0.1942 (ground + `RightTrackBar` 0.2794); x −0.590: −0.2489 (ground + `LeftTrackBar` 0.2413) | ±0.511: −0.2586 (ground + 0.17333) | — |
| Fuel at the start; estimated sinking front / rear | 83.3 L (61.6 kg); −0.9 / +10.1 mm | 57 L (42.2 kg); −1.9 / +10.4 mm | 50 L (37 kg); +1.7 / +1.6 mm |

### 15.3 Struts

| | NSC06 front / rear | AE86 front / rear | FBMW07 front / rear |
|---|---|---|---|
| c; `AdjustSuspRates`; s | 0.98287 / 0.99228; 0; 1 | 0.98163 / 0.97815; 0; 1 | 0.50432 / 0.59701; 1; 3.9317 / 2.8057 |
| k of the strut (N/m); k_c | 88,877 / 39,841; the same | 43,930 / 28,439; the same | 369,582 / 246,898; 129,000 / 128,000 |
| δ = W/k_c (mm) | L 44.17, R 34.93 / L 86.78, R 68.63 | 48.04 / 46.22 | 8.33 / 10.92 |
| Static L; L₀ (m) | 0.40697; L 0.45192, R 0.44251 / 0.40311; L 0.49057, R 0.47227 | 0.45800; 0.50694 / 0.42600; 0.47325 | 0.62460; 0.62880 / 0.53600; 0.54253 |

### 15.4 Motion ratios, stiffnesses, roll (fixed body, rigid tyres)

"Port" = current vertical model: wheel rate `Spring`·`SpringMult`·(c² if `AdjustSuspRates` = 0, otherwise 1), bar K on the lengths × c.

| | NSC06 | AE86_N2 | FBMW07 |
|---|---|---|---|
| Kinematic MR front (dL/dy); MR/c | L 0.9231, R 0.9178; 0.939, 0.934 | 0.8681; 0.884 | 0.4126; 0.818 |
| MR rear | axle, heave L 0.9995, R 0.9850 | axle, heave 1.0159 | 0.5594; 0.937 |
| Axle in roll: dL/dφ; ÷ (track/2) | 0.513 m/rad; 0.668 | 0.549; 0.782 | — |
| Wheel rate front / rear (N/m), game | 75,728 and 74,866 / 39,805 and 38,656 (heave) | 33,108 / 29,349 | 62,914 / 77,267 |
| Negative camber gain in compression | FL +0.267, FR +0.129 °/cm | +0.417 °/cm | front −0.070, rear +0.233 °/cm |
| Bar: value; K on the struts | front 232,463 → 116,232 N/m; rear 539.9 → 269.9 | front 39,854 → 19,927; rear 4,767 → 2,383.5 | front 140,000 → 275,220; rear 55,000 → 77,156 |
| **Front roll, game** (port) | **321,438 N·m/rad** (366,528, ×1.14) | **61,440** (78,555, ×1.28) | **166,876** (249,329, ×1.49) |
| **Rear roll, game** (port) | **21,204** (46,946, **×2.21**) | **20,035** (31,358, ×1.57) | **129,061** (146,988, ×1.14) |
| Front share of the roll, game (port) | 0.938 (0.886) | 0.754 (0.715) | 0.564 (0.629) |
| Equilibrium gap at the start W − F·MR (N) front / rear | FL 239, FR 206 / RL −25, RR +20 | 244 / −51 | 196 / 88 |

Reading: the NSC sinks by about 3 mm at the front in the first steps, the AE86 by about 7 mm; the NSC axle is 2.2 times less stiff in roll than in the port (base of the springs 0.513 against track/2 0.768).

### 15.5 Solver

| | NSC06 | FBMW07 |
|---|---|---|
| N; bandwidth; non-zeros; fill-in | 34; 23; 246; 0 | 40; 26; 330; 0 |
| κ(A) at the pose; after scaling | 1.1·10⁴; 8.3·10² | 3.6·10⁴; 2.9·10³ |
| Relative error of λ in float (LDLᵀ) | 1.8·10⁻⁵ (median), 5·10⁻⁵ (max) | 2.6·10⁻⁵, 9.4·10⁻⁵ |

Check FBMW07 FL against `spec_suspension_coins` §8: W 1,074.7 N, δ 8.33 mm, c 0.504323, k 369,582 N/m, bar K 275,220 N/m: identical.

---

## 16. Uncertainties

1. **The game's x87 precision** (§12.4): very probable, not measured. If it is confirmed, it also touches the "in double" choices made elsewhere (temperatures that stalled in float: the game would stall in the same way). To be checked with a debugger on the running game.
2. **Do the three specialised solvers** do exactly the same operations as the general solver? Same pattern and same order, without pivoting: probable. Their code (13 to 17 KB each) was not followed.
3. **Diagonals of the ground grid**: exact direction of the cut of the cells (x + z or x − z constant), deduced from the rejection tests, not followed in `sub_56C940`. Testing the 18 triangles avoids the question.
4. **Positions of the wheels** of the check values: those of the PM with the dimensions of the HDV, not those of the 3D model. The loads, heights, struts and ratios do not depend on them; only the absolute positions (vector d) depend on them.
5. **Direction of the Panhard**: the code does put `RightTrackBar` at the body point and `LeftTrackBar` at the axle point (setup indices 15 and 14). The NSC PM puts the body point on the left: the garage's label seems inverted. Behaviour to keep.
6. **Factor 2 of the tank's damping**: stored at the loading according to the inventory, not read again here.
7. **Torn-off wheel**: the second body put back at the origin with the wheel is not identified with certainty; flag of disabled joint set by `sub_57B3F0` (not read).
8. **Costs** of §12: estimated from the published latencies of the Cortex-A9 and from a model of the operations, not measured.
9. **Speed coefficients of the criterion** in phase 3: the game takes the total efforts, reactions included; how often they trigger with wheels of 13 to 25 kg remains to be measured.

---

## 17. Corrections to the existing notes

- `spec_physique_inventaire.md` §2.3 and §7.1 point 2: the residual inertia does use m·d (not d²), confirmed in the disassembly; the x axis of the wheels takes `SpinInertia` at the placement.
- `spec_physique_inventaire.md` §2.5: there is no "choice between a specialised or dense solver" in the sense of different algorithms; the general solver is already sparse (LDLᵀ on a fixed pattern), and the three specialised ones unroll it for the patterns 34 (×2) and 40. The fill-in is zero.
- `spec_physique_inventaire.md` §2.5 and §6.2: "in double precision in the game" is to be qualified (§12.4).
- `spec_physique_inventaire.md` §4.4: the body points of the axle arms follow the average displacement of the rear wheels, in height too; `CorrectedInnerSuspHeight` concerns only the body–upright bars (steering links included).
- `spec_physique_inventaire.md` §4.4: the toe and the camber are applied as a local **rotation vector**, not as Euler angles (identical at small angles).
- `spec_integrateur.md` §8 point 8: the reading of Baumgarte is confirmed (position × ω₀², velocity × 2ω₀, on the points of the ball joints, the length of the bars and the angle of the hinges).
- `spec_pneu_joueur.md` §6: exact rule of the choice of the 4 columns and rows of the grid (§8.3).

## 18. Additions of 16 November 2026, evening (work item 10) [H]

- **Precision (uncertainty 1)** (conclusion corrected in §19: the simulation goes back to 53 bits): the Direct3D 9 device is created (`sub_5F0830`, call of `IDirect3D9::CreateDevice` at 0x5F11A9) with the flags 0x20, 0x40, 0x50 or 0x80 (software, hardware, "pure" hardware, mixed), never `D3DCREATE_FPU_PRESERVE` (0x2); the exe imports neither `_controlfp` nor `_control87`, and its `fldcw` are local pairs (conversions to integer, maths functions of the C library). Direct3D 9 then puts the x87 FPU of the thread that creates the device in single precision (24-bit mantissa), and the simulation runs on this thread. The game's computations are therefore rounded to 24 bits at each operation, even when stored in double. Certainty: high (static reading, not measured while running).
- **Torn-off wheel (uncertainty 7)**: `sub_57B3F0` disables, for a wheel on an upright, all the bars that touch the upright (bit 0 of + 68 of the records of 72 bytes): wheel and upright go away together, free; for a wheel of an axle, the ball joint and the hinge between the wheel and the axle. Reset (argument 0): the same bits cleared and the wheel set back at its static place.

## 19. Additions of 16 November 2026, night (end of work item 10, copies `p1_susp` and `p1_frmot`) [H]

**Precision of the computation (corrects §12.4, point 1 of §12.5, uncertainty 1 of §16 and the first point of §18).**
- Direct3D 9 does put the thread that creates the device in single precision (§18), but the simulation does not stay so.
  `sub_60CB00` reads the x87 control word (`fstcw`), replaces its precision field (bits 8 and 9, mask 0x300) by
  the value received in `ecx` if it differs, reloads it (`fldcw`) and returns the old field; `sub_60CB40` puts back the field
  it is given.
- `sub_60CB00` is called with **0x200 (53-bit mantissa)** at the entry of 15 functions, and `sub_60CB40` gives back
  the old field at their exit (unless it was already 0x200):
  - `sub_4625A0`, the general pass at 40 Hz (controllers, advance of the cars and of the objects, collision passes);
  - `sub_581500` (step of the player's car), `sub_581220` (preparation of the car);
  - `sub_56AF30`, `sub_56B050`, `sub_5A6500` (state at 40 Hz), `sub_59C9F0`, `sub_5BF260`, `sub_5BF780`, `sub_41F0F0`,
    `sub_444640` (objects of the circuit at the loading), `sub_48F070`, `sub_48F620`, `sub_585480`, `sub_5A0870`.
- The whole simulation therefore runs at **53 bits of mantissa** (extended exponent of the x87): the stored doubles have their
  53 bits, the floating values stored as float are rounded to 24 bits at the write only. The rest of the thread (rendering, D3DX at the
  conversion of the textures, interface) stays at 24 bits.
- Certainty: strong (disassembly of `sub_60CB00`, `sub_60CB40` and of the 15 callers read, `mov ecx, 200h` before each
  call). A measurement on the running game is no longer needed; it would confirm: breakpoint just after the call
  of `sub_60CB00` in `sub_4625A0` (0x4625CB), precision field of the control word = 0x200.

**Consequences.**
- The double is closer to the game than the float (the reverse of the conclusion of §12.4). What the port keeps in double
  (temperatures of the oil, of the water and of the tyres, wear, engine life, the player's shift timer:
  `spec_transmission_joueur` §12) is right; nothing is to be put back in float.
- The multibody and the free objects of the port stay in float, by choice (§12.5, cost on the Vita): the gap is
  a rounding one only. (Since 20 November 2026, the PC's multibody is in double, like the game: §20.) Harness: `wall` −221.35 m in float, −222.12 m with `MB_DOUBLE`; `mbtime` +4 % in double on PC.
- An exact equality or a countdown that falls exactly depends on the precision: it is the case of the shift timer
  (`spec_transmission_joueur` §12).

**Specialised solvers (uncertainty 2 of §16).** Their code (0x625BE9 to 0x62B2D6) is not recognised as a function by
IDA; disassembled separately. It is the LDLᵀ factorisation of the general solver `sub_6347A0` written for a fixed pattern (largely unrolled):
"right-looking" factorisation (for each column, 1/D by `fld1` / `fdiv`, then the elimination of the following rows), and
for each element the subtractions in the same order as the general solver. The results are therefore those of the general
solver, to the bit. Certainty: strong for the pattern (start read instruction by instruction, count of the instructions
over the whole range), medium for the equality over the whole range (more than 5,500 instructions, not followed one by one). The
port unrolls in the same way (PORTING, "Phase 3: multibody").

## 20. Additions of 20 November 2026: what the game stores in float and in double (copy `p2_4`) [H]

**Method.** On the call trees of the passes of the simulation, count of the memory operands of the x87 instructions
(loads, stores, operations with an operand in memory) according to their width (4 bytes: float; 8: double) and
their base (field of an object, stack, global). No SSE instruction in these trees: everything goes through the x87, at 53 bits under
`sub_60CB00(0x200)` (§19).

| Tree (depth of the calls) | Functions | Fields read float / double | Fields written float / double |
|---|---|---|---|
| Multibody: stages `sub_623410`, `sub_623640`, assembly `sub_636A50`, solver `sub_6347A0`, reactions `sub_635FC0`, setting the wheels back `sub_569640`, struts `sub_576000` | 7 | 0 / 212 | 0 / 60 |
| Static placement `sub_578840` | 1 | 14 / 532 | 1 / 91 |
| Player's step `sub_581500` (6) | 218 | 535 / 4,651 | 196 / 989 |
| Free objects: step `sub_558BF0` (1) | 13 | 89 / 306 | 12 / 84 |
| AI step `sub_5A1290` (6) | 26 | 788 / 29 | 233 / 2 |
| AI controller `sub_4318C0` (4) | 207 | 2,236 / 91 | 703 / 55 |
| Contact `sub_5A7BD0` (5) | 178 | 1,774 / 823 | 311 / 232 |

**Reading.**
- **The multibody is entirely in double**: state of the bodies, joints, system A, multipliers, struts; not a
  single float field in its functions, and no float variable on the stack. The three specialised solvers (§19) do
  the same operations as the general solver.
- **The rest of the player's car is in double too** (nine fields out of ten of the step). The floats it reads come
  from shared objects: the driver's controls (`sub_4AD200`, filter of the steering called by the rack
  `sub_57BE30` and by the interface), the triangles of the track (`sub_620FF0`, `sub_621D00`, tree walks), the collision
  object of the car and a few values of the files. A float value is rounded to 24 bits there only when it is
  stored; every intermediate computation stays in the registers at 53 bits.
- **The free objects** (cones, signs, parts) are integrated by the same stage functions as the bodies of the
  multibody (`sub_558BF0` calls `sub_623410` and `sub_623640`): their state is in double; their definition and their
  contacts are in float.
- **The AI stores in float**: its physics object (step `sub_5A1290` and its callees: springs, tyres, drivetrain,
  integration) and its controller are in float; the only doubles of its step are those of the ground query
  (`spec_sol_hat`); its controller reads a few of them (91 reads out of 2,327). But it computes at 53 bits: a float expression is evaluated in double precision in
  the registers and rounded to 24 bits when it is stored (in a field or a variable of the stack).
- **The contact** is mixed: the collision object of each vehicle is in float, the pieces of the player's multibody
  that it touches in double.

**What "doing like the game" means.**
- The player's multibody and the free objects: double everywhere (storage and computation). The port's PC does it for the multibody
  (line `PORT_MULTIBODY_FLOAT` of `port.h`, 0 on the PC) and for the bodies of the free objects (`PORT_PLAYER_FLOAT`,
  same day); the Vita keeps the float (NEON, §12).
- Rest of the player's physics: double in the game. The port's PC does it since 20 November 2026 for the tyres,
  the struts, the aerodynamics, the engine's torque, the discs, the controls and the aids, and the efforts given to the
  bodies (`PORT_PLAYER_FLOAT`, `simreal.h`); stay in float the fields that the port's structure shares with the object
  of the AI (pose, rotation of the wheels, engine rpm, clutch, fuel), hence the drivetrain (its locks hold
  through exact equalities between these speeds: one side in double and the other in float breaks them), the contacts and the
  damage. A rounding gap; roadmap.
- AI: storage in float, intermediate computation at 53 bits. The port stores in float like the game; its intermediate
  computations are in float (SSE on the PC, VFP on the Vita). An exact reproduction would require evaluating each
  expression in double before storing it.
- Outside the simulation (rendering, conversion of the textures by D3DX, interface, the frame's sound, pose of the vehicles at
  the frame's clock, done by `sub_463F90` after `sub_4625A0`): 24 bits, the setting of Direct3D 9 (§18).

**Measurement in the port** (harness, `-DMB_DOUBLE`, on 20 November 2026): 15 outputs out of 32 change, to within rounding
(at rest: error of the joints 10⁻¹⁶ instead of 10⁻⁷ m at the start, ‖RᵀR − I‖ 10⁻¹⁶ instead of 10⁻⁷; `wall`: −222.12 instead
of −221.35 m after 20 s); cost of the multibody on PC (x86-64, SSE2): the same to within 2 %.

Certainty: strong for the width of the fields (count over the whole tree, no exception in the multibody); the
count does not say, field by field, which of the floats of the player's step are inputs or outputs.

## 21. Additions of 21 November 2026: the player's drivetrain locks and the contact's storage (copy `p2_4`) [H]

**The drivetrain's stage (`sub_573720`, its callers `sub_575510` and `sub_5756C0`) is in double**: every field and
local it reads or writes is a double (308 field reads, 66 writes, no float: §20). Its lock rule, read in full:
- **States at the stage's start**, one per lock: wheel i stuck when its speed is exactly 0, else the sign of its speed;
  the clutch stuck when the engine's and the input shaft's speeds are exactly equal, else the sign of their difference;
  in gear, the box meshed when |q Σ ω_driven − ω_s| < 10⁻⁹ (`sub_568BB0`, whose only caller this is), else the sign;
  in neutral, free with no torque (q = 0, no `BaulkTorque`). The driven speeds are summed as the two driven wheels, or
  with four-wheel drive as wheels 0, 3, 2 and 1 in that order.
- **Each segment**: the 6 × 6 system is solved (`sub_60CD10`), then the releases of `spec_transmission_joueur` §5.6 (a
  stuck wheel whose |B| exceeds its capacity, the stuck clutch whose |T_c| exceeds C = (1 − c)(1 − c_s) × ClutchTorque,
  in that order of the product; the meshed box never) and a new solve, until nothing is released.
- **The events' times**, each "never" (the largest double) unless it is positive: every wheel's stop (−1/α_i) × ω_i
  when α_i is not 0, for all four (a stuck wheel gives 0); the meshing (q Σ ω − ω_s) / (α_s − q Σ α) when that
  denominator, q and `BaulkTorque` are not 0, **whatever the box's state**; the clutch's catch (ω_e − ω_s) / (α_s − α_e)
  when that denominator and C are not 0, **whatever the clutch's state**. α_s = (F − T_c − T_g) / I_s and
  α_e = (T_e + T_c) / I_e from the solve, in every state; Σ α with four-wheel drive as wheels 3, 0, 1, 2.
- **The segment** s is the smallest of these times and of the time left. At its end **every lock whose time equals s
  takes its event**: each such wheel is set to 0 and stuck, the box meshes (ω_s = q Σ ω of the new speeds), the clutch
  sticks (ω_e = ω_s); a lock stuck before stays so. Several events can happen at once (the two wheels of an equalised
  differential stopping together), and at the stage's end (s equal to the time left).
- **The end**: the stage ends when s equals the time left; the number of segments has no bound.
- **Exactness**: the equalities hold because the assignments give both sides one value, in double; a side kept in
  another type breaks them (§20, the port's first try: the shaft in double and the engine in float).
- Certainty: strong (the whole function read, the comparisons and the order of the tests at their addresses).

**The contact pass's storage.** In the contact's tree (table of §20) the floats are the collision object of each
vehicle (`sub_5A7BD0`, `sub_5A7780` for the struck car, `sub_59DD00` the scraping, `sub_5A5250` the damage's
application), for the player's car as for the AI's; the doubles are the multibody's bodies and the player's bent
wheels. `sub_5728A0` (called by `sub_5A5250`) adds to the wheel's toe and camber, in double, the sine and the cosine of
a phase u·π (u the shared table's next value) times the amount × 5° (the double constant 0.0872664626), each held within
±10° (0.1745329252), adds the angle to the wheel's sum (past 0.015 rad: retirement reason 4), then rebuilds the wheel's
axes (`sub_56BA40`). Certainty: strong for the widths (count per function), medium for the attribution of each float
field to the collision object (not followed field by field).

**In the port** (21 November 2026): on the PC the drivetrain, the player's fields paired with the AI's object, the
bent wheels and the driver's head in double; the lock rule above on both machines (PORTING, "Multibody in double
precision on the PC", third part). On 27 November 2026 the setup's constants the port's structures held for both kinds
of vehicle (masses, CG, inertias, springs, dampers, the tyres' and the engine's file values, the slip curves, the PM),
read again in double for the player as the game reads them with `%lf` (fifth part).

## 22. Additions of 21 November 2026: the AI evaluated at 53 bits in the port (copy `p2_4`) [H]

The AI's engine coupling holds by an exact equality of two floats in rad/s (`spec_ai_physics.md` §33), which no precision
of evaluation breaks. With it, the PC evaluates the float expressions of `physics.c` and `ai.c` in double and rounds them
to float where they are stored (clang's `eval_method(double)`; the exact operations, fabs, sqrt, floor, ceil, min and
max, on the evaluated value), as §19 and §20 describe the game: the port's line `PORT_AI_FLOAT_EVAL` (Vita 1, PC 0).
Measured: the harness's AI modes differ from the float evaluation by rounding only (`drive` 57.5 m/s at 60 s in both;
the first try without the coupling in rad/s gave 55.1); at Montréal the BMW handed to the AI laps in 76.87 s (the
game's recording 024: 76.94; the float: 77.16 with a lap lost, main 76.84), hairpin 52.6 km/h (52.8; 52.2; 51.8). What
stays in float on both machines: the functions of `simmath.c` (the game's x87 computes its transcendental functions with
its own instructions, not read), and `objects.c`, `race.c`, `weather.c`.

## 23. Additions of 27 November 2026: the transcendental functions of the game's simulation (copy `p2_pcprec`) [H]

**Method.** In the call trees of the simulation (the world pass `sub_4625A0` to depth 40, 1,330 functions; the player's
step `sub_581500` and its preparation `sub_581220`, the AI's pass `sub_5A1290`, its controller `sub_4318C0`, the contact
`sub_5A7BD0`, the free objects' step `sub_558BF0`), the count of the x87's transcendental and exact instructions, and of
the run-time library's functions they call; then a reading of the library's entries and of a few call sites.

**What the simulation uses.**
- **The x87's own instructions, inline**: `fsin` (57 in the world pass's tree), `fcos` (45), `fpatan` (48: the two
  arguments' arctangent, `atan2` and `atan`), `fptan` (5), `fsqrt` (235). No `f2xm1`, `fyl2x`, `fyl2xp1` or `fscale` in
  any of these trees: the simulation computes no exponential and no logarithm of its own.
- **The run-time library** (Microsoft's, linked in): `__CIasin`, `__CIacos`, `__CIpow` (the player's step, the contact, the
  objects, the AI's controller), `__CIfmod` (through `__cintrindisp2`, the x87's `fprem`: exact) and `_floor` (exact).
  `__CIasin`, `__CIacos` and `__CIpow` start by testing a global flag (the library's choice of its SSE2 functions, set at
  start-up on a processor that has SSE2), the SSE unit's masks (all exceptions masked) and the x87's exception masks of
  the control word (its low 7 bits; not its precision field): with all three, they jump to their SSE2 forms
  (`__CIasin_pentium4`...), which take the argument as a double and give a double result; else the x87 forms. Every PC of
  the game's time with SSE2 takes the SSE2 forms, at 53 bits or 24 alike.
- **Their precision.** The x87's transcendental instructions are not subject to the precision control (the Intel manuals:
  only the additions, subtractions, multiplications, divisions and the square root are): `fsin`, `fcos`, `fptan`,
  `fpatan` give a 64-bit result whatever the field (`fsin` and `fcos` reduce their argument with the x87's 66-bit pi: no
  difference that matters for the simulation's angles). The SSE2 functions give a double within about one ulp.
- **How the results are used** (read at a few sites): the argument is the register's value as evaluated, not rounded to
  float first, and the result stays in the register for the rest of the expression, rounded only where it is stored.
  `sub_5A1290` (the AI's pass) adds the step's yaw to the stored angle, stores the sum as a float but takes `fcos` and
  `fsin` of the register's sum; `sub_592930` (the AI tyre's relief) adds two `fsin` results to a product without storing
  them; `sub_43CAC0` stores the angles of `__CIasin` and `fpatan` as floats at once.

**What "like the game" means.** On the PC, where the simulation's float expressions are evaluated at 53 bits
(`PORT_AI_FLOAT_EVAL` 0, §22), a transcendental function of a float expression is the double function of the value as
evaluated, its double result kept in the expression and rounded to float only where stored; the player's double code
calls the double functions already. The 64-bit results of the x87 and the double of the port's functions round to the
same float but in rare double-rounding cases. On the Vita the float functions stay, as the rest of its evaluation.

**In the port** (27 November 2026): `simeval.h`, included by `physics.c` and `ai.c`, maps `sim_sinf`... `sim_powf` to
their double forms with `AI_EVAL_DOUBLE` (and `rintf`, `lrintf`, `fmodf` to theirs, exact on the value as evaluated, as
`fabsf`, `sqrtf`...); the port's exponential, logarithm and `exp2` the same way (the game has none in its simulation). Not
read: the precision at which each of the port's other uses of these functions runs in the game (outside these trees).

**Where the game's code runs at 53 bits** (the same copy). The 15 functions that call `sub_60CB00(0x200)` (§19) and
everything they call (1,470 functions, the direct calls followed), against what the frame `sub_463F90` reaches without
passing through one of them (3,373 functions): the functions the port's `objects.c`, `race.c` and `weather.c` cite as
landmarks, classed so.
- **The free objects**: their step and pass (`sub_558BF0`, `sub_559C50`, `sub_557810`, `sub_59AC10`, `sub_444000`...) are
  in the 53-bit closure (the world pass), `sub_444640` (the track's objects at the load) is itself one of the 15; only
  the replay's frame (`sub_441F00`) is outside.
- **The weather's update** (`sub_5C3730`) is called by `sub_5C3C80`, which the frame `sub_463F90` calls itself, and by
  the session's setup (`sub_5C6860` from `sub_463DD0`): never under a 53-bit function. It runs at Direct3D's 24 bits.
- **Race control**: in the world pass the steward's tick (`sub_46B7D0`, its speeding judge, cuts, queues and yellows),
  the pit object and its service (`sub_560670`, `sub_563220`, `sub_563750`, `sub_55E270`), the player's car's removal
  (`sub_5A0DA0`), the car's commands (`sub_45F5F0`, `sub_45FA00`, `sub_461870`), the aids' context (`sub_57BE30`); from
  the frame, outside, the session's phases and clock (`sub_488900`, `sub_484870`, `sub_4BD950`), the start's lights
  (`sub_464AE0`, `sub_4844A0`), the incidents (`sub_48A870` through `sub_48B200` and `sub_48B630`) and the cameras.
- **At 24 bits** the precision control rounds every addition, subtraction, multiplication, division and square root to
  24 bits of mantissa, a double's as well as a float's (the weather's update computes the hour, the sun's term and the
  track's temperature in doubles: at 24 bits in the game). Certainty: strong for the closures (direct calls; a call
  through a pointer is not followed), medium for a function both reach (113 of the 403 cited: its precision is its
  caller's).

**In the port** (27 November 2026): `objects.c` whole and the groups of `race.c`'s functions of the world pass above
evaluated at 53 bits on the PC (`simeval.h`, `simeval_end.h` around each group); `weather.c` and the rest of `race.c` in
float, as the game's 24 bits for their float expressions. Not ported: the 24 bits of their double expressions.

## 24. Additions of 27 November 2026: the player's brakes, aerodynamics, aids and steering lock as the game reads and prepares them (copy `p2_pcprec2`) [H]

**Method.** The HDV's readers for the keys the port read as floats for every car (`sub_5A9470`, the wheel blocks;
`sub_5AB930`, the general sections and the controls; `sub_5A9960`, the fenders), the settings' range reader
(`sub_5B5140` through `sub_5A8B30`), the player's preparation (`sub_57F6F0`, `sub_571F60`) and the tank's step
(`sub_572E80`): the key reader each one calls, the widths of the fields it fills and of the fields the preparation
writes, the constants' widths.

**What the game reads in double.**
- **The brakes** (wheel block, `sub_5A9470`): `BrakeTorque`, `BrakeTorqueAI`, `BrakeWearRate`, `BrakeOptimumTemp`
  (written to both bounds), `BrakeFadeRange`, `BrakeResponseCurve`, `BrakeHeating`, `BrakeCooling`, `BrakeDuctCooling`,
  `BrakeDiscInertia`, `BrakeFailure`: each a double of the block, read with `%lf` by the key reader (`sub_60BB20`,
  `sub_60B7F0`).
- **The aids and the controls** (`sub_5AB930`): `TractionControlGrip`, `TractionControlLevel`, `ABSGrip`, `ABSLevel`
  (pairs of doubles of the HDV object), `ABS4Wheel` a byte.
- **The aerodynamics** (`sub_5AB930`, `sub_5A9960`): `FWLiftHeight`, `FWLiftSideways`, the wings' and the body's
  triplets, `BodyDragBase`, `BodyDragHeightAvg`, the diffuser's keys (`DiffuserLimits`, `DiffuserStall`,
  `DiffuserDraftLiftMult`...), the fenders' `FenderLiftParams`, `FenderSideways`...: doubles. A `...PeakYaw` angle is
  multiplied at the reading by the double 0.017453292519943295.
- **The settings' ranges** (`sub_5B5140`): min, step and count read with `%lf`; a range read with a scale has its min
  times the scale and the scale times its step (`SteerLockRange` with 0.017453292519943295, the brakes' ranges with 1).
  A setting's value is notch x step + min, in double.

**The player's preparation** (`sub_57F6F0`, `sub_571F60`), in double:
- **Brakes**, per wheel: the bounds in kelvins, each value + 273.16; the cold bound the curve's when it is at least
  -1e18 as a float (the double -9.999999843067494e17), else T_min - `BrakeFadeRange`; the hot one the same with
  T_max + `BrakeFadeRange`; c_f = pi / (cold - T_min) when that difference is negative, c_c = pi / (hot - T_max) when
  positive, with the double pi 3.141592653589793; e0 = (n - 1) x step + min of `BrakeDiscRange`; h = `BrakeHeating`
  x e0, a0 = `BrakeCooling[0]` x e0, a1 = e0 x (the duct's value x `BrakeDuctCooling` + `BrakeCooling[1]`); the wear
  `BrakeWearRate` / (T_mid x (T_mid x T_mid)) with T_mid = (T_max + T_min) x 0.5, both in kelvins; the failure's
  thickness the normal draw x `BrakeFailure[1]` + `BrakeFailure[0]`, held to [0.01 e, 0.99 e]; the wheel's inertia
  `BrakeDiscInertia` x e + `SpinInertia`.
- **Aids**: the player's object copies `TractionControlGrip`, `TractionControlLevel` (level 2 the half of the two
  levels' sum, read before they are held), `ABSGrip` and `ABSLevel` from the HDV's doubles and holds the levels to
  [0, 1], all in double (`spec_freins_moteur` 4.2, 4.3).
- **Steering lock** (`sub_571F60`): L_set = notch x step + min and L_max = (n - 1) x step + min of the range in
  radians (`spec_reglages` 5.1).
- **The tank** (`sub_572E80`, after the step): the fuel's mass with the double 0.74 (the constant at 0x6EFC78).

**In the port** (27 November 2026, the PC's `PHYS_DOUBLE`): the player's values of the brakes, the aids, the steering
lock and its range, the aerodynamics (tables, rotations, draft multipliers, yaw factors, heights, diffuser, fenders,
intake, body points and `UndertrayParams`, the wings' and the body's coefficients), the CG and tank of the car without
the multibody model and the session's time the step counts are read and worked out in double, the floats the AI reads
unchanged (pairs); manual "Multibody in double precision on the PC", eighth part. Not followed: the disc's temperature,
which the port kept in degrees C (the game's in kelvins: a rounding of the double only); in kelvins since 27 November
2026 (§27).

## 25. Additions of 27 November 2026: the weather's update at Direct3D's 24 bits (copy `p2_pcprec2`) [H]

**Method.** `sub_5C3730` (the update, spec_annexes_physique 6.3), its frame `sub_5C3C80` and the session's setup
`sub_5C6860` read instruction by instruction: the widths of the arguments, fields and constants, and the order of
the operations. All three run outside the 53-bit closures (§23): every addition, subtraction, multiplication and
division is rounded to 24 bits of mantissa; `fcos` gives 64 bits whatever the precision.

**The frame** (`sub_5C3C80`, at each frame): the session clock S (`dbl_9D5C80`, a double) and the frame's game time
(`dbl_9D5C78`, rounded to a float); t = S x the scale (+4, a float); the hour H = fmod(t + the start time
(`flt_9D4B68`, a float), 86 400), stored at +100 as a float at every frame; the countdown (+8, a float) less the
frame's time; under 0, an update of duration dt_m = (1 - countdown) x the scale, at t and H (the update's arguments
are floats), then the countdown at 1. The elapsed time is not counted apart.

**The update** (`sub_5C3730`), its operations in the game's order:
- first, whatever the mode: c1 = -cos((H - 4 500) x Omega) and sigma = (1 + (-cos(Omega x (H - 8 100)))) x 0.5, stored
  as a float; 4 500 and 8 100 floats, Omega = 7.27220521664304e-5 a double (2 pi / 86 400): each product a 24-bit
  value, the cosine taken of it;
- modes 0 to 3: air = c1 x b + a, the conditions the mode's float; modes 4 and 5: from the current step and the next,
  f = (t - t_a) / (t_b - t_a), air = (air_b - air_a) x f + air_a, conditions = f x (c_b - c_a) + c_a;
- clouds and rain (`sub_5C2020`) of the conditions, the air stored;
- on the path: when the rain is above w_on, w_on = the rain; else when w_on is above 0,
  w_on = w_on - ((N x K1 + T x K2) + K1) x dt_m with T the track's temperature when it is 0 or more, else 0,
  K1 = 1.1574074e-5 and K2 = 1.1574074e-6 the floats of 1 / 86 400 and 0.1 / 86 400, N the vehicles as an integer;
  then not under the rain; off the path the same with w_off - (T x K2 + K1) x dt_m;
- the lateral table (`sub_5C1E80`);
- the track: target = ((w_on + w_off) x 0.5 x -3 + 1.5) + (1 - c) x sigma x 6 + N x 0.1 + air (the constants floats);
  when dt_m is under the float 499.99997, track = dt_m x (target - track) x 0.002 + track (0.0020000001 as a float),
  else the target.

**Before the start** (`sub_5C6860`): 30 updates of 10 s at t = -300, -290... -10 with one vehicle, at the hour
start time + t, not taken modulo the day.

**Before the first step** (modes 4 and 5): the update keeps a pointer to its current step (+0x44), which the session's
setup sets to the first step of the list; at each update it moves on while the time reaches the next step's, and the
values are those of the current step and the next with f = (t - t_a) / (t_b - t_a), whatever the sign of f. A time
before the first step (the 30 updates before the start) therefore carries the line of the first two steps back
(f < 0); with a single step, its values.

Certainty: strong (the operations and their operands read at their addresses).

**In the port** (27 November 2026, both machines): `weather.c` `update` and `weather_frame` as above in float
arithmetic, Omega's products the float of the double product and the cosines the double function of the 24-bit
argument (`om24`): the game's numbers within the rounding of a double rounded again (a 53-bit result on a 24-bit
midpoint) and of the cosine (64 bits against the port's double). `weather_day_seconds` gives the frame's float hour.
The port's Variable weather (its chronology), its storms' two hours and its file of mode 4 call the same update.
Manual "Multibody in double precision on the PC", ninth part.

## 26. Additions of 27 November 2026: the session clock at 53 bits, the frame's phases at 24 bits (copy `p2_pcprec2`) [H]

**The clock.** The only writes of the session clock `dbl_9D5C80` are its reset to 0 (`sub_4647E0`), the session's
simulated end (`sub_4C0F30` and its loop `sub_471630`, which adds its own step), and the end of each frame,
`sub_48F620` (one of the 15 functions of §23 that call `sub_60CB00(0x200)`), through its object at 0x9D5BF8: between
the precision's set and its restore (`sub_60CB40`) it stores the frame's real time at +0x78 (`dbl_9D5C70`), its game
time at +0x80 (`dbl_9D5C78`: 0 in the pause, else the real time times the scale +0x5C, 0.5 s at most) and adds that
game time to the clock at +0x88 (`dbl_9D5C80`). The clock is therefore a double summed at 53 bits: no 24-bit rounding
accumulates in it.

**Its readers in the frame.** `sub_488900` (the session's phases, each frame, outside the 53-bit closures) compares the
double clock with float fields (the phases' times) and with float sums (a field + 15, + 4, + 3..., `Value` x 0.4 + 2.5
+ a field), stores it in floats, and works out differences (a field - the clock) and fmod(clock, 1): every such
operation at 24 bits, a comparison exact. The weather's frame (§25) multiplies it by the scale at 24 bits.

Certainty: strong for the writers (every reference to the address) and the 53 bits of the sum (the call of
`sub_60CB00(0x200)` before it in the same function); medium for "every reader of the frame at 24 bits" (`sub_488900`
read; the others classed by §23's closures).

**In the port** (27 November 2026, both machines): `race.c` `g_clock` a double summed at each step; in the frame's code
an operation on it rounded to a float where its result is compared or used further (`CLK24`), as at 24 bits; manual
"Multibody in double precision on the PC", tenth part.

## 27. Additions of 27 November 2026: the constants of the player's double code, and the discs in kelvins (copy `p2_pcprec3`) [H]

**Method.** For each function of the player's code where the port's double code took a constant of its own spelling
(pi as 3.14159265, 2 pi as 6.2831853, the float 9.8100004 of its gravity, a degree as 0.0174532925 or pi / 180), the
x87 operands of the function that are constants of the read-only data, each with its width and value, then the
instructions about it, to see which expression it enters and in which order of the operations; for the discs, every
instruction that reads or writes the temperature's field of the player's wheel (its displacement over the whole
program) and of the AI's object, and the real game's telemetry.

**The constants of the player's code: doubles, but where said.**
- **The tyre.** The TBC's reader (`sub_584160`) turns `CamberLatLong`'s peak and `HeatDistrib`'s angle into radians
  with one product by the double 0.017453292519943295 (`dbl_6EFB08`; the constructor's default peak is the double
  0.04363323129985824, 2.5 degrees, `sub_583AE0`). The fitting (`sub_57AC20`) tests the peak against the double pi / 2
  (1.5707963267948966, `dbl_6EFB58`) for its message, takes (pi / 2) / peak (0 when the peak is 0 or less), C2 x 2 / pi
  (0.6366197723675814, `dbl_6EFE58`) and pi / (pi / 2 - peak) with the double pi (`dbl_673F38`) whatever the peak. The
  peaks (`sub_5830F0`) keep (a + b) / 2, (a - b) / 2, c and 1 / c (the message "Tire load factor should be positive"
  when c is 0 or less, 1 / c taken all the same); the tyre's evaluation (`sub_56DD80`) takes, under the load c, the
  cosine of ((1 / c) x F) x pi, and tests the camber shape's |gamma| against the double pi / 2. Its ground lattice's step
  is sqrt(2) h_w with the double 1.4142135623730951, the contact patch's tests 1 + sqrt(2) the double
  2.414213562373095.
- **The head.** `MinOri` and `MaxOri` are read in degrees, each value then times 0.017453292519943295 (`sub_56D3D0`);
  its settling's weight is m x -9.81, the double (`sub_57F1B0`).
- **The aids** (`sub_57BE30`). Steering Help's angle: the inverse of the step's lock times 9.5 or 6.5 times
  0.017453292519943295, held by phi'. Spin Recovery's threshold: |delta| <= 0.3141592653589793 (pi / 10 as one double,
  `dbl_6EFF30`). Autopit's pull: its quarter cosines of ((d - 7.5) x pi) / (2 (Lambda - 7.5)) and (d x pi) /
  (2 (Lambda - 7.5)) with the double pi, Lambda = 2 |b| + 11.5, b a double of the player's object (+748). The steering
  lock's law of the speed: the cosine of (v / V_r) x pi (V_r a float, `flt_AAE504`); the sensitivity's of v x
  0.04908738521234052 (the double pi / 64: the same double as pi v / 64).
- **The oil** (`sub_572E80`): the pressure's target |omega| x 0.5358549222797928, cut above the optimum by
  sin((T_opt x pi) / (T_oil x 2)) with the double pi.
- **The wheels** (`sub_581500`): at the end of the player's call each wheel's own angle (+0xC4) is fmod(phi,
  6.283185307179586) (`dbl_673F30`, through the run-time library's `__CIfmod`), and nothing more: an angle that runs
  backwards stays negative.
- **Gravity.** The static placement (`sub_578840`) takes the double 9.81 (`dbl_6EFDD0`): the tank's sag
  9.81 / `FuelTankMotion`[0], the sprung weight W = (m_body + 0.5) x 9.81, the sprung CG's moments ((x_t x 0.5) x 9.81)
  x (1 / W) for x and z, the corners' loads ((1 - rear)(1 - right)) W, ((1 - rear) right) W, ((1 - right) rear) W and
  (rear right) W, each tyre's deflection ((m_carrier + m_wheel) x 9.81 + W_c) / k. The multibody's bodies' weight is
  m x -9.81 (`dbl_6A7CA0`) added to each body's force after the struts and the aerodynamics (`sub_57B8C0`), the jacks'
  anchor m x 1.5328125e-05 (`dbl_6EF998`, 9.81 / (4 x 160,000) as one double, `sub_56B0D0`).
- **Not of the player's code, read on the way:** the AI's preparation (`sub_5A1630`) multiplies by the double 9.81 too,
  as do `sub_5B45D0` and `sub_5B4910`; at the AI's 53 bits (§22) that is the double's value.

**The game's floats in the player's code.** A float constant is loaded exactly, its value in double that of the float
(0.95 is 0.949999988079071). The aids take such floats: Brake Help's speed allowed and its pedals (3.1666667, 0.95,
269.99994, 0.8, 1 / 13 as 0.07692308, 1 / 3 as 0.33333334), Autopit's pedals (0.2, 0.1, 0.05), and the wraps of the two
headings: Steering Help's difference of two arctangents (the nose's and the aim's) brought into the half turns with the
floats pi and 2 pi (3.1415927, 6.2831855: Delta > pi, Delta - 2 pi; Delta < -pi, Delta + 2 pi), Spin Recovery's with the
double pi for the test and the float 2 pi for the move. The port takes one arctangent of the target in the car's
frame, and Steering Help's h as the angle / L where the game multiplies by 1 / L. Ported on the PC since (§29).

**The discs' temperature, in kelvins.**
- **The player's**: a double of each wheel (+0x5B0), in kelvins. Its constructor's 293.16 (`sub_56ACB0`); the
  preparation (`sub_57F6F0`): T = the air (`flt_B24564`) + 273.16; the bounds T_min + 273.16 and T_max + 273.16, the
  curve's cold + 273.16 when it is at least -1e18 as a float, else T_min - `BrakeFadeRange` of the kelvins, the curve's
  hot + 273.16, else `BrakeFadeRange` + T_max; c_f = pi / (cold - T_min) when that difference is negative and c_c =
  pi / (hot - T_max) when positive, of the kelvins; the glow's start `BrakeGlow`[0] + 273.16 and its scale
  1 / (`BrakeGlow`[1] - `BrakeGlow`[0]); the wear `BrakeWearRate` / (T_mid x (T_mid x T_mid)), T_mid = (T_max + T_min) x
  0.5 of the kelvins, times the `Failure Rate`'s factor further on. The step (`sub_569330`): the ambient ((track + 273.16)
  + (273.16 + air)) x 0.5 of the weather's two floats (`flt_B24568`, `flt_B24564`); the flux h P + (T_amb - T)(v_f a1 +
  a0); a broken disc T + dt (flux / e_r); else e - (P x ((T x T) x T x w)) x dt, then, e still above e_r, the fade of the
  T from before (f x `BrakeTorque`) and T + dt (flux / e). Brake Help holds it under 1148.16 (`sub_57BE30`); the glow
  is (T - T_0) x k (`sub_577A50`); the plugins' telemetry copies it as it is (`sub_596AF0`): the real game's recordings
  give `mBrakeTemp` 299.1 to 300.0 at the start of each of the eleven Montreal sessions (the recordings 014 to 024), the
  air in kelvins.
- **The AI's object**: a float of each wheel, one per axle written to both (`sub_59B790`, at the AI's step): T_amb =
  (track + air) x 0.5 + the float 273.16 (`flt_6D82E4`, 273.1600036621094); T <- ((P_l + P_r) H x 0.5 + (C1 |v| +
  C0)(T_amb - T)) dt + T, C0 and C1 each the axle's sum x 0.53, prepared apart (`sub_5A1630`); the start at the air +
  the float 273.16 (`sub_5A1630`), the glow's start `BrakeGlow`[0] + 273.16 and its scale as the player's, stored as
  floats.

Certainty: strong for the widths and values (each operand at its address) and for the orders read on the x87 stack;
strong for the unit (the constructor, the preparation, the step, the cap and a real game's observation agree).

**In the port** (27 November 2026): the player's double code takes the constants above (`physics.c` `PL_PI`,
`PL_HALF_PI`, `PL_TWO_PI`, `PL_DEG`, `PL_GRAVITY`, `PL_FD`), the float build the port's to the bit; both discs in
kelvins on both machines, the Vita in float; manual "Multibody in double precision on the PC", twelfth and thirteenth
parts.

## 28. Additions of 27 November 2026: who reads the session clock, in which precision; the AI's dry weight (copy `p2_clock`) [H]

**Method.** Every instruction that reads the session clock `dbl_9D5C80` (308 references in 184 functions; the writes are
§26's), the controller's own copy of it (+0x5838 of the AI controller: 135 references in 27 functions, from
`sub_421FF0` to `sub_4316E0`) and the vehicle's step instant (+0x286C, a double), each read with the instructions
around it (the width of what it is stored to, compared with, added to), the functions classed by §23's closures; then
the only users of the double 9.81 (`dbl_6EFDD0`) and of the float 9.8100004 (`flt_6A807C`).

**The AI's controller: its float copy, and the double where it reads it.**
- At the start of each car's tick the controller (`sub_425CC0`) stores the float of the clock at +0x5838 (its reset,
  `sub_425AC0`, sets it with the block of fields it clears). The rest of the controller reads that float: its timers and deadlines (the line locks'
  and the decisions' tests, the slip reaction's 50 N deadline, the stuck test against +0x57E4, the mistakes' windows
  of `sub_42D0F0`, the lights' phase's own timer +0x3ED4), and the braking walk's test of a mark (`sub_429D50`: a
  waypoint's deadline +0x74 against the float, the mark live while the float is below it).
- It reads the double itself, at the world pass's 53 bits, in four functions:
  - the marks' poster `sub_4325A0` (from `sub_4237E0`, `sub_425CC0`, `sub_42C020`): a deadline of 3.4e38 left alone;
    the mark live while the double is at or below its deadline (then the speeds and the bands compared), else a new
    one; in both cases the deadline becomes the double + the hold (a float argument), stored as a float;
  - the placement `sub_42D560`: the stuck test's last good instant +0x57E4 = the double + 5.0;
  - the placement `sub_4304B0`: the next mistake +0x592C = rand() % 30 + 30 / AI Mistakes stored as a float, then the
    double + that float, stored;
  - the lights' phase `sub_430FC0`: the window 2.5 + 2 x (1/7) x (G mod 8), kept in the register, against the double
    less the first light's float `flt_9D4BE8`; in the blips, the part's end +0x594C compared with the double, the time
    into the part the double less its start +0x5948 (stored as a float, then held to [0, 1] by `sub_425A90`), a new
    part's start the double's float.
- Where the expression calls rand() after loading the clock (the line locks +0x3EA8 of `sub_42C020`, `sub_42D560`,
  `sub_430FC0`, a blips part's end +0x594C), the compiler keeps the clock across the call in a float of the stack
  (`fstp` of 32 bits): the float of the double, the copy's value; the sum (the rand() term + that float) at 53 bits.

**The scoring's crossing** (`sub_46C6F0`, the `TIMING` response of the car's collision pass, in the world pass). The
crossing time is `sub_595580`'s: the vehicle's step instant +0x286C (the double of the clock its last step stored,
`sub_5A7520`; `sub_5A71A0` at its preparation) less the part of the tick before the line, interpolated between the
distances of the car's two poses to the line's plane (at most 0.025 s; the instant itself when the part is negative).
Its float a3 becomes the lap's start (+0x7C, a float) and the crossing the replay and the results keep; the time into
the lap a2 is the double less the lap's float start at 53 bits, stored as a float (the lap's time at the line).
`sub_46A5C0` scores with them: the lap's time a2, the finish time a3 less the green's float `flt_9D4B24`, the timed
race's end tested with the float a3 against the end's float; at the flag `flt_73400C` = the double + 2.

**The results' stream** (`sub_486760`): every line `<kind et="%.1f">` is written with the clock's double itself, at the
moment of the writing; the score line's own `t=%.3f et=%.3f` are a2 and a3 (`sub_46A5C0`).

**The replay.** Every record's time is the float of the double (the writers store it with an `fstp` of 32 bits:
`sub_46C6F0`, `sub_590210`, `sub_5A5250`, `sub_5A7BD0`, `sub_5AFE80`, `sub_4673F0`...); the deformation's and the
backfire's the float of the vehicle's +0x286C (`sub_5A5250`, `sub_5950E0`).

**The stall** (the pit object, in the world pass): `sub_562E30` stores the service's start as the double's float
(+0x7EC); `sub_563220` the stop's time, the double less the stop's start, stored as a float (+0x80C); `sub_560670` the
fuel's ((start + delay) - the double) x rate at 53 bits; `sub_55D530` a timer +0x1A4 against the double.

**The cameras** do not read the clock: the track's cameras move by the frame's game time (`dbl_9D5C78`), the vehicle's
by its real time (`dbl_9D5C70`), `sub_43ACC0`, `sub_43B8E0`; the replay's frame reads the replay's clock
(`dbl_752530`).

**The frame's readers** (outside §23's closures: the session's phases `sub_488900`, the lights `sub_4844A0`, the
formation's `sub_486690`, `sub_48B200`, `sub_4863B0`, the yellows' `sub_48A3B0`, `sub_488180`, the incidents) read the
double at Direct3D's 24 bits: a comparison of the double exact, an operation on it rounded to 24 bits (§26).

**The AI's dry weight.** The double 9.81 has five users: the player's static placement (`sub_578840`, §27), the AI's
preparation `sub_5A1630`, and the garage's estimates (`sub_5B45D0`, `sub_5B4910`, from `sub_5B85F0`). In `sub_5A1630`,
at 53 bits: W = the HDV's Mass (a double of the vehicle's file object) x 9.81; the two CG settings as doubles
(notch x step + min of their ranges: right A, rear B); each wheel's share (1 - A)(1 - B), (1 - B) A, (1 - A) B, A B
kept in the register and stored as the wheel's float (+0x1AC); each wheel's dry load the share x W stored as a float of
the stack, then given to the wheel (its sink, `load / k`) -- the rear left's share read back from its float before its
product (it is stored first). The float 9.8100004 is the AI's tables' (`sub_598D90`) and the HUD's (`sub_49D6C0`,
`sub_49E760`).

Certainty: strong for the widths and the orders (each operand at its address, the stack followed instruction by
instruction), for the copy +0x5838 (its two writers, every reader of it), and for the readers' closures as §23's.

**In the port** (27 November 2026): `ai.c` keeps the double at the tick (`g_clock_s`, given by `ai_update`) beside the
controller's float copy (`g_clock`, its float): the marks' poster, the first mistake's schedule, the lights' phase
(`grid_throttle`), the crossing's time into the lap and the lap's time, the stall's jacks and fuel read the double, on
both machines (as `race.c`'s world pass groups, the Vita too: an operation on the double is a double's); the rest of
the controller the float copy, as before. `results.c` writes the stream's et with the double and keeps the crossing's
float; the replay's timing event takes the double less the lap's start; the port's camera paths (`campath=`) the
double. The AI's dry weight on the PC as `sub_5A1630` (`physics.c`, `AI_PREP_GRAVITY`, `AI_D`); in float the port's to
the bit. Not ported then, since ported (§30): the crossing's interpolation in the tick (`sub_595580`: the port's
crossing was its tick's clock), the placement's +0x57E4 (the port's stuck test had no such grace), the frame's readers
of the double in `ai.c` (the formation's, the yellows'), which kept the float copy. Manual "Multibody in double precision on the PC",
fourteenth and fifteenth parts.

## 29. Additions of 27 November 2026: the aids' floats and their operands, their headings, the jacks' anchor (copy `p2_aids`) [H]

**Method.** `sub_57BE30` (the player's aids), `sub_568BE0` (Brake Help's crossing) and `sub_56B0D0` (the jacks) read
instruction by instruction from §27's constants on: for each float constant of the aids, the expression it enters, the
width and value of each operand there (the x87 stack's values, the stack's slots stored as floats and loaded again,
the fields), and the order of the operations, at the world pass's 53 bits (§23). Below, x, y, z are the body's axes in
world space (z its rear axis, so the nose is -z), the CG the body's position (+4, a double).

**The float constants.** 1 / 3 (0.3333333432674408), 3.1666667 (3.1666667461395264), 0.95 (0.949999988079071),
269.99994 (269.99993896484375), 0.8 (0.800000011920929) and 1 / 13 (0.07692307978868484) of Brake Help; 0.2 and -0.2
(0.20000000298023224) of Autopit's pedals; 0.05 (0.05000000074505806) of Repeat Shifts; pi and 2 pi (3.1415927410125732,
6.2831854820251465) of the two headings: each loaded as a float, its value in double the float's. The roadmap's
"Autopit's pedals 0.2, 0.1, 0.05" (§27) holds for the 0.2 only: the float 0.05 is Repeat Shifts', the float 0.1 the
lane worker's wave (below).

**Brake Help** (spec_aides 4).
- The speed v: |V|^2 = V_x^2 + (V_y^2 + V_z^2), V_x and V_y the velocity's doubles still on the stack, V_z read back
  from the float the function stores; v a double, its float stored too.
- b = (v - V_ref) x 1/3 + 1 below V_ref; level 1's (b + B) x 0.5.
- The guard (v above the double 14): the CG's floats in x and z, its height 0; the nose's three components stored as
  floats; of the 25 waypoints after the nearest, the first takes the side with the nose's doubles (still on the stack),
  the others with its floats, the side's sum (n_y p_y + n_z p_z) + n_x p_x against 0; each edge point wp + perp x the
  right width (or - perp x the left width) stored as a float. The crossing (`sub_568BE0`, of floats): with the edge's
  direction a = (p_z, 0, -p_x) and d = the edge point less the CG in x and z, when a_x is 0, r = a_x / a_z and
  t = (d_x - d_z r) / (n_x - r n_z), else r = a_z / a_x and t = (d_z - d_x r) / (n_z - n_x r); a zero denominator (or a
  of no length) gives the float's largest value. Ahead (t > 0), the miss m = edge - (t n + CG), its y edge_y - t n_y,
  (m_x^2 + m_z^2) + m_y^2 against the float 400; t_min a float (the float 500 at the start).
- lambda = |((-E_y) p_y + (z_CG - E_z) p_z) + (x_CG - E_x) p_x| at the nearest waypoint (the CG's floats, its height
  0); c = |(n_y d_y + n_z d_z) + n_x d_x| with the nose's floats and the waypoint's direction.
- V_r = 14, + (3 - lambda) x 3.1666667 under 3 m, + (|c| - 0.95) x 269.99994 above 0.95, + t_min x 0.8 (the floats).
- The pedals compare the speed's float: above V_r no throttle, and B = min(1, (v - V_r) x 1/13) when that is above B;
  within 13 m/s under it T = min(1, (V_r - v) x 1/13) when that is below T.

**The line point** (Brake Help and Steering Help, once per step when either is on, before both).
- The nearest waypoint's cache (+0x268) keeps the CG's double (+0x26C); the waypoint is looked for again (with the
  CG's floats) when (dz^2 + dy^2) + dx^2 is above the double 0.010000000000000002 (0.1 x 0.1); Spin Recovery's cache
  (+0x2D0, +0x2D4) the same with (dx^2 + dz^2) + dy^2.
- The point x the line point reads is the CG on the stack: its doubles when the cache held, the floats it searched with
  after a search (the two paths join with the point on the stack).
- p = (E - x).dir in the order (t_y d_y + t_z d_z) + t_x d_x, stored as a float.
- Half the car's offset from the line, a0 = ((x - E).perp, the same order) x 0.5; o0 = a0 perp, its y and z stored as
  floats, its x kept on the stack.
- The neighbour's share f: p >= 0, p / the previous waypoint's length; p < 0, -(p x (1 / the length of the nearest)),
  the next one; held to [0, 1].
- At the neighbour a1 the same; the aim's offset in x o0_x + (a1 np_x - o0_x) f (o0_x the double), in z
  (a1 np_z - o0_z) f + o0_z (o0_z the float), both stored as floats.
- V_ref = vb + f (vb' - vb) of the two waypoints' floats (no test of an unknown speed: the port keeps its own).

**Steering Help** (spec_aides 3).
- D = max(0, V.dir) x 0.29 + 3 (doubles), V the velocity's three floats, (x + y) + z.
- The walk from p (the float): |dir| = sqrt((d_y^2 + d_z^2) + d_x^2), the sums of the lengths in double, the
  straight-on aim E + dir (D - s) stored as a float.
- The offset (floats) added to the aim's floats in double; with Autopit's pull the offset is (share x b) x the nearest
  waypoint's perp, stored as floats, without the neighbour (the port interpolates it as the half offset: not ported).
- The heading: Delta = atan2(-z_z, -z_x) - atan2((a_z + o_z) - z_CG, (a_x + o_x) - x_CG), the CG's floats whatever
  the cache; above the float pi Delta - the float 2 pi, below -pi Delta + 2 pi; h = Delta x (1 / L), 1 / L the step's
  (a double), held to [-1, 1].
- The fade's speed along the rear axis w = (z_z V_z + z_y V_y) + z_x V_x, the doubles.

**Spin Recovery** (spec_aides 6).
- (V_z^2 + V_x^2) + V_y^2 under the double 4; y_y above 0.5.
- The CG's floats; the garage spot's floats less them, (d_x^2 + d_z^2) + d_y^2 under the float 9: no torque.
- The side ((y_CG - wp_y) p_y + (z_CG - wp_z) p_z) + (x_CG - wp_x) p_x, off the road below -width_l or above width_r.
- The heading wanted atan2(-(wp'_z - z_CG), wp'_x - x_CG) towards the next waypoint's wp_pos off the road, else
  atan2(-dir_z, dir_x); the nose's atan2(z_z, -z_x); when the heading wanted less the double pi is above the nose's,
  the nose's + the float 2 pi, else when the heading wanted + the double pi is below it, the nose's - the float 2 pi;
  Delta = the heading wanted less the nose's; |Delta| at most the double pi / 10: no torque.
- r = (y_z w_z + y_y w_y) + y_x w_x; the torque r x -1100 +- 19,000 (+ for Delta > 0) about y.

**Autopit** (spec_aides 7).
- The pedals' 0.2 and -0.2 are floats (the stop, the exit at red, the traffic); the exit's target is (delta + 10) x the
  double 0.2.
- The stop: the car's AIW point (`sub_595520`) and its offset to PitPos stored as floats; d its dot with the stall's
  heading (from the stall's matrix, `sub_60BE80`, floats) in the order (x + z) + y; v_s the velocity's floats on it in
  the order (y + z) + x; e from d as computed, the stall's share and its cosines from d's float.
- Read on the way, not ported (rules rather than widths, for both machines): the traffic's rho is -(V_o.z) - |V|, the
  other's velocity on the car's 3D rear axis ((z + x) + y) less **the car's speed |V|** (the port's: its speed along
  the nose in the ground plane), the window -25 < (P_o - CG).z < 0 and |(P_o - CG).x| < 3 on the 3D axes from the
  CG (the port's: from the car's origin, in the ground plane); the exit at red measures its objects from the CG's
  floats, (dy l_y + dz l_z) + dx l_x with the nearest waypoint's direction, the first object's distance stored as a
  float, the second's kept as a double (the port: from the car's origin, `race.c`'s direction); the lane worker's
  wave is its float time + the float 0.1 below the float clock (+0x108; the port counts the time since, `race.c`); the
  stall's heading is its matrix's (the port's from its yaw).

**Repeat Shifts and the override** (spec_aides 9.1, 9.2). A press is dropped while (n + 1) x 0.05 + the last shift's
date (+0x3C, a double) is above the step's clock (+0x84), the date then moved to the clock; Auto Shift Override Time
the same with the setting's float; Manual Shift Override Time's test (the date + its float below the clock) was
already the port's.

**The jacks** (`sub_56B0D0`). The anchor of point j in y is one double: (((y_j - h_j) + lift_j) + ride height_j) +
m x 1.5328125e-05, y_j the point's world height (the rotation's products in the order z, y, x, + the CG's), h_j its
height above the ground, the lift a float argument; x and z the point's world coordinates. All four lifts 0: off.

Certainty: strong for the widths, values and orders (each operand at its address, the x87 stack followed through each
branch); strong for the line point's two widths (both paths read to their join).

**In the port** (27 November 2026, the PC's `PHYS_DOUBLE`): all of the above but what is said not ported (and the
jacks' rotation order, the port's `PTO_WORLD` everywhere), behind PORT_PLAYER_FLOAT: `simreal.h` `PR_F32` (a float of
the game in the player's double code, its float in float), `physics.c` `line_pt`, `g_near_new`; the Vita's float code
unchanged to the bit. Manual "Multibody in double precision on the PC", sixteenth part.
## 30. Additions of 27 November 2026: a crossing's time within its tick, the frame's readers of the formation and the caution, the AI's reset's grace (copy `p2_cross`) [H]

**A crossing's time** (`sub_595580`, called by the scoring's `sub_46C6F0` on the vehicle's object at +4). The step
instant +0x286C is the double the general pass gives the vehicle's step (`sub_5A7520`, from `sub_4625A0` and the
advance `sub_443F20`): the physics' own time, the count of steps times 1/360 s (`dbl_698948`) summed as a double, at the
end of the step whose 40 Hz pass runs; not the session clock `dbl_9D5C80`, which the steps follow. The message the
`TIMING` response carries is the cut's record (`sub_5DC880`): the instance, the segment's index (+0x14), the
triangle's normal turned into the world (+0x24) and the cut point (+0x30). `sub_5DD440` takes the instance's meshes,
`sub_5DC880` each triangle in its order against the 13 segments in theirs (`sub_594660`) and sends the response at
each cut at once (`sub_5E1410`): the scoring's first message in order is the first triangle cut, by the lowest of its
segments. Then `sub_595580`: d the float of n.c; for two points, the end of that segment (the feeler's point
+0x336C + 12 k, from the object's origin in its axes) and the point R (`sub_595200`: on the axis, at the front tyres'
contact level, at the front of the feelers' box, `spec_placement` §3.3), the point in the world (`sub_43CB20`: the axes
+0x2874, the origin +0x2898) and its velocity (`sub_592810`: the velocity +0x28BC plus the rotation +0x28C8 cross the
point, in the car's axes, turned into the world); the time (n.x - d) / (n.v), 0 when n.v is 0, the segment's stored as
a float, R's kept in the register; the larger of the two; negative: the instant itself; at most the float 0.025: the
instant less it; else the instant less the double of the float 0.025. All at the world pass's 53 bits. So the time
since the point crossed the plane at its velocity of this pass (the pose of the pass before is not read): with the
lines met by the nose, the time since the nose crossed.

The real game's 024 (Montreal, the player's car under the AI, its results of 2026-11-18 21:11): the 44 crossings' et
modulo 1/40 s fall in five bins of 5 ms 12, 7, 11, 7, 7, two within 0.5 ms of a tick: spread over the tick.

**The frame's readers** (outside §23's closures, at Direct3D's 24 bits). `sub_486690`, the files' upkeep: in the
formation's phase (3) the clock against the float sum (+0xB4, the phase's start) + 4, exactly; past it every car of
the list not in a file joins one (`sub_4823F0`, `sub_482250`) and the last upkeep's time +0x754 becomes -10; then at
each frame the float +0x754 less the double, rounded, its absolute value at least 1: the upkeep (`sub_481D70` for both
files, `sub_482490`), +0x754 the double's float. `sub_4844A0`, the lights' launch: its record's time the double's
float, the first light the double + 3, the green ((the double + 3) + 2r) + 5 (`dbl_682828`), each operation rounded, r
the shared table's next uniform (`flt_B23C54`). `sub_4863B0`: the skip's time the double + 3 as a float; `sub_488180`:
the green's time +0xB8 the double's float; `sub_48A3B0`: each queued car's time against the double, their difference
rounded, within 3 s; `sub_48B200`: its messages' times the double + 300, + 1 and + 3 as floats, its tests the double
against float sums (the phase's start + 1.5, + 4).

**The AI's reset's grace.** The slow-car tests' last good instant +0x57E4 is the controller's float copy whenever the
car is over 0.8 of its line speed (+0x57D0, 1 above 40 m/s; `sub_425CC0` at 0x426694). The float copy less it, at 53
bits: over 1 s, an AI car's slow-car mark (0x426CF3, or the heading 0.7 rad off); over 3 s, the human car's (0x4260CF,
or the heading; then its expected speed +0x5AAC above its speed along the waypoint +0x57C0: `sub_4237E0(1)`); under
0.5 s with v over 0.75 V, or v over 50 m/s, a recovery ends (`sub_42D260`). Every placement sets it to 0 (`sub_4304B0`:
the same store as +0x5AAC's, the x87 stack followed through the function); the AI's reset to the double + 5
(`sub_42D560`, on its way to its end: a car within 1.75 m of its stall returns before). `sub_42D560` is called by
`sub_430FC0` (a waiting car at the phase's green, with -1), `sub_464AE0` (the formation's phase: every vehicle and at a
rolling start the safety car, with -1; the placing that follows, `sub_47FA60` -> `sub_4304B0`, sets 0 again),
`sub_47F710` (Toggle AI Control, -1) and `sub_4863B0` (the rolling start's skip, every vehicle, the human's included,
with 0).

Certainty: strong for the crossing's operands and order (each read instruction by instruction), for +0x57E4's writers
and readers (every reference in the controller's range), and for 0 at `sub_4304B0`; medium for the message the
scoring takes when several segments cut in one pass (the order of the cuts and the sending at each are read, the
sending's queue was not followed).

**In the port** (27 November 2026, both machines): `track.c` `track_trigger_cuts` finds a line's first cut in that
order; `physics.c` `coll_pass` takes the part of the tick before each line at the pass that meets it (`trig_part_of`),
with the port's R (`ref_q`), the pass's velocity and spin (world), and the player's pass's time into its call; `ai.c`
times an AI car's line at its tick's clock less the part (the vehicle's step instant: the port's tick's clock, the
session's, which the game's steps follow), `race.c` the human's at his call's start plus the pass's time less it;
`results.c` writes the stream's line at the clock and its et, the laps and the replay's event from the crossing.
`ai.c`'s formation and caution functions take the tick's double, each operation on it rounded (`CLK24`), `race.c`'s
lights the game's order; `plant` (the placement) puts the last good instant at 0, `pl_reset` and `ai_form_skip` at the
double + 5. Manual "Multibody in double precision on the PC", seventeenth part.
