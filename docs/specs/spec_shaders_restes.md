# Shaders and programs: assembler, uncertainties, the game's families (16 November 2026)

Behaviour note (clean-room) of the sub-work item `g5`. Sources: the exe (copy `p2_g5\rf.i64`), the player's
files (`coreshaders.mas` and its 102 members, `GameData\Shared\*.GFX`, `GameData\Shared\RW`, the same under
`Rallyworld\`, the GMTs of all the installed MAS: 29,454 GMTs of `GameData`, 495,817 of `Rallyworld\GameData`), the port
(`shaders.c`, `hlsl.c`, `gfx_vitagl_prog.c`, `platforms/pc/src/vulkan/vk_prog.c`, `vk_hlsl.c`, `particles.c`, `track.c`,
`spin.c`). The `sub_xxxxxx` addresses are landmarks. No text of a shader of the game is copied: the formulas are
written with the notations of `spec_shaders.md` §3 (B, T1, S, E, V, D, k, lum…).

Confidence levels: **(H)** seen in the exe or in the files; **(M)** deduced from several clues; **(B)** hypothesis.

Completes `spec_shaders.md` (does not replace it): §1 (loading), §4 (families), §6 (states), §11 (uncertainties), §13
(registers). The points that belong to other sub-work items are referred to them (g1 night and omni, g2 sky and
fog, g3 planar reflections, g6 effects).

---

## 1. Inventory of the installed shaders (H)

| Where | Files | Language |
|---|---|---|
| `GameData\Shared\coreshaders.mas` (and its identical copies `Shared\RW\`, `Rallyworld\GameData\Shared\`, `…\RW\`: same fingerprint) | 7 GFX, 120 `ShaderName` blocks; 33 `VS11_*` (HLSL, profile vs_1_1), 13 `VS20_*`, 13 `PS20_*` (HLSL 2.0), **47 `PS11_*` in assembler** `ps.1.1` / `ps.1.2` | the `VS11` are HLSL; only the `PS11` are in assembler (`Language=Asm`, 80 lines in the GFX) |
| `GameData\Shared\LIGHTFLARE.GFX`, `VS20_LIGHTFLARE.VSH`, `PS20_LIGHTFLARE.PSH` | `L2LightFlare`, `L2LightFlareHeadlights` | HLSL 2.0 |
| `GameData\Shared\RW\` (= `Rallyworld\GameData\Shared\RW\`, identical files) | `CBUMPSPEC.GFX` (`L2BumpSpecMapT0Custom`, `L2BumpSpecT0Custom`, `L2SpecularMapT0Custom`), `FRESNEL.GFX` (`L2FresnelCubeMapSpecMapT0`, `L2FresnelCubeMapSpecAddT0`), `LIGHTFLARE.GFX`; 6 `PS20_*`, 6 `VS20_*` (of which `VS20_BLINNBUMP`, `VS20_BLINNBUMPSPECMAP`, `VS20_BLINNSPECMAP` identical to the byte to those of the core) | HLSL 2.0 |

- `ShadersDir`: `Config.ini` `GAMEDATA\SHARED\`; the rFm `RALLYWORLD4` (and `RALLYWORLD4raid`) changes it to
  `GAMEDATA\SHARED\RW\`. The other rFm do not give it (commented line).
- **No installed mod shader is in assembler**; a single mod shader reads a cube map (`samplerCUBE` of the
  two `Fresnel…`), already ported ("Shaders of the mods…" of the manual).
- `L2TwoTonePaintT0` (core) reads a `samplerCUBE` and nine "Special1" constants (§4.6).

## 2. Loading, compilation and refusal of the shaders by the game (`sub_5FB460`, `sub_5F97C0`, `sub_607770`)

1. **Order** (H): first each loose `*.GFX` of each folder of the search list of the shaders (the `ShadersDir`
   in force), in the order of `FindFirstFile`, then the `*.GFX` of `coreshaders.mas`. Before them, the engine creates the
   internal `L0SCREENT0`, `L0NOLIGHTING` ("Level 0 default": vertex of the fixed pipeline, FVF 0x4D2), `L1USEVERTEXONLY`,
   `L2USEVERTEXPIXEL`.
2. **A name already created is not created again** (H): the first `ShaderName` block of a name wins (the loose files come
   before the core: a mod can replace a shader of the core by taking its name). The "vertex shader" and
   "pixel shader" objects are **shared by entry point name** (`VertexShader=…`, `PixelShader=…`): an entry point
   already compiled is not compiled again, the next one that names it takes the first one (`sub_5F8610`, `sub_5F86A0`). No installed
   case changes text that way (the three `VS20` of RW that carry the names of the core are identical).
3. **Block without `ShaderLevel`** (H): its passes are not read, the shader is not created.
4. **Profiles** (H): level 0 → vertex `vs_1_1`, **no pixel shader** (fixed stages `StageState`); level 1 →
   `vs_1_1` and `ps_1_2`; level 2 → `vs_2_0` and `ps_2_0`.
5. **Language** (H): `File=asm` / `File=hlsl` (text in the GFX; no installed file), otherwise `File=<file>` read by
   the game's file search; `Language=ASM` or `HLSL`. Defines `Define=(NAME, value)` passed to the preprocessor
   (both languages). The assembler goes through `D3DXAssembleShader` (text `vs.1.1`, `ps.1.1` to `ps.1.4`; the profile of the
   block does not serve: the version is in the text); the HLSL through `D3DXCompileShader` with the profile of the level and
   the option "prefer the branches".
6. **Graphics cards** (H): a block whose level goes beyond what the card and `ShaderLevel` allow (cap of the
   vertex 1 or 2 for a level 2 block; of the pixel 256 or 512) is not created. `ShaderLevel=1` (DX7) creates only the
   level 0 blocks, `ShaderLevel=2` (DX8) those of levels 0 and 1, `ShaderLevel=3` all of them.
7. **AltProfile** (H): if the card refuses the assembled `ps_1_2` pixel shader, the game compiles again with `ALTPROFILE=1` and the
   profile `ps_1_1`. On a DX9 card, the first trial passes: the "not alt" branch of the `PS11` is the game's.
8. **Failure** (H): file not found ("Error opening vertex/pixel shader file"), assembly or compilation refused
   ("Fatal error compiling vertex/pixel shader %s. Please compile offline for more info.", "Fatal error assembling
   shader.") or entry point of a pass not found: `sub_5F97C0` returns −1, the loading of the shaders fails,
   **the initialisation of the rendering fails** (`sub_5F0830`): the game does not start. There is **no fallback** at
   compilation.
9. **`ShaderDowngrade` and `ShaderUpgrade` are never read** (H): the engine stores them in the shader object (+0x23C,
   +0x27C) and no instruction reads them again (only writes: `sub_5F9420`, `sub_5F97C0`). The only fallback is that
   of the material (`spec_shaders.md` §1.3, `sub_607DA0`): a name not found — unknown, or block not created (point 6) —
   makes the material go down to its lower level, then `L0BumpT0` / `L0DiffuseT0`.
10. **Passes** (H): pass 0 draws; the following passes (`Pass=(1)`, `Omni` variants) serve the omni lights
    (g1).
11. **Where a shader's file is found** (H, read again on 28 November 2026 for a big mod, rFactor Shift Street Ultimate
    Renewed: copy `p2_sstrsh`): every file of the shader load (each `*.GFX` the folder lists, each `*.GFX` member of
    `coreshaders.mas`, each `File=<name>` of a block) is opened by the game's general file opener (`sub_5DE270`), by
    the name as written, put in capitals: (1) from the game's working folder (its own folder); (2) below each folder
    of the local search list, while that list is on (`byte_742FEC`, on from the start); (3) below each folder of the
    global list; (4) as a member of each MAS of the local list, (5) then of the global list; else "Could not locate
    file". A folder and the name are joined with `\` and handed to `fopen`, so **a name may hold sub-folders**, with `/`
    or `\` (Windows takes both): the SRPL blocks' `File=SRPL_ShaderPack/L25/SRPL_L25_TERRAIN01.VSH` is
    `<ShadersDir>\SRPL_ShaderPack/L25/SRPL_L25_TERRAIN01.VSH`. The shader load (`sub_5FB460`) puts the `ShadersDir` in
    the local list (`sub_5CA540`, the path tried from the working folder, else below the folder of `byte_B25214`),
    lists that folder's `*.GFX` (`FindFirstFile`: its sub-folders are not walked, a GFX in one is not read), reads
    them, opens `coreshaders.mas` and reads its GFX (the MAS is in the list only then), and takes the path out of the
    list again (`sub_5C9DF0`). The loose GFX are read and their blocks compiled before the core MAS is open: a mod's
    block whose file only the core MAS holds makes the load fail (point 8). A listed GFX and a core member are looked
    for by their name first in the game's folder, then in the `ShadersDir`: a loose file with a core GFX's name in the
    `ShadersDir` is read in place of the member (its blocks then already exist: the core's of that file are never
    made). Point 8 gives the check: a mod the game runs has every shader file it names, and every one compiles.
12. **No bound on the blocks and their defines** (H): the shaders are a linked list of the engine (`sub_5F9610`
    creates one, `sub_5F8820` looks one up by name, and by name and level when a level is given), with no count: the
    mod above has 468 blocks in its 18 GFX, besides the core's 120. The creation's test passes the block's level
    (`sub_5F97C0`: a name is made once per level, M on what a material then finds when two levels carry it: no
    installed file has that), a material's lookup passes none (`sub_607DA0`). A stage's `Define` lines go to a table
    of 32 entries (`sub_5F97C0`), handed whole to the compiler (the SRPL blocks give 13, 353 bytes of `#define`
    lines). `D3DXCompileShader`'s preprocessor replaces the macros before the entry point is looked for: an entry named
    by a macro is found (`PS_OUTPUT MAINFUNCTION(PS_INPUT Input)` with `Define=(MAINFUNCTION, ANT_CARBODY_T0SPECCUBE)`
    and `PixelShader=ANT_CARBODY_T0SPECCUBE`: 156 blocks of the mod above write their entries so). M: D3DX's own
    behaviour, the game passing the GFX's entry name and defines as they are.

