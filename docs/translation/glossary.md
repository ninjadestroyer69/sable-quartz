# Translation glossary (French → English)

The words of the manual (`docs/PORTING.md`), the PC manual and the specifications, and how every batch of the
translation writes them, so that one French term keeps one English term. The game's own terms stay as the game writes
them (file keys, option names, commands, messages); identifiers, file names, test words and log lines quoted between
backquotes do not change. Add a row when a batch meets a new recurring term.

The translation was completed on 21 November 2026 (the manual, the PC manual, the log lines and the 77
specifications): the repository is written in English, and this table stays the reference for its words when a
section is added or corrected. The French column also serves older branches that still carry French text.

## Writing rules

- Dates: `14 novembre 2026` → `14 November 2026`; `12 novembre, soir` → `12 November, evening`; `nuit` → `night`.
- Numbers: decimal point (`0,5` → `0.5`), thousands with a comma (`2 584` → `2,584`, `14 897 N·s` → `14,897 N·s`);
  numbers between backquotes stay as they are. Ordinals: `2ᵉ` → `2nd`, `1re` → `1st`, `2ᵉ partie` → `part 2`.
- Units: `Mo` / `Go` → `MB` / `GB`; `Mio` / `Kio` → `MiB` / `KiB`; `octet` → `byte`; `tr/min` → `rpm`; the others as
  they are (`km/h`, `N·s`, `kN·s`, `°C`, `kPa`, `ms`, `µs`).
- Spelling: British, as `AGENTS.md` and `docs/ROADMAP.md` (`behaviour`, `colour`, `tyre`, `kerb`, `licence`,
  `analogue`, `initialisation`).
- (During the translation.) References to a heading not yet translated kept its French title, between straight double quotes in English text:
  `voir « Phase 3 : multicorps »` → `see "Phase 3 : multicorps"`. `tools/doc_refs.py --rename` rewrote them when that
  heading was translated.
- Quotation marks: `« … »` → `"…"`.

## Terms

