# Errors of substance found by the translation

**This list is closed (22 November 2026).** Every error was corrected or left with its reason: column **Status**,
with the commit (rfvita, unless stated); kept as history. The corrections carry a dated sentence ("Corrected on 22
November 2026: …") in the document, and no section was renumbered. None of them revealed a gap of the code with the
game: `docs/ROADMAP.md` is unchanged.

The translation into English (20 and 21 November 2026: the manual `docs/PORTING.md` in batches M1 to M7, the PC
manual in M8, the 77 specifications in S1 to S12b) kept the meaning as it was, errors included: a translation does
not correct. This list gathers the errors of substance that the batches found, by document, so that they can be
corrected in separate changes, each checked against its evidence (the code, the harness, a log, the spec, the
executable). The numbers (1 to 26, PC1 to PC5, S1 to S64) are those of the batches and stay as they are; line numbers
are those given in each section; find the passage by its text if they have moved.

| Document | Errors |
|---|---|
| `docs/PORTING.md` (the manual) | 26 |
| rfpc `docs/PORTING_PC.md` (the PC manual) | 5 |
| `docs/specs/spec_ai_physics.md` | 1 |
| `docs/specs/spec_aides.md` | 1 |
| `docs/specs/spec_annexes_physique.md` | 1 |
| `docs/specs/spec_cameras.md` | 1 |
| `docs/specs/spec_carriere.md` | 1 |
| `docs/specs/spec_circuits.md` | 2 |
| `docs/specs/spec_collisions_joueur.md` | 2 |
| `docs/specs/spec_commandes.md` | 1 |
| `docs/specs/spec_contact.md` | 3 |
| `docs/specs/spec_controle_ia.md` | 1 |
| `docs/specs/spec_drapeaux.md` | 2 |
| `docs/specs/spec_effets.md` | 2 |
| `docs/specs/spec_effets_restants.md` | 1 |
| `docs/specs/spec_erreurs.md` | 1 |
| `docs/specs/spec_garage.md` | 1 |
| `docs/specs/spec_garage_moniteur.md` | 2 |
| `docs/specs/spec_hdvkeys.md` | 1 |
| `docs/specs/spec_integrateur.md` | 1 |
| `docs/specs/spec_interface_restante.md` | 1 |
| `docs/specs/spec_lcd_tableau.md` | 2 |
| `docs/specs/spec_menus_avant_piste.md` | 1 |
| `docs/specs/spec_menus_seance_options.md` | 1 |
| `docs/specs/spec_meteo.md` | 2 |
| `docs/specs/spec_modeles_voiture.md` | 1 |
| `docs/specs/spec_multicorps.md` | 1 |
| `docs/specs/spec_nombre_adversaires.md` | 1 |
| `docs/specs/spec_ombres.md` | 1 |
| `docs/specs/spec_pc_entrees.md` | 1 |
| `docs/specs/spec_pc_video.md` | 1 |
| `docs/specs/spec_peloton.md` | 2 |
| `docs/specs/spec_perf.md` | 4 |
| `docs/specs/spec_petits_systemes.md` | 1 |
| `docs/specs/spec_phares.md` | 1 |
| `docs/specs/spec_placement.md` | 1 |
| `docs/specs/spec_replacements.md` | 1 |
| `docs/specs/spec_replay.md` | 1 |
| `docs/specs/spec_retros_cockpit.md` | 1 |
| `docs/specs/spec_safetycar.md` | 1 |
| `docs/specs/spec_seances.md` | 2 |
| `docs/specs/spec_shaders.md` | 2 |
| `docs/specs/spec_shaders_restes.md` | 1 |
| `docs/specs/spec_son.md` | 1 |
| `docs/specs/spec_speed.md` | 1 |
| `docs/specs/spec_stands.md` | 2 |
| `docs/specs/spec_tick.md` | 2 |
| `docs/specs/spec_transmission_joueur.md` | 2 |
| **Total** | **95** |

## Manual (`docs/PORTING.md`)

Found by batches M1 to M7. Line numbers are those of `docs/PORTING.md` at the end of batch M7 (8,192 lines).

| # | Line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| 1 | 150 | §5, harness reference | The `wall` line ends `(wall -251.4)`; the reference of `AGENTS.md` and of the later sections is `(wall -251.5)`. | M1 | corrected, 3575c91 |
| 2 | 20, 513 | §1 table; "Platform layer and the port's choices per platform" | §1 gives a newlib heap of "160 MB"; the table of the port's choices (and §11) gives 128 MiB. | M1 | corrected, 3575c91 |
| 3 | 743, 788, 2407 | §9, mod shaders on the Vita | `~Mod Shader Mul` (and the word `hlslmul`) is described as a live option; it was replaced by `~Mod Depth Per Vertex` on 16 November 2026 (line 475; line 2424 says it no longer exists). | M1 | corrected, 3575c91 |
| 4 | 3 | the manual's header | "Last update: 14 November 2026 (…)": stale, the manual goes on to 20 November 2026. | M1 | corrected, 3575c91 |
| 5 | 1482, 1496 | "Memory: sharing, safeguards and heavy mods" | "112 MiB since …" and "(112 MiB, see …)": the size applied is 128 MiB (line 1536: 112 MiB made Vita3K stop at Nürburg). | M2 | corrected, 3575c91 |
| 6 | 1332 | "Simulation CPU optimisation", **The harness is not the console for rounding** | "the reference of `AGENTS.md` is the console's (`final x -222.28 (wall -252.4)`)": stale, the reference is now `final x -221.35 (wall -251.5)`. | M2 | corrected, 3575c91 |
| 7 | 1352 | "Simulation CPU optimisation", **Advance of the simulation** | Tautological sentence: "beyond 0.5 s per frame the game slows down, like the game" (the port slows down, like the game). | M2 | corrected, 3575c91 |
| 8 | 2227 | "The newlib heap, decoding and raising the textures" | The sentence ends on "and the space has its lock:" with nothing after the colon but a pointer (incomplete). | M2 | corrected, 3575c91 |
| 9 | 3134 | "Menus, interface, championship and career: what remained open, closed" | The game's help line is paraphrased ("right click for the lap times"); the game's text is "Right click to see lap times for driver" (to be quoted as the game writes it, after a check). | M3 | corrected, 3575c91 |
| 10 | 2982, 3062, 3253, 3273, 3287, 3305, 4935, 5267 | quoted log lines and values | Decimal commas inside backquotes (`one 17,1 two 95,9 us/call`, `here 30,0 ahead 43,1`, `state copies 30,5 (295 KiB) per frame`, `ctrl 3,07: plan 1,09`, `prof: draw 3,35 ms (cars 2,0)`, `+ 0,5`, `57,3`, `FOG = 0,25`): the port's log prints a decimal point; the quotations were retyped in the French style. Check each against a real log before correcting. | M3 | corrected, 3575c91 (checked against the console's journals of `mesures_vita` and the code's `%.1f`); `1240,2` (a pair of coordinates) and `pitlanepaths=(7,8)` (a file's two integers) are not decimals, kept |
| 11 | 3172, 3206 | "Simulation spread over several threads" | Contradiction on the Vita's default of `~Simulation Workers`: "Vita 1 (… 1 by default since the test on the console of 15 November 2026)" against "Cost on the Vita by default (`~Simulation Workers` 0): no thread created". The second paragraph predates the change of default. | M3 | corrected, 3575c91 |
| 12 | 4704 | "Player's car under the AI compared with the real game…", tests | "`prof ai` blocks identical (before 0.01 ms, after 0.02 ms per frame)": the figures differ, "identical" is wrong or means something else. | M4 | corrected, 3575c91 |
| 13 | 4052, 4099 | "Toggle AI Control in the garage…"; "AI: end of a session outside a race and last stint" | Line 4052 says the port holds its AIs in the garage after the end of a session outside a race ("the port, which holds them, already does"); line 4099 lists that holding as remaining ("guard not found in the exe"). | M4; corrected 21 November 2026: both say the port holds them by the exit light, the game's rule still not found (`spec_stands.md` §12) | already corrected on 21 November 2026 (see the row) |
| 14 | 6090 | "HUD and cockpit: work item 5, from the exe", **Checks** | Harness `wall` "at the reference … wall −251.4": the reference is −251.5. | M5 | left: right for its date; on 16 November 2026 the reference was `-221.35 (wall -251.4)`, `-251.5` came with the shift delay in double that night ("Player physics: end of work item 10"); §5 now gives the history (error 1) |
| 15 | 5754 | "Flags", **Rules read** | "Oval or road: `TrackType` of the GDB contains "Oval" or "Speedway" (`track_is_oval`)": stale, `track.c` takes the oval from the six exact values of `TrackType` (line 4993). | M5 | corrected, 3575c91 |
| 16 | 5667, 5710 | "Talent of the drivers"; "AI: ported blocks" | The table row gives "× (`AI Aggression` + 1) / 2"; line 5710 says the key does not exist and `AI Realism` replaces it. | M5 | corrected, 3575c91 |
| 17 | 5564 | "Digital displays" | "Place: `" %d/%d"` (today 1/1, no AI)": stale, the AIs have driven since 12 November 2026. | M5 | corrected, 3575c91 |
| 18 | 6057, 6077 | "Driving HUD"; "HUD and cockpit: work item 5, from the exe" | Line 6057: "The safety car (glyph 91, grey) is not there yet"; line 6077 lists the safety car `0x909090` glyph 91 among the Automap's colours. | M5 | corrected, 3575c91 |
| 19 | 6538 | "Phase 1: brakes and engine" | The French text wrote `phys_engine_start(immediat)`; the code's parameter is `immediate` (written so by the translation; check that the call meant is the code's). | M6 | corrected, 3575c91 |
| 20 | 7562 | "Dedicated AI physics" | "see "Pit strategy"" points at a bold paragraph of "AI: ported blocks" (line 5717), not at a heading: `tools/doc_refs.py` cannot follow it. Write it "see "AI: ported blocks", **Pit strategy**". | M6 | corrected, 3575c91 |
| 21 | 6348 to 6372 | "Menus before the track: profiles, career, cars, tracks" | Paths that began with `\r` or `\n` (`\rfvita_options.ini`, `\rfactor_20team.tga`, `\navtest`…) were turned into line breaks before the translation: the lines start with "fvita_options.ini", "factor_20team.tga", "avtest". Rebuild the paths from the original notes. | M6 | corrected, 3575c91 |
| 22 | 988 | "Garage and vehicle settings", NSC check | "(see "Incertain")" meant the section's own paragraph **Not ported or uncertain** (line 995, the rounding of "1.562 in"), and led to the heading of chapter 14 "Uncertain (check on the Vita…)". Rewritten by M7 as "see the paragraph **Not ported or uncertain**". | M7 | corrected by M7 itself (the paragraph is named), nothing left |
| 23 | 7747 | "Replay, kiosk, chat and learning: what remained", not ported | "("Shared opponent models")" names a section that does not exist (no such heading in any version of the manual). | M7 | corrected, 3575c91 |
| 24 | 7894, 7908, 7909, 7911 | §14, "Done and playable", "Not done / outside the near plan" | Stale table: "spotter without other cars" (AIs drive); "Bink videos: Ignored" (ported through FFmpeg, "Bink videos"); "LCD of an AI of another model: a single set of instruments" (one set per cockpit model since 16 November 2026, line 5634); "no omni, no shadows" (shadows ported on 16 November 2026, "Shadows (the game's rule)"). | M7 | corrected, 3575c91 |
| 25 | 7830 | "Replay (12 November 2026)", **Recording** | "the port makes its passes at the session's fixed step (60 Hz), not at every frame": superseded on 16 November 2026 (line 7688: recorder passes at every frame). | M7 | corrected, 3575c91 |
| 26 | 8103, 8159, 8168 | §15 and §17 | Instructions for the project's own assistants, now out of place in a public manual: "Report in French", "explain in French" (the repository works in English, `AGENTS.md`), and §17 addressed to "Grok". | M7 | corrected, 3575c91 |