**What the port must do**: also compile the assembler of a mod (vs.1.1, ps.1.x), the game's refusal (point 8) being
a fatal error that a player would see only on a broken shader; and never take `ShaderDowngrade`. A shader
that the game accepts but that a machine of the port cannot compile is a port choice (§7).

## 3. Uncertainties of `spec_shaders.md` §11, resolved

1. **Composition of `Camb`, `Cdir`, `Cspec`**: resolved in §13.3 of `spec_shaders.md` (H). Addition: the **alpha
   component** counts. The DX9 pixel shaders compute `D` on four components: `D.a = sat(Camb.a + O.a)` = `sat(ambient
   alpha of the material)` (`Cdir.a` = 0, `O.a` = 0 without omni); the reflection read in the cube map has its alpha forced to 1,
   the specular has the alpha 0. The output alpha follows the same formula as the colour (§4).
2. **Interpolation dawn / day / dusk / night and pictures of the sky**: resolved by `spec_meteo.md` §2.2 and §2.4 (g2).
3. **Depth of the blended ones and sorting** (H, `sub_6017A0`): the view draws its buckets 0 to 7 in order. Bucket 0: depth
   test **off** (`ZENABLE` 0) and planes 1–10,000; bucket 1: always without test, then the planes of the view come back;
   bucket 2: test back, near plane + 0.0002; bucket 3: test and **writing**; bucket 4: writing always on (the
   0x40000 materials write the depth); buckets 5, 6, 7: **writing off** (`ZWRITEENABLE` 0), bucket 6 with the
   near plane + 0.0002; at the end, writing back on. No sorting by distance: bucket, then shader, then material
   (`spec_shaders.md` §6.4). The opaque particle systems come just before bucket 4, the blended ones **after
   bucket 7** (lists of the view +0x2AC and +0x2C0): g6.
