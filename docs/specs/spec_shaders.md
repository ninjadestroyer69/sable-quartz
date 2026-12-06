# Shaders of the game: how rFactor draws each material, and how to redo it on the Vita

Behaviour note (clean-room), 12 November 2026. Sources: the player's files (`GameData\Shared\coreshaders.mas`,
`GameData\Shared\*.GFX`, the GMTs of the MAS of cars and tracks, SCN, GDB, PLR, `Config.ini`, `rF Config.exe`),
the exe in IDA (copy `p1_susp\rf.i64`), the port (`glview.c`, `track.c`, `spin.c`, `gmt.c`) and vitaGL as
installed (`$VITASDK`). The `sub_xxxxxx` addresses are only landmarks. Nothing here copies the code
of the exe or the text of a shader of the game: the formulas are described with our notations.

Confidence levels: **(H)** seen in the exe or in the files; **(M)** deduced from several clues; **(B)** hypothesis.

Neighbouring notes: `spec_modeles_voiture.md` (reading of the GMTs and GENs of cars), `spec_circuits.md` (reading of the SCNs and
GMTs of tracks), `spec_perf.md` (mirror, LOD, shadows, sky: settings of the PLR), `spec_aiguilles.md` (dials, render
targets), `spec_shared.md` (search of the files, mips of the textures).

---

## 0. Summary

1. The game has **three levels of shaders**, chosen by "Shader Level" of `rF Config.exe`: *Performance (DX7)*,
   *Balanced (DX8)*, *Quality (DX9)*. The value is written in `Config.ini` (`ShaderLevel=1..3`). **The player is at 3
   (DX9).** It is the visual reference. (H)
2. Each GMT material carries **three shaders**, one per level (`L0…`, `L1…`, `L2…`), each with its own list
   of texture stages. The game takes that of the level chosen, and goes down one level if the material asks for it
   (`L2UseVertexPixel`, `L1UseVertexOnly`) or if the shader is unknown. (H)
3. The shaders are **files of the player**: `coreshaders.mas` contains 7 `.GFX` files (descriptions) and 95
   `.VSH` / `.PSH` files: 69 in version 1.1 (`VS11_*`, `PS11_*`, for the DX7 and DX8 levels, in assembler or
   in HLSL) and 26 in version 2.0 (`VS20_*`, `PS20_*`, DX9 level, HLSL). `GameData\Shared\LIGHTFLARE.GFX` (a mod)
   adds two. The game loads all the `*.GFX` of the `ShadersDir`. (H)
4. At level 3, **five shaders cover 89 % of the car materials** and **five others 87 % of those of the tracks**
   (§4.1). The most frequent: `L2DiffuseT0`, `L2BumpSpecMapT0` (roads, walls), `L2BumpCmapSpecMapAddAlphaReflectT0`
   (all the bodies), `L2SpecularMapT0`, `L2CmapAddAlphaReflectT0` (chromes, windows, rims).
5. The DX9 lighting is **per pixel**: a sun (direction and colour), an ambient, omni lights per vertex, a
   Blinn specular, **vertex colours** that multiply everything, and a **fog per vertex** at radial distance.
   The colours of the sun, of the ambient and of the fog come from the **GDB according to the hour** (dawn, day, dusk, night),
   not from the SCN. (H for the keys, M for the application)
6. The reflections are **static cube maps** (`CAR_CUBE_DX9.DDS`, 256² × 6 faces, DXT5), read with the reflected
   vector in world space. The engine can render dynamic maps (`ReflectionMapper`), but **no installed
   file declares any**. (H)
7. The flags of the GMT material decide the states: **0x800 = double-sided** (no culling), 0x20 and 0x40000 =
   blending, 0x40 = specular, a **chroma** stage (0x80) = alpha test, with the reference read in this stage (1, 127 or
   191) and the test "≥". The drawing is done by **buckets of fixed order** (sky, opaque, transparent…). (H)
8. (Corrected on 22 November 2026: the port of 12 November 2026, kept as history; the shaders were ported the next day, manual "Shaders and render states (13 November 2026, `spec_shaders.md` §1–§6, §9; steps 1 to 4 of §10, step 5 in part)": the port's own programs per family with the game's stages and render states, cube maps, bump and specular, and §13 speaks of the port's registers.) **The port uses only one texture per material**, that of level 0, without vertex colours, without material
   colours, with the fixed lighting of vitaGL (per vertex) and the colours of the SCN. It takes the bit 0x800 for an alpha
   test (it is the double-sided one), does no culling on the track, has neither cube map, nor bump, nor specular, nor shadow,
   and shows picture 0 of the animated sky (§7).
9. On the Vita, **the fixed pipeline of vitaGL is not enough** for the DX9 level: at most 2 textures, no cube map,
   no generation of coordinates, lighting per vertex. But this fixed pipeline is **already made of CG shaders compiled
   at run time** (SceShaccCg). Writing our own CG shaders therefore adds no dependency (§9).
10. Advised order (§10): complete data of the material and of the vertex, then exact render states (free), then a
    family of CG shaders of our own (diffuse, bump-spec, body, cube, multitexture), then time of day and sky, then
    omni, projected headlights and shadows.

---

## 1. The "Shader Level" option and the choice of the shader of a material

### 1.1 The option

- `rF Config.exe` offers "Shader Level:" with *Performance (DX7)*, *Balanced (DX8)*, *Quality (DX9)*, and writes
  `ShaderLevel=%d` in `Config.ini`. The exe reads it again (`SHADERLEVEL`, `sub_495250`). (H)
- The player's installation: `ShaderLevel=3`. There is no other shader option in the PLR. (H)
- There is no "Shader Detail" option in the installed files. `Texture Detail`, `Texture Filter`,
  `MIP Mapping`, `Compressed Textures` set the textures (§6.7). (H)

### 1.2 The three shaders of a material

A GMT material contains, for each of the three levels: a shader name (64 bytes), the index of its first stage,
the number of stages, and eight blocks of 24 bytes (empty in all the installed files). The stages of all the levels
are stored one after the other in a single list (§3.2). The reading is described in `spec_modeles_voiture.md`; here, only
the meaning matters. (H)

Example, NSC body (`STK_E_BODY_01.GMT`, material `WCCARBODY`):

| Level | Shader | Stages |
|---|---|---|
| 0 (DX7) | `L0CMAPT0` | `STK_BODY.DDS` (base), `CAR_CUBE_DX9.DDS` (cube, blend 35 %), `MATH` |
| 1 (DX8) | `L1CMAPADDALPHAREFLECTT0` | base, cube, `MATH`, `MATH` |
| 2 (DX9) | `L2BUMPCMAPSPECMAPADDALPHAREFLECTT0` | base, `STK_BODY_S.DDS` (specular), `STK_BODY_B.DDS` (normals), cube, `MATH`, `MATH` |

### 1.3 Rule of choice (`sub_607DA0`) (H)

1. If the graphics card and the option allow the DX9 level: take the name of level 2. If it is
   `L2UseVertexPixel`, there is no DX9 shader for this material. Otherwise look for this name among the known shaders;
   not found = no shader at this level.
2. Otherwise, or failing that, the same thing at level 1 (`L1UseVertexOnly` = nothing at this level).
3. Otherwise the shader of level 0. If it is not found: `L0BumpT0` if the material has the internal flag 0x8, otherwise
   `L0DiffuseT0`.
4. The level kept sets three things: the shader, **the subset of stages** (first stage, number) and the **render
   state word** of this level (§6.1).
5. The addressing modes of the textures (Wrap, Clamp) are copied from the `SamplerState` of the shader, not from the GMT.
   All the material shaders are in Wrap; only the shadow shaders are in Clamp. (H) Corrected on 28 November 2026 (H,
   `sub_5F97C0`, `sub_607DA0`, `sub_602C40`): the core's DX8 `L1…Spec…` blocks clamp their sampler 3, the specular
   power map the engine makes; a block's `SamplerState=(n, U, V, W)` (`WRAP`, `CLAMP`, `MIRROR`; another word is
   kept as −1) is copied into stage n of the material's level whenever the block has a pixel shader (levels 1 and 2),
   and set as `D3DSAMP_ADDRESSU`, `V`, `W` of sampler n at each material. Mods use it: rFactor Shift Street Ultimate
   Renewed's SRPL and SSTR blocks clamp their cube and their paint's lookup table (84 of its 468 blocks).

At level 3, out of the 28,060 installed materials (6,018 of cars, 22,042 of tracks): 1,686 track materials
say `L2UseVertexPixel`, of which 1,459 also `L1UseVertexOnly` (83 and 72 on the car side). The latter take their
level 0 shader, `L0DiffuseT0` for 1,449 of them (DX7, lighting per vertex), even in DX9 quality. The sky of Brianza says `L2UseVertexPixel` and takes `L1DiffuseT0lerpT1`. (H)

### 1.4 Where the shaders come from (H)