## PC manual (rfpc `docs/PORTING_PC.md`)

Found by batch M8 (20 November 2026) while translating the PC manual (formerly `docs/PORTAGE_PC.md`). Line numbers
are those of `docs/PORTING_PC.md` after the translation (908 lines, the same as the French text).

| # | Line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| PC1 | 3 | the manual's header | "Last update: 15 November 2026 (…)": stale, the manual goes on to 18 November 2026 (§29, §30, §32). | M8 | corrected, rfpc d7ff1c7 |
| PC2 | 23 | §2, table of the folders | `tools/` lists only `simlog_diff.py`; `tools/smoke.py` (the smoke run, cited by `AGENTS.md`) is there too. | M8 | corrected, rfpc d7ff1c7 |
| PC3 | 333 | §7.6, test words of the window | "the checks of the commands of §6.9.6" (`xpad …`, `command NAME [V]`, `presets`, `presetload NAME`): those words are in §6.9.7; §6.9.6 is "Vibrations". | M8 | corrected, rfpc d7ff1c7 |
| PC4 | 807 | §28, table of the port's own options, `VideoAspect` | "The "not applicable" of §7.5 is stale": §7.5 (line 329) no longer says it ("not done (the videos exist since §18; state: §28)"); the remark itself is stale. | M8 | corrected, rfpc d7ff1c7 |
| PC5 | 269 | §6.9.6, vibrations | "with the preset (`FFB Device Type` 3)": the XInput preset was removed on 15 November 2026 (§6.9, §6.9.3, §16); the effects' addresses are those of any rumble-pad profile. | M8 | corrected, rfpc d7ff1c7 |