4. **Buckets 2 and 6, flags**:
   - buckets 2 and 6 (H): an object whose state word has bit 31 puts its opaque materials in bucket 2 (instead of 3) and
     its 0x20 materials in bucket 6 (instead of 5) (`sub_5DB570`); they are drawn with the near plane moved back by
     0.0002 (a slight depth offset). Bit 31 is set by the update of the time of day (`sub_5D5890`, called
     by `sub_5C3C80` and `sub_5C6860`) on the objects marked 0x40000000: the night instance groups (g1). (M on
     the exact link with `NIGHTLIGHT`.)
   - material flag 0x40000000: the emissive × intensity (`spec_shaders.md` §13.3); 0x200000, 0x1000000,
     0x8000000: likewise (H). 0x10000: only the mask of the buckets (0x10020 = bucket 7) (H). 0x4000000 and 0x20000000:
     neither the state word (`sub_5D8270`, `sub_5FEC20`: bits 0x4, 0x400, 0x1, 0x800, 0x1000, 0x10, 0x20, 0x100), nor the
     constants of the shaders, nor the choice of the shader read them; they change nothing in the drawing of a material (M).
   - stage flag 0x10: the texture of the stage is a **cube map** (`sub_5F2CF0` compares this bit with the type of
     the picture) (H). 0x4 / 0x8: mip levels (`spec_modeles_voiture.md`). 0x4000, 0x8000, 0x20000: no reader in
     the loading of the textures or in the drawing (M).
   - "stage number" field (w112): **the drawing does not use it to choose the UV pair**. The vertex
     declarations of the game give `TEXCOORDn` = the n-th UV pair of the GMT (`sub_607970`, tables of `D3DVERTEXELEMENT9`) and
     each vertex shader passes `TEXCOORDn` to the sampler `n`: **stage n of the level is read with pair n**
     (H). It is worth its position in 99.98 % of the installed materials; the others (19 materials) differ.
   - **binding of the samplers** (H): the sampler `sN` of the pixel shader reads stage `first + N` of the level,
     whatever the type written in the GMT; the role of `sN` (base, S map, bump, cube) is that of the GFX block
     (`StageState=(N, type, …)`). 88 installed materials (out of 93,749 of `GameData`) have stages in another order
     than their shader: the game then reads, for example, a second base as a specular map (`WALL_BLUEA`
     of Essington, `L2BumpSpecMapT0` on [base, base, S]).