- `Config.ini`: `ShadersDir=GAMEDATA\SHARED\`. The game opens `coreshaders.mas` there ("core shaders MAS file") and also reads
  each `*.GFX` of the folder (`sub_5FB460`).
- **Once, at the start** (read on 30 November 2026): the engine is made by `VidMan::Enter` (`sub_48E5E0`), which gives it
  the `ShadersDir` of that moment, the profile's series' (its `ConfigOverrides`, else `Config.ini`), and the shaders are
  loaded when its device is created (`sub_5F0830` -> `sub_607970` -> `sub_5FB460`). A series chosen afterwards does not
  read them again: its materials whose blocks the first folder lacks fall to their lower levels (§1.3)
  (`spec_reglages` §4, "What a change of rFm reads again, and what it does not").
- `coreshaders.mas`: `SHADERDESC.GFX` (instructions for the format), `DIFFUSE.GFX`, `SPECULAR.GFX`, `CUBEMAP.GFX`,
  `BUMPMAP.GFX`, `CARPAINT.GFX`, `SHADOW.GFX`; `VS11_*`, `PS11_*` (DX7 and DX8), `VS20_*`, `PS20_*` (DX9).
- `GameData\Shared\LIGHTFLARE.GFX` + `VS20_LIGHTFLARE.VSH` + `PS20_LIGHTFLARE.PSH`: addition of a mod (2009),
  `L2LightFlare` and `L2LightFlareHeadlights`, used by the headlight glows of the AE86 (`T_LFLARE`, `LLIGHTFLARE`).
- A few shaders are internal to the exe: `screenT0` (screen quads), `L0NoLighting`, `L1UseVertexOnly`,
  `L2UseVertexPixel`, and a table of `L0…`/`L1…` names for the fallbacks (`sub_5F7490`).

### 1.5 The GFX format (what serves the drawing) (H)

A `ShaderName` contains: a description, a `ShaderDowngrade` (the shader of the lower level to take if this one
cannot be created), a `ShaderLevel` (0, 1 or 2), one or several passes (`Pass`). Each pass has a
`VertexShader` (file, language, `Define`, vertex declaration, constant sets) and a `PixelShader` (file or
`FixedM`, `FixedMA`… for the DX7 without pixel shader), plus `StageState` and `SamplerState` per stage.

Values read in the GFX parser (`sub_5F97C0`); they are the numbers found in the stages of the GMTs:

| Stage type | Value | | Stage operation | Value |
|---|---|---|---|---|
| `DiffuseMap` | 1 | | `Replace` | 1 |
| `SpecularMap` | 2 | | `Add` | 2 |
| `OpacityMap` | 3 | | `Multiply` / `Modulate` | 3 |
| `ReflectionMap` | 4 | | `Shader` (done by the pixel shader) | 4 |
| `BumpMap` | 5 | | `Lerp` (blend by the percentage c4) | 5 |
| `SpecularPowerMap` (generated power table) | 9 | | `Diffuse` (× lit colour) | 6 |
| `SphereMap` | 10 | | `Blend` | 7 |
| `CubeMap` | 11 | | `MultiplyAdd` | 9 |
| `Normalizer` (generated normalisation cube) | 14 | | `LerpVertexAlpha` | 11 |
| `Math` / `Computational` (no texture) | 15 | | | |

Vertex declarations: `NShadeDecl` (without light), `GShadeDecl` (light per vertex), `PShadeDecl` (per pixel),
`PShadeBumpDecl` (per pixel with tangent and binormal), `AShadeDecl` (skeleton), `SShade*Decl` (shadows),
`ParticleDecl`.

Vertex constant sets: `ViewProj` (c0–c3), `World` (c4–c7), `MatLight` (c12–c15: ambient, directional,
specular, shadow colours), `Fog` (c9: in, out, density, active), `OmniLight` (c84–c95, up to 6
omni), `SpotLight`, `Bones`, `ShadowMap`. Pixel constants: `Lighting` (c0 ambient, c1 colour of the sun, c2
direction of the sun, c3 specular colour with the power in `.a`), `CubeMapBlend` (c4: blend percentage),
`SpecPower`, `BumpScale`, `ShadowProject`.

---

## 2. What the drawing expects of the data (contract with the file readers)

The reading of the GMTs belongs to `spec_modeles_voiture.md` (cars) and `spec_circuits.md` (tracks). The drawing
needs all that follows, for the level kept:

### 2.1 Material (H, the game's reader `sub_5D92A0`)

| Field (order of the file) | Meaning for the drawing |
|---|---|
| name (64) | name of the material; `WC…` = generic livery maps, `NIGHT_…` = lights up at night (§5.6) |
| flags (4) | §6.1: double-sided, blending, specular, order bucket, sky |
| 4 RGBA float colours | **ambient, diffuse, specular, emissive**, in this order |
| source, destination blend | `D3DBLEND` values (1 ZERO, 2 ONE, 3 SRCCOLOR, 5 SRCALPHA, 6 INVSRCALPHA…) |
| specular power (float) | Blinn exponent (1 to 25 in the files; 15 for the bodies) |
| 3 × (first stage, number, shader name, 8 × 24 bytes) | §1.2 |
| 32 bytes | not read for the drawing |
| list of the stages | §2.2 |

### 2.2 Texture stage (H)

| Field | Meaning |
|---|---|
| texture name (64) | texture; `MATH` = no texture |
| stage flags | **0x80 chroma** (alpha test, §6.2), 0x2 render target (dials, `spec_aiguilles.md`), 0x40000 simple animation, 0x100 / 0x200 go up to the material; 0x8, 0x10, 0x4000, 0x8000, 0x20000 not elucidated |
| number of pictures | > 1: animated texture `<base>NN<ext>` with a sequence and a mode (the sky uses mode 6, §5.9) |
| type | table of §1.5 |
| operation | table of §1.5 (level 0: real operation; levels 1 and 2: 3 for stage 0, 4 "Shader" afterwards) |
| blend percentage (float) | c4.a of the "lerp" shaders; the cube of the body is worth 0.35 at level 0 and 1.0 at level 2 |
| stage number in the shader | 0, 1, 2…; **it is also the UV pair read by this stage** (§2.3) |
| chroma colour (RGB) | colour made transparent (0x808080, 0x000000, 0xFF00FF, 0x0000FF…) |
| **alpha reference** (integer) | 1 in general, 127 or 191 on the chroma stages (§6.2) |
| mip bias (float) | 0, −0.5, −1, −1.2, −2, −3; the roads and the body are at −1 or −2 (§6.7) |

### 2.3 Vertex (H for the presence, M for the routing)

- Position, normal, **ARGB diffuse colour**, ARGB specular colour (32 bytes).
- **Four UV pairs** per vertex (block of 32 bytes). Stage n of a shader reads pair n: the vertex shader
  passes `TEXCOORDn` to sampler n. Examples: the grass `GRASSB` of Barcelona has pair 0 at 4 to 18 (base),
  pair 1 at 79 to 366 (detail × 20), pair 2 at 39 to 183 (× 10); the road `BMPC_OLDROADB` of Brianza has the base on
  pair 0, the specular and the bump on pairs 1 and 2 (spread over ~900 units).
- **Tangent and binormal** (24 bytes) for the bump primitives (flag 0x20 of the primitive tag, buffer at +20 of
  the record); a second UV block (+16) when the bit 0x4 of the tag is present. The bump needs them.
- Non-white vertex colours: **35 % of the primitives of `Brianza.mas`**, 45 % of those of `NSC06.MAS`, 3 % of
  `Barcelona.mas`. 135 primitives of Brianza have a vertex alpha < 255: it is the factor of the
  `…LerpT1VertexAlpha` shaders (grass and earth).

---

## 3. Notations of the formulas

Everything is in RGBA, each channel between 0 and 1. `sat(x)` bounds to [0, 1]. The final result is bounded by the writing into the
8-bit target. The operations apply to the alpha too, unless stated.

- `B`: texel of stage 0 (base, livery). `T1`, `T2`, `T3`: other "DiffuseMap" stages.
- `S`: texel of the specular map. `Nm`: normal read in the bump map, brought back from [0, 1] to [−1, 1].
- `E`: texel of the cube map, **with its alpha forced to 1**.
- `V`: vertex colour (ARGB of the GMT).
- `Camb`, `Cdir`, `Cspec`, `p`: ambient, colour of the sun, specular colour and power, **already combined with the
  material** by the engine (c0, c1, c3; §5.2).
- `L`: direction towards the sun. `N`: normal (of the vertex, or `Nm` passed into the tangent-binormal-normal frame
  of the vertex). `Vw`: direction from the eye to the point. `H = normalize(L − Vw)`.
- `O`: sum of the omni lights at the vertex (§5.4), 0 by day.
- `k`: blend percentage of the cube stage or of the second stage (c4.a).
- Diffuse lighting: `D = sat( sat(N·L) × Cdir + Camb + O )`.
- "Colour" specular: `Sc = sat( (N·H)^p + O ) × Cspec`. "Map" specular: `Sm = sat( (N·H)^p × Cspec + O ) × S`.
- Reflection: `R = reflect(Vw, N)` in world space; `E = cube(R)`.
- `lum(x) = 0,30 r + 0,59 g + 0,11 b`.

---

## 4. Inventory of the shaders

### 4.1 Frequency at level 3 (installed files)

Shader really taken by the rule of §1.3, over the distinct materials of all the MAS of `GameData`:

| Cars (6,018) | % | Tracks (22,042) | % |
|---|---|---|---|
| `L2DiffuseT0` | 38.2 | `L2DiffuseT0` | 36.3 |
| `L2BumpCmapSpecMapAddAlphaReflectT0` | 15.5 | `L2BumpSpecMapT0` | 31.5 |
| `L2SpecularMapT0` | 13.4 | `L2SpecularMapT0` | 7.8 |
| `L2CmapAddAlphaReflectT0` | 12.9 | `L0DiffuseT0` (via `UseVertex…`) | 6.6 |
| `L2BumpSpecMapT0` | 8.6 | `L2BumpT0` | 4.6 |
| `L2SpecularT0` | 1.5 | `L2SpecularMapT0xT1T2` | 3.7 |
| `L2CmapT0` | 1.3 | `L2DiffuseT0xT1T2` | 2.1 |
| `L2CmapSpecT0` | 1.2 | `L2SpecularMapT0lerpT1VertexAlpha` | 1.7 |
| `L2BumpT0` | 1.2 | `L2CmapAddAlphaReflectT0` | 1.3 |
| `L2BumpCmapAddAlphaReflectT0` | 1.0 | `L2BumpCmapSpecMapAddAlphaReflectT0` | 0.9 |
| 19 others | 5.1 | 19 others | 3.5 |

29 distinct shaders on each side. No unknown shader name in the installed files. `L2TwoTonePaintT0`
(metallic flake paint) is used by no installed material. (H)

### 4.2 DX9 families (level 2): stages, blending, UV

The formulas describe the behaviour of the player's `PS20_*` / `VS20_*` files.

**Diffuse** — `L2DiffuseT0`, `…T0T1`, `…T0xT1`, `…T0T1T2` to `…T0xT1xT2xT3` (16 variants). Lighting per pixel.
- Stages: 1 to 4 diffuse textures, each on its UV pair.
- Combination of the textures according to the name, with the usual priority: "x" multiplies, nothing between two `Tn` adds
  (`T0xT1T2` = B × T1 + T2; `T0T1xT2` = B + T1 × T2). The result is bounded.
- Colour = `D × sat(combination) × V`.
- `L2DiffuseT0xT1T2` (grass of Barcelona, 459 materials): `GRASSB` × `GRASS_MULTA` (× 20) + `GRASS_ADD` (× 10).

**Diffuse lerp** — `L2DiffuseT0lerpT1`, `L2DiffuseTexModT0lerpT1`: **without lighting**. Colour = `lerp(B, T1, k) × V`.
`TexMod` adds a UV offset (scrolling, c11). `L2DiffuseTexModT0`: B alone, without lighting, UVs offset.

**Diffuse lerp vertex alpha** — `…T0lerpT1VertexAlpha`: base = `lerp(T1, B, V.a)` (vertex alpha 1 = base,
0 = second stage), then as Diffuse.

**Specular** — `L2SpecularT0`, `…T0T1`, `…T0xT1`, `…T0T1T2`…: colour = `(D × combination + Sc) × V`. The specular
is not cut on the shadow side (no N·L test).

**Specular map** — `L2SpecularMapT0` and multi-texture variants and `…lerpT1VertexAlpha`: the last stage is
the S map (type 2). Colour = `(D × combination + Sm) × V`. `L2SpecularMapT0lerpT1VertexAlpha` (grass borders of
Brianza: `GRASS_FULL`, `GRASS_PATCH`, `GRASS_SPEC`) blends the two bases with the vertex alpha.

**Bump** — `L2BumpT0`, `…T0T1`, `…T0xT1`, `…T0lerpT1VertexAlpha`: normal of the bump map, light passed into
the tangent frame by the vertex shader. Colour = `D(Nm) × B × V`. `L2BumpSpecT0` computes a specular but **does not
add it**: its rendering is that of `L2BumpT0`. (H)

**Bump + specular map** — `L2BumpSpecMapT0` (roads, walls, buildings; 31.5 % of the tracks):
- stages: base (UV 0), S (UV 1), bump (UV 2), two `MATH`;
- colour = `(D(Nm) × B + Sm(Nm)) × V` (a term `− D × Sm × O.a` exists, zero by day);
- variants: `…LerpT0` (two sets base/specular/bump blended by c4.z), `…T0LerpT1VertexAlpha`,
  `…T0MulT1MatAlphaVertexAlpha` (base × lerp(T1, 1, `Camb.a`)).

**Cube** — reflection of a cube map, reflected vector in world space, normal of the vertex:

| Shader | Colour (then × V) |
|---|---|
| `L2CmapT0` | `lerp(B × D, E × D, k)` |
| `L2CmapAddT0` | `B × D + E × D × k` |
| `L2CmapAddAlphaReflectT0` | `B × D + E × D × B.a` — **the alpha of the base is the reflection mask** |
| `L2CmapLerpAlphaReflectT0` | `lerp(B × D, E × D, B.a)` |
| `L2CmapT0T1`, `…T0xT1` | base = B + T1 or B × T1, then as `CmapT0` |
| `L2CmapAddAlphaReflectT0T1` | `B × D + E × D × T1.a` (NSC windows: `STK_E_WINDOWS` + `STK_E_WINDOWS_S`) |
| `L2CmapAddColorReflectT0T1` | `B × D + E × D × T1.rgb` |
| `L2CmapAddGrayscaleReflectT0T1` | `B × D + E × D × lum(T1)` |

**Cube + specular** — `L2CmapSpecT0`: `lerp(B × D + Sc, E × D, k) × V`; `L2CmapSpecAddT0`:
`B × D + E × D + Sc × V` (only the specular is multiplied by V); `L2CmapSpecMapT0`: `lerp(B × D + Sm, E × D, k)`;
`…SpecMapAlphaSwapSpecMapT0`: specular weighted by `B.a`, reflection by S; `…SpecMapAddGrayscaleReflectT0`: reflection
weighted by `lum(S)`.

**Bump + cube (+ specular map)** — bump normal passed into world space, reflection computed with this normal:
- `L2BumpCmapSpecMapAddAlphaReflectT0` (**all the bodies**, except the rTrainer): stages base/livery (UV 0),
  S (UV 1), bump (UV 2), cube, two `MATH`. Colour = `(B × D + Sm + E × D × B.a) × V`. **The alpha of the livery is
  the reflection mask, not a transparency.**
- `…AddSpecularReflectT0`: reflection weighted by `S.a`; `L2BumpCmapSpecMapT0`: `lerp(B × D + Sm, E × D, k)`.
- `L2BumpCmapAddAlphaReflectT0` (rTrainer, helmets): `(B + E × B.a) × D × V`; `L2BumpCmapT0`:
  `lerp(B, E, k) × D × V`; `T0T1` variants: reflection weighted by `T1.a`, `T1.rgb` or `lum(T1)`.

**Without lighting** — `L0NoLighting` (internal), `L0NoLightingT0` and `L1NoLightingT0`: `B × V`, without D. The DX9 pixel
shader without light (`L2DiffuseTexModT0`) renders `B` alone, without V.

**Headlight glow of the mod** — `L2LightFlareHeadlights`: the vertex shader makes a panel turned towards the camera, whose
size grows when one looks along the axis of the headlight (power of `the alignment`, a very narrow flash in addition), × the
specular power of the material; no fog; the depth is corrected. Colour = `Camb × B` (texture in
greyscale).

**Shadows** — §5.7.

### 4.3 Levels 1 (DX8) and 0 (DX7)

- **DX8** (`L1…`, `VS11_BLINN*` + `PS11_*` in assembler 1.1): the same formulas, simpler. The generated tables
  replace the computations: `Normalizer` stage (normalisation cube), `SpecularPowerMap` stage (power). The omni
  are an added **second pass**.
- **DX7** (`L0…`, `VS11_GOURAUD*` + fixed stages): lighting **per vertex**, `lit vertex colour =
  sat(Cdir × sat(N·L) + Camb) × V`, then the fixed stages:
  - `FixedM`: B × lit colour;
  - `FixedMA`: (B + T1) × lit colour;
  - `FixedMM`: lit colour × B × T1;
  - `FixedLerp`: lerp(B, T1, k), without lighting;
  - `FixedLerpVertexAlpha`: lerp(B, T1, V.a) × lit colour;
  - `FixedCubeLerp`: lerp(B, cube, k) × lit colour, reflected vector computed per vertex.
  The omni are a second pass. The alpha follows modes per stage (`sub_5FC090`: texture × factor, texture ×
  current, texture alone, factor alone, current × diffuse…).

---

## 5. Lighting

### 5.1 Where the computation is done

| Level | Diffuse | Specular | Omni | Fog |
|---|---|---|---|---|
| DX7 | per vertex | per vertex (fixed, if the specular bit is on) | 2nd pass | per vertex |
| DX8 | per pixel (normalisation cube) | power table | 2nd pass | per vertex |
| DX9 | per pixel | per pixel, Blinn | same pass, computation per vertex | per vertex |

### 5.2 Colours of the scene and of the material

- The SCN gives `AmbientColor=(r, g, b)` and `Light=… { Type=Directional Color=… Dir=… }` (Brianza_JR: ambient 126,
  sun 220, direction (0.5; −0.9; 0.5)). The reader (`sub_5E0AF0`, `sub_5DEA20`) also takes `Range`, `Intensity`
  (default 1), `Active`, `CastShadow`, `Moveable`, `Attenuate`, `HotSpot`, types `Omni`, `Spot`, `Volume`. (H)
- **The time of day replaces these values** (§5.6): each update of the sky and of the light sets the ambient
  (`sub_5E8B20`), the direction and colour of the sun (`sub_5EE5C0`, `sub_5EE4D0`) and the colour of the fog
  (`sub_5E8FF0`) from the GDB. (M: the call seen, not followed to the screen)
- The engine pushes to the shaders a "light of the material" block: ambient, directional, specular (with the power
  in `.a`) and shadow colour (`sub_5F67C0`, `sub_5F7F90`). The exact composition with the colours of the material was not
  followed. Hypothesis consistent with the shaders and the files: `Camb = scene ambient × material ambient +
  material emissive`, `Cdir = sun × material diffuse`, `Cspec = sun × material specular`. (B)
  Clues: the glow of the mod colours its texture with `Camb`; the lamps (`STK_SHIFT_LIGHT29`, emissive (1; 0.92; 0.77))
  and the `NIGHT_…` materials (emissive set to white at night) have no other means of shining.
- The material colours of the files: ambient and diffuse almost always white; specular black on the matt
  materials, grey to white elsewhere (body 1.0; road of Brianza 0.67 to 0.75); emissive black except lamps and dials
  (0.71 to 0.78 on the NSC dials).
- The bit 0x40 of the material turns on the **fixed** specular; it is removed if a stage is a specular map, a cube map
  or a computed one (the shader takes care of it). (H)

### 5.3 Specular

Blinn with the half vector between the sun and the eye (local eye, not at infinity). Exponent = power of the material. No
cut on the shadow side in DX9. The specular colour of the vertex is not used by the DX9 shaders. (H)

### 5.4 Omni lights

- Computed **per vertex**: for each omni within its radius (distance² < radius²) and facing the vertex,
  `contribution = sqrt(N·l) × colour × (1 − distance × attenuation)`. The DX7 uses `N·l` without the root. The code of the spots is
  present but disabled. (H)
- The result `O` is added to the diffuse and to the specular (§3). Constants: up to 6 omni (DX8/DX9 declare up to
  64 in the shader, the constant set passes 6). (H)
- Installed files: only `Joesville_Speedway.scn` declares omni lights (about twenty, `Range=(0, 14 to 40)`,
  `Intensity` 1 to 1.2). (H)

### 5.5 Headlights

- Each car declares `Projector=Headlight { Pos, Dir, Radius, Blend=(InvDstColor, One), Texmap=headlight1.tga }`
  (650 GENs). The engine **projects the texture** onto the objects of the scene (projection shaders, stage type
  `TEXTUREPROJECT`), with this inverted additive blend. (H for the keys, M for the projection on the whole scene)
- PLR: `Max Headlights` (256), `Headlights On Cars` (the headlights light the cars too).
- The glows (`HLGLO…`, `BLGLO…`) are meshes with blended materials (§6.4, bucket 7); the AE86 uses the glow
  shader of the mod (§4.2).

### 5.6 Time of day (`sub_5C6860` at the reading, `sub_5C3C80` at each update) (H for the keys)

- GDB: `SunriseAmbientRGB`, `SunriseDirectionalRGB`, `SunriseFogRGB`, then `Day…`, `Sunset…`, `Night…`. Six numbers
  allowed (a second triplet is read then replaced by the first). Defaults of the game if the key is missing: dawn ambient
  (76.5; 51; 51), sun (229.5; 204; 178.5); day ambient 76.5, sun 255; dusk ambient (76.5; 51; 51),
  sun (178.5; 178.5; 127.5); night ambient 25.5, sun 51; black fogs.
- `Latitude`, `NorthDirection`, `RaceDate` (default "March 21") and the hour of the session (`RaceStart = 14:00`…) give
  the position of the sun.
- `SkyBlendSunAngles=(a, b, c, d)` in degrees of height of the sun (or `SkyBlendRange` in sines; default −0.35; −0.05;
  0.05; 0.35): below `a` night, from `a` to `b` passage night → dawn (or dusk in the afternoon), from `c` to `d` passage
  towards the day, above `d` full day. The colours are interpolated between these states. (M for the interpolation)
- `ShadowMinSunAngle` (default sin = 0.325) limits the direction of the shadows; `NightLightThreshold` (default 0.825) sets
  the switching on of the `NIGHTLIGHT…` instances.
- Sun below the horizon: the `NIGHT_…` materials receive a white emissive, night instance groups are
  switched on. (H)
- Rate: at each frame (Corrected on 22 November 2026: this said "`Sky Update Frames` (150) frames between two updates of the sky and of the light"; the sky, the colours and the light follow the frame and `Sky Update Frames` paces only the static shadows, `spec_ciel.md` §1.1 and §3.1, `spec_meteo.md` §2, `spec_pc_video.md` §9.5).
- Brianza_JR at 14:00 on 10 September (latitude 47.65°): sun about 40° high, above `d` = 25.5°: **full
  day**, ambient (80; 89; 126), sun 255, fog (203; 214; 236), instead of the 126 / 220 / (194; 236; 236)
  of the SCN. (M)

### 5.7 Shadows (H for the keys, M for the rendering)

- `MeshFile=… ShadowCaster=(True|Static|Dynamic, Solid|Texture, width, height [, texture])`: the mesh is rendered
  seen from the sun into an alpha map of the given size (`ShadowDraw`: alpha 1 where it covers). `Dynamic` = recomputed
  when the object moves; `True`/`Static` = computed once (`Shadow Updates` per frame). A named texture (for
  example `undershadow`, `STK_Shadow.DDS`) adds a fixed shadow blob ("Ambient" variant of the projection shader).
- `ShadowObject=…`: likewise, but the mesh is never drawn.
- `ShadowReceiver=True`: the mesh receives the shadows. The projection reads the map at 5 points in a cross (`Shadow Blur`),
  and darkens the receiver according to an adjustable intensity (`1 − intensity` × map).
- SCN `MaxShadowRange`; PLR `Shadows` (0 to 4), `Shadow Blur`, `Shadow Cache`, `Shadows In TV Cockpit`; no shadow
  in the mirror (`spec_perf.md` §1.7, §3.6).
- The NSC car: `STK_Shadow_Obj.gmt Render=False ShadowCaster=(Dynamic, Solid, 512, 512, STK_Shadow.DDS)`.

### 5.8 Fog (H)

- SCN: `FogMode=LINEAR|EXP|EXP2`, `FogIn`, `FogOut`, `FogDensity`, `FogColor` (Brianza_JR: linear, 100 → 4,000 m,
  density 0.2). The colour is replaced by that of the hour (§5.6). The AIW also has rain fogs
  (`RainyFogColor`, `IntermediateFogPlanes`…).
- Computation **per vertex**, on the **radial distance** eye → vertex: factor `f = (FogOut − d) / (FogOut − FogIn)`
  (for the linear mode), bounded, then `colour = lerp(fog colour, colour, f)` by the fixed unit.
- The glow of the mod disables the fog (factor forced very large).

### 5.9 Sky (H for the files, M for the selection of pictures)

- The instance `SKYBOXI` of the SCN, with its children (`Sky`, `CLOUDS`, `CLOUDSNY`, `CLOUDRNY`, and depending on the tracks
  `SUNRISE`, `SUNSET`, `NIGHT`, `CLOUDY`), follows the camera (`sub_5C2F80`). `Skybox Positioning` < 1 brings it closer.
- Brianza: `SKY.GMT`, material `SKY` (flags 0x100: sky bucket), `L1DiffuseT0lerpT1`, two stages
  `Sky.tga` animated with **5 pictures** (`SKY00` to `SKY04`, in `commonmaps.mas`; `SKY04` is the night, `SKY01` the day) in
  mode 6, sequences [0, 0, 1, 1, 2, 3, 4] and [1, 2, 2, 3, 3, 4, 0]. The engine chooses the pair of pictures according to the hour
  and **fades them into each other** with the blend c4: without lighting, `lerp(picture a, picture b, k) × V`.
  The exact correspondence hour → cell of the sequence is not surveyed.
- `SKYBOXI.GMT`: distant scenery `BKA`, `BKB` (flags 0x120: blended sky, `SRCALPHA/INVSRCALPHA`).
- The domes `SUNRISE`/`SUNSET`/`NIGHT`, when they exist, are shown or hidden and their alpha set according to the hour.

### 5.10 Reflections (H)

- The cubes are DDS of the player, **static**: `CAR_CUBE_DX9.DDS`, `CAR_CUBE.DDS`, `CHROME_CUBE.DDS` (256², DXT5,
  6 faces, without mip, `cmaps.mas`), `HELMET_CUBE.DDS` (128²), `STK_CHROME_CUBE`, `STK_COCKPIT_CUBE`, `STK_WINDOW_CUBE`
  (NSC), `TRACK_CUBE.DDS` (tracks).
- The reflected vector is in world space: the reflection does not turn with the car.
- `ReflectionMapper=name { Type=Planar|Spherical|Cubic TextureSize (32) UpdateRate StaticSwitch TrackingIns Reflector=… }`
  exists (`sub_5DF950`), but **no installed SCN or GEN has one**. `Reflect=True` (on almost all the car
  meshes) and `ReflectPlane=(0, −1, 0, 0)` (671 GENs) serve only with such a mapper. (M)

---

## 6. Render states

### 6.1 State word of a material (`sub_5DB570` → `sub_5D8270`, applied by `sub_5FEC20`) (H)

At loading, the engine computes a state word for the level kept:

| Source in the GMT | State bit | Direct3D effect |
|---|---|---|
| (always) | 0x100 | Gouraud shading |
| material flag **0x20** | 0x800 | blending on, with the source / destination of the material |
| material flag **0x40000** | 0x800 | blending on |
| material flag **0x800** | 0x4 | **culling off (double-sided)** |
| material flag **0x40** | 0x400 | fixed specular on (removed if a stage is specular, cube or computed) |
| a stage with the flag **0x80** (chroma) | 0x1 | **alpha test** on |
| (otherwise) | — | normal culling, no blending (`ONE/ZERO`), no alpha test |

Other known state bit: 0x1000 = additive blending `ONE/ONE`. 0x10 and 0x20 = flat shading.

Installed files: bit 0x20 on 3,070 materials, all blended; 0x800 on 5,709 (fences, trees, crowds, cables,
helmets…), of which 3,521 with a chroma stage; 1,511 materials have a chroma stage **without** 0x800; 0x40 on 4,257
(walls, roads, part of the bodies).

### 6.2 Alpha test and chroma (H)

- Comparison function set at initialisation: **"≥"** (`sub_5F1500`). Reference = **the "alpha
  reference" field of stage 0** of the current level (1, 127 or 191 in the files; `sub_5FC950`).
- Reference 1: only the texels of zero alpha are thrown away; 127: alpha < 0.5; 191: alpha < 0.75.
- Chroma colour: the texels of this colour are made transparent; in the installed files they already have
  the alpha 0 (ZR dials, fences).
- The alpha test is independent of the blending: a tree can be tested **and** blended (`TREEAALPHA`, 0x820).

### 6.3 Culling and depth (H)

- Default culling: counter-clockwise of Direct3D (value 3 set at initialisation, `sub_5EEB40`), so back
  faces removed everywhere, **except** the 0x800 materials. The rendering in a mirror inverts this direction (`sub_601C50`). (M
  for the mirror)
- Depth: test "<" by default. `MeshFile … ZBuffer=False` turns off the depth test of the mesh;
  `ZBias=n` sets a depth bias per primitive (`sub_5D9F60`). PLR: `Overlay Z Bias` (skid marks and rubber),
  `Overlay Height` (0.04 m).
- Depth writing of the blended materials: not surveyed (the note of the dials shows quads without depth,
  but it is a particular path). (B)

### 6.4 Drawing order: buckets (H for the buckets, M for the order)

Each material falls into a bucket according to its flags `& 0x50120`:

| Flags | Bucket | Typical content |
|---|---|---|
| 0x100 | 0 | opaque sky (`SKY`) |
| 0x120 | 1 | blended sky layers (`BKA`, `BKB`) |
| none | 3 (2 for certain instances) | opaque (24,913 materials) |
| 0x40000 | 4 | blurred spokes of rims, windows of the pits (63) |
| 0x20 | 5 (6 for certain instances) | transparent: fences, trees, windows, glows (2,832) |
| 0x10020 | 7 | last: headlight glows, car windows, garage doors (216) |

- The rendering goes through the buckets in order, then in each bucket **the shaders, then the materials of each shader**
  (`sub_5FC950`). No sorting by distance was seen for the transparent ones. (M)
- `VisGroups`: an instance whose groups are not all in the current mask is not loaded (already ported:
  `Track Detail`, `Rearview Cull`, `spec_perf.md` §1.7). `GroupMethod=Dynamic|LinkSingle` sets the grouping of the
  static objects.

### 6.5 Instances and meshes (H)

`Render=False` / `Visible=False` (hidden mesh), `ShadowObject` (§5.7), `Billboard=True` (instance turned towards the
camera), `Stamp=True`, `Deformable=True`, `Special1/2`, `Planes`, `Reflect`, `LODIn` / `LODOut` (a LOD that takes over
exactly where the previous one ends is very slightly extended to avoid a hole).

### 6.6 Animated textures

Stages with several pictures `<base>NN<ext>`: start lights, pit exit (already ported), car lamps (ported),
sky (mode 6, §5.9, not ported).

### 6.7 Sampling (H)

- Addressing: Wrap for all the materials (§1.3).
- Mip: all the textures with their mip chain; **bias per stage** of the GMT (−1 to −3: sharper); filter according to
  `Texture Filter` (0 bilinear, 1 trilinear, 2 to 5 anisotropic ×2 to ×16; player: 3 = ×4).
- `Mipmap LOD Bias` and `Mipmap LOD Speed` of the PLR have no reader (`spec_perf.md` §3.4).

---

## 7. The port today (reading only, 12 November 2026)

(Corrected on 22 November 2026: "today" is 12 November 2026, before the porting of the next day, manual "Shaders and render states (13 November 2026, `spec_shaders.md` §1–§6, §9; steps 1 to 4 of §10, step 5 in part)". Kept as history.)

### 7.1 What it does

- `gmt.c`: per material, keeps the name, the flags, the blending, **the texture of the first stage of level 0**, the
  number of this stage as UV pair (always 0), the chroma flag of this stage, the animation. It skips the colours,
  the power, the shaders and all the other stages. The vertex keeps position, normal and **one** UV pair.
- `glview.c`: fixed pipeline of vitaGL. A directional light (`GL_LIGHT0`) and a global ambient,
  `GL_COLOR_MATERIAL` in ambient + diffuse with a white colour, `GL_NORMALIZE`. Depth "≤".
- `track.c`: colours of the SCN (`AmbientColor`, first `Directional`, `FogMode=LINEAR`, `FogIn/Out/Color`); background
  cleared to the colour of the fog; `SKYBOXI` drawn first, without light or depth, centred on the camera in x
  and z; then opaque, then tested (bit 0x800, "> 0.5"), then blended without depth writing, in the order of
  loading; **no culling**.
- `spin.c`: same model; culling of the back faces for the opaque pieces, windows and glows double-sided; alpha
  test if 0x800 **or** chroma, "> 0.5"; lamps and hot discs drawn without lighting; liveries on the
  `WC…` materials.
- Neither bump, nor specular, nor cube, nor multitexture, nor vertex colour, nor omni, nor shadows. The headlight is a quad laid
  on the ground in front of the car.

### 7.2 Differences, from the most visible to the least visible

| # | Difference | Materials touched | Effect on the screen |
|---|---|---|---|
| 1 | No cube reflection | bodies, chromes, windows, rims, helmets: ~35 % of the car materials | matt cars, grey chromes, windows without reflection |
| 2 | No vertex colour | 35 % of the primitives of Brianza, 45 % of the NSC | precomputed shading missing; grass and earth without their blends |
| 3 | A single stage | multitexture of the tracks (grass × 20 / × 10, blends by vertex alpha), specular and bump maps | uniform and blurred grounds, roads without grain or shine |
| 4 | Lighting per vertex, without specular, SCN colours | everything | flat light, different tint (Brianza: grey ambient 126 instead of bluish (80; 89; 126)) |
| 5 | Bit 0x800 taken for an alpha test | 2,188 materials 0x800 without chroma, among them the helmets (`WCHELMET`) and five rF3 bodies | holes where the alpha (reflection mask) is < 0.5; these faces should be double-sided |
| 6 | Tracks: chroma ignored | 1,511 chroma materials without 0x800 | coloured edges instead of transparent ones |
| 7 | Fixed alpha reference 0.5, test ">" | all the tested ones | fences and foliage thinner (reference 1 in the game) or fatter (191) |
| 8 | No culling on the track | all the opaque ones of the track | back faces visible (GPU cost, inverted lighting of the faces seen from behind) |
| 9 | Order: opaque / tested / blended in loading order | transparent ones | order of the buckets 0–7 not respected (glows and car windows last in the game) |
| 10 | Sky: picture 0 (`SKY00`), no fade | sky of all the tracks with an animated `Sky.tga` | dawn sky at 14:00 |
| 11 | Level 0 instead of level 2 | 401 materials (1.4 %) whose base texture changes | e.g. `PROPRAILING` of Brianza: `GSTANDFENCEA` instead of `SAFEFENCE` |
| 12 | GL fog on the depth (vitaGL) instead of the radial distance per vertex | everything | fog that moves with the rotation of the camera (to be checked) |
| 13 | Alpha of the windows | `CmapAddAlphaReflectT0T1` (NSC windows) | the game adds the alpha of the reflection mask to that of the base (more opaque window); the port has only the base (M) |
| 14 | DXT without mips, no mip bias | almost everything | shimmering in the distance; the game is sharper close up (bias −1 to −3) |
| 15 | No shadows, headlight on the ground | cars, track | no blob under the cars and no cast shadows |
| 16 | Emissive and `NIGHT_` | lamps, night windows | the port cuts the light (`bright`) instead of adding the emissive |

On the "mosaic of liveries" of the stock cars (point 6 of the manual): the UVs of the NSC bodies (`STK_E_BODY_01` to `_04`)
are identical on the four pairs and fit in a single tile (u 0.01–0.99; v −0.73–−0.01); the livery
(`NSC06_10.dds`) is a DXT3 1024² with 11 mips. The stages and the UVs therefore do not explain the mosaic. The decoding of the
reduced mip of the DXT3 liveries (corrected on 12 November, `spec_shared.md` §5) is the most probable cause: to be reviewed on
the console with the current build. (M)

---

## 8. Examples taken from the player's files

### 8.1 NSC body (`NSC06.MAS`, `STK_E_BODY_01.GMT`, `WCCARBODY`)

- Flags 0x68900003 (opaque, normal culling, bucket 3). Colours: ambient 1, diffuse 1, specular 1, emissive 0,
  power 15.
- Level 2: `L2BumpCmapSpecMapAddAlphaReflectT0`; stages: livery (replaces `STK_BODY.DDS`, UV 0, bias −1),
  `STK_BODY_S.DDS` (UV 1), `STK_BODY_B.DDS` (UV 2), `CAR_CUBE_DX9.DDS`. Tangents present (tag 0x20004035).
- Game: `(livery × D + Sm + reflection × D × alpha of the livery) × V`, bump per pixel. The livery `NSC06_10.dds` is a DXT3:
  its alpha decides where the body reflects.
- Port: livery alone, lighting per vertex.
- Vita: "body" shader (§9.3, program P5), 4 textures.

### 8.2 NSC window (`STK_E_SS_WINDOWS_01.GMT`, `WCWINDOWS`)

- Flags 0x68910023: blended (`SRCALPHA/INVSRCALPHA`), bucket 7 (last). No bit 0x800: normal culling.
- `L2CmapAddAlphaReflectT0T1`: `STK_E_WINDOWS.DDS` (UV 0), `STK_E_WINDOWS_S.DDS` (UV 1, mask), `STK_WINDOW_CUBE.DDS`.
- Game: `B × D + reflection × D × T1.a`, alpha = alpha of B + alpha of T1 (bounded), × V.
- Port: base alone, double-sided, without reflection.
- Vita: program P4 (cube with mask of a second stage).

### 8.3 Rim (`STK_LFWHEEL_01.GMT`)

- `STK_SIDEWALL`: `L2SpecularMapT0`, `TR_WALL_STK.dds` (chroma, reference 127) + `TR_WALL_S.DDS`; power 5,
  specular (0.75; 0.74; 0.71). Tested at 0.5.
- `STK_TR`: `L2BumpSpecMapT0`, UV up to 4.27 (repeated), tangents present.
- Vertex colours 0x404040 to 0xDCDCDC on the rim: the shading of the rim is **in the vertices**.
- The chromed rims of the other series (`ALMS_SPK4_ALUM`, `HW_SPK*`, and their blurred versions `…_SPIN`) are in
  `L2CmapAddAlphaReflectT0` or `L2DiffuseT0`, blended (bucket 5), with a flag 0x4000000 whose role is not
  surveyed; the spokes `BMWSPOKES` of the F1 have the flag 0x40000 (bucket 4).

### 8.4 Asphalt of Brianza (`HISTA_TRACKMAIN01.GMT`, `BMPC_OLDROADB`)

- Flags 0x68900043: opaque, fixed specular asked for (removed by the S map).
- `L2BumpSpecMapT0`: `TRACK_OLD2.DDS` (UV 0, bias −3), `ROAD_SPEC.DDS` (UV 1), `ROAD_BUMP.DDS` (UV 2), two `MATH`;
  specular 0.667, power 3.
- Game: bump per pixel, reflections of the grazing sun on the asphalt, very sharp base (bias −3).
- Port: `TRACK_OLD2` alone, without mips, lighting per vertex.

### 8.5 Fence and tree (alpha)

- `WINDOW NET` NSC: flags 0x68900803 (double-sided), chroma stage 0x8099, reference 127 → test "≥ 0.5"; no
  blending.
- `TREEAALPHA` (tracks): 0x820 → blended **and** double-sided, bucket 5; `TREEACHRMA`: chroma → tested. The two materials
  of one same tree are drawn one tested, the other blended.
- Port (track): test "> 0.5" on every 0x800, no culling.

### 8.6 Sky of Brianza (`SKY.GMT`, `SKY`; `SKYBOXI.GMT`, `BKA` / `BKB`)

- See §5.9. Flags 0x68900103 (bucket 0). Emissive colour 1. Effective level: `L1DiffuseT0lerpT1`, without lighting.
- Port: `SKY00` (dawn) fixed, `BKA`/`BKB` blended after the opaque sky (right order).

---

## 9. Reproduction on the Vita with vitaGL

### 9.1 What the installed version of vitaGL does (`libvitaGL.a` of 12 October 2026, vitasdk of 25 August 2026)

Surveyed in the objects of the library (`ffp.o`, `custom_shaders.o`, `textures.o`) and `vitaGL.h`:

- **The fixed pipeline is made of CG shaders generated and compiled at run time** by SceShaccCg (`vitashark`,
  `SceShaccCg_stub`, linked by `CMakeLists.txt`), with a cache in memory and on disk (`ux0:data/shader_cache`).
  The port therefore already depends on the shader compiler of the console (module `libshacccg.suprx` of the system). (H)
- Fixed pipeline: **at most 2 texture units** (two combination passes), `GL_COMBINE` combiners (replace,
  modulate, add, add signed, interpolate, subtract, DOT3); texture matrix per unit; up to 8 lights
  per vertex (directional or point, specular with the eye at infinity); linear / exp / exp2 fog
  **per pixel, on the depth of the window**; alpha test; clipping planes. **No cube sampler, no
  generation of coordinates (`glTexGen` missing)**, no secondary colour. (H)
- Shaders of our own: `glCreateShader`, `glShaderSource`, `glCompileShader`, `glLinkProgram`, uniforms, attributes,
  `glProgramBinary` / `glGetProgramBinary` (saving of the compiled programs), CG or translated GLSL. (H)
- Textures: DXT1/3/5, cubes (compressed ones included: `gpu_alloc_compressed_cube_texture`), `GL_TEXTURE_LOD_BIAS`,
  anisotropy (constant defined), 16 samplers on the GXM side. The compressed mips cause a problem in the port
  (`PORTING.md` §11 "Mirror", mipmaps). (H for the presence of the functions, to be checked in use)

### 9.2 Fixed pipeline or compiled shaders, shader by shader

| Shader of the game | Fixed pipeline of vitaGL | Shader of our own |
|---|---|---|
| `L0DiffuseT0`, `L0NoLighting(T0)`, `L1NoLightingT0` | **enough**: light per vertex, `GL_COLOR_MATERIAL` with the vertex colour, `MODULATE` | — |
| `L0/L1/L2DiffuseT0lerpT1`, sky | enough (`INTERPOLATE` with a constant, 2 units, without light) | — |
| `L2DiffuseT0`, `…T0T1`, `…T0xT1` | approximated (light per vertex instead of per pixel) | advised (light per pixel, radial fog) |
| `…T0lerpT1VertexAlpha` | approximated (`INTERPOLATE` by the alpha of the primary colour) | advised |
| `L2DiffuseT0xT1T2`, `…T0T1T2T3`, `L2SpecularMapT0xT1T2` | **impossible** (3 to 4 textures) | required |
| `L2Specular…`, `L2SpecularMap…` | impossible faithfully (specular per vertex, no S map) | required |
| `L2Bump…`, `L2BumpSpecMap…` | impossible (DOT3 would need the light in the tangent frame on the CPU at each frame) | required |
| `L2Cmap…`, `L2BumpCmap…`, bodies | **impossible** (no cube, no reflected vector) | required |
| headlight glow of the mod | impossible (panel computed in the vertex shader) | required, or panel made on the CPU |
| projection of the headlights, shadows | impossible faithfully | required |

Conclusion: for the player's DX9 look, **CG shaders of our own** are needed. As vitaGL already compiles its own
shaders at run time, this adds neither a tool nor a module. The fixed pipeline can stay for the 2D interface and serve as
a fallback.

### 9.3 Set of shaders proposed for the Vita

A single CG source written by us, compiled with `#define` into about fifteen programs when the
track is loaded (and kept with `glProgramBinary` under `ux0:data/rfvita/`). The `.PSH`/`.VSH` files of the game are not adapted:
the formulas of §4 are applied (see §11 for the option "compile the player's files").