## Specifications (`docs/specs/`)

Found by batches S1 to S12b (21 November 2026). Line numbers are those of the English file, the same as the French
text, line for line. An error that concerns two specifications is listed under the first one named in its row.

### `spec_ai_physics`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S54 | `spec_ai_physics`, 125 | §2.5 heading | "(`sub_59E800`, at every tick)": §24 and §27 of the same spec call `sub_59E800` the AI's **one-second** update, and `spec_tick` (line 358) corrects §2.5 the same way (every second, with a step of 1 s); the heading was not updated. | S12a | corrected, dd09018 |

### `spec_aides`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S3 | `spec_aides`, 71 | §1.3, switches in the car | "Handled only when the player drives": `spec_commandes` (its list of corrections, point 5) reads that `sub_461870` runs during the whole session as soon as there is a local car, monitor included. | S1 | corrected, dd09018 |

### `spec_annexes_physique`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S1 | `spec_annexes_physique`, 174 and 180 | §2.12, failures of the AI | The preparation says the AI timers exist only for `Failure Rate` 1 or 2 ("3: no AI failure"), but the engine's partial failure gives "at most 60 s with `Failure Rate` 3": one of the two is wrong (or the cap belongs to another value). | S1 | corrected, dd09018 (no contradiction: the cap serves the engine timer that a hit sets, §2.8; note added) |

### `spec_cameras`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S2 | `spec_cameras`, 467 and 475 | §5.3 last bullet; §5.4 point 5 | "With the option at 0 … the needles stay in the model's pose": `spec_aiguilles` §1.3 corrects it (the face is never redrawn and shows the file's picture, without a needle); `spec_cameras` was not updated. | S1 | corrected, dd09018 |

### `spec_carriere`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S4 | `spec_carriere`, 37, 57, 212, 605, 652 | Vocabulary, §0 point 5, §2.4, §5, §6 step 4 | The field +14332 is still called C_L′, the "effective downforce coefficient"; §10 (line 772) corrects it to the maximum power-to-weight ratio, and `spec_championnat` §13 No. 9 agrees. The earlier lines and the porting plan were not updated. | S2 | corrected, dd09018 |

### `spec_circuits`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S5 | `spec_circuits`, 244 | §2.2, behaviour | "The update (every `Sky Update Frames` frames, PLR)": `spec_ciel` §1.1 and §3.1 and `spec_meteo` §2 (line 46) and §5.6 say the sun, colours and fog are recomputed at each frame and `Sky Update Frames` paces only the fixed shadows. | S2 | corrected, dd09018 |
| S6 | `spec_circuits`, 1043 | heading "12.5 Measurements of the port" | A §12 sub-section placed after §13 (between §13.4 and the end): the numbering is right, the place is not. | S2 | corrected, dd09018 |