5. **Fog of the fixed pipeline** (H): `D3DRS_RANGEFOGENABLE` is never set (`sub_5F1500` and all the writes
   of states of `sub_5C0000…60A000`): the **fixed** fog of Direct3D is computed per vertex on the **depth in
   the view** (|z|), with `FOGVERTEXMODE` (linear, EXP, EXP2). It touches only what is drawn without a vertex
   shader: the internal shader `L0NOLIGHTING` (fixed pipeline, fixed lighting off: `D3DRS_LIGHTING` 0, vertex colour
   × texture). Everything else has a vertex shader: radial linear fog (§13.4).
6. **`ReflectPlane` / `Reflect=True`**: g3.
7. **Projection of the headlights**: resolved by `spec_phares.md`.
8. **Compiling the player's shaders**: decided for the mods (HLSL: done; assembler: §5); the shaders of the core are
   drawn by the port's programs after the families (§4), as agreed.
9. **Frequencies**: a statistical finding, not a behaviour; recomputed here on all the installed GMTs (§4.8; Corrected on 22 November 2026: this cited §4.7, the pixel constants `c4`).

## 4. The families of the shaders of the core, as the game compiles them

The game chooses the formula of a block by **its file and its `Define`**, not by its name. The names mislead in five
blocks (§4.1). For each family: the base `c` (combination of the diffuse maps), the lighting `D` (four
components), the specular, the reflection `E`, the alpha, the vertex colour `V`. All the operations are on RGBA
unless stated. `D = sat(sat(N·L) × Cdir + Camb)` (so `D.a = sat(Camb.a)`). Fog: radial linear (§13.4) for
all the blocks (their vertex shaders write it).

### 4.1 DX9 diffuse (`PS20_BLINNDIFFUSE`, `VS20_BLINNDIFFUSE` or `VS20_NOSHADE`)

- Base according to `NUMTEX` and `MULTEX`: 2 maps: `MULTEX` 0 `B + T1`, 1 `B × T1`; 3 maps: 0 `B + T1 + T2`, 1
  `B + T1 × T2`, 2 `B × T1 + T2`, 3 `B × T1 × T2`; 4 maps: 0 `B+T1+T2+T3`, 1 `B×T1+T2+T3`, 2 `B+T1×T2+T3`,
  3 **`B+T1+T2×T3`**, 4 **`B×T1×T2+T3`**, 5 `B×T1+T2×T3`, 6 `B+T1×T2×T3`, 7 `B×T1×T2×T3`. The GFX give
  `L2DiffuseT0xT1xT2T3` → `MULTEX` 3 and `L2DiffuseT0T1T2xT3` → 4: **their formulas are swapped with respect to their
  names** (H).
- `LERPALPHA` (2 maps): `lerp(T1, B, V.a)`; with 4 maps and `MULTEX` 2 (`L2DiffuseT0LerpT1xT2T3VertexAlpha`):
  `lerp(T1, B, V.a) × T2 + T3`, **lit** (2,857 materials of RallyWorld).
- Lit output: `D × sat(c) × V` (alpha `D.a × c.a × V.a`).
- `LERPTEX` (`L*DiffuseT0lerpT1`, sky): `lerp(B, T1, k) × V`, without lighting or bound.
- `L2DiffuseTexModT0` (`PS20_NOSHADE`): `B` alone (no `V`); UV offset `c11` (0 outside the shadows).

### 4.2 DX9 specular (`PS20_BLINNSPEC`, `PS20_BLINNSPECMAP`)