| Program | Covers | Textures | Varyings | Computation per pixel |
|---|---|---|---|---|
| P0 without light | NoLighting, lerp sky, scenery | 1–2 | UV, colour | 1 blend |
| P1 diffuse per vertex | the `L0…` (1,449 track materials) | 1–2 | UV, lit colour, fog | 1–2 products |
| P2 diffuse per pixel | `L2DiffuseT0…` (up to 4 textures, + and × by bit mask), `VertexAlpha` | 1–4 | 2 UVs packed ×2, normal, colour, fog | N·L, ~6 operations |
| P3 specular map | `L2Specular(Map)…` | 2–4 | + eye vector | + power, half vector |
| P4 cube | `L2Cmap…` (all the variants: lerp, add, alpha mask of B or of T1, colour, grey) | 2–3 | + eye vector | + reflection, 1 cube read |
| P5 bump + cube + specular | bodies, `L2BumpCmap…` | 4 | + tangent frame (3 × vec3) | + transformation of the normal, power, cube |
| P6 bump + specular | `L2BumpSpecMap…`, `L2BumpT0…` | 2–3 | + light and eye in the tangent frame | + normalisations, power |
| P7 glow | `L2LightFlareHeadlights` | 1 | UV | 1 product |
| P8–P9 shadows | alpha drawing of the map, 5-point projection | 1 | projected UVs | 5 reads |