### `spec_collisions_joueur`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S7 | `spec_collisions_joueur`, 421 | §17.4 | "`spec_pneu_joueur` §547" is a line number, not a section (no §547; the rule "C.y + 0.1 m" is at line 549 of `spec_pneu_joueur`, in French for now). | S2 | corrected, dd09018 |
| S8 | `spec_collisions_joueur`, 623 | §25, introduction | "Replaces §22 for the order of the cuts": §22 is "Corrections to the existing notes"; the order of the cuts is in §5 ("the last cut tested") and §23 No. 4. | S2 | corrected, dd09018 |

### `spec_commandes`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S9 | `spec_commandes`, 562, 663 and 717 | §18 point 8, §20.5, §20.8 | The sentence quoted from the manual's "Menus: commands" ("stay in the list, without a default key; a key given to them is kept in the file, without effect") and the list "Without a default key" of the manual's §13 no longer exist: the manual's section is now "Menus: commands, presets, garage, replay (…)" and lists the 133 commands with the aids, §13 has no such list. | S3 | corrected, dd09018 (lines 562 and 717; line 663 left: there §13 is rightly the table of the Vita's bindings) |

### `spec_contact`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S10 | `spec_contact`, 159 and 538 | §3.2, §14 point 3 | "S = p_A + 0.025 · v_B": `spec_collisions_joueur` §22 (line 588) corrects it (S is the CG of A stored at the previous pass + 0.025·v_B, a swept test); `spec_contact` was not updated, and its own §16.3 does not say it either. | S3 | corrected, dd09018 |
| S11 | `spec_contact`, 62 and 556 | §1.3, §15 | The "global mode" `byte_9D4B59`, "not identified" (§15: "tied to the playback of the recordings (replay?)"), is the private qualifying (`PrivateQualifying`), as `spec_safetycar` §3.4 and §3.7 say (French for now); `spec_contact` §16.12 and §17 do not take it up. | S3 | corrected, dd09018 |
| S12 | `spec_contact`, 82 | §1.4 | "With at most 13 cars, a brute double loop is enough on the Vita": stale, the field goes up to 104 cars (`GAME_FIELD_MAX`, `AGENTS.md`) and the Vita's limit is the port choice `~Max Opponents`. | S3 | corrected, dd09018 |

### `spec_controle_ia`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S53 | `spec_controle_ia`, 137, 369, 564 to 566, 603 | §3.1 point 1.2, §7 uncertainty 2, §10.2, §10.8 | +0x31E0 called "launch revs" (drawn by LaunchRPMLogic): §15 (20 November 2026) says that +0x31E0 and the full model's +0x291C are the **starter's timer**, and that §10.2 is corrected there; the earlier paragraphs carry no mark. | S12a | corrected, dd09018 |

### `spec_drapeaux`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S13 | `spec_drapeaux`, 92 and 118 | §3.3; §3.4 point 4 | Line 92 gives the steward's threshold as min(0.21·V_wp, V_wp − 60): `spec_commissaire` §1.2 (line 19) corrects it to the max. Line 118 "In single file, everyone is in 22": `spec_safetycar` §3.7 says it is wrong (the single file is the table +0x348, state 21, line 9). Neither correction was carried into `spec_drapeaux`. | S3 | corrected, dd09018 |
| S14 | `spec_drapeaux`, 254, 255 and 258 | §7, uncertainties "t*", "temporary request at 1.5·Vf", "AI step" | Resolved elsewhere without an update here: `spec_tick` §4.3 (t* = t + 2 s at the queue's line; the request is a full-width mark of the current waypoint for 0.5 s) and `spec_formation` (the AI's step is 40 Hz, dt = 0.025 s). | S3 | corrected, dd09018 |

### `spec_effets`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S15 | `spec_effets`, 462 | §14.1, last bullet (DISPLAY presets) | "**Ultra → 3**": `spec_affichage_restes` §3.1 and §7 correct it (Ultra sets `Special FX` to 4: the register is set at the start of the function for all the presets, only High replaces it); `spec_effets` was not updated (`rfvita` `settings.c` had followed the 3). | S4 | corrected, dd09018 |
| S17 | `spec_effets`, 21, 562, 589 to 610 | §0 point 9, §17 point 15, §19.1 and §19.2 | The port's state of 14 November 2026 ("none of this exists apart from the rain, sprays and wet band; `BACKFIRE` is hidden"; "The port takes 3,000 without the key"; the journal text `autres … (non portees)`) is stale: the effects are ported (`vfx.c`, `particles.c`, manual "Special effects: backfires, skid marks, smoke, dust, sparks, wall marks, rubber (14 November 2026, `spec_effets.md` §1–§16, plan of §19)"), `spec_effets_restants` §8 gives FLT_MAX for a missing `WallSkidThresh`, and `particles.c` no longer writes that line. §19.1 is dated; §0 point 9 is not. | S4 | corrected, dd09018 |

### `spec_effets_restants`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S16 | `spec_effets_restants`, 287 to 291 | §8, DISPLAY preset Auto | "a and b two levels of the machine (`dword_AAD7AC`, `dword_AAD7B0`). **No writer** in the binary: they are −1 … all at their minimum": `spec_affichage_restes` §3.2 reads the same two words as `ObjDetail` and `TexDetail` of `Config.ini` (defaults 1 and 1), which gives High then `Texture Detail` 1, `Track Detail` 1, `Player Detail` 1, `Opponent Detail` and `Pitcrew Detail` 0; `spec_effets_restants` was not updated. | S4 | corrected, dd09018 |

### `spec_erreurs`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S55 | `spec_erreurs`, 12, 140, 213 | §0 (widths), §3.5 (targets of the modes 0 and 1), §3.7 (exit at 5 m) | The drivable widths `D₋`, `D₊` are said to come from `wp_dwidth`: `spec_steer` §6 No. 9 ("Correction for `spec_erreurs.md`") says the recovery target and the band `R` use the "far" widths of `wp_width` (3rd and 4th values), not `wp_dwidth`; `spec_erreurs` carries no mark (its §8 takes up the on-track flag only). | S12a | corrected, dd09018 |