- Base: 2 maps `sat(B + T1)` or `B × T1`; 3 and 4 maps: tables of §4.1 (`MULTEX` 0 to 3; 4 maps: 0 and 1),
  bounded; `LERPALPHA`: `lerp(T1, B, V.a)`.
- `Sc = sat(pow(N·H, p)) × Cspec` (colour); `Sm = sat(pow(N·H, p) × Cspec) × S` (map); alpha 0.
- Output: `(D × c + S) × V`. The S map is the stage that follows the diffuse maps (UV pair = its position).

### 4.3 DX9 reflection (`PS20_BLINNCMAP`, `…CMAPSPEC`, `…CMAPSPECMAP`)

`E` = cube map read by `reflect(eye→point, N)` (world space), **`E.a` = 1**. With `D` on four components:

| Block (Define) | Output |
|---|---|
| `CmapT0`, `CmapT0T1`, `CmapT0xT1` (default) | `lerp(c × D, E × D, k) × V` |
| `CmapAddT0` (`ADD`) | `(c × D + E × D × k) × V` |
| `CmapAddAlphaReflectT0` (`ADDALPHA` 1) | `(B × D + E × D × B.a) × V` — **alpha `2 × B.a × D.a × V.a`** |
| `CmapAddAlphaReflectT0T1` (`ADDALPHA` 2) | `(B × D + E × D × T1.a) × V` — alpha `(B.a + T1.a) × D.a × V.a` |
| `CmapAddColorReflectT0T1` (`ADDCOLOR` 1) | `(B × D + E × D × T1) × V` (T1 on four components) |
| `CmapAddGrayscaleReflectT0T1` (`ADDCOLOR` 2) | `(B × D + E × D × g) × V`, **`g = 0,30 r + 0,59 g + 0,11 b + 1 × a` of T1** |
| `CmapLerpAlphaReflectT0` (`LERPALPHA`) | `lerp(B × D, E × D, B.a) × V` |
| `CmapSpecT0…` (default) | `lerp(c × D + Sc, E × D, k) × V` |
| `CmapSpecAddT0` (`ADD`) | **`B × D + E × D + Sc × V`**: neither `k`, nor `V` on the base and the reflection |
| `CmapSpecMapT0` (default) | `lerp(c × D + Sm, E × D, k) × V` |
| `CmapSpecMapAddGrayscaleReflectT0` (`ADDALPHA`) | `(B × D + Sm + E × lum(S) × D) × V` (`lum` without alpha) |
| `CmapSpecMapAlphaSwapSpecMapT0` (`SWAPALPHA`) | `(B × D + Sc × B.a + E × S × D) × V` (S on four components) |

The specular of these families is `sat(pow(N·H, p)) × Cspec` (× S or × B.a): the bound is on the power, not on
the product (identical as long as `Cspec` ≤ 1).

### 4.4 DX9 bump (`PS20_BLINNBUMP`, `…BUMPSPEC`, `…BUMPSPECMAP`, `…BUMPCMAP`, `…BUMPCMAPSPECMAP`)

`Nm = 2 × map − 1`, **never normalised**. Two frames:
- **Tangent frame** (`BUMP`, `BUMPSPEC`, `BUMPSPECMAP`): the vertex shader gives, per vertex, the light
  `Lt = (L·T, L·Bn, L·N)` and the eye `Et = (e·T, e·Bn, e·N)` (`T`, `Bn`, `N` of the file turned by the world, **not
  normalised**; `e` = eye → vertex). `BUMP` / `BUMPSPEC`: `D = sat(sat(normalize(Lt)·Nm) × Cdir + Camb)`;
  `BUMPSPECMAP`: `Lt` **not normalised**, `H = normalize(Lt − normalize(Et))`, `Sm = sat(pow(sat(H·Nm), p) × Cspec) ×
  S`. Outputs: `D × c × V`; `BUMPSPEC` computes a specular and does not add it; `BUMPSPECMAP`: `(D × c + Sm) × V`.
  `MULTALPHA`: `c.rgb = B.rgb × lerp(T1.rgb, 1, Camb.a)` and **the alpha of `D × c` replaced by
  `lerp(T1.a, 1, Camb.a)`**. `LERP` (`L2BumpSpecMapLerpT0`): two sets (base, S, bump) at stages 0–2 and 3–5,
  `lerp(set 2, set 1, c4.z)`, `c4.z` = the float field "w140" of the bump stage (1 when the file has 0:
  the first set) (H, `sub_5F6F30`).