| French | English | Note |
|---|---|---|
| règle du jeu | the game's rule | in titles: `(règle du jeu)` → `(the game's rule)` |
| choix du port | port choice; the port's choices | a line of `port.h` |
| comme le jeu | like the game | |
| harnais (physique) | (physics) harness | `tools/simtest` |
| palpeur | feeler | collision probes of the car (`Feeler…` keys) |
| vitrine, showroom | showroom | |
| stalle | stall | a car's place in the pit lane |
| voie des stands | pit lane | |
| stands | pits | `le menu des stands` → `the pit menu` |
| box (des stands) | pit box | |
| multicorps | multibody | |
| pas (de la simulation) | step | `pas de 1/360 s` → `step of 1/360 s` |
| passe (à 40 Hz) | pass | |
| image | frame (rendering); picture (a file, an image) | |
| séance | session | |
| manuel | manual | |
| relevé (de télémétrie, du vrai jeu) | recording | `rfvita_telem_024.csv` |
| mot d'essai | test word | words of `autotest.txt` |
| essai | test (a run); practice (a session of the game) | |
| journal | journal | `log.txt`; a log line stays `line` |
| ligne `prof …` | `prof …` line | |
| couche plateforme | platform layer | `plat.h` |
| mise en œuvre | implementation | |
| interface de rendu | rendering interface | `gfx.h` |
| programme de base | base program | the old fixed pipeline |
| étage (d'un matériau) | stage | |
| carte (texture) | map | `carte cubique` → `cube map` |
| relief (bump) | bump | |
| reflet | reflection | |
| cible (de rendu) | (render) target | |
| cadran | dial | |
| afficheur | display | |
| rétro, rétroviseur | mirror | the game's key stays `Rearview` |
| fil (d'exécution) | thread | `fil de travail` → `worker thread` |
| ouvrier | worker | |
| cœur | core | |
| tas | heap | |
| espace des gros blocs | large-block space | |
| plancher | floor | |
| plafond, plafonner | cap, to cap | |
| budget de la mémoire graphique | GPU memory budget | |
| lot (de la piste, de travail) | batch | |
| morceau | chunk; piece | |
| tirage | draw | random draws |
| générateur du jeu | the game's random generator | `gamerand.h` |
| graine | seed | |
| contrôleur (fichier) | controller file | |
| manette | pad | |
| commande | command; control | the game's 133 commands |
| retour de force | force feedback | |
| volant | steering; steering wheel | |
| patinage | wheelspin | |
| passage (de rapport) | shift | |
| boîte | gearbox | |
| embrayage | clutch | |
| caisse | body | |
| cap (de la voiture) | heading | |
| choc | hit | |
| crevaison | puncture; burst (a tyre bursts) | |
| voile (d'une roue) | buckle | |
| butée (du joueur ; de l'IA, par essieu) | bump stop | |
| barre (antiroulis) | anti-roll bar | |
| carrossage | camber | |
| pincement | toe | |
| traînée | drag | |
| appui | downforce; press (of a button) | |
| ligne sèche | dry line | AIW |
| latitude (d'une ligne) | latitude | AIW |
| vibreur | kerb | |
| trace (au sol) | skid mark | |
| retour de flamme | backfire | |
| fumée | smoke | |
| étincelle | spark | |
| livrée | livery | |
| adversaire | opponent | |
| IA | AI | |
| moniteur | monitor | the game's garage screen |
| clé (d'un fichier) | key | |
| dossier propre | own folder | `plat_own_root` |
| racine (du jeu) | (the game's) root | |
| fidélité | faithfulness | |
| non vérifié | not checked | keep every reservation |
| incertain, ajusté | uncertain, adjusted | |
| repère | landmark | `sub_…` as a landmark |
| écart | gap; difference | |
| à l'octet, au bit | to the byte, to the bit | `identiques à l'octet` → `identical to the byte` |
| sous-module | submodule | |
| étape (A1, B, D2…) | step | the PC version's steps |
| chantier | work item (chantier N) | `chantier 9` → `work item 9`, as in the heading "Cost of the simulation (work item 9)" |
| pièce (d'une voiture, `SpinPart`) | piece; part | `part` where pieces of 384 indices are near |
| morceau (de 384 indices, de piste) | piece; chunk (a track buffer, `pack_chunks`) | |
| face (d'un cadran, d'un afficheur) | face | the cockpit's `Face` |
| seau (d'ordre de dessin) | bucket | |
| réserve (de particules, de vitaGL) | pool | |
| retenue (du budget) | reserve | |
| garde-fou | safeguard | |
| remontée (de niveau des textures) | raising | |
| échange (d'images) | swap | |
| essai (forme du solveur, A/B) | trial | |
| plateau (d'adversaires) | field | `le plateau RAID` → `the RAID field` |
| restes ; ce qui reste ouvert | what remains; what remains open | the `**Restes.**` paragraphs → `**What remains.**` |
| à regarder sur la console | to look at on the console | |
| fil des pas | the steps' thread | step E |
| contrôleur (d'une IA) | controller | not the controller file |
| marche de freinage | braking walk | `plan_speed`, `walk_v` |
| passe (de collision, d'une IA) | pass | `passes faites d'avance` → `passes done ahead` |
| capture (d'écran) ; capture (d'une liaison) | screenshot; capture | |
| croix (directionnelle) ; Croix (bouton) | d-pad; Cross | the Vita's buttons keep their names (Cross, Circle, Triangle, Square) |
| case (de la grille) ; case (de saisie) | cell; entry box | |
| stand ; garage | pit; garage | `garage 0 du stand 0` → `garage 0 of pit 0` |
| abandon, abandonner | retirement, to retire | |
| appui ; relâche | press; release | the game's mouse |
| survol | hover | |
| poignée, glissière (d'un ascenseur) | thumb, track (of a scroll bar) | |
| fondu | fade | |
| vidéo (Bink) ; fond animé | video; animated background | |
| préréglage | preset | the game's `PRESETS` list |
| retenue (à la sortie des stands) | hold | the port's former hold at the closed pit exit |
| talon (d'une branche de l'AIW) | stub | a point whose next point is itself |
| loi de file | following law | the AI behind another car |
| file (du jaune, de voitures) | queue | `la file du jaune` → `the yellow queue` |
| commissaire | steward | as the code (`steward_reset`) |
| réalisateur | director | the TV director (`camera.c`) |
| panne tirée | drawn failure | |
| état mécanique | mechanical state | |
| pose saine | sound pose | `CrashRecovery` |
| pièce détachée, arrachée | detached part, torn-off part | |
| relais (d'une IA) | stint | |
| sortie (d'essais) ; sortie (des stands) | outing; exit | |
| bretelle (des stands) | slip road | |
| frôlement ; accrochage par l'arrière | brush; rear hit | |
| maintien d'écart | gap keeping | the pack's 2 m rule |
| peloton (loi) | pack | `spec_peloton` |
| apprentissage (de l'IA) | learning | `Autocalibrate AI Mode` |
| discussion | chat | |
| mode kiosque | kiosk mode | `[AUTOLAUNCH]` |
| bascule (Toggle AI Control) | switch | |
| neutralisation | caution | |
| damier | chequered flag | |
| moyeu ; point de roue | hub; wheel point | the AI's wheel model |
| fond de caisse | undertray | |
| relief (du matériau) | relief | `BumpAmp` |
| vérins | jacks | |
| aile ; aileron | fender; wing | the AI's aerodynamics |
| glisse (de la caisse) | slide | `dérive (de la caisse)` is `drift` (Stability Control's β) |
| épingle | hairpin | |
| rupteur | rev limiter | |
| ajustement des lignes | adjustment of the lines | `Auto Line Smooth` |
| construction (de profil) | build | |
| point visé ; créneau (de visée) | aimed point; slot, aim slot | `AIAimSpeedsPerWP`; `aim slot` where `slot` alone could be a garage slot |
| marque d'obstacle | obstacle mark | |
| point de référence R | reference point R | the car's nose, `spec_placement` §3.3 |
| gonflage ; air dynamique | boost; ram air | the AI engine's torque |
| couplage (du pneu de l'IA) | coupling | |
| tronçon | section | per-section times |
| retournement ; tête-à-queue | turning over; spin | |
| sol courbe ; HAT | curved ground; HAT | `hat.c` |
| lissage ; regroupement | smoothing; merging | the HAT's build |
| milieu (d'arête) | midpoint | |
| phares ; faisceau ; lueur | headlights; beam; glow | `lights.c` |
| projecteur ; receveur | projector; receiver | |
| ombre fixe, mobile ; tache | fixed, moving shadow; blob | `shadows.c` |
| réfection (d'une liste) | remake | the beams' receiver lists |
| glisse (son) ; frottement ; frottement de carrosserie | skid; friction; body scraping | the sounds 34–38, 33 and 39 of `spec_son` |
| couche (du son moteur) ; auditeur | layer; listener | |
| gel (de l'image) | freeze | |
| essuie-glace | wiper | |
| dôme (du ciel) | dome | |
| mapper (de reflets) ; carte de reflet | mapper; reflection map | `ReflectionMapper=` |
| équipe des stands ; agent de la voie ; cadre au sol | pit crew; lane agent; ground outline | `spec_stands` §8 |
| hôtesse de grille ; incrustation télé | grid girl; TV overlay | |
| reconnaissance ; présentation (d'avant-course) | reconnaissance; (pre-race) presentation | |
| file (simple, double) | (single, double) file | the queue's files A/B; the queue itself stays `queue` |
| planificateur (de l'IA) | planner | |
| classement | standings | the paragraph **Standings** of "Flags" |
| dialogue ; pile (des pages) ; grisé | dialog; stack; greyed | the menus |
| clavier système | system keyboard | `sceImeDialog` |
| liaison (d'une commande) ; attente d'une entrée | binding; waiting for an input | `controls.c` |
| socle (de navigation) | base | the menus' navigation base |
| fin de séance simulée | simulated end of a session | Finish Session |
| repli (du port) | fallback | the log's `repli hors jeu` became `the port's fallback` (M8) |
| écarté (au scan du jeu) | ruled out | `spec_shared` §1.1 |
| aspiration ; sillage | slipstream; wake | |
| rotule ; charnière ; barre ; ligne (du système) | ball joint; hinge; bar; row | the multibody |
| porte-moyeu ; porteur | upright; carrier | |
| essai ; étage ; réduction (du pas) | trial; stage; reduction | the integrator |
| repose (des roues) | setting back | `mb_drive` |
| débattement ; butée de détente | travel; rebound stop | |
| ancre d'adhérence | grip anchor | the tyre |
| écrasement (du pneu) | deflection | |
| antipatinage ; boîte auto ; embrayage auto | traction control; automatic gearbox; automatic clutch | |
| montée ; descente (de rapport) ; point mort | upshift; downshift; neutral | |
| trajectoire ; hors trajectoire ; ligne mouillée | racing line; off the line; wet line | the weather |
| humidité (de la piste) | wetness | |
| gouttes ; gerbes ; bande humide | drops; sprays; wet band | `particles.c` |
| reprise (de travail) ; piste (hypothèse) | resuming; lead | "Resuming: state on 12 November 2026"; `Pistes :` → `Leads:` (not a track) |
| finitions (du PC) | finishing touches | "PC finishing touches (work item 15)" |
| frise ; signet ; miniature (du studio) | strip; bookmark; thumbnail | the Replay Studio's timeline |
| éclaircissement (d'un replay) | thinning | the recorder's samples |
| ramasse-miettes | garbage collector | vitaGL |
| dent (de scie) ; résidu ; efficace | tooth (sawtooth); residual; RMS | `tools/camlog.py` |
| cran (d'un réglage) | notch | `v = min + pas·cran` → `v = min + step·notch` (specs) |
| aileron ; aile ; écope (de frein) ; admission | wing; fender; (brake) duct; intake | `spec_aero_joueur` |
| meneur ; suiveur | leader; follower | the wake |
| assiette ; décrochage ; talonner | rake; stall; to bottom out | the diffuser |
| arraché (aileron) | torn off | |
| rappel (fonction) | callback | the scene loader |
| effacement (`Clear`) ; présentation (d'une image) | clear; presentation | the loading screen |
| image fixe (du démarrage) | still picture | `LegalNotice.jpg` |
| zone (de l'interface) | (interface) area | `spec_pc_video` §4.1 |
| sous-chantier | sub-work item | `sous-chantier g8` → `sub-work item g8` |
| incertitude levée | uncertainty resolved | `Levée.` → `Resolved.` |
| pénalité de poids ; plafond (d'une aide) | weight penalty; cap | `spec_aides` |
| temps de priorité | override time | `Manual Shift Override Time` |
| dérive (de la caisse) | drift | Stability Control's β; a sliding car is a `slide` |
| poussée des mécaniciens | push of the mechanics | `Pitcrew Push` |
| aiguille ; aiguille de pic ; compte-tours | needle; peak needle; rev counter | `spec_aiguilles` |
| cible de rendu ; remise à zéro (d'une face) | render target; reset | |
| branchement (d'un instrument) ; alimenté | connection; powered | |
| chenillard | chaser | the rev LEDs' pattern |
| vie (du moteur) ; panne partielle ; casse franche | (engine) life; partial failure; outright failure | `spec_annexes_physique` §2 |
| minuterie (de panne) ; reporter (une panne) | (failure) timer; to put off | the AI's failures |
| raté (du moteur) | misfire | |
| bélier (effet) ; cran de boost | ram (effect); boost notch | `RamEffects`, `BoostEffects` |
| 4RM ; 2RM ; propulsion ; traction | 4WD; 2WD; rear-wheel drive; front-wheel drive | |
| blocage (d'un différentiel) | locking | |
| levée (d'un vérin) | lift | the pit jacks |
| heure (`14 h`, `9 h 00`) | `14:00`, `9:00` | 24-hour clock |
| voiture regardée ; jeu de caméras | watched car; camera set | `spec_cameras` |
| vue libre ; regard arrière | free view; look back | |
| relecture (d'un replay) | replay playback | `en relecture` → `in replay playback` |
| recalage (d'une caméra) ; tremblement | snap; shake | |
| type de contrôle ; mode de vue | control type; view mode | |
| porte des 400 m | 400 m gate | `sub_58D890` |
| multiplicateur ; gains (de séance) ; crédits | multiplier; (session) earnings; credits | `spec_carriere` |
| tirage des adversaires ; poids (d'un candidat) | draw of the opponents; weight | `sub_471B20` |
| force (d'une voiture, carrière) | strength | not the physics' force |
| drapeau de mi-séance | mid-session flag | `byte_9D4B82` |
| fiche (de piste, de tours, d'un véhicule) | record | `[PLAYERTRACKSTAT]`, lap records |
| amende ; droit d'entrée | fine; entry fee | `FineMoneyMult`, `EntryFee` |
| remise à neuf (de la carrière) ; saturé | reset; saturated | `sub_4738D0`; the additions of credits |
| arrondi au plus proche pair | rounding to nearest even | the x87 conversion |
| emplacement (de véhicule) ; entrée (d'une saison) | slot; entry | `[OPPONENTnn]` |
| porter (une séance à la saison) | carry (to the season) | `sub_472A10` |
| ex aequo | tie, tied | `ex aequo partagés` → `ties shared` |
| classement des pilotes, des constructeurs | drivers', constructors' standings | `spec_championnat` §5 |
| n° (d'une incertitude, d'un sous-§) | No. | `### n° 1 du §8` → `### No. 1 of §8`; code comments `13 n° 5` → `13 No. 5` |
| dôme ; facteur de jour J ; défilement (des nuages) | dome; day factor J; scrolling | `spec_ciel` |
| seau du ciel ; effacement de la vue | sky bucket; clearing of the view | |
| objet libre ; maintien éveillé ; endormissement | free object; keep-awake; falling asleep | `spec_circuits` §4 |
| déclencheur | trigger | `XPITIN`… |
| étage animé ; cadence ; genre (d'animation) ; tenu, arrêté | animated stage; rate; kind; held, stopped | `spec_circuits` §11.0 |
| pylône des numéros ; feux de neutralisation | pylon of the numbers; caution lights | `Scoreboard…`, `CautionLight` |
| mur à deux faces ; à sens unique | two-sided wall; one-way | the collision segments |
| enregistrement (de contact) ; masse effective | record; effective mass | `spec_collisions_joueur` §6, §7 |
| distance brute, recalée, de classement | raw, adjusted, standings distance | `spec_classement` §1 |
| secteur de chronométrage ; intermédiaire ; indicateur « tour ouvert » | timing sector; split; "lap open" indicator | |
| départ arrêté ; départ lancé | standing start; rolling start | |
| gabarit français entre accents graves | translated | `<nom>`, `clé = nombre`, `AAAA_MM_JJ`: placeholders, as the manuals did (each listed as a difference of `translation_check.py`) |
| front ; maintien ; répétition (du clavier) | edge; hold; (keyboard) repeat | the read modes of `spec_commandes` §1.3; its table writes E, E·r, H |
| demi-axe ; table des liaisons ; non liée ; touche fixe | half-axis; binding table; unbound; fixed key | `spec_commandes` |
| sans objet (SO) | not applicable (NA) | the port columns of `spec_commandes` |
| rapport direct ; rapport visé ; grille en H ; palette | direct gear; aimed gear; H-pattern gate; paddle | |
| biais (de freinage) ; regard | (brake) bias; look | |
| étiquette (d'une voiture) ; incrustation | label; overlay | `Display Vehicle Labels`, `Broadcast Overlay` |
| lot (d'un plan de portage) | batch | `lot 0` → `batch 0` (`spec_commandes` §20) |
| jaune général ; jaune local | full-course yellow; local yellow | as the manual |
| gravité (d'incident) ; contribution | (incident) severity; contribution | `spec_commissaire` §1 |
| ordre figé | frozen order | `Adjust Frozen Order` |
| voiture à suivre ; tête de file ; queue de file ; compteur de file | car to follow; head of the queue; end of the queue; queue counter | `spec_drapeaux_joueur` |
| rangée ; partenaire de rangée ; relance | row; row partner; restart | the queue and the double file |
| jugement ; surveillance ; avertissement ; rappel | judgement; watch; warning; reminder | `sub_468690` |
| feu (des stands) ; feu d'entrée, de sortie | (pit) light; entry light, exit light | not the red flag |
| purger (une pénalité) | serve (a penalty) | |
| statut de fin ; fiche de score ; raison d'abandon | finish status; score record; reason for retirement | |
| en solo ; en réseau | in single player; on the network | |
| tour de décélération ; coups d'accélérateur ; maintien de régime | cool-down lap; throttle blips; holding the revs | `spec_drapeaux` §3.6, §3.7 |
| voies de départ | start lanes | the ±2 m offsets per row |
| hors d'usage (état mécanique 2) | out of use | `spec_degats_ia` §1 |
| épreuve | event | `SeasonRaces → <event>` |
| tic (de 1/360 s) ; ensemble de collision | tick; collision set | `spec_contact` |
| coque (de collision) ; point d'appui ; enfoncement | (collision) hull; support point; penetration | `CollTarget=True` |
| choc plastique ; arrachage ; roue tordue | plastic hit; tearing off; bent wheel | |
| répartiteur (de modes, des commandes) | dispatcher | |
| lampe de nuit ; halo ; clignotement de tube ; éclat (du soleil) | night lamp; glow; tube flicker; brightness | `spec_eclairage` §5 |
| lumière omni ; spot ; directionnelle | omni light (omni); spot; directional | the SCN's `Light=` blocks |
| réaction ; réserve circulaire ; place (d'une réserve) | reaction; circular pool; place | `spec_effets` §2, the TDF's `Reaction=` |
| gerbe (d'étincelles) ; bouffée (de fumée) | shower (of sparks); puff (of smoke) | a spray of rain stays `spray` |
| trace dure, molle, au mouillé ; trace de mur ; gomme | hard, soft, wet mark; wall mark; rubber | `skid`, `softskid`, `wetskid`, `wallskid`, `groove` |
| enveloppe attaque / tenue / déclin ; sous-pas | attack / sustain / decay envelope; sub-step | `ASDEnvelope`; the 4 sub-steps of 6.25 ms |
| écoulement (« Flow ») ; étiquette (d'une particule) ; lueur de disque ; état compact | flow; label; disc glow; compact state | `spec_effets` §13, `spec_effets_restants` §2 |
| loi de file (formation, neutralisation) | queue law | as `spec_drapeaux`; the manual's "following law" is the same law |
| cinématique de grille ; saut de formation ; départ lancé rapide ; meneur virtuel ; fin de service | grid cinematic; skip of the formation; fast rolling start; virtual leader; end of service | `spec_formation` |
| laisse (au partenaire) ; ramper | leash; to crawl | `spec_formation_stop` §5 |
| démarreur ; allumage ; ralenti ; calage, caler ; panne sèche | starter; ignition; idle; stall, to stall; out of fuel | `spec_freins_moteur` §2 |
| carte de frein moteur ; limiteur de régime, de vitesse ; corps réservoir ; pulsation | engine braking map; rev limiter, speed limiter; tank body; angular frequency | `spec_freins_moteur` |
| verrou (de frein) ; capacité (du verrou) ; fading | lock; capacity; fading | `spec_freins_moteur` §3 |
| instance unique ; économiseur d'écran ; trace (`trace.txt`) ; perte du périphérique | single instance; screen saver; trace; loss of the device | `spec_finitions_pc` |
| chaîne d'échange ; image d'arrière-plan ; retour vertical ; déchirure | swap chain; back buffer; vertical retrace; tearing | `spec_finitions_pc` §6 |
| symboles (H_av, v_seuil, d_hors, v_attendue…) | kept as they are when another specification uses them | local symbols may be translated (`T_huile` → `T_oil`) |
| cran d'usine ; plage (d'un réglage) ; curseur (de base) ; setup fixe | factory notch; range; (basic) slider; fixed setup | `spec_garage_moniteur`; `parc fermé` stays |
| pont (de boîte) ; dents menante, menée ; étagement ; cale | final drive; driving, driven teeth; spacing; wedge | `spec_garage_moniteur` §2.3, §4 |
| point milieu ; rattrapage (des pas) ; liaison (du multicorps) ; accouplement | midpoint; catching up (the manual's `~Catch-up Limit`); joint; coupling | `spec_integrateur` |
| ressort de maintien ; corps « réservoir » ; essai réduit | holding spring; "tank" body; reduced trial | `spec_integrateur` §3.2, §2.3 |
| montage (d'un pneu) ; mise en température ; fraction d'adhérence ; demande (du pneu) | fitting; warming up; grip fraction; demand | `spec_ia_pneus` |
| extinction (de la compensation) ; enfoncement statique ; point de roue ; course restante | fade-out; static deflection; wheel point; remaining travel | `spec_ia_pneus` §3.5, `spec_ia_suspension` |
| mélange d'essieu ; plafond d'accélérateur ; reprise | axle blend; throttle cap; recovery | `spec_hdvkeys` (AISlipReaction) |
| zone HUD ; barre de stats ; centre de messages ; voiture regardée | HUD area; stats bar; message centre; watched car | `spec_hud` |
| boîte d'Échap ; case de saisie ; infobulle ; ligne d'aide ; atelier de replay ; magnétoscope | Esc box; entry box; tooltip; help line; replay studio; video recorder | `spec_interface_restante`; the studio's `frise` stays `strip` |
| stylo (texte du LCD) ; mode brut ; alimenté | pen; raw mode; powered | `spec_lcd_tableau` §1.3, §3 |
| page morte ; page surgissante ; état ok / partiel / absent / faux | dead page; popup page; state ok / partial / missing / wrong | the state columns of `spec_menus_avant_piste`, `spec_menus_seance_options` |
| droit de conduire ; nom imposé (d'une livrée) ; matériau générique | right to drive; imposed name; generic material | `DriveAnyUnlocked`; `spec_modeles_voiture` §6 |
| allumée ; traversée seulement ; éteinte (instance) | on; walked only; off | `spec_modeles_voiture` §3.8.2 |
| case (d'une séquence animée) ; fondu ; éclat ; feu de pluie | cell; fade; brightness; rain light | `spec_meteo` §2.4, §4.5 |
| déluge ; temps de météo ; bande humide ; trace au mouillé | deluge; weather time; wet band; wet mark | `spec_meteo` §3.4, §4.4 |
| marche le long de la grille ; module télé ; canal télé ; prise (des caméras) | walk along the grid; TV module; TV channel; hold (of the cameras) | `spec_mods_seuls` (`GRIDWALK`, `CAMERA_ACQUIRE_CONTROL`) |
| hôtesse de grille ; panneau (de l'hôtesse) ; reconnaissance | grid girl; sign; reconnaissance | `spec_mods_seuls` §8 |
| jambe ; second membre ; remplissage ; motif creux ; descente et remontée | strut; right-hand side; fill-in; sparse pattern; forward and back substitution | `spec_multicorps` |
| rapport de mouvement (RM) ; pompage ; rappel de Baumgarte ; repose (des roues) | motion ratio (MR); heave; Baumgarte correction; setting back | `spec_multicorps` §5, §6.5, §15 |
| AVG, AVD, ARG, ARD ; G / D (dans les tableaux) | FL, FR, RL, RR; L / R | local symbols translated (`W_AVG` → `W_FL`); `x_G`, `x_D`, `z_AV`, `z_AR`, `M_caisse` kept (`spec_suspension_coins`) |
| emplacement (de véhicule) ; groupe de stand ; lieu de départ ; grille alternative | slot; pit group; start location; alternative grid | `spec_nombre_adversaires` |
| roues floues ; bande (de flou) ; bande de roulement ; ordre de lecture ; image montrée | blurred wheels; band; tread; reading order; image shown | `spec_objets_etat`; "image k" of a texture animation stays `image` |
| carte d'ombre ; projeteur, projecteur ; tache (fixe) ; « tache seule » ; force (d'une ombre) | shadow map; projector; (fixed) blob; "blob only"; strength | `spec_ombres` |
| calque ; fabrique ; atteinte (d'une page) ; jeu d'attributs ; légende (`Caption`) | layer; factory; reach; attribute set; caption | `spec_pages_osc` |
| glisser-déposer ; case (à cocher) ; curseur (de réglage) ; liste déroulante ; boîte à défilement ; ligne de temps | drag and drop; check box; slider; drop-down list; scroll box; timeline | `spec_pages_osc` |
| atteintes `solo`, `mp-hors-ligne`, `mp-réseau`, `morte`, `démo` | `solo`, `mp-offline`, `mp-network`, `dead`, `demo` | the reach labels of `spec_pages_osc` §2 |
| coupe de piste ; contresens ; drapeau bleu ; faux départ ; tour lancé | track cutting; wrong way; blue flag; false start; flying lap | `spec_penalites` |
| zone limitée (de la voie) ; retardataire ; décompte (des tours) ; fusion (des pénalités) | limited zone; backmarker; countdown; merging | `spec_penalites` §2.2, §5, §6 |
| masque de chargement, d'exécution ; plan proche, lointain ; plans de coupe | loading mask, run mask; near plane, far plane; clipping planes | `spec_perf` §1.6, §1.7, §3.4 |
| pose dessinée ; estime (extrapolation) ; rattrapage (de l'horloge) | drawn pose; dead reckoning; catching up | `spec_perf` §2.3, §6 |
| curseur (axe DirectInput) ; chapeau ; actionneur ; emplacement (de manette) | slider; hat; actuator; (pad) slot | `spec_pc_entrees` §2.3, §7.2; the menus' `curseur de réglage` stays `slider` |
| décalage, amplitude (d'un effet) ; recentrage ; secousse ; tirage (du vibreur) ; effort de biellette | offset, magnitude; centring; jolt; pull; rack force | `spec_pc_entrees` §5 |
| désacquisition ; registre (du fichier contrôleur) ; chemin courant ; aiguillage | unacquisition; register; current path; routing | `spec_pc_entrees` §11, §14 |
| zone neutre ; fil à cadence fixe ; avance L ; instant visé | neutral zone; fixed-rate input thread; lead L; targeted instant | `spec_pc_entrees` §5.4, §16 |
| définition (d'écran) ; fréquence (d'un mode) ; lanceur ; synchro | resolution; refresh rate; launcher; sync | `spec_pc_video` |
| anticrénelage ; masquable ; tampon arrière ; pochoir ; rampe gamma | anti-aliasing; maskable; back buffer; stencil; gamma ramp | `spec_pc_video` §1.5 to §1.8 |
| bande 4:3 ; tiers central ; vues latérales en éventail ; écran légal | 4:3 band; central third; side views in a fan; legal screen | `spec_pc_video` §4.1, §9.10 |
| jeu d'images ; rebond (`Generic_Bouncer`) ; infobulle flottante ; repos (événement) | image set; bouncer; floating tooltip; idle | `spec_pc_video` §9.8 |
| symboles locaux de S8 | `C_g`/`C_d` → C_l/C_r, `T_tour` → T_lap, r_joueur → r_player (`spec_penalites`); ω_av/ω_ar/ω_m → ω_f/ω_r/ω_e, g_AVG → g_FL, f_préc → f_prev, n_route → n_road (`spec_pc_entrees`); x_écran → x_screen (`spec_pc_video`) | local, translated |
| mode de maintien ; greffons matériels ; talent (d'une IA) ; décalage appris ; tolérance | holding mode; hardware plugins; talent; learnt offset; tolerance | `spec_petits_systemes` §1, §2 (`ArcadeSupport`, the AI's learning) |
| compteur d'inactivité ; lancement (du kiosque) ; séance sans voiture du joueur | inactivity counter; launch; session without a car of the player | `spec_petits_systemes` §9 |
| projecteur mélangé ; feu de recul ; feu d'alerte ; feu de pluie forcé ; octet affiché | blended projector; reversing light; warning light; forced rain light; shown byte | `spec_phares` |
| écart manquant, différent, approximé, ajouté ; fiche (d'un composant) | difference missing, different, approximated, added; record | `spec_physique_inventaire` §4 |
| fusée ; troisième élément ; écrou de vérin ; poids croisé ; amortissement réduit | spindle; third element; jacking nut; cross weight; damping ratio | `spec_physique_inventaire` §4.5 to §4.11 |
| lentille (du pneu) ; réseau de sol ; jante ; zone de bande ; carcasse ; surchauffe | lens; ground grid; rim; tread zone; carcass; overheating | `spec_pneu_joueur` |
| pic (de glissement) ; dérive (angle) ; raideur de dérive ; marque (de pneus) | (slip) peak; slip angle; cornering stiffness; brand | `spec_pneu_joueur` §3 |
| emplacement (AIW) ; appui (d'une roue) ; recalage au sol ; téléportation de dépannage ; boîte englobante | location; support; setting back on the ground; recovery teleport; bounding box | `spec_placement` |
| symboles locaux de S9 | T_huile → T_oil, s_pic → s_peak, F_pic → F_peak, γ_pic → γ_peak, u_usure → u_wear, R_jante → R_rim, T_carcasse → T_carcass, ω_dernier → ω_last, T_piste → T_track, t_ancre → t_anchor, C_frein → C_brake, e_haut → e_up, v_avant → v_forward, Sec / Mouillé → Dry / Wet (`spec_physique_inventaire`, `spec_pneu_joueur`); y_sol → y_ground, P_monde → P_world, p_modèle → p_model (`spec_placement`) | local, translated; kept: T_dép, x_G, x_D, f_D, f_AR, z_AV, z_AR, L_G, L_D, zAv, zAr, xG, xD, fD, fR |
| mouvement de tête ; mise au repos ; affaissement ; suivi de tête (matériel) | head movement; settling; sag; (hardware) head tracking | `spec_reglages` C §3, `spec_retros_cockpit` §1.5 |
| regard (Glance, Look) ; rampe linéaire ; exagération du lacet ; plan lointain, proche | look; linear ramp; exaggeration of the yaw; far plane, near plane | `spec_reglages` C §2, §4 |
| méthode linéaire, pondérée (commandes numériques) ; surcharge de braquage ; exception de contre-braquage ; aide au volant ; biellette | linear, weighted method; extra steering lock; opposite-lock exception; steering aid; tie rod | `spec_reglages` B §4, §5 |
| fraction de bande restante ; montage (d'un composé) ; crevé ; grip d'usure ; fraction de glissement | fraction of remaining tread; fitting; punctured; wear grip; slip fraction | `spec_reglages` D |
| bloc saison (du `.cch`) ; défaut d'enregistrement ; préfixe de mode ; surcharge (`ConfigOverrides`) | season block; registration default; mode prefix; override | `spec_reglages` E |
| gestionnaire de replay ; échantillon ; décimation ; tranche ; flux de travail ; passage (d'une ligne) | replay manager; sample; decimation; slice; working stream; crossing (of a line) | `spec_replay`; a `.Vcr` frame stays `frame` |
| image d'annulation ; pile d'annulation ; piste, clip, sous-clip, signet (du studio) ; frise et son pointeur | undo snapshot; undo stack; track, clip, sub-clip, bookmark; strip and its pointer | `spec_replay` §9 |
| différé (« Tape Delay ») ; bandeau d'aide ; bandes noires | delay ("tape delay"); help strip; black bands | `spec_replay` §5, §11 |
| replacement ; contrôle (de `CrashRecovery`) ; remise ; chronomètre de retournement, d'immobilité ; état de sortie ; octet « pilote présent » | replacement; check; reset; turning-over timer, stillness timer; exit state; "driver present" byte | `spec_replacements` |
| rétro virtuel ; pré-rendu ; couleur d'effacement ; plan médiateur ; reflet (de l'œil) | virtual mirror; pre-rendering; clear colour; perpendicular bisector plane; reflection | `spec_retros_cockpit` |
| pose (d'une instance) ; pivot ; balayage (`ROTATE`) ; jeton ; panneau de public ; fenêtre de fichiers | pose; pivot; sweep; token; spectator board; file window | `spec_scene_reflets` |
| copie réfléchie ; culling inversé ; mapper plan, sphérique, cubique ; instance suivie ; réflecteur | reflected copy; inverse culling (the word `gfx.h` quotes); planar, spherical, cubic mapper; followed instance; reflector | `spec_scene_reflets` §5, §14 |
| symboles locaux de S10 | g_froid / g_chaud → g_cold / g_hot (`spec_reglages`, also in `spec_pneu_joueur`), h_siège / z_siège → h_seat / z_seat, p_tête / R_tête → p_head / R_head, p_caisse / R_caisse → p_body / R_body, μ_pneu → μ_tyre, a_IA → a_AI, ω_m → ω_e, T_piste → T_track (`spec_reglages`); Δt_img → Δt_frame, the strip's g, d, h₀, b, x_souris → l, r, y₀, y₁, x_mouse (`spec_replay`); t_prec / α_prec → t_prev / α_prev, ϑ_tête → ϑ_head (`spec_retros_cockpit`) | local, translated; kept: T_dép, M_sol, M_t (`spec_reglages`), the mirror's edges G and D (R is the reflected eye, `spec_retros_cockpit`) |
| registre (des TBC) ; remontée (recherche) ; fenêtre (de scène) ; liste permanente, de scène | register; going up; window; permanent, scene list | `spec_shared` §1, §2; `écarté` stays `ruled out` |
| fonctions des formules `mélange`, `normaliser`, `réfléchir`, `combinaison` | `lerp`, `normalize`, `reflect`, `combination` | as HLSL writes them (`spec_shaders`, `spec_shaders_restes`); `lum` and `sat` kept |
| sous-chantier ; cœur (`coreshaders.mas`) ; repli (du matériau) ; jeu de constantes ; échantillonneur | sub-work item; core; fallback; constant set; sampler | `spec_shaders_restes` |
| sorte (d'un groupe de morceaux) ; pli ; nœud ; réserve (de nœuds) ; ajustement (d'une surface) | kind; fold; node; pool; fit | `spec_sol_hat` §2, §3 (`fold_of`) |
| sondage ; portée ; triangle d'avant ; maille de 3p ; réseau (de sol) | probe; reach; triangle of last time; mesh of 3p; (ground) grid | `spec_sol_hat` §4 (the 64 × 64 search grid is also a grid) |
| jambe ; flèche statique ; précharge ; marge ; part suspendue | strut; static deflection; preload; margin; sprung share | `spec_suspension_coins`; corners FL, FR, RL, RR |
| roulement (son) ; hauteur (d'un son) ; panoramique ; poignée (de voix) ; émetteur | road noise; pitch; panning; handle; emitter | `spec_son` §1 to §7 |
| cornes de brume ; annonceur ; klaxon des stands ; zone d'écho ; flux (du spotter) | foghorns (horns); announcer; pit horn; echo zone; stream | `spec_son` §7, §10 |
| étiquette, plage, nœud (du script du spotter) ; lecture (d'un événement) ; périmée | label, range, node; playing; stale | `spec_son` §10 |
| arbre d'entrée ; mise en prise ; verrou collé / glissant ; synchro ; rapport global | input shaft; engagement; stuck / slipping lock; synchro; overall ratio | `spec_transmission_joueur` |
| retenue (couple) ; lever de pied ; couple de blocage ; arbre de transmission ; roues tenues | coast; lifting off; locking torque; propeller shaft; wheels held | `spec_transmission_joueur` §5, §8; `en traction` (differential) → `under power` |
| coéquipier de stand ; place de garage ; tour planifié final ; temporisation ; ordonnanceur | pit team-mate; garage place; final planned lap; delay; scheduler | `spec_stands` §0 to §3 |
| facteur d'envie ; disponibilité de piste ; creux (de forme) ; part concurrente, séquentielle | desire factor; track availability; dip; concurrent, sequential share | `spec_stands` §3.8, §3.10, §3.11 |
| marque « aux stands » ; équipe « 10 s » ; retenir / faire signe (agent) | mark "in the pits"; "10 s" crew; hold / wave | `spec_stands` §8, §9 (the code's `lane worker` is the lane agent) |
| symboles locaux de S11 | f_ressort / f_amort / f_seuil → f_spring / f_damp / f_threshold, seuil_c / seuil_d → threshold_c / threshold_r, RH_moy → RH_mean, y_roue → y_wheel, m_ns,arrière / droite → m_ns,rear / right, c_ArG → c_RL, W_AvG → W_FL (`spec_suspension_coins`); c_préc / c_pédale → c_prev / c_pedal (`spec_transmission_joueur`); g_IA → g_AI, n_piste → n_track, t_ligne → t_line, `usé` → `worn` (`spec_stands`) | local, translated; kept: x_G, x_D, L_G, L_D, F_G, F_D, M_caisse (`spec_suspension_coins`), the wheels G and D of `spec_transmission_joueur` §5.3 (L is the locking torque) |
| complément (daté) ; compléments | complement; complements | `Complément du 16 novembre 2026` → `Complement of 16 November 2026`, as the sections the port already wrote in English (S12a) |
| erreur volontaire ; fenêtre (d'erreur) ; armement ; échéance | deliberate mistake; (mistake) window; arming; deadline | `spec_erreurs` §3.1 |
| récupération ; glissade ; blocage (voiture coincée) ; marche arrière de déblocage ; réalignement | recovery; slide; being stuck; reverse to get unstuck; realignment | `spec_erreurs` §3.3 to §3.5 (the code's `slide counter`, `stuck sample`) |
| rangé (état IA 4) ; saine, retour à la santé ; dégagement ; ondulation ; bavardage | parked; healthy, return to health; run-off; weave; chatter | `spec_erreurs` §3.6, §3.7, §3.9, §3.10 |
| sortie de garage ; sortie d'emplacement ; rejoindre la voie ; stalle-moignon ; registre de la voie ; distance de relâche | way out of the garage; way out of the stall; rejoining the lane; stall stub; lane register; release distance | `spec_garage` (states 11, 10, 19) |
| survirage ; accélérateur neutre ; prédicteur avant ; coupe au volant ; régime de lancement ; mode lancement | oversteer; neutral throttle; front predictor; steering cut; launch revs; launch mode | `spec_garage` §3.5, §3.7 |
| créneau (de visée) ; plage atteignable ; reprise (du waypoint) ; dent de scie ; poussée côte-à-côte ; bande hors route ; pas de retour | aim slot; reachable range; reacquisition; sawtooth; side-by-side push; off-road band; return step | `spec_steer` |
| bascule ; prise de contrôle ; type de contrôle ; pose en mouvement ; recalage (dans le temps) ; bascule en attente | switch; takeover; control type; putting down in motion; shift (in time); pending switch | `spec_controle_ia` |
| objet physique (à 40 Hz) ; modèle complet ; passe générale ; boucle monde ; mise à jour d'une seconde | physics object (40 Hz); full model; general pass; world loop; one-second update | `spec_controle_ia`, `spec_ai_physics` |
| ancrage (du pneu) ; anti-dépassement ; relâchement (des freins) ; inertie réfléchie ; verrou (du différentiel) | anchor; anti-overshoot; release; reflected inertia; lock | `spec_ai_physics` §2.4, §2.6, §25 |
| symboles locaux de S12a | v_autre → v_other, N_cible → N_target, N_ralenti → N_idle, a_motrice → a_drive (`spec_garage`); path_sec / path_mouillé → path_dry / path_wet, wp_pos_brut → wp_pos_raw, δ_ancien → δ_old, λ_A^précédent → λ_A^previous (`spec_steer`); p_joueur → p_player, k_barre → k_bar, T_max,essieu → T_max,axle, a_suiv / a_préc → a_next / a_prev, z_avant / z_arrière → z_front / z_rear, T_fermé → T_closed, I_moteur → I_engine, S_ancien → S_old, a_mot → a_eng (`spec_ai_physics`); `<préfixe>` → `<prefix>` (`spec_controle_ia`) | local, translated; kept: v_attendue (`spec_controle_ia`), T_bas, T_haut (`spec_steer`, used by `spec_peloton` and `spec_speed`), H_av, H_ar, a_av, a_ar, m_sol, v_caisse, T_dép, T_opt (`spec_ai_physics`) |
| parcours de freinage ; planificateur ; vitesse visée ; marge (du planificateur) | braking walk; planner; aimed speed; (planner) margin | `spec_speed` §3.3 (the walk is the manual's "marche de freinage") |
| plafond A, B ; plancher (des plafonds) ; vitesse de ligne ; accélérateur de maintien ; roue libre | cap A, B; floor; line speed; holding throttle; coasting | `spec_speed` §3.4, `spec_peloton` §5 |
| échelle de frein ; coupure au volant ; amortisseur de signe ; ellipse d'adhérence | brake scale; steering cut; sign damper; grip ellipse | `spec_speed`, `spec_peloton2` §0.1 |
| peloton ; voisin ; côte-à-côte ; minuteur de côté ; bornes tenues ; distance libre ; cédage ; candidat (au dépassement) | pack; neighbour; side by side; side timer; held bounds; free distance; yielding; (overtaking) candidate | `spec_peloton`, `spec_peloton2` |
| file indienne ; recul ; plafond « non-dérive » ; rapprochement ; force de dépassement ; côté haut, bas | single file; dropping back; "no-drift" cap; closing; overtaking strength; high, low side | `spec_peloton` §4.5 to §4.10 (the latitude's sides) |
| voiture de sécurité (SC) ; sortie sous jaune ; attardés ; seconde file ; lissage de chargement | safety car (SC); exit under yellow; stragglers; second file; loading smoothing | `spec_safetycar` |
| journée d'essai ; tour de sortie ; tour lancé ; limite de tours ; recherche à quatre niveaux | test day; out lap; flying lap; lap limit; four-level search | `spec_seances` |
| fondu de ligne ; voie de départ (compteur, décalage) ; gestionnaire d'arrêt ; remise des décalages ; récupération automatique | line fade; start lane (counter, offset); stop handler; reset of the offsets; automatic recovery | `spec_tick` |
| symboles locaux de S12b | V_virage → V_corner, d_adh / d_puiss / d_roue_libre → d_grip / d_power / d_coast (`spec_speed`, `spec_peloton2`); λ_ligne → λ_line, ρ_haut / ρ_bas → ρ_high / ρ_low, λ_haut / λ_bas → λ_high / λ_low, λ_cible → λ_target, S_haut / S_bas → S_high / S_low, D_haut / D_bas → D_high / D_low, L_moi / Wc_moi / F_moi / A_moi → L_me / Wc_me / F_me / A_me, κ_sèche → κ_dry, G_av_haut… → G_f_high…, `abaisser_A` / `relever_λmin` → `lower_A` / `raise_λmin`, `t_serré` → `t_tight`, `côte` → `beside`, `t_début` → `t_start`, `t_décision` → `t_decision`, `manœuvre` → `manoeuvre`, `t_opportunité` → `t_opportunity`, `avantage` → `advantage`, V_profil → V_profile, u_préc → u_prev, v_réf → v_ref, frein_planif → brake_planner (`spec_peloton`, `spec_peloton2`, `spec_tick`); `<Séance>Duration` → `<Session>Duration` (`spec_seances`) | local, translated; kept: v_seuil, d_hors, k_tr, a_eng, T_bas, T_haut, v_attendue, Vt, V_c |
| noms inventés de la fiche de score (`spec_drapeaux_joueur` §1.2) | `statut` → `status`, `t_tete` → `t_head`, `t_lent` → `t_slow`, `suivable` → `followable`, `deja_juge` → `already_judged`, `ecart_ref` / `ecart_prec` → `gap_ref` / `gap_prev`, `suivie` → `followed`, `annoncee` → `announced`, `t_dep` → `t_pass`… | translated in the final review (S12b); not names of the code |