### `spec_garage`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S56 | `spec_garage`, 343 to 352 | §9.6, §9.5 | §9.6 comes before §9.5 in the file (9.4, 9.6, 9.5); §9.6 also refers to "(lane: §9.5)". Order only, the numbers are cited as they are. | S12a | corrected, dd09018 |

### `spec_garage_moniteur`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S18 | `spec_garage_moniteur`, 34 and 600 to 679 | §0 point 9, §9 (differences of the port) | The port's state of 12 November 2026 ("displays "N/A" for missing ranges … has neither `.svm` files, nor stock car rules …") is stale: the garage was ported on 13 November 2026 (manual "Garage and vehicle settings (13 November 2026, `spec_garage_moniteur.md` §1 to §8, §10, §11; …)", `spec_menus_seance_options` "already ported (`garage.c`)"); only the Assign row of §9.5 was updated. | S5 | corrected, dd09018 |
| S19 | `spec_garage_moniteur`, 831 | §12 point 3 | "Format of the `.gal` not read": §6.7 (16 November 2026) reads it; the uncertainty was not closed. | S5 | corrected, dd09018 |

### `spec_hdvkeys`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S20 | `spec_hdvkeys`, 30, 36, 167 and 307 | Summary table; "State in the port" of AIWear and of AI Realism | "missing (no wear)" and "the port reads a key `AI Aggression` that does not exist": stale, the AI's wear is ported (manual "AI: wear, damage, multi-line AIW, physical safety car (12 November 2026, afternoon)") and the port reads `AI Realism` (manual line 5822). | S5 | corrected, dd09018 |

### `spec_integrateur`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S21 | `spec_integrateur`, 29 to 38 and 313 to 334 | §0 point 6, §6 (in the port) | The port described (semi-implicit Euler, 6 fixed passes, implicit wheel rotation, locks in Δω/h) is that of the morning of 12 November 2026: phase 2 ported the midpoint and the locks the same day (manual "Phase 2: integrator (12 November 2026, `spec_integrateur.md` §2–§7; …)"), and §10 of the same spec speaks of the port's trials. | S5 | corrected, dd09018 |

### `spec_interface_restante`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S22 | `spec_interface_restante`, 234 and 558 | §2.5, remaining uncertainty 1 | "The studio seems inaccessible with the game's files (B on the entry)": `spec_replay` (line 397) establishes the entry (`sub_4D8880` is the picture method of `APP_BUTTON_PLAYREPLAY`) and the port has the studio (`studio.c`); `spec_interface_restante` was not updated. | S5 | corrected, dd09018 |

### `spec_lcd_tableau`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S23 | `spec_lcd_tableau`, 39 and 494 to 520 | §0 point 5, §8 (state of the port) | "In the port, `cockpit.c` draws only a partial version of page 0": stale, the LCD was ported on 13 November 2026 (manual "LCD display of the dashboard (13 November 2026, `spec_lcd_tableau.md`; `spec_hud.md` §6–§8; `spec_aiguilles.md` §4)"), and §11, §12 of the same spec speak of the port's LCD. | S6 | corrected, dd09018 |
| S24 | `spec_lcd_tableau`, 625 and 652 | headings "11. Binary landmarks" and "11. Work item 5" | Two sections numbered 11; the second (and "12. What remained of work item 5") should follow the numbering (12, 13). Kept as it is: the code and the manual cite `spec_lcd_tableau` §11 and §12 for work item 5. | S6 | corrected, dd09018 |

### `spec_menus_avant_piste`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S28 | `spec_menus_avant_piste`, 35 to 68, and the "Port" / "State" columns | §0, §1 to §7 | The port's states ("missing", "wrong", the `.cch` paths relative to `GameData/Vehicles`…) are those of 13 November 2026 before the porting: the manual's "Menus: navigation" and "Menus before the track: profiles, career, cars, tracks (13 November 2026, `spec_menus_avant_piste.md` §2 to §6, §8.4 to §8.12)" ported them the same day (the `.cch` paths: manual line 364). | S6 | corrected, f0c1bf6 |

### `spec_menus_seance_options`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S29 | `spec_menus_seance_options`, 13 to 27, and the "Port" / "State" columns | §0, §2 to §9 | Same as S28: states of 13 November 2026 in the evening, before the manual's "Menus: commands, presets, garage, replay" and "Menus: session, results and leaving the car" (13 November 2026, `spec_menus_seance_options.md` §2.6–§2.9, §3, §4 to §7…); only the Assign row of §4.2 was updated (16 November 2026). | S6 | corrected, f0c1bf6 |

### `spec_meteo`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S25 | `spec_meteo`, 47 and 64 | §0 points 3 and 9 | Point 3 "The port has neither σ nor the PLR option" is stale (manual "Weather outside the physics (13 November 2026, `spec_meteo.md` §2 to §8, §9, §12; …)", the single clock with σ); point 9 still names the mode 4 file `<GDB path>weather.txt`, which §12 uncertainty 10 corrects to `UserData\Log\weather.txt` (the correction was carried only into §8.2 by reference). | S6 | corrected, f0c1bf6 |
| S26 | `spec_meteo`, 700 | §12 uncertainty 2 | "+0x3178 is the engine rpm (corrected on 16 November 2026, §4.5 above)": the correction is in §6.4 (AI headlights, line 492); §4.5 is the rain light. `spec_phares` §5.4 (line 184, French for now) also corrects §4.5 on the "forced" flag, which `spec_meteo` §4.5 still says is never set. | S6 | corrected, f0c1bf6 |