- **World frame** (`BUMPCMAP`, `BUMPCMAPSPECMAP`): `Nw = T × Nm.x + Bn × Nm.y + N × Nm.z` (interpolated vectors, not
  normalised), `D = sat(sat(L·Nw) × Cdir + Camb)`, reflection `reflect(eye→point, Nw)` (normal not normalised), body
  `H = normalize(L − normalize(e))`, `Sm = sat(pow(H·Nw, p)) × Cspec × S`.

| Block | Output |
|---|---|
| `BumpCMapT0` | `lerp(B, E, k) × D × V` |
| `BumpCMapAddAlphaReflectT0` | `(B + E × B.a) × D × V` |
| `BumpCMapAddAlphaReflectT0T1` | **`(B × D + E × T1.a) × V`** (reflection without `D`) |
| `BumpCMapAddColorReflectT0T1` | `(B × D + E × D × T1) × V` |
| `BumpCMapAddGrayscaleReflectT0T1` | `(B × D + E × D × g(T1)) × V`, `g` with the alpha (§4.3) |
| `BumpCmapSpecMapT0` | `lerp(B × D + Sm, E × D, k) × V` |
| `BumpCmapSpecMapAddAlphaReflectT0` (bodies) | `(B × D + Sm + E × D × B.a) × V` |
| `BumpCmapSpecMapAddSpecularReflectT0` | `(B × D + Sm + E × D × S.a) × V` |
| `BumpCmapSpecMapT0MulT1MatAlphaVertexAlpha` | `c.rgb = B.rgb × lerp(T1.rgb, 1, Camb.a)`, `D.a = lerp(T1.a, 1, Camb.a)`, `E.rgb × (1 − D.a)`, **`(c × D + Sm + E × D × k) × V`** (an addition, not a blend) |

### 4.5 DX8 (`PS11_*` assembler, "not alt" branch, `VS11_BLINN*`)

Same roles of the stages, lighting per pixel with the normal (or the light in the tangent frame) **interpolated, not
normalised** (passed through a texture coordinate then `_bx2`), power through a generated table (`SpecularPowerMap`,
§4.5.1). Combinations (read in each file, H):
- diffuse: `T0`; `B + T1`; `B × T1`; `B+T1+T2`; **`(B + T1) × T2`** (`T0T1xT2`); `B × T1 + T2`; `B×T1×T2`;
  4 maps: `B+T1+T2+T3`; **`T0T1xT2T3` = `B+T1+T2+T3`**; `B×T1+T2+T3`; **`T0T1T2xT3` = `(B+T1+T2) × T3`**;
  **`T0T1xT2xT3` = `(B+T1+T2) × T3`**; **`T0xT1T2xT3` = `(B×T1 + T2) × T3`**; `B×T1×T2+T3`; `B×T1×T2×T3`. Output
  `D × c × V`. `lerpT1VertexAlpha`: `lerp(T1, B, V.a)` lit; `T0lerpT1`: `lerp(B, T1, k) × V`.
- specular: `(D × c + Sc) × V`, `(D × B + Sm) × V`.
- reflection: `CmapT0` `lerp(B, E, k) × D × V`, `CmapAddT0` `(B + k E) × D × V`, `CmapT0T1` / `T0xT1`
  `lerp(E, c, k)`… (the second argument is the reflection: `lrp k, c, E` = `lerp(E, c, k)`; H);
  **`CmapAddAlphaReflectT0`: `(B.rgb + lum(E) × B.a) × D × V`, alpha `B.a × D.a × V.a`** (reflection in grey);
  `CmapAddAlphaReflectT0T1`: `(B + E × T1.a) × D × V` (alpha `B.a + T1.a`); `CmapLerpAlphaReflectT0`:
  `lerp(B × D, lum(E) × D, B.a) × V`; `CmapSpecT0`: `(lerp(B × D, E × D, k) + Sc) × V`;
  **`CmapSpecAddT0`: `(sat(B + E) × D + Sc) × V`**, alpha `B.a × D.a × V.a`; `CmapSpecMapT0`:
  `(lerp(B, E, k) × D + Sc × S) × V`.
- bump: `BumpT0` `D(Nm) × B × V`; `BumpT0T1` `D × sat(B + T1) × V`; `BumpT0xT1` `D × B × T1 × V`;
  `BumpSpecMapT0` `(D(Nm) × B + Sc(Nm) × S) × V`.
- `L1NoLightingT0`: `B × V`.

#### 4.5.1 Generated tables (H for their existence, M for their exact use)