Common uniforms: matrices, position of the eye, direction and colour of the sun, ambient, fog (in, out,
colour), omni (6 at most, night only). Per material: `Camb`, `Cdir`, `Cspec`, `p`, `k`, operations of the stages.

Vertex: position, normal, colour (4 bytes), the UV pairs **really read** by the stages of the level kept, and
the tangent / binormal for P5 and P6 only. Today 32 bytes per vertex; a bump road would ask for 72 to 80.

### 9.4 Cost and budget

- Measurements of the manual (real Vita, 12 November): the wait for the GPU stays around **0.2 ms** per frame; the drawing is limited
  by the **CPU** (4 to 9 ms for the main view, 12 to 20 ms with the mirror, 110 to 770 track batches). The GPU therefore has
  margin today.
- The SGX543MP4+ is a tile-based renderer that does not colour the hidden opaque fragments, **as long as the shader does not throw away
  pixels**: the cost per pixel follows mostly the visible surface, plus the blended layers. The tested materials
  (chroma) break this elimination: keep them after the opaque ones, as the port already does.
- Order of magnitude (to be measured, not a commitment): P6 on the whole road does 3 texture reads and about thirty
  operations per pixel; P5 on a body 4 reads of which one is a cube read. At 960 × 544, it is reasonable in
  `half` precision; the cube and the powers are the most expensive operations. Measure with the `perf:` /
  `prof:` lines (time of the screen swap = wait for the GPU).