### `spec_modeles_voiture`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S27 | `spec_modeles_voiture`, 22 to 34 and 932 to 978 | §1 points 1 to 3, §7 (mosaic of the stock cars) | The diagnosis and the "Port" paragraphs (§2.2, §3.4, §3.5, §5.1 to §5.3, §6.6) describe the port of 12 November 2026: the loading of the car models and the DXT3 fix were ported on 13 November 2026 (manual "Loading the car models (13 November 2026, `spec_modeles_voiture.md` §3–§7, §9 steps 1 to 4 and 6, §9.5 read only)" and its item on the NSC mosaic). | S6 | corrected, f0c1bf6 |

### `spec_multicorps`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S30 | `spec_multicorps`, 36 and 483 to 528 | §0 point 9, §13 (the port today) | "Differences of the current port" and §13.1 describe the vertical model of `physics.c` of 12 November 2026: phase 3 ported the multibody the next day (manual "Phase 3: multibody (13 November 2026, `spec_multicorps.md` §2–§10, §14, §15; `spec_placement.md` §3.4, §3.5)"), and §19 to §21 of the same spec speak of the port's multibody. §13.1 is dated; §0 point 9 is not. | S7 | corrected, f0c1bf6 |

### `spec_nombre_adversaires`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S31 | `spec_nombre_adversaires`, 363 | heading "8. Group names of more than 31 characters" | The sections go from §6 to §8: there is no §7. Kept as it is (the code and the docs may cite §8). | S7 | corrected, f0c1bf6 |

### `spec_ombres`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S32 | `spec_ombres`, 165 | §5, consequence | "a track of 82 fixed shadows (Brianza_JR) takes 11 frames": §9 (line 265) recounted Brianza_JR on 16 November 2026 ("the first version of this paragraph gave 82 / 50 / 394 … it was wrong"): 71 fixed projectors (36 `ShadowCaster` and 35 `ShadowObject`) and 32 moving ones; the figure of §5 was not updated. | S7 | corrected, f0c1bf6 |

### `spec_pc_entrees`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S37 | `spec_pc_entrees`, 10, 24 and 309 | Neighbouring notes; §0 point 6; §5.5 | The rack force (car+0x1E94) is cited as `spec_multicorps.md` §9.2: §9.2 is "Rack"; the force is in §9.3 ("Force feedback", "Rack force = signed λ of `fl_steering` − signed λ of `fr_steering`"). | S8 | corrected, f0c1bf6 |

### `spec_pc_video`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S38 | `spec_pc_video`, 58 to 59 and 570 | §0 point 11; §7.2, row "Videos" | Probably stale: "the PC refers the mouse to the whole window" (the menu mouse on the interface area was ported on 15 November 2026, manual "Menu mouse (PC) and touch screen (Vita)", `spec_pc_video` §9.8) and "as soon as a Bink decoder exists; until then, like the Vita: nothing" (the Bink videos were ported through FFmpeg, manual "Bink videos"). Check against the code before correcting. | S8 | corrected, f0c1bf6 |

### `spec_peloton`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S58 | `spec_peloton`, 60, 449 to 450, 485 and 489 | §2.2 ("Top speed `Vt` (`0x5874`)"), §4.9 ("profile ≤ 0.9·Vt"), §4.10 (φ) | 0x5874 is V_min, the speed of the slowest corner of the track, not the top speed: `spec_speed` §3.2 and its uncertainty 5 ("`spec_peloton.md` calls this field "Vt" wrongly"), and `spec_peloton2` §1.6 writes the same formulas with V_min; `spec_peloton` carries no mark. | S12b | corrected, f0c1bf6 |
| S62 | `spec_peloton`, 673 to 721; `spec_peloton2`, 350 to 382 | `spec_peloton` §6, `spec_peloton2` §3 (comparisons with `game/ai.c`) | Probably stale: line numbers of an `ai.c` of 2,239 and about 4,600 lines, functions renamed or ported since (the pack, `keep_gap`, `traffic_step`, the free-distance table); the manual describes the pack as ported (line 6043: multi-line AIW, `spec_peloton.md` 4.5, 4.10, 4.12). Check against the code before correcting. | S12b | corrected, f0c1bf6 (marked as history with a short state of today read in the code; the verdicts were not checked again row by row) |

### `spec_perf`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S33 | `spec_perf`, 15 to 22, 148 to 165, 241 to 248, 374 to 387 | §0 point 5, §1.9, §2.7, §3.9 (the port) | The port described (mirror redrawn one frame in three, `Rearview Cull` not applied, field of 64°, player physics at 600 Hz, the "pace" reduction) is that of 12 November 2026: the manual says the mirror is now redrawn at every frame with `Rearview Cull` and a field of ≈ 126° (lines 5717 and 8203), and `spec_pc_entrees` §16.5 has the port's steps of 1/60 s made of six passes of 1/360 s. The "In the port" paragraphs were not updated. | S8 | corrected, f0c1bf6 |
| S34 | `spec_perf`, 81 and 186 | §1.4 last bullet; §2.1 point 7 | Wrong section numbers: the static shadows are "(§3.7)" (§3.7 is `Special FX`; the shadows are §3.6), and the update of `Auto Detail Framerate` is "(§2.6)" (§2.6 is "What does not exist"; the factor is §2.5). | S8 | corrected, f0c1bf6 |
| S35 | `spec_perf`, 416 | heading "3.8 bis `Pitcrew Detail`" | A §3 sub-section placed after §5 (between §5 and §6): the numbering is right, the place is not. Kept as it is. | S8 | corrected, f0c1bf6 |
| S36 | `spec_perf`, 315 to 318 and 342; `spec_pc_video`, 57 and 532 | `spec_perf` §3.5 (sizes of the shadow caches), §3.6 (`Sky Update Frames`); `spec_pc_video` §0 point 10, §6.3 | Corrected elsewhere without an update here: `spec_ombres` §2.3 corrects the cache sizes of §3.5; `spec_pc_video` §9.5 says that the sky, colours, fog and light follow the frame and that `Sky Update Frames` only triggers the recomputation of the static shadows, while `spec_perf` §3.6 and `spec_pc_video` §0 point 10 and §6.3 still say "the sky and the lighting are recomputed every N frames" (§9.5 names its own correction, the earlier lines were left). | S8 | corrected, f0c1bf6 |