`Normalizer` (type 14): cube map each texel of which is worth `0,5 × normalize(direction) + 0,5` (`sub_602E70`): the
normalisation of a vector by one read. `SpecularPowerMap` (type 9): 2D texture filled with
`2 × (x)^p − 1` with `x` the first component of the coordinate of the texel normalised in 2D and `p` the power of the
material (`sub_602E10`); read by `texdp3tex` with `u = (vector of the stage)·N`. The port computes these two operations
directly (normalisation, `pow`): the size of the table, which sets its exact curve, is not surveyed; two
installed materials are concerned (`L1CmapSpecAddT0`, `L1BumpSpecMapT0`).

### 4.6 DX7 (`VS11_GOURAUD*`, `VS11_NOSHADE`, `VS11_NONDIRECTIONAL` + fixed stages)

- Lit vertex colour `Vl = sat(Cdir × sat(N·L) + Camb) × V` (**alpha `sat(Camb.a) × V.a`**), normal not
  normalised (that of the file, turned).
- Specular (`VS11_GOURAUDSPEC`, `…SPECMAP`, without omni): **per vertex**, `pow(sat(normalize(L − normalize(e))·N), p)
  × Cspec`, added by Direct3D only if the state word has the bit 0x400 (0x40 material without a specular stage, cube or
  computed); `FixedSpecMA`: × the S map.
- Reflection (`VS11_GOURAUDCMAP`): **reflected vector per vertex** `e − 2 (N·e) N` (not normalised), interpolated, read in the
  cube map; `FixedCubeLerp` / `FixedCubeMA`: `lerp(B, E, k) × Vl` / `(B + E) × Vl` (alpha of the base).
- `FixedM` `B × Vl`; `FixedMA` `(B + T1) × Vl`; `FixedMM` `B × T1 × Vl`; `FixedLerp` `lerp(B, T1, k) × V`;
  `FixedLerpVertexAlpha` `lerp(B, T1, V.a) × Vl`.
- **`L0NonDirectionalT0`** (H, `VS11_NONDIRECTIONAL`): `Vl = V × sat(Camb + Cdir)`: the ambient **plus** the diffuse
  colour of the material lit, **without direction**; then `B × Vl`. It is the shader of the particles without `NoShade`
  (`sub_5EC0F0`); their material is created by `sub_5D9AF0` with the default colours of the engine (`sub_5D8430`:
  ambient and diffuse white, specular and emissive black, alphas 1), so `Camb = min(1; ambient of the scene)`,
  `Cdir = colour of the sun` (§13.3), and the light of a shaded particle is **`sat(ambient + sun)`** per channel,
  alpha 1.
- **`L0NOLIGHTING`** (internal): fixed pipeline of Direct3D, fixed lighting off: `B × V`; fixed fog per vertex
  on |z| with the mode of the scene (§3 point 5).
- `L2TwoTonePaintT0`: flake paint, reflection `texCUBEbias`, nine "Special1" constants (c4–c12) that **the
  engine never writes** (`sub_5F6F30` handles only `CubeMapBlend`, `BumpScale`, `RefEnhance`, `ShadowProject` and the
  `UserDefined` callback): these registers keep what a previous drawing left in them. No installed material takes this
  shader; its picture has no fixed definition: **impossible to reproduce** other than by copying the order of the
  game's drawings. The port keeps its approximation (colour specular).

### 4.7 Pixel constants `c4` (H, `sub_5F6F30`)

`c4.w`: percentage of the blend stage (the `Lerp` stage, or the cube / `ReflectionMap`); `c4.z`: "w140" of
the bump stage (`BumpScale`); `c4.y`: the next float of the `ReflectionMap` stage (`RefEnhance`, 0 in the
files); `c4.x`: 0. A register is written again only if the shader has the matching set of constants.

### 4.8 What is drawn (installed files, ShaderLevel 3)

Shaders kept by the rule of §1.3, distinct materials: `GameData` 95,706 (level 2: 93,686; level 1: 261;
level 0: 1,759), `Rallyworld\GameData` 654,125 (level 2: 609,385; level 1: 44,153, of which 38,995 `L1DiffuseT0` and
5,139 `L1DiffuseT0xT1T2`, coming from the unknown level 2 name `L2DiffuseFaceStampT0AlphaTest`; level 0: 587). Formulas
of §4 touched in practice: `L2DiffuseT0LerpT1xT2T3VertexAlpha` 2,857 (RW), `L2CmapAddAlphaReflectT0` 2,269 (282
blended), `L2CmapSpecMapAddGrayscaleReflectT0` 2,588 (212 blended), `L2CmapSpecAddT0` 64, `L2CmapLerpAlphaReflectT0`
26, `L1CmapAddAlphaReflectT0` 80. `L2DiffuseT0xT1xT2T3`, `L2DiffuseT0T1T2xT3`, `L2BumpSpecMapLerpT0`,
`L2TwoTonePaintT0` and the `…MulT1MatAlpha…`: no installed material.