- On the CPU side, one program per batch changes the uniforms at each material: **sort the batches by program, then by
  material** (the game does the same, §6.4), and group the uniforms per frame.
- Lever faithful to the game: read `ShaderLevel` of `Config.ini` (1, 2, 3) and apply the rule of §1.3. The DX8 or
  DX7 level becomes the "performance" mode, exactly as on PC.
- The mirror (1024 × 64) costs little in pixels with these shaders; its cost stays that of the calls.

### 9.5 Traps

- **Compilation at run time**: the fixed pipeline of vitaGL compiles a new shader for each new combination
  of states, at the first use. The stutters at the pit exit (point 4 of the manual) could come from it when
  AIs with new materials appear. (B, to be measured) Our programs must be compiled at loading.
- Vita3K: the colour noise comes from the fixed lighting of vitaGL (`PORTING.md` §5); our shaders no longer go through it.
  To be checked again.
- DXT5 cube without mips: simple sampling; check the sending of the six compressed faces by vitaGL.
- The tangent frame of the GMT is in object space: transform it like the normal.
- The background of the grass and of the roads rests on very stretched UVs (× 20, up to ~900 units): precision of the UVs in
  `float` in the vertex shader, `half` at most for the varyings of the small scales.
- Keep the port's convention: no inversion of V, mirror in Z from gMotor to GL; the "counter-clockwise" culling of
  Direct3D becomes the removal of the back faces in the port's frame (to be checked on a non-symmetric piece).