### `spec_petits_systemes`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S52 | `spec_petits_systemes`, 49 | §2 point 2 | "`spec_stands` §2.4: "never comes in by plan"": `spec_stands` has no §2.4 (§2 has 2.1 to 2.3, the inputs); the words and the test day's plan (`N = 0`, `s₀ = 999 999`) are in §3.2 (line 142). | S11 | corrected, f0c1bf6 |

### `spec_phares`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S40 | `spec_phares`, 283 to 288 | §12 (differences of the port found on 16 November 2026) | Probably stale: the lateral test of the steward (`dark_tick` now takes the lateral gap and the road widths), the automatic switching on by the absence of `HLIGHTDS` and `HLIGHTPS`, and the forced rain light of the AIs by `SpeedLimiter` are in `race.c` today; the paragraph still says "To add". Check the last point (headlights of an AI whose driver got out) against the code before correcting. | S9 | corrected, f0c1bf6 |

### `spec_placement`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S39 | `spec_placement`, 20 to 21 and 201 to 251 | §0 point 4, §4 (comparison with the port), §5 (advised correction) | The port described (`phys_place` putting the origin of the model on the AIW location, the probe at the AIW point, the `home` conventions of `ai.c`) is that before phase 3: the manual's "Phase 3: multibody (13 November 2026, `spec_multicorps.md` §2–§10, §14, §15; `spec_placement.md` §3.4, §3.5)" ported the placement, and §7 of the same spec says the port places the player's car through `phys_place_aiw` (the AIs too, with their front `front_z`). Not dated in the text. | S9 | corrected, f0c1bf6 |

### `spec_replacements`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S43 | `spec_replacements`, 204, 236, 254 to 258 | §8.1, §8.2, §8.3 ("Current port") | Probably stale: the line numbers (`race.c:1834–1876`, `ai.c:8305`, `ai.c:6338–6349`) no longer match, and the code now does what these paragraphs list as differences: `race.c` `player_removal` sets the interface state 2 and goes back to the monitor (comment of 8.2), `ai.c` excludes the safety car from both `crash_recovery` and `bot_removal`, and a finished AI's driver leaves the car after 15 s. Check against the code before correcting. | S10 | corrected, f0c1bf6 |

### `spec_replay`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S42 | `spec_replay`, 41, 327 to 336 | §1.1 (player `xfg`); "What already exists in the port" | The port described ("No recorder, no reader, no `.Vcr` file", the `settings.c` labels, `APP_PICTURE_REPLAYDISPLAY` showing the race live) is that of 12 November 2026: the recorder, the reader and the studio were ported on 16 November 2026 (manual "Replay Studio and the game's files (the game's rule)", §15 of the same spec), and the manual's sentence it quotes ("Replay: page open, no recorder") no longer exists. Line 555 also quotes "the previous §15" ("the playback never writes the time"), words that §15 (a pointer to the manual) does not contain. | S10 | corrected, a9ecbe5 (line 41 left: the game's rule with the profile's values, still `Record Replays` 0 and `Record Hotlaps` 0) |

### `spec_retros_cockpit`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S41 | `spec_retros_cockpit`, 284 | §7, `OrientationOffset` | "The doubt of `spec_cameras.md` §6 ("not compared with the PC game") is resolved": `spec_cameras` §6 has no such words; its doubt on the direction of the angles is uncertainty 3 ("the visual direction depends on the angle convention. Medium confidence"), and §6 itself is the check of the convention on the AIW. | S10 | corrected, a9ecbe5 |

### `spec_safetycar`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S64 | `spec_safetycar`, 482 | §3.8 point 5 ("Current port") | Probably stale: "`ai.c:8304` (`crash_recovery` is applied to it: gap)"; S43 (`spec_replacements` §8) found that `ai.c` now excludes the safety car from both `crash_recovery` and `bot_removal`, and the line numbers no longer match. Check against the code before correcting. | S12b | corrected, f0c1bf6 |

### `spec_seances`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S57 | `spec_seances`, 211 | §9, arrival with a penalty not served | "(ETAT « À la ligne »)", translated "(STATE "At the line")": no section or state of that name in `spec_seances`; probably `spec_penalites` §6 "At the line, in a race" (`sub_46A5C0`). Write the reference as a section number. | S12b | corrected, a9ecbe5 |
| S63 | `spec_seances`, 13 to 22 and 261 to 290 | §0 ("The port …" of each point), §11 (game / port / gap) | Superseded without a mark: §14 of the same spec says that points 1 to 10 and 12 of §12 were ported on 16 November 2026 (e.g. `apps.c` leaves the player alone on a private test day, `ai.c` gives the timed chequered flag), but §0 and §11 still list these gaps. | S12b | corrected, a9ecbe5 |