## 5. Mod shaders in assembler: what the port does (the game's rule)

The game assembles (§2). The port translates the assembler text, after the `Define` of the GFX and its conditionals, into an equivalent
HLSL text (same registers: `c0…` constants filled by register as for the HLSL, `t0…` / `v0`, `v1` / `r0…`
of the pixel, `v0…` / `oPos`, `oD0`, `oD1`, `oT0…`, `oFog` of the vertex, `a0`), then the path of the HLSL shaders of the mods
takes it (registers of the game, alpha test and fixed fog of Direct3D, CG and GLSL outputs). The role of a pixel `tN` is
that of stage N of the block (`StageState`): 2D, cube, `Normalizer` (direct normalisation), `SpecularPowerMap` (direct
power). An instruction that the port cannot translate refuses the shader: the material takes the lower level (§7).

Pixel 1.x (H for the language, from the documentation of Direct3D 8 / 9): `tex`, `texcoord`, `texkill`, `texbem`,
`texbeml`, `texreg2ar`, `texreg2gb`, `texreg2rgb`, `texm3x2pad`, `texm3x2tex`, `texm3x3pad`, `texm3x3tex`,
`texm3x3spec`, `texm3x3vspec`, `texdp3`, `texdp3tex`, `texld`, `texcrd`, `phase`, `mov`, `add`, `sub`, `mul`, `mad`,
`lrp`, `dp3`, `dp4`, `cnd`, `cmp`, `nop`, `def`; modifiers `_x2 _x4 _x8 _d2 _d4 _d8 _sat`, sources `-r`, `1-r`,
`r_bias`, `r_bx2`, `r_x2`, selections `.r .g .b .a .rgb .rgba` and masks; co-issue `+`. The values of the 1.x pixel
shaders: constants bounded to [−1, 1], colours `v0`, `v1` and `texcoord` to [0, 1].
Vertex 1.1: `dcl_*`, `mov`, `add`, `sub`, `mul`, `mad`, `dp3`, `dp4`, `rcp`, `rsq`, `min`, `max`, `slt`, `sge`, `exp`,
`expp`, `log`, `logp`, `lit`, `dst`, `frc`, `m4x4`, `m4x3`, `m3x4`, `m3x3`, `m3x2`, `def`, relative addressing `c[a0.x + n]`.

## 6. `…Custom` and `L2FresnelCubeMap…` shaders of RallyWorld (H, proof)

Sweep of the 654,134 materials of `Rallyworld\GameData` and of the 95,708 of `GameData` (MAS and loose GMTs; 678 encrypted
GMTs and 102 unreadable ones set aside, all outside RallyWorld except 73 encrypted GMTs of other series):
- `L2BumpSpecMapT0Custom`, `L2BumpSpecT0Custom`, `L2SpecularMapT0Custom`: **no material names them**, at any
  level. The game reaches a shader only through the name of a level of a material (`sub_607DA0`): they are never
  drawn.
- `L2FresnelCubeMapSpecMapT0`: a single material, `WCCARBODY` of `supramk4.MAS|SHADOW.GMT`, which the GEN declares
  `MeshFile=shadow.gmt Render=False … ShadowCaster=(Dynamic, …)`: never drawn with its material (only in
  the shadow map, with the shadow shaders).
- `L2FresnelCubeMapSpecAddT0`: a single material, `WCWINDOWS` of `RX8cp.mas|rx8_cpitbody.gmt`; **no installed GEN
  names `rx8_cpitbody.gmt`** (the cockpit of the RX8 takes `RX8_CPIT_SPINNER.gmt`, `RX8_INTWINDOWS.GMT`…): never
  loaded.

It is the game's rule: nothing to draw. The port compiles them at loading (as the game compiles them) and does not draw them
either.

## 7. Port choices

- A shader that the game compiles and that a machine of the port refuses (compiler of the console, glslang, assembler
  instruction not translated): the game itself would stop on a fatal error for a **broken** shader; for a valid
  shader that the port cannot translate, the port applies the game's rule of a missing shader: **the lower level
  of the material** (never `ShaderDowngrade`, which the game does not read). Line of `port.h` `~Refused Shader Level Down`.
- The other differences proper to the Vita remain those of the manual ("Rendering differences of the Vita").