---

## 10. Advised porting order

1. **Data** (with `spec_modeles_voiture.md` and `spec_circuits.md`): the three levels, all the stages (type,
   operation, blend, number, chroma, alpha reference, mip bias, animation), the four colours and the power;
   at the vertex, the colour, the useful UV pairs, the tangent. Rule of choice of §1.3 with `ShaderLevel`.
2. **Exact states, without a new shader** (fixed pipeline, immediate and visible gain): double-sided = 0x800, culling
   elsewhere (track included), alpha test = chroma stage with the reference of the file and "≥", buckets 0 to 7, vertex
   colours multiplied (`GL_COLOR_MATERIAL` on the vertex colour), base texture of the level kept.
3. **Time of day**: colours of the GDB (ambient, sun, fog), direction of the sun, pictures of the sky and their fade,
   `NIGHT_` emissives.
4. **CG shaders**: P2 (diffuse per pixel, 38 % of the materials), P6 (roads, 31 % of the tracks), P5 (bodies), P4
   (cubes), P3, then the multitexture of the grounds. Radial fog per vertex in all of them.
5. DXT **mips** and bias per stage; filter according to `Texture Filter`.
6. **Omni** (Joesville), **projection of the headlights**, **glow of the mod** (AE86).
7. **Shadows** (alpha maps, 5-point projection, fixed blobs), according to `Shadows`.