### `spec_shaders`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S44 | `spec_shaders`, 42 to 45 and 524 to 568 | §0 point 8, §7 (the port today) | The port described (one texture per material, fixed lighting of vitaGL, bit 0x800 taken for an alpha test, no cube, no bump) is that of 12 November 2026: the manual's "Shaders and render states (13 November 2026, `spec_shaders.md` §1–§6, §9; steps 1 to 4 of §10, step 5 in part)" ported it the next day, and §13 of the same spec speaks of the port's registers. §7 is dated in its heading; §0 point 8 is not. | S11 | corrected, a9ecbe5 |
| S45 | `spec_shaders`, 392 and 843 to 844 | §5.6 (rate), §13.3 | "`Sky Update Frames` (150) frames between two updates of the sky and of the light" and "the update of the sky every `Sky Update Frames` frames": `spec_ciel` §1.1 and §3.1, `spec_meteo` §2 and `spec_pc_video` §9.5 say the sky, the colours and the light follow the frame and `Sky Update Frames` paces only the fixed shadows (as S5 and S36). Check what sets the bits 0xF00 of the light before correcting §13.3. | S11 | corrected, a9ecbe5 (§13.3 read again in the executable, copy `p2_6`: `sub_5EE4D0` sets 0x400 at each call, `sub_5EE5C0` sets 0x200; who clears 0x400 not read, marked M) |

### `spec_shaders_restes`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S46 | `spec_shaders_restes`, 117 | §3 point 9 | "recomputed here on all the installed GMTs (§4.7)": the frequencies are in §4.8 ("What is drawn"); §4.7 is "Pixel constants `c4`". | S11 | corrected, a9ecbe5 |

### `spec_son`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S51 | `spec_son`, 358 to 368 | §12, "Not ported, with the reason" | Superseded without a mark: §14 ports the spotter's engine (§10), §15.3 relays the AIs' body scraping, §17 ports the wind through the wake, the horn and traction control of type 0 and the AI's starter. §12 is dated (16 November 2026), its list is not. | S11 | corrected, a9ecbe5 |

### `spec_speed`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S59 | `spec_speed`, 273 to 317 | §4 (comparison with the port), §5 (order of implementation) | Probably stale: the port described (`ai_update` at 1/60 s, `phys_pace` with the player's curve, `seg_factor` on the length, `bind_ahead` of 48 points, no B_max…) is that of the time of the reading; `ai.c` now runs the controller at a fixed 1/40 s (`AI_TICK` 0.025) with the walk's factor on the margin, and §7.3 and §8.5 of the same spec describe later ports. Check each row against the code before correcting. | S12b | corrected, a9ecbe5 (marked as history with a short state of today read in the code; the verdicts were not checked again row by row) |

### `spec_stands`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S47 | `spec_stands`, 16 | §0, vocabulary, stop state | Stop state 2 = "arrival at the stall": §8.1 (line 385) and §11.1 give 2 = in the lane towards the stall (set at the request's entry into the lane), the arrival at the stall being the change 2 → 3, as §1 point 5 of the same spec writes. | S11 | corrected, a9ecbe5 |
| S48 | `spec_stands`, 313 to 337 | §5 (comparison with `game/ai.c`) | Probably stale: the line numbers (`l. 616–618`, `l. 1099`…) and the verdicts ("Missing" for the starting fuel, the tyres, the damage, the yellow, the practice outings) are those before the porting: the manual has the AI's fuel strategy aligned with `spec_stands.md` (line 6085), the 5 s checks (line 3578) and the end of a session outside a race (§10.7 of the same spec). Check against the code before correcting. | S11 | corrected, a9ecbe5 (marked as history with a short state of today read in the code; the verdicts were not checked again row by row) |

### `spec_tick`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S60 | `spec_tick`, 11 to 15 and 370 to 404 | §0 points 1 to 3 and 5, §5 (comparison with `game/ai.c`) | Probably stale, as S59: "The port calls `ai_update` at **60 Hz**", the line numbers of an `ai.c` of 3,506 lines and the five states `ST_*`; `ai.c` now has the 40 Hz tick (`AI_TICK`, `g_tick_acc`). Check against the code before correcting. | S12b | corrected, a9ecbe5 (marked as history with a short state of today read in the code; the verdicts were not checked again row by row) |
| S61 | `spec_tick`, 5 and the tables of §1 | Neighbouring notes; column "Coverage" | `spec_steer.md` and `spec_speed.md` are said to be "being written in parallel" and cited "(in progress)": both are written (and translated). | S12b | corrected, a9ecbe5 |

### `spec_transmission_joueur`

| # | Spec, line | Where | What is wrong | Found by | Status |
|---|---|---|---|---|---|
| S49 | `spec_transmission_joueur`, 60 to 66 and 471 to 492 | §0 point 7, §6 (what the port does today) | The port described (clutch ramp of 0.5 s, efficiency 0.95, AI differential, shift logic at 60 Hz) is that before phase 1, ported the same day (manual "Phase 1: transmission (12 November 2026, `spec_transmission_joueur.md` §2–§5, §7.1–§7.4; inventory §4.16)"); §8 also gives "Port" values of that time. Not dated in the text. | S11 | corrected, a9ecbe5 |
| S50 | `spec_transmission_joueur`, 211 | §2.3, oval | The list of the `TrackType` values that make an oval lacks "superspeedway"; §11 (line 801) gives the six values, as `spec_son` §10.7 and `spec_circuits` do; §2.3 was not updated. | S11 | corrected, a9ecbe5 |
