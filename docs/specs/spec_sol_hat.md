# Clean-room specification — The game's ground ("HAT", `htree.cpp`): building, curved surfaces, queries (rFactor 1.255)

Written on 16 November 2026, from the copy `p2_1/rf.i64` (raw outputs `p2_1/g01.txt` to `g19.txt`, read for
the behaviour, never copied), the files that the game writes itself (`UserData/LOG/HAT/*.hat`, read without
modifying them) and the GMTs of the installed tracks. Completes and corrects `spec_ia_pneus.md` §3.8 (query of the AI's wheels) and
`spec_pneu_joueur.md` §3.14 and §6 (the player's ground grid).

**Overall degree of certainty: very high.** The port builds the ground with these rules (`game/hat.c`) and finds again, **to
the byte**, the seven files of the game present on the machine (Brianza_JR, Brianza_HistA, Orchard_Lake_Oval,
Orchard_Lake_RC, Lienz_24H, Lienz_RHC, Nuer_EuropeanGP): 460,346 triangles, 1,381,038 vertex heights,
1,381,038 heights of edge midpoints, all the flags and all the materials (`tools/hatcheck.py`). What is
not covered by this check is said in §7.

---

## 0. What to remember

1. The game's ground is not made of the triangles of the meshes. When a track is loaded, the game makes **a list of
   its own** from them: it cuts each triangle into four, **smooths the heights** (the vertices move by ±2.5 cm at most),
   merges the pieces that agree, and lays on each remaining triangle **a second-degree surface**
   h(x, z) = a·x² + b·z² + c·xz + d·x + e·z + f that goes through its three vertices and the midpoints of its three edges.
2. This surface is **lowered by the `Sink` of the material** (f − `Sink`): `Sink` is therefore not "read without use", it
   is in everyone's ground (player, AI, placement, objects). Grass +0.014, gravel +0.017 (the physical ground is
   lower than the mesh), kerbs −0.014 (higher).
3. Only the triangles of the `HATTarget` meshes whose material has a `[FEEDBACK]` block with a non-zero
   `Dry`, and which face upwards (n_y ≥ 0.001), enter the ground. A material without a block has **no ground**.
4. A query takes, under (x, z), the triangle whose surface is nearest a height y, none more than
   `reach` above; the **triangle of last time** is tried first and kept without searching. A **flag** per triangle
   ("it overlaps another triangle of the ground") forbids this shortcut for one of the two forms of the query.
5. The player's tyre makes at each evaluation 4 corner probes, 16 grid points and 1 probe under the contact
   point, each with its triangle of last time (§4.3).

---

## 1. Landmark functions

| Address | Role |
|---|---|
| `sub_5572A0` | building of the ground at loading (called by the TDF reader `sub_49EEB0`) |
| `sub_5569B0` | gathering of the triangles of the scene, checksum of the cache |
| `sub_553BC0` | addition of a triangle, cut of the edges longer than 150 m |
| `sub_552DC0`, `sub_552C70`, `sub_5519B0`, `sub_551920` | list, shared nodes (vertices, midpoints) |
| `sub_556290` | filter: smoothing then `sub_555990`, then `sub_551CF0` and `sub_552730` |
| `sub_552650`, `sub_551DD0`, `sub_551AA0` | smoothing of a list, smoothed height of a node |
| `sub_555990`, `sub_555720`, `sub_553D60`, `sub_553DA0`, `sub_553E80` | cut into four, classification and merging |
| `sub_551CF0` | removal of the triangles with two vertices merged in (x, z) |
| `sub_552730`, `sub_552560`, `sub_551BC0`, `sub_551C70`, `sub_552390` | overlap flag |
| `sub_554420`, `sub_60CD10`, `sub_60CB70`, `sub_6343F0`, `sub_60CC20` | surface of a triangle, Gaussian elimination |
| `sub_5566D0`, `sub_554AF0`, `sub_555120`; `sub_556340`, `sub_554B80`, `sub_5553A0` | writing and reading of the `.hat` cache |
| `sub_553F00`, `sub_556190`, `sub_5554F0`, `sub_553B20`, `sub_553270` | 64 × 64 grid and search trees |
| `sub_5576D0`, `sub_5533A0`, `sub_5531F0` | query: preparation, test of a triangle, normal |
| `sub_554130`, `sub_5541B0`; `sub_5541F0` | the two forms of the query (with and without the flag) |
| `sub_56DD80` | evaluation of the player's tyre (probes of §4.3) |
| `sub_5D92A0`, `sub_5DB570`, `sub_5DB2C0`, `sub_5D9E90` | reading of a GMT, triangle list of the mesh |
| `sub_49A1E0`, `sub_49A880`, `sub_49A8F0` | material of the TDF, search by name |

---

## 2. The triangles of the scene

### 2.1 Order and source (`sub_5569B0`)

- For each instance of the scene, in the order of the scene; for each of its meshes that carries `HATTarget`
  (bit 0x400000); for each triangle of the **triangle list of the mesh**, in the order of this list.
- **The triangle list of a GMT** is a separate table in the file: count at +0x17C, position at +0x180
  (relative to file + 4), records of 32 bytes: three vertex numbers (u16) in the buffer of the
  triangle's primitive, at +8 the number of the primitive in the table of the primitives (+0x174, +0x178). They are the
  same triangles as those of the index lists of the primitives, with the same vertices in the same order, but **in
  another order of triangles** (checked on `Oval_TrackMain08.gmt` and `HistB_TrackEdge01.gmt` of Brianza: 1,260 and
  374 common triangles, none at the same rank). The rest of the record (16 bytes at +16: four floats, a
  sphere?) is not read here.
- The order matters little but it matters: it sets the order of the sums of the smoothing (last bit) and, in §3.3, which triangle
  writes a shared height last. With the order of the primitives, 0.07 % of the heights differed from the game's
  file by one unit of the last digit and two heights by 2·10⁻¹³ m; with the order of the list, none.
- Vertices: the positions of the buffer of the primitive (floats), as they are.

### 2.2 Triangles kept

A triangle is kept if, in order:
1. the name of its material finds a `[FEEDBACK]` block of the TDF (`sub_49A880`, without case); otherwise it is not in
   the ground;
2. the `Dry` of this block is not 0 (the game computes `Dry` − (`Dry` − `Wet`)·0);
3. its normal n = (P0 − P1) × (P2 − P1), normalised (computed in double from the floats, sum n_z² + n_y² + n_x²,
   result stored as a float), has an n_y ≥ 0.001; a triangle without area is left out.

Measured: Brianza_JR 23,511 kept out of 23,583; Orchard_Lake_Oval 19,273 out of 25,986; Lienz_RHC 67,422 out of 68,783.

Each triangle kept carries the **block number** of its material (index in the table of the blocks) and a smoothing
key. The key comes from a variable (`dword_AAE298`: 1 → `Legal` of the block, 2 → `FilterID`, otherwise "none") that no
code writes: it is always "none", and the smoothing then compares **the block numbers**.

Without any triangle: a triangle of 1 cm at the origin, and four error lines ("Cannot seem to find any HAT
polys…").

### 2.3 Cut of the long edges (`sub_553BC0`)

The squares of the lengths of the three edges (differences of x and of z rounded as floats, height in double;
sum dz² + dx² + dh²). If the largest goes beyond 22,500 (150 m), the triangle is cut in two at the middle of this
edge, and each half is taken again likewise (the first half first). On a tie the edge 0–1 comes before 1–2, and
1–2 before 2–0. No installed track has any.

### 2.4 Lists and shared nodes (`sub_552DC0`)

- A triangle of a list names six **nodes**: vertex 0, midpoint 0–1, vertex 1, midpoint 1–2, vertex 2, midpoint 2–0.
- A node has x and z (floats), an original height H₀ and a smoothed height H (doubles; H = H₀ at creation), and
  the list of the triangles that name it (**the first 11 only**, the count going on beyond).
- Two pools per list, the vertices and the midpoints. In a pool, a node is found again when x, z and H₀ are
  **exactly equal**; otherwise it is created. A midpoint has x = (x_a + x_b)/2 and z = (z_a + z_b)/2 rounded as floats,
  H₀ = (H₀a + H₀b)/2. Two neighbouring triangles therefore share their common vertices and the midpoint of their common edge;
  two triangles whose vertices differ by one bit share nothing.
- A triangle may be added with three imposed heights: they become the H of its three midpoints (the last
  triangle added has the last word on a shared midpoint).

---

## 3. The filter (`sub_556290`)

`sub_5572A0` calls the filter with the **constant 2**: `HATFilterMethod` of the TDF is read (0 to 2, otherwise a message)
but is passed on nowhere. Method 2 is therefore always applied: smoothing of the list of the scene (§3.1),
cut into four and second smoothing (§3.2), merging (§3.3), then §3.5 and §3.6.

### 3.1 Smoothing of a list (`sub_552650`)

1. **Each node** (vertices and midpoints) receives H = H₀ + s, s being the sum of §3.1.1 bounded to ±0.025 m. A node named
   by a single triangle, or by more than 11, keeps H = H₀. The computation reads only the H₀: the order of the nodes does not matter.
2. For each triangle, the H₀ of each midpoint becomes the mean of the (smoothed) H of the two vertices of its edge.
3. Each midpoint: H ← (H₀ + H)/2. A midpoint therefore ends halfway between the mean of its two smoothed vertices and its
   own smoothed height.
4. For each triangle, x, z and H₀ of each midpoint are set back to the means of its two vertices (original H₀).

#### 3.1.1 The sum of a node N (`sub_551DD0`)

- For each triangle T of N (in the order of its list): its normal (P0 − P1) × (P2 − P1) with the H₀; T counts if
  n_y/|n| ≥ 0.7 (|n| = √(n_x² + (n_z² + n_y²))). The **neighbours** of N in T, in this order:
  - N is vertex 0: midpoint 0–1, midpoint 2–0; vertex 1: midpoint 1–2, midpoint 0–1; vertex 2: midpoint 2–0, midpoint 1–2;
  - N is midpoint 0–1: vertex 1, midpoint 1–2, midpoint 2–0, vertex 0; midpoint 1–2: vertex 2, midpoint 2–0, midpoint 0–1,
    vertex 1; midpoint 2–0: vertex 0, midpoint 0–1, midpoint 1–2, vertex 2.
- A table of entries (neighbour, block number): each neighbour of the list is looked for in it (same node, same block), added
  if it is missing; if it has no "previous" yet it receives the neighbour before it in the list, if it has no
  "next" the neighbour after it. Two triangles of different blocks are therefore not smoothed together.
- For each entry (in the order of creation) that has a previous c and a next b, with a = the neighbour, all taken
  relative to N (dx and dz: differences of the floats in double; dh: difference of the H₀):
  - u = a × (0, 1, 0) (horizontal, across the line N→a), w = u × a (in the vertical plane of the line, upwards),
    each normalised (sum of the squares: (u_z² + u_y²) + u_x², (w_z² + w_x²) + w_y²);
  - s_b = u_x·b_x + (b_z·u_z + u_y·b_h), s_c = u_x·c_x + (u_y·c_h + u_z·c_z): on which side of the vertical plane;
    h_b = (b_x·w_x + w_z·b_z) + b_h·w_y, h_c = (c_x·w_x + c_z·w_z) + c_h·w_y: height above the line;
  - the entry counts only if b and c are **on either side** (s_b and s_c of opposite signs, strictly);
  - fold = |atan(h_b/s_b) − atan(h_c/s_c)|; beyond **0.15 rad** the entry does not count (a sharp edge is not
    smoothed);
  - sum ← ((h_b + s_b/(s_b − s_c)·(h_c − h_b)) / w_y)·(1 − fold·6.666…)·0.5 + sum: the height at which the
    segment b–c passes above the line N→a, brought back to the vertical, weighted down to zero when the fold reaches
    0.15 rad, and counted for half.
- **The arc tangent** is the processor's (x87 instruction, result on 64 bits): the first is stored in
  double (53 bits), the second stays in its register (64 bits), and their difference is rounded to 53 bits. An arc
  tangent in double differs from it by one unit of the last digit from time to time, and the surfaces fitted afterwards
  amplify the gap (up to 7·10⁻¹² m on a midpoint). The port computes them on about 80 bits and reproduces these
  roundings (`hat.c`, `fold_of`): identity to the byte on the seven files.

### 3.2 Cut into four (`sub_555990`, start)

After the smoothing of the list of the scene, each triangle (P0, M01, P1, M12, P2, M20, with their smoothed H) gives four
triangles of a new list, in this order: (P0, M01, M20), (M01, P1, M12), (M20, M12, P2), (M12, M20, M01). The
H of the first list become the H₀ of the second. The second list is smoothed in its turn (§3.1).

### 3.3 Merging (`sub_555990`, `sub_555720`)

For each group of four pieces, in order:
1. The surface of each of the four pieces is fitted (§3.4, without `Sink`). If one fails: kind 4.
2. Otherwise the surface Q of the whole triangle (its six nodes in the second list: P0, M01, P1, M12, P2, M20) is fitted,
   and compared with the surfaces of the pieces, **to within 0.5 mm**, at the quarters of its edges (the midpoint of edge k of each
   piece that borders edge k of the triangle):
   - an edge one of whose two quarters differs is "curved";
   - more than one curved edge: **kind 0**, the four pieces stay;
   - none: comparison at the three inner midpoints (piece 0 edge 1, piece 1 edge 2, piece 2 edge 0); all
     agreeing: **kind 4**, the whole triangle comes back; otherwise the three edges are held as curved;
   - for each curved edge k (in order): the two **halves** of the triangle cut from the midpoint of edge k to the
     opposite vertex are fitted; if the first agrees with piece k at the midpoint of its edge k+1, and the second
     with piece k+1 at the midpoint of its edge k+2: **kind k+1** (two triangles). None: kind 0.
3. Then, for each group of non-zero kind, in the order of the groups: Q is fitted again and the heights H
   of the **quarters of the edges** of the whole triangle are replaced by Q(x, z), except on the curved edge (kinds 1 to 3).
   These nodes are shared with the neighbouring triangle: **the last group that writes has the last word**.
4. The final list, group by group: kind 0, the four pieces; kinds 1 to 3, the two halves; kind 4, the
   whole triangle; each triangle with the H of its vertices (which become its H₀) and the H of its three midpoints
   imposed.

Measured (pieces by 4 / 2 / 1): Brianza_JR 2,478 / 1,586 / 19,447 groups → 32,531 triangles; Lienz_RHC
27,971 / 8,822 / 30,629 → 160,157; Orchard_Lake_Oval 2,923 / 847 / 15,503 → 28,889.

### 3.4 The surface of a triangle (`sub_554420`)

- **Edges** (floats): for the edge a→b with the third vertex o: A = z_a − z_b, B = x_b − x_a,
  C = B·z_a + x_a·A (B in double before being stored), the whole changed in sign if o is on the wrong side. A point is
  **in** the triangle if A·x + B·z ≥ C for all three (the border is inside). The game then sorts the three edges by
  length (without effect on the result).
- Triangle **without area in (x, z)** (the first two edges parallel): refused ("Verts can't be calculated from
  edges").
- **Six conditions**: h = a·x² + b·z² + c·xz + d·x + e·z + f at the three vertices (x, z floats, H) and at the three
  midpoints (x and z = means of the vertices **in double**, H of the midpoint node). Gauss–Jordan elimination **without
  pivoting** (`sub_60CD10`): a row is swapped only for a pivot exactly zero (the first following row whose
  term is not zero); the row is multiplied by the inverse of the pivot (except pivot 1); each other row whose
  term is not zero receives pivot_row × (−term), the zero terms of the pivot row being skipped.
- **Check**: if the surface departs by more than **1 mm** from one of the six nodes, it is replaced by the **plane** of the
  three vertices (a = b = c = 0, same elimination with 3 rows). Measured: 6 planes out of 32,531 at Brianza_JR, 4 out of 160,157 at
  Lienz_RHC, none at Orchard Lake and at the Nürburgring.
- **`Sink`**: for the triangles of the final ground (writing as well as reading of the cache), f ← f − `Sink` of the material.
- **Height** at a point, in this order: h = x·((c·z + a·x) + d) + z·(b·z + e), then + f.
- **Normal** (`sub_5531F0`): x and z rounded as floats; g_x = ((x·a)·2 + z·c) + d, g_z = (2·(z·b) + x·c) + e;
  n = (−g_x; 1; −g_z)/√((g_z² + g_x²) + 1), stored as floats.

### 3.5 Triangles removed (`sub_551CF0`)

In the final list, a triangle two of whose vertices have the same (x, z) is replaced by the last one of the list, which
is not examined in its turn. None in the seven tracks.

### 3.6 The flag (`sub_552730`, `sub_552560`)

The flag of a triangle of the final ground is 1 if it **overlaps in (x, z) another triangle of the ground**. The
(x, z) boxes of the triangles are sorted by minimum x; for each pair whose boxes overlap (strictly in z),
the test is:
- a vertex of one strictly inside the other **shrunk by 1 mm** (each edge moved by 1 mm towards the
  inside); or
- two edges **of the same rank** (edge k of one, edge k of the other: the game does not cross the ranks) that cut each other more than
  1 mm from their four ends.

Two neighbouring triangles of a mesh do not overlap; a marking, a strip or a kerb laid on the road
overlaps the triangle of the road. Two exactly superposed triangles (same vertices in x, z) are **not** seen
(no vertex strictly inside, merged edges): this is why 1,840 superposed triangles of Orchard_Lake_Oval
do not have the flag. Measured: 1,987 flags out of 32,531 at Brianza_JR, 1,984 out of 28,889 at Orchard_Lake_Oval,
5,785 out of 44,122 at Orchard_Lake_RC, 3,537 out of 160,157 at Lienz_RHC.

**Use**: `sub_554130` does not take again a triangle of last time that has the flag (it then looks for the nearest
surface); `sub_5541F0` ignores it.

### 3.7 The cache (`sub_5572A0`, `sub_5566D0`, `sub_556340`)

- File `UserData\LOG\HAT\<scene>.hat` (gzip). Read again, without building, if it is **more recent than the SCN and the
  TDF**, if its header is "Ver 0.14 This file is automatically generated" and if its **checksum** is that
  of the scene (a sum of the bits of the vertices weighted by a counter from 7 to 900, on the triangles kept whose
  block has `Legal`, plus the triangles of five other groups of meshes).
- Content: sum, origin and step of the grid (4 doubles), number of triangles, of tree nodes, of vertices; the
  vertices (x float, H double, z float); the tree, with per triangle the three H of the midpoints (0–1, 1–2, 2–0), three
  vertex indices on 21 bits, the flag (bit 31) and the block number.
- The coefficients of the surfaces are not in the file: they are fitted at reading as at writing.

### 3.8 The search structure

A grid of 64 × 64 cells over the (x, z) extent of the ground (`sub_553F00`: step = extent/64, origin at the half step), a
cell found by **rounding to the nearest** of (x − origin)/step (`fistp`; `spec_ia_pneus` §3.8 said "truncated":
wrong), folded onto 12 bits; each cell holds a subtree of a tree of oriented planes (16 directions,
`sub_553270`). It is only an acceleration: the answer of a query is given by the tests of the triangles (§4.1).
The port has its own grid (cells of 8 m).

---

## 4. Queries

### 4.1 Test of a triangle (`sub_5533A0`)

Inputs (doubles): x, y, z, the reach upwards, the best gap (at the start the float 10³⁷), the triangle.
The point is in the triangle (three edges, border included); h (§3.4); refusal if h − y > reach; refusal if |h − y|
is not **strictly** smaller than the best gap; otherwise the triangle becomes the best. On an equal gap the
first one met stays.

### 4.2 The two forms

- `sub_554130` (wheels of the AI, placement, aerodynamics, objects, corners of the mesh of the player's tyre…): the triangle
  of last time, **if it does not have the flag** and if the test of §4.1 takes it, is returned without searching anything; otherwise search
  in the cell.
- `sub_5541F0` (points of the grid and contact point of the player's tyre): the same, without looking at the flag.
- `sub_5541B0`: `sub_554130` then the normal (§3.4).

### 4.3 The probes of the player's tyre (`sub_56DD80`)

At each evaluation of a tyre, with p the step of the grid (`spec_multicorps` §8.3), (X₀, Z₀) the corner of the mesh of 3p
that contains the low point, X₁ = X₀ + 3p, Z₁ = Z₀ + 3p, and **y = height of the wheel centre + 0.1 m**, reach upwards
**zero** everywhere (the nearest surface is then the highest under y):

1. **Four corners**, with `sub_554130`: (X₀, Z₀) trying the triangle of the tyre (wheel + 0x2D4); (X₁, Z₀) and (X₀, Z₁)
   trying that of the first; (X₁, Z₁) trying that of the third. The triangle of the tyre becomes that of the first
   corner.
2. **Sixteen points of the grid**, with `sub_5541F0`, each trying the triangle of the corner **on its side** of the mesh:
   the columns X₀ − p, X₀, X₀ + p are on the X₀ side, the columns X₁ − p, X₁, X₁ + p on the X₁ side; likewise in z.
   Height of the point: h + relief of the material of the triangle found; for the material of the first corner, the game adds
   sin(k·z)·A and sin(k·x)·A computed separately, then h; for another one, (sin(z·k) + sin(x·k))·A + h. Without a triangle:
   y − 100 m.
3. The lens against the 18 triangles of the grid (`spec_pneu_joueur` §6) gives the penetration and the point P. **Each cell is cut by the diagonal that goes from its corner (column + 1, row) to its corner (column, row + 1)**: the half of the corner (column, row) and the half of the corner (column + 1, row + 1) (points numbered column + 4·row: cell 0 = {0, 1, 4} and {1, 4, 5}, middle cell = {5, 6, 9} and {6, 9, 10}). With S = x + z and D = x − z of the low point, **twelve halves are tried only under a condition** (read in the disassembly, 0x570340–0x570840): {0, 1, 4} if x₀ + z₀ ≥ S − 2.414·p; {1, 4, 5}, {1, 2, 5} and {4, 5, 8} if x₅ + z₅ ≥ S − 1.414·p; {2, 3, 6} and {3, 6, 7} if x₆ − z₆ ≤ D + 1.414·p; {8, 9, 12} and {9, 12, 13} if x₉ − z₉ ≥ D − 1.414·p; {7, 10, 11}, {10, 13, 14} and {10, 11, 14} if x₁₀ + z₁₀ ≤ S + 1.414·p; {11, 14, 15} if x₁₅ + z₁₅ ≤ S + 2.414·p. The six others ({2, 5, 6}, {5, 8, 9}, {5, 6, 9}, {6, 9, 10}, {6, 7, 10}, {9, 10, 13}) always are; a half not tried is worth a zero penetration. These conditions are not always conservative (a step of more than 10 cm one cell from the low point would be ignored). The test of a triangle (`sub_56C940`) starts, except for the two middle halves, with an exact rejection: if the first vertex is outside the main sphere and if the two others are short of the plane tangent to the sphere on the side of this vertex, zero penetration; then the point of the triangle nearest each sphere, the penetration being the smaller of the two. Between two equal penetrations the first in the order of the trials stays. **The second sphere always exists**: for a tyre wider than it is high (r ≤ h_w), the first is raised by h_w − r and takes the radius h_w, and the second (centre C + a·(h_w + 1)) has the radius 2·h_w + 1 (`spec_pneu_joueur` §6 gave it only for r > h_w). If the axis of the wheel is exactly vertical, the game takes e = (0; 0; 1) and a = (0; 1; 0). Without
   penetration the evaluation stops there (the triangle of the tyre stays that of the first corner).
4. **The contact point**: (P.x, y, P.z), `sub_5541F0`, trying the triangle of the grid point of rank 5
   (2nd column, 2nd row). The triangle found becomes **the triangle of the tyre** and gives the material of the contact. Without
   a triangle: that of point 6, 7 or 8 (3rd and 4th columns of the 2nd row, 1st column of the 3rd), otherwise that of the first
   point that has one; none: no contact.

Consequence: where two surfaces are superposed under the tyre, the tyre stays on the one where it was, unless it has
the flag (the corner then looks for the highest under y, and the points of the grid that are in this same triangle
keep it).

`CrashRecovery` reads this triangle of the tyre (null: no ground under the wheel).

### 4.4 The relief of the material (reminder, `sub_49A1E0`)

A = `BumpAmp` × 0.25 (float); k = the float of (1/L × 2π) computed in double, L = `BumpWavelen` raised to 0.4 if it
is smaller; without `BumpWavelen` the block keeps k = 2π/0.1. `Sink` is stored in double (§3.4).

---

## 5. What the port does (16 November 2026)

- `gmt.c` reads the triangle list of the GMT (game geometry); `track.c` gives the `HATTarget` triangles to
  `hat_build` in the game's order; `hat.c` builds the ground (§2 to §3.6) and answers the queries (§4.1, §4.2);
  `track_surface` (the highest under y), `track_ground` (`sub_554130`), `track_ground_any` (`sub_5541F0`);
  `physics.c` does the probes of §4.3 (`mb_probe`, `mb_contact`) and the relief of §4.4.
- Declared differences: §7.

## 6. Check values

`python -I tools/hatcheck.py <hatdump.bin> <UserData/LOG/HAT/…hat>` (the port writes `hatdump.bin` with the test word
`hatdump`): for the seven tracks, all the triangles found again, all the heights equal to the bit, all the
flags and block numbers equal.

| Track | triangles of the scene | kept | final ground | flags | planes |
|---|---|---|---|---|---|
| Brianza_JR | 23,583 | 23,511 | 32,531 | 1,987 | 6 |
| Brianza_HistA | 28,550 | 28,478 | 40,755 | 2,638 | 6 |
| Orchard_Lake_Oval | 25,986 | 19,273 | 28,889 | 1,984 | 0 |
| Orchard_Lake_RC | 40,164 | 31,821 | 44,122 | 5,785 | 0 |
| Lienz_24H | 42,679 | 42,122 | 107,208 | 550 | 0 |
| Lienz_RHC | 68,783 | 67,422 | 160,157 | 3,537 | 4 |
| Nuer_EuropeanGP | 26,273 | 25,902 | 46,684 | 2,664 | 0 |

## 7. Uncertainties and differences

1. **Cases not exercised by the seven tracks** (read, not checked against a file): the cut of the edges longer than
   150 m (§2.3), the removal of the triangles with merged vertices (§3.5), the swap of rows of the elimination, the fallback
   triangle without ground.
2. **Fits that fail**: the game then keeps in its buffer the surface of the previous fit (or stack
   bytes at the very first); the port also keeps the previous one, zeros at the first. A final triangle without
   area in (x, z) stays in the game's ground with uninitialised coefficients (no point is inside, except on
   a line); the port leaves it aside. No case in the seven tracks.
3. **Equal gap** (§4.1): the first one met wins, in the order of the game's tree; the port takes the order of
   its grid. Happens only for two surfaces of the same height at the same point.
4. **The processor's arc tangent**: reproduced by computation (identical on the seven files written by this PC); another
   processor may give a different last bit in rare cases.
5. The game's search structure (folded grid, tree) is not ported: outside the extent of the ground, or if a
   subtree of the game missed a triangle, the answers could differ; not observed.
6. The checksum of the cache and the dates are not ported (the port neither reads nor writes the game's cache).
7. Precision: the game gives the queries positions in double; the port gives them as floats (precision choice of
   the port's physics, `spec_multicorps` §12), and computes the surface in double.

## 8. A triangle with a corner of no number (1 December 2026, copy `tr_1`) [H]

The scene's triangles (`sub_5569B0`) go to the ground only when the normal's function (`sub_587C20`) succeeds. It
compares 0 with l2 (the normal's length squared, before the root) by `fcomp`, then `test ah, 5` and `jp` to its failure:
equal (C3 alone) and unordered (C0, C2 and C3) fail alike, so a triangle whose l2 is not a number, a corner of no
number, is left out as a flat one is (it returns −1 and the caller skips the triangle). The next test, the normal's y
against 0.001 (`fcomp`, `test ah, 5`, `jnp` to the next triangle), keeps an unordered value; it is never reached by one.

The cut of the long sides (§2.3, `sub_553BC0`) never settles with a NaN (every comparison false, it cuts again): the
game never gives it one. Installed: one mesh of RallyWorld's BalcondeBizkaia/Goiuriaoiz has a triangle with two corners
of no number (its third at −628.1, 482.4, 560.3). The port left out l2 ≤ 0 only until 1 December 2026: that triangle went
on to the cut, and the track's load ended in a stack overflow (the port closed); now `hat.c` tests `!(l2 > 0)`.