---

## 11. Uncertain, to be checked

1. Exact composition of `Camb`, `Cdir`, `Cspec` from the colours of the material and of the scene, and place of
   the emissive (§5.2). To survey: who fills the block of light pushed by `sub_5F67C0` / `sub_5F7F90`.
2. Interpolation of the colours between dawn, day, dusk and night (§5.6), and correspondence hour → cells of the
   sequence of the sky (mode 6, §5.9). Compare with a PC capture at 14:00 and at dusk.
3. Depth writing of the blended materials (§6.3) and possible sorting of the transparent ones by distance (§6.4).
4. Meaning of the buckets 2 and 6 (instance bit) and of the material flags 0x10000, 0x4000000, 0x20000000, 0x40000000;
   stage flags 0x8, 0x10, 0x4000, 0x8000, 0x20000.
5. Fog of vitaGL: depth of the window or distance? (the game: radial distance per vertex).
6. Behaviour of the `ReflectPlane` / `Reflect=True` without `ReflectionMapper` (assumed without effect).
7. Exact rendering of the projection of the headlights (which objects receive it, intensity).
8. Option ruled out by default, to be submitted to the user: compile at run time the player's DX9 `.PSH`/`.VSH`
   (they are files of their installation, like the MAS). The CG compiler of the Vita is close to HLSL, but
   the register bindings, the `FOG` output and the omni loops would have to be adapted, and the DX7/DX8 shaders in
   assembler would not pass. It would also follow the mod shaders. But it is a mechanical transformation of the
   code of a shader of the game: to be done only with the explicit agreement of the user with regard to the clean-room rule.
9. The frequency summary (§4.1) counts the distinct materials per MAS, not the surface on the screen.

---

## 12. IDA landmarks (to resume the study, not to copy)

| Landmark | Role |
|---|---|
| `sub_495250` | reading of `Config.ini` (`SHADERLEVEL`) |
| `sub_5FB460` | loading of the shaders: `coreshaders.mas`, `*.GFX`, internal shaders |
| `sub_5F97C0` | GFX parser (stage types and operations, constants, samplers) |
| `sub_5F7490` | table of the names of the internal and fallback shaders |
| `sub_607DA0` | choice of the shader and of the level of a material |
| `sub_5D92A0` | reading of a GMT material library (colours, levels, stages) |
| `sub_5DB570` | end of the loading: state word, buckets, primitive flags |
| `sub_5D8230` / `sub_5D8270` | reading / writing of the state word per level |
| `sub_5FEC20` | application of the state word (culling, specular, alpha test, blending) |
| `sub_5FC950` | walk bucket → shader → material; alpha reference of stage 0 |
| `sub_5FC090` | alpha modes of the fixed stages |
| `sub_5F1500`, `sub_5EEB40` | default states (test "≥", depth "<", counter-clockwise culling) |
| `sub_5F67C0`, `sub_5F7F90`, `sub_5F6F30` | light and blend constants pushed to the shaders |
| `sub_5E0AF0` | globals of the SCN (ambient, fog, `ReflectPlane`, `MaxShadowRange`) |
| `sub_5DFD30` | instance and `MeshFile` (`VisGroups`, `ZBias`, `ZBuffer`, shadows, `Reflect`) |
| `sub_5DEA20` | lights of the SCN |
| `sub_5DF950` | `ReflectionMapper` |
| `sub_5C6860`, `sub_5C3C80` | time of day: reading of the GDB, update of the sky and of the colours |
| `sub_5C2F80` | instances of the sky (`SKYBOXI`, clouds) |
| `sub_5E8C70` | levels of the shadow shaders |

---

## 13. Registers of the shaders, light colours of the materials, fog (15 November 2026, copy `p2_4`)

Reading of the behaviour only (outputs `g_t*`, `g_u*` outside the repository). It **corrects** §1.5 (content of c9, of
c14 and c15, of c0) and §5.2 (the composition of the colours is no longer a hypothesis). The names given to the registers
are those that the shaders of the game and of the mods give them (`coreshaders.mas`, `GameData\Shared`), read again to know
how they use them; no shader text is taken into the port.

### 13.1 The constant sets of a shader (`sub_5F97C0`) (H)

`ShaderConstants` of the vertex gives a word of bits: `ViewProj` 0x1, `World` 0x2, `MatLight` 0x4, `Default` 0x7
(the three), `ShadowProject` 0x8, `Fog` 0x10, `OmniLight` 0x20, `SpotLight` 0x40, `Bones` 0x80, `BumpMap` 0x100,
`UserDefined` 0x1000 (a function of the engine attached to the shader), `TextureProject` 0x2000. On the pixel side: `Lighting`
0x10000, `CubeMapBlend` 0x20000, `ShadowProject` 0x40000, `SpecPower` 0x80000, `BumpScale` 0x100000, `Special1`
0x200000 (and 0x800000, one more word after `BumpScale`). The help text of `SHADERDESC.GFX` ("C12-C15 :
amb/dir/spec/shadow colors", "C9 : fog in/out/density/enabled") does not say what the engine writes (§13.2).

### 13.2 What the engine writes into each register (H unless stated)

The matrices are Direct3D matrices (row vector) sent as they are; with the column-major storage
of HLSL, the `mul(matrix, vector)` of the shaders therefore applies the Direct3D transformation (which the port does by
filling the registers with the rows of its OpenGL matrices: the same matrix seen by the shader).

- **c0-c3** (`sub_5F7D00` at each object, `sub_5F7920` at each view): for a mobile mesh (flag 0x8000 of the
  mesh: cars, mobile objects) the product **world × view × projection**; for the track (fixed meshes) view ×
  projection, the world being the identity. The shaders do "screen position = c0 × position of the file", without c4: c0
  is therefore always "world × view × projection". (The name `viewProjMatrix` of the shaders misleads.)
- **c4-c7**: the world of the object (the identity for the track).
- **c8**: the position of the camera taken in its transformation (`sub_5CBE80`, field +0x1B8 of the view), which the
  shaders add to the world position of the vertex to obtain the vector eye → vertex: **minus the position of the eye**
  (M on the sign read in the engine, H by the use that the 36 vertex shaders make of it). `c8.w` = 0 (never written).
- **c9** (`sub_5F7920`, at each view): (1 / (FogOut − FogIn), FogOut / (FogOut − FogIn), 0, 0), FogIn and FogOut of the
  scene (after the weather). The vertex shaders of the game write `FOG = c9.y − c9.x × |eye → vertex|`: a
  **radial linear** fog, whatever `FogMode`.
- **c11**: no writer outside the shadows (`sub_5F80A0` puts a direction of the shadow projection there). The
  `…TexMod…` shaders (`SCROLLTEX`) read a UV offset there: 0, or what the last shadow projection left there (M).
- **c12-c15** (`sub_5F7F90`, set `MatLight`) and, if the pixel shaders exist (version > 1.0), **pixel c0-c3**: the
  same block of four vectors, stored in the material (+0x88): **ambient**, **diffuse**, **direction of the light**,
  **specular** (power in `.a`). The direction (+0xA8) is the opposite of the direction of the light (so **towards the
  sun**), in world space, `w` = 0, a **unit vector**: the light's setter (`sub_5EE5C0`, called by the SCN's `Light`
  reader `sub_5DEA20`, by the sky `sub_5C3C80` and by `sub_5EA050`) normalizes the direction it is given (read on 28
  November 2026; SSTR's showroom writes `Dir=(-0.326, -0.326, 0.186)`, of length 0.50); it is turned into the frame of an object only in a particular path
  (argument of `sub_5F8990`, objects with the flag 0x2000000) that the ordinary drawings do not take (M).
  The shaders read c14 as `dirLight` and c15 as `specLight`; the pixel reads c2 `worldLight`, c3 `specularColor`.
- **c16-c19, c20-c23** (`sub_5F7D00`, only if the shader has `BumpMap`): the view, then the transpose of the
  transformation of the camera (the inverse of the view); the shader reads the position of the eye in `invViewMatrix[3]`. A
  shader without `BumpMap` that declares c16 (the glow of the mod, set `Default`) reads what a previous shader left there:
  in a race, the view (the `BumpCmap…` bodies come before the glows of bucket 7) (M).
- **Integer i0** (`SetVertexShaderConstantI`): (number of omni lights, 0, 1, 0); (0, 0, 1, 0) without omni
  (`sub_5F7920`, DX9 level); with omni (`sub_5F8260`) the omni in c72… and c84… (DX8) or c136… (DX9).
- **Pixel c4** (`sub_5F6F30`): `.w` the percentage of the blend stage (set `CubeMapBlend`); `.z` a field of another
  stage with `BumpScale`, `.y` with the word 0x800000 (M on their meaning); `.x` 0.
- **Pixel c5**: the ambient of the scene (set `ShadowProject` of the pixel). **Pixel c6**: (1 / width of the texture, 0, 0,
  0) for the shadow (`sub_5F80A0`).

### 13.3 The block of light of a material (`sub_5D82B0`, `sub_5C8E30`, `sub_5C8FF0`, `sub_5C90E0`) (H)

Redone for all the materials when the light changes (`sub_5EAF70`, bits 0xF00 of the light). (Corrected on 22 November 2026: this said "the
update of the sky every `Sky Update Frames` frames". Read again in the copy `p2_6`: the setter of the sunlight's colour,
`sub_5EE4D0`, sets the bit 0x400 at each call, and the sky's update calls it at each frame, `spec_pc_video.md` §9.5 [H];
the setter of the direction, `sub_5EE5C0`, sets 0x200, which is cleared outside the frames of `Sky Update Frames`. The
block is therefore redone at each frame [M: who clears 0x400 was not read].) With A, D, S, E the ambient, diffuse, specular, emissive colours of the
material (GMT), a the ambient alpha, P the power, Ls the colour of the scene (ambient of the time of day,
`sub_5E8B50`), Ld the diffuse colour of the light, ia and id its ambient and diffuse intensities (`sub_5EE1D0`;
`Intensity` of the SCN, 1 without the key):

- **ambient** = min(1; A′ × Ls × ia + E′) per channel, `.a` = a; A′ = A × id if the material has the bit 0x200000, E′ = E ×
  id with the bit 0x40000000;
- **diffuse** = D′ × Ld × id² (the colour of the light is already multiplied by id, then again), `.a` = 0; D′ = D × id
  with 0x1000000;
- **specular** = S′ × Ld × id, `.a` = P; S′ = S × id with 0x8000000.

It is hypothesis B of §5.2, confirmed, with the bound at 1 of the ambient. No directional light of the installed SCNs
gives `Intensity`: id = ia = 1 everywhere and the four bits change nothing today.

### 13.4 Fog of the shaders (`sub_5FF470`, `sub_6017A0`) (H)

- States of the fog: colour `D3DRS_FOGCOLOR` (that of the scene and of the hour), start, end, density,
  `D3DRS_FOGVERTEXMODE` according to `FogMode` (0x10 linear, 0x20 EXP, 0x40 EXP2); `D3DRS_FOGTABLEMODE` is never set
  (no fog per pixel); `D3DRS_FOGENABLE` at 1 for a view with fog (`sub_6017A0`), at 0 without a mode,
  for the headlight pass (`sub_600E40`) and according to the material (`sub_601C50`).
- With a vertex shader, Direct3D 9 takes the factor `FOG` that it writes (`FOGVERTEXMODE` does not serve) and blends it
  after the pixel shader: colour = f × colour + (1 − f) × colour of the fog, f bounded to [0; 1]. All the vertex
  shaders of the game write the linear factor of c9: **with the shaders, the fog is always linear**
  (`FogIn`, `FogOut`), even for an `EXP` or `EXP2` scene (no installed scene has one: all `LINEAR`). The glow
  of the mod writes 100,000: no fog on it.

### 13.5 Shaders of the installed mods (read in `GameData\Shared`)

- `L2LightFlare` / `L2LightFlareHeadlights`: screen position by c0 (the panel turned towards the camera with c16 and c4),
  size × `c15.a` (the specular power of the material), colour = pixel c0 × texture; depth written by the
  pixel shader (`DEPTH`) = z / w of a point moved forward towards the camera, computed at the vertex and passed in `TEXCOORD1`.
- The five others of RallyWorld (`CBUMPSPEC.GFX`, `FRESNEL.GFX`): c0, c4, c8, c9, c14; omni by i0 (none);
  `samplerCUBE` for the reflection (`texCUBE`); pixel c0-c4.
