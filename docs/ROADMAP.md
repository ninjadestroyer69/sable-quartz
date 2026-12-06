# Roadmap

What remains to do, grouped by area: each `###` item is one task of the project's author. The project takes no pull
request for now ([CONTRIBUTING.md](CONTRIBUTING.md)); a problem or a difference with the real game goes to the issues.

Evidence from the real
game decides: when a task says "the game does X", the source is cited (a specification in `docs/specs/`, a section of
`docs/PORTING.md`, or a recording of the real game). The Montreal figures below compare the port with the real game's
telemetry run 024 (the BMW Sauber `NH07.VEH` driven by the game's AI at Montreal_GP, private practice, recorded with
the `tools/telemetry` plugin; the port's run uses the same series, car and track with the test word `telem` and, since 27
November 2026, 024's session: 024 was its session's second drive, so the port drives to the monitor and back first,
`tomonitor=1 redrive=2`, each drive moving the AI's lines once more).


## AI at Montreal compared with the real game

Labels: AI, game difference

The lap time, the hairpin, turns 1-2 and the early laps of 8-9, the full-throttle acceleration, the revs and the top
speed now match the real game's run 024 within a few tenths (manual, "Player's car under the AI compared with the
real game: N passes a tick on the PC, the AI tyre's vertical rate at the hot pressure"; eight runs per build, the PC and
the float build); the car keeps its speed after a rollover, as the game's (manual, "Player's car under the AI compared
with the real game: the AI's aerodynamic damage, the rollovers at the last chicane"); and since 22 November 2026 the
AI's tables and its body's CG are the game's (manual, "Player's car under the AI compared with the real game: the
tables' CG height, the object's CG, the two lateral tables, the reverse's deadline (the game's rule)"), and since 23
November 2026 it reads them as the game (manual, "Player's car under the AI compared with the real game: the tables'
read segment and the lateral tables' side (the game's rule)"; sixteen runs per build from then on). Since 27 November
2026 the runs reproduce 024's session, its second drive (manual, "Player's car under the AI compared with the real
game: recording 024's second drive, the vertical curvature's inputs, the pit exit's release at Brianza_JR"): every
corner's onset is the game's within 0.3 m on the PC and in float, 3-4's too once the onset is measured on the brake's
ramp (manual, "Player's car under the AI compared with the real game: the brake's ramp at turns 3-4, the slip
reaction's 50 N lock, the exits' throttle (the game's rule)"; see "Done"). What is left:

### Turns 3-4: the minimum 0.8 km/h high, out of the second apex

On main 9c58346 (a new frozen copy of the real game's profile, sixteen runs a build), the lowest speed of turns 3-4 is
114.9 km/h on the PC and 114.8 in float against the game's 114.1 (by groups of laps 116.5 / 115.1 / 114.2 and 116.4 /
114.9 / 114.2 against 115.4 / 114.4 / 113.6); with the 50 N lock of the slip reaction ported (see "Done") 115.0 and
114.8 (116.2 / 115.2 / 114.2 and 116.4 / 115.2 / 114.3), within the runs' spread. The braking is the game's: its onset
on the brake's ramp at s 649.3 as the game's (see "Done"), the speeds to the second apex within 0.1 to 0.5 km/h (s 652
to 712), the front pair's grip fractions within 0.01 to 0.03. The minimum is set after the second apex, at s 715 to 721
(waypoints 137 and 138), where the port gains speed sooner (115.1 against 114.6 km/h at s 718, 116.0 against 114.6 at
721, 125.9 against 124.0 at 736): the AI ticks' throttle requests climb in both from the holding throttle, but in five
of the game's eleven laps (laps 2 to 6) they stay at 0.53 to 0.68 for 3 to 7 m (the slip reaction's oversteer branch,
toward the throttle of no engine torque: the rears slide in both, their grip fraction 0.40 to 0.43, the game's 1 to 3 %
lower) where a run of the port's holds so in two laps of eleven and reaches 1 within two to four ticks in the others;
the front right wheel leaves the ground on the exit's kerb (load under 50 N at s 715.6 to 719) in every lap of both.
Read again and found equal to the port: the walk (`spec_speed.md` §9.1), the oversteer branch, the front predictor and
its ceiling (`sub_426D90`). What is left: the rears' sliding and the throttle out of the second apex, the item "Corner
exits lose the slide too quickly" (manual, "Player's car under the AI compared with the real game: the brake's ramp at
turns 3-4, the slip reaction's 50 N lock, the exits' throttle (the game's rule)"). At Brianza_JR (recordings 035, 037,
039) the port also lifts 0.2 to 2.2 m before the game at some corners (the BMW's in lap at T1 and T4, the Hammer's T3),
the BMW's lap 1 within 0.5 m, counted as the last AI tick without brake: to measure again on the brake's ramp.

### Turns 8-9: the late laps' minimum still falls a little

On main 9c58346 (a new frozen profile, sixteen runs a build), by groups of laps (2-4, 5-7, 8-12) the minimum of turns
8-9 is 148.8 / 146.5 / 145.8 km/h on the PC and 148.4 / 147.0 / 146.0 in float against the game's 148.8 / 146.4 / 146.6
(148.4 / 147.5 / 146.3 and 148.6 / 147.5 / 146.2 with the 50 N lock ported): from lap 8 on still 0.6 to 0.8 under it.
The braking is the game's: the walk binds at the second apex as at 3-4 and the brake's ramp starts at s 1922.9 on the PC
and in float against 1922.7. The minimum is set at the throttle's pick-up out of it (s 1994 to 2001), by the slip
reaction: in some laps the AI ticks' requests climb from 0.02 with its ceiling (0.02 to 0.1 a tick, the front pair near
its peak after a front wheel's lost grip let the ceiling fall), in others they are freed at once to 0.57 to 0.70 by s
1997.6 (the ceiling released by a drop of the fronts' use, or the lock while the front right wheel is off the exit's
kerb). In the game's laps 8 to 12 three of five are freed and the two others still keep 146.5 km/h; in the port's about
a quarter (0.26 on the PC and in float), the others at 145.6. The car's latitude at the exit is the game's within 3 cm
in every group of laps (s 1985 / 1995 / 2000, laps 8 to 12: −2.036 / −1.503 / −1.098 m in the game, −2.035 / −1.486 /
−1.068 on the PC), but the front right wheel's first tick under 50 N after s 1996 comes at s 1999.5 in the port's late
laps against 1997.4 in the game's (1998.1 and 1998.2 in laps 2 to 4). Read again and found equal to the port (27
November 2026): the oversteer branch, the front predictor and its ceiling (`sub_426D90`); before, the wear's grip curve,
the one-second update of the grip and the tables' rebuild (23 November 2026). What is left: the fronts' use and the
front right wheel over the exit's kerb in the late laps (manual, "Player's car under the AI compared with the real game:
the brake's ramp at turns 3-4, the slip reaction's 50 N lock, the exits' throttle (the game's rule)").

### Corner exits lose the slide too quickly

On main 9c58346 (a new frozen profile), out of turns 3-4 the port's body slide is 7.6 degrees at s 728 on the PC and 7.5
in float where the game's stays at 7.7, 7.7 and 7.5 against 8.1 at s 724, 11.8 and 11.4 against 10.7 at s 736; out of
8-9 2.1 and 2.1 against 2.4 at s 2,008. Out of 3-4 the rears slide in both (grip fraction 0.40 to 0.43 at s 712 to 722,
the game's 1 to 3 % lower) and the port's car gains speed sooner (1.4 km/h more at s 721, 1.9 at 736), with fewer laps
held on the slip reaction's oversteer branch (see "Turns 3-4"). What is left: about 0.5 degree out of 3-4 at s 724, the
rears' saturation there (manual, "Player's car under the AI compared with the real game: the brake's ramp at turns 3-4,
the slip reaction's 50 N lock, the exits' throttle (the game's rule)").

### Rear tyres saturating under braking in 2nd gear

When braking in 2nd gear (the hairpin), a rear tyre is saturated on 53 % of the lines on the PC and 54 % in float (the
laps under 80 s) against 49 % in the real game (56 % before 22 November 2026). The rear wheels now slow against the
fronts as the game's (rear over front spin 0.9936 against 0.9952 on the sixth line, 0.9880 against 0.9887 on the
seventh; the sixth saturated on 2 to 4 % of the laps, the game's on none), but the brake pedal stays about 1 % above the
game's on every line (0.826 / 0.829 against 0.818 on the sixth) with the same loads. Not the brake scale of
`spec_speed` 3.4, step 13 (23 November 2026): on these lines the port's walk has f1 = 1 and a margin near -7 m/s, so
the scale is 1 and the pedal is B_max itself. B_max (`sub_593DA0`) read again is the port's formula; left: its inputs
(each wheel's F_max of the last pass, the engine braking's share at the revs, which are 1.1 % under the game's on these
lines and 0.5 % at the same speed, the brake coefficients).

### A car caught at the wall of the last chicane's exit

After a rollover at the last chicane (the real game's car rolls there too, see "Done") the car can land beyond the left
road edge and crawl along the pit wall for the rest of the session (x 325, z -4: forward at full lock into the end of
the pit wall, stuck 4 s, a reverse of about 1 s that the bearing to the waypoint's line point ends, and again), 0 or 1
run in 8 a build. Read as the game's (`sub_429800`; `Vehicle Removal`, `sub_5A0DA0`, restarts its 30 s at every check
above 2 m/s, which the reverse reaches), the same loop would hold the game's car; the game's two rollovers (recording
024) did not end so. A recording of more rolls would tell.

## AI at Brianza_JR compared with the real game

Labels: AI, game difference

The real game's recordings 037 (the Hammer, `SRGrandPrix05`) and 039 (the BMW, `OWChallenge06`), with 035, at
Brianza_JR, practice, the player's car handed to the AI in its garage: one lap from the lane, the in lap, the stop.
Since 23 November 2026 the pit entry, the lane, the stop and the garage are the game's, and so are the Hammer's corner
speeds and its launch out of its garage (see "Done"). What is left:

### The BMW's first chicane on its first lap

The BMW's lowest speed at T1 on its lap from the lane is 67.7 km/h on the PC and in float against 66.2 and 64.4 in the
real game (recordings 039 and 035; the game itself varies by 1.8 km/h). On that lap the car is still on the pit exit's
branch (waypoints 617 to 621): the second apex's brake is the walk's first point, waypoint 618, while the car's centre
runs from s 273.6 to 278.6, its margin the point's corner speed less the front tyres' use squared less the speed. The
downshift, the brake's onset (s 272.0, as 035's) and its plateau (0.59, the brake scale's f₁ 0.5 on a branch outside a
race, against 0.60) are the game's; the port releases it about one tick earlier (s 278: 0.08 against 0.28 and 0.42).
Measured on 27 November 2026 (manual, "Player's car under the AI compared with the real game: recording 024's second
drive, the vertical curvature's inputs, the pit exit's release at Brianza_JR"): the same decision rebuilt from each
recording's own state gives the game's car a margin 0.25 to 0.45 m/s lower at s 276 to 276.5 (−1.16 and −1.08 against
−0.83 at s 276), from a speed 0.1 to 0.3 m/s higher and a front pair sliding a little more; fed with the game's state
it keeps the brake as the game does, then the release feeds itself (less brake, less sliding, a higher limit). Not the
pedals' decision, the waypoint step or the walk: the car's state entering the release, its speed from s 272 on (0.1 to
0.16 m/s under both recordings at s 273.5, between them before) and its front tyres' sliding under braking at full lock
in first gear. The Hammer's T1 on the same lap is the game's since 23 November 2026 (first gear at the second apex in
four runs of four, 45.7 km/h: its XPITOUT line met by its nose, see "Done").

## The AI's steering on straights and its pedals in a group

Labels: AI, game difference

The user's two observations, on every track and car: the port's AI cannot hold its steering wheel still on a straight,
and it jerks the brake and the throttle in a group, where the real game is calm and smooth. Manual, "AI: the steering's
heading on straights and the throttle behind the safety car against the real game".

The steering on straights and the throttle behind the safety car are done (see "Done" below). What is left:

### Brake and throttle jerks behind a car in green-flag running

Measured on 23 November 2026 against the real game's race 043 (Montreal, `NH07.VEH` handed to the AI on the grid among
the 10 BMWs of `OWChallenge06`, 5 laps, the plugin's scoring stream; manual, "AI: the pack against the real game's race
043, and the partner under a pending caution"). The question left by the practice 020 is answered: in a race the port's
follower does not sit at the safety distance more often than the game's. Following (under 1 s), laps 2 to 5: the game
16.6 brake onsets and 22.8 lifts a minute, the port 14.1 ± 0.8 and 19.1 ± 0.6 (PC, 24 races), 16.0 ± 0.8 and 21.1 ±
1.0 (float); the switching (lifts and one-tick brake taps) at about the same rate, but the game's at 6-8 m behind the
car ahead (a quarter of its following time; its lifts on the straights at 7.9 m median) and the port's 1.5 to 2 m
farther back (10.3 ± 0.6 m PC, 9.4 ± 0.6 float). And behind a car braking for a corner 12 to 60 m ahead the port brakes
sooner: from the alone lap's braking point (024), the game's follower −5.6 m (median of 11 zones), the port's −14.3 m
(PC, 213 zones) and −15.5 m (float); at the same zone and gap 84 to 88 % of the port's onsets come before the game's.
The port's early onsets come from its gap keeping (the root's target, "too close", the overtaking cap) with the car
ahead's trend about −8 (the queue factor about 6, a safety distance of 18 to 26 m). The gap keeping, its root, the
slot's trend, the trend itself, the box and the tick's order were read again and are the port's (`spec_peloton2.md`
§8.4). The rule found missing, the drafting term (`sub_593CF0`, the drag a wake takes away, off the braking walk's
deceleration, the pedals' coast band and, with several lines, V_c), is ported since 27 November 2026 (manual, "AI: the
drafting term in the braking walk and the pedals (the game's rule)"): its effect on the 24 races is within their spread
(following share 0.60 → 0.40 on the PC, 0.44 → 0.47 in float; 043 0.80; the lifts on the straights at 8.7 to 9.1 m
against 043's 5.9).
What is left: the cause of the port's longer following distance and of its earlier reaction. More race recordings of
the same kind (the car among others, the scoring stream) would give the game's figures their spread.
At a race's start too (the launch the game's since 27 November 2026, see "Done"): the player's car, 10th on the grid,
lifts or brakes behind the car ahead 1.2 to 1.8 s after the green in 17 races of 24 (44 to 63 km/h 2 s after it,
043's 80.4; 75 to 84 in the other 7), and the field's spread at the first corner is 2.19 s against 043's 1.81.

### Pack: what is left of the game's decision

Read in `sub_42D9D0`, not ported (`spec_peloton2.md` §8.2; manual, "AI: the pack against the real game's race 043, and
the partner under a pending caution"): the very slow player's bonus (+200 (1 − r) on both sides and V = max(5, V_c),
r the player's car's 0x57D0, its speed over the reference speed of its waypoint step, 0.4 or less). It needs the human
player's waypoint step, which the port does not run: the running order places him at his nearest waypoint (the port's
traffic sees him in the pit lane since 23 November 2026, as the game's: manual, "AI: the human player in the pit
lane").

## Pit lane

Labels: pit lane

### The 5 s checks and the player's car under the AI

The game's 5 s checks of an AI car (`sub_4316E0`, then `sub_42B5B0`: the retirement of a car out of use, without fuel
or a wheel; the garage of a car whose status is retired) skip the local player's car (`sub_47FC20`), the AI driving it
or not (`spec_garage.md` §11). The port's `retire_check` runs for the player's car under the AI too, on the track and,
since 26 November 2026, in the lane. Find what the game does with the player's car under the AI out of use, without
fuel or a wheel, and port it.

### The player's car handed to the AI before the green: its line out of the garage

Checked against the real game (recording 032): the car down Jacksonville500's lane holds its line 7. Left: the player's
car handed to the AI before the green leaves its garage on the grid's parity line (recording 031: line 7); the port, which
gives that car no grid number outside a race, keeps the dry line (`spec_garage.md` §9.6). The user's real-game check (22 November
2026): handed to the AI before the green, the car does not move from its garage until the green, then leaves, as the
port does; only the line out is left.
Checked again by the user (27 November 2026): handed before the green, the car stays in its garage until the green,
then leaves as any AI car does and joins the track.

### A field AI car's way out of its garage against the real game

The real game's recordings of a way out of a garage are all of the player's car handed to the AI (Brianza_JR 027 to
030, Montreal 015): at the player's garage of Brianza_JR the car is off the road by its AIW widths and keeps the 0.8
cap. A field AI car's garage there is on the road (its nose 9.25 to 9.50 m from the lane's line, the road's edge + 1 m
9.50 to 9.80 m), so it leaves at full throttle: 6.6 m/s at the end of the `GarageDepth` straight in the port (manual,
"AI: the launch holds the engine's speed (the game's rule)"). Record a field car leaving its garage in the real game
(the telemetry plugin's scoring stream, `rfvita_scor_<n>.csv`, a practice with AIs at Brianza_JR) and compare its speed
at the end of the straight and its contacts with the pit wall.
The user's look at the real game (27 November 2026): it depends on the car; the AI cars leave their garages gently and
speed up once on the lane's line. To find: the game's rule that makes that start gentle (the port's car is at 6.6 m/s at
the end of the `GarageDepth` straight), still best with a recording.
Read again on 27 November 2026 (manual, "AI: the launch holds the engine's speed (the game's rule)", its last part): the
way out (`sub_427C50`) and the straight's state (`sub_42C020` cases 7 and 11) set no speed nor pedal; the launch at the
idle's torque is the one car-dependent rule found. Measured at the end of the 4 m straight (the journal's `lane: ...
garage-out`, `lanelog`): OWChallenge06 5.4 to 6.9 m/s, SRGrandPrix05 4.6 to 6.0, NSCRS06 4.0 to 4.9, RALLYWORLD4 2.8 to
9.1. Needed: a recording of a field car leaving its garage (the plugin's scoring stream, its car named), to compare its
speed on the straight and in the turn into the lane.

## Animated pit crew (a port feature)

Labels: pit crew

The port draws an animated crew from the crew sets it ships in `packs/pitcrew/` or from a player's own (manual, "Animated pit
crew (a port feature)"): the game has none, so each item below is the port's own work, with the game's rule where the
game has one. A change to the pack of `packs/pitcrew/` keeps its licences and credits (`packs/pitcrew/LICENSE.md`).

### The animated crew's cost on the console

Labels: Vita

On the Vita the player's car's crew is drawn from the set's light model (`~Pit Crew Low Model` 1) and the AI cars have
none (`~AI Pit Crews` 0): their cost on the console is only estimated from Vita3K (about 0.15 ms of CPU and 0.75 ms of
GPU per crew in view: manual, "Animated pit crew (a port feature)", its "Cost"). Measure the `prof pitcrew:` and `perf:`
lines on a console with the player's crew, then with `~AI Pit Crews` 1 while a full field stops, and choose the Vita's
values of both lines from the figures.

### More crew sets

A historic crew, and a stock-car stop whose two changers cross from the right side to the left one (the clips the
current sets were made from have none). A new set needs only its folder, `crew.ini` and its models (their format:
manual, "Animated pit crew (a port feature)"); a new step or role kind needs `crew.c`.

## Sessions

Labels: sessions

### The game's guard that holds a car in its garage at a session's end

The real game (the user's check of 27 November 2026): a car that has not left its garage when a session outside a race
ends cancels its outing and does not move. The port follows the observation at both values of `~Session End Like A
Race` since then (below in "Done"), but the guard was not found in the executable (`spec_stands.md` §12.8: the exit's
functions read no phase nor end time; the AI's tick runs a garage's states only while the car has a current waypoint,
+0x5684, and nothing found clears it at the end). Find it, to know its exact edge: a car whose way out began just
before the end (on the straight out of its garage, or in the lane), and the player's car handed to the AI in its garage
after the end (the reading: it goes out).

## Damage

Labels: physics, game difference

### The hub damage against the real game

Since 24 November 2026 a big hit near a wheel that stays on moves its hub as the port's choice `~Hub Damage` (manual,
"The deformation's suspension and hub (port choice)"): shifted along the push, turned by the hit's moment, rubbing then
locked. Its values (`~Hub Damage From` 0.5, `~Hub Shift` 0.1 m, `~Hub Turn` 6°, `~Hub Drag From` 0.75, `~Hub Lock
From` 1) are on the game's own measure of a hit (its bend's x) but chosen, not read. To set them from the world: a
recording of a real car's suspension after a crash (wheelbase and toe changes against the impact's speed), or the
user's feeling of the cars after hits in the port. Not done: the 40 Hz wheel point the damage and the wheel against
wheel contact read stays the game's (the hub's static place, `spec_contact` §17.2), a moved hub is not seen there; the
AI's tyre has no camber, its hub's camber is drawn only.

### Soft pieces: what remains (after the panels and the pieces torn off by the air)

Since 24 November 2026 the soft pieces are rigid panels joined by hinges (no face stretched), a hanging half takes the
air and tears off at speed as its own object, and what leaves the car takes its lift, drag and weight (manual, "Panels,
hinges and pieces torn off by the air (port choice)"). Left: the simulation's hanging half is still a quasi-static
pendulum (the drawn panels flap on their own; panels in the simulation would make them one); a free piece's panels do
not meet the ground (they bend from its object's landing only); a half's object takes its contact points from its half of
the piece's first mesh; a `DEBRIS`'s half torn off stays off at a repair (as a `DEBRIS`); the Vita: the panels stand
(`~Soft Pieces` 0) and an AI model has no panels (`~Deform AI Cars` 0), so an AI car's half torn off is not drawn there;
the strengths and the air's pressure on a half (`~Part Hinge Strength`, the flapping half's `q A`) to check against the
user's feeling; the panels pass through the body (no contact with it: a hanging half crosses the gearbox); the groups of
triangles of the body or of an instance that never comes off that touch only pieces (none in the vanilla cars, 345 of
the mods' models: test word `denttest`, `spin: islands census:`) stay on the car when the pieces go (many touch the body
through a gap the model leaves: a rule from the meshes alone would take the body's front away with a bumper);
`~Soft Seam Tear` (0.03 m) to check against the user's feeling. Since 25 November 2026 the replays draw what the live
drawing showed (manual, "Soft pieces in the replays and at the monitor (port choice)"); left there: the safety car's
records are not written in the files (as its hubs); a car driving with a hanging or half wing makes about 20 records a
second (1.4 KiB a second of the recording before its gzip, about 5 MiB an hour, and as much again in memory for the
instant replays: the manual's cost): a lighter coding (deltas against the last record, a coarser tolerance where the
panels only flutter) if the user finds the files too big; the user's eye on the three replays against the live race
(the trailer's storm race).

### The repairs against the real game, the cars reset in their garage by the AI's stops

Since 28 November 2026 the port follows the game's two repairs of the body (manual, "The car repaired back at the
monitor (the game's rule)"): back at the monitor, and at the getting in, the body is whole (seen in the real game);
a repair at a stop only trims the dents to 7.5 cm. To see in the real game: an rTrainer (`DefaultLimit` 1 m) or the
SSTR's 360 Challenge Stradale (2.5 m) hit hard at the front, a stop with Repair Body: the dents shallower but still
there, the HUD's damage at its first level where it was at the second. Left: the game resets with its first argument
0 a car whose stop puts it in its garage for good (`sub_4292C0` event 6: an AI car finished, the player's car handed
back by the AI) and every AI car at the session's simulation (`sub_4C0F30`): its physics read again from its files and
its body repaired. The port parks those cars as they are (their damage and, with `~Deform AI Cars`, their dents kept);
and that the reset mounts a wheel torn off again and straightens a bent one is deduced from the files read again
(`spec_deformation` §12), not read.

### A bent wheel against the real game

Since 23 November 2026 a bent wheel turns as the game's (a bent front wheel toes in on both sides: manual, "Bent wheels:
the turn of the bend (the game's rule)"). Compare with a recording of the real game (telemetry plugin): an F1 2000 or
an rTrainer on a straight at a steady 100 km/h, hands still, before and after a hit that bends the right front wheel,
then the left one (a wall at 40 to 60 km/h on the wheel): the steering angle needed to go straight, the yaw rate, the
front wheels' lateral forces.

## PC precision

Labels: physics, PC

The multibody model is in double on the PC since 20 November 2026 (`PORT_MULTIBODY_FLOAT`), and the rest of the
player's car where the game keeps double too (`PORT_PLAYER_FLOAT`, `simreal.h`): its tyres, legs, aerodynamics, engine,
aids, drivetrain (with the game's lock rule, on both machines), bent wheels and head, since 21 November 2026 the fields
it shares with the AI's object (`PR_PAIR`), and since 27 November 2026 the setup's constants it shares with it (masses,
CG, inertias, springs and dampers, the tyres' and the engine's file values) and its brakes, aerodynamics, controls, CG
and tank and the session's time its step counts, its own constants as the game's doubles and its discs in kelvins; the
contacts and the damage are float, as the game's collision object; the AI's dry weight and the session clock's readers
take the game's doubles, a line's crossing its time within the tick, the formation's and the caution's readers the
clock's double at 24 bits, the AI's reset its 5 s grace (manual "Multibody in double precision on the PC";
`spec_multicorps.md` §20, §21, §24, §27, §28, §29, §30). What remains:
take the game's doubles; the aids take the game's floats with their operands, their line point and their two headings
the game's forms, the jacks' anchor its order (manual "Multibody in double precision on the PC"; `spec_multicorps.md`
§20, §21, §24, §27, §28, §29). What remains:

### The aids' rules read with their floats (both machines)

Read in the exe on 27 November 2026 while porting the aids' floats (`spec_multicorps.md` §29), and not ported: rules,
not widths, so they are for both machines (the Vita's float code was kept to the bit):
- **Autopit's traffic** (`sub_57BE30`): rho is the other's velocity on the car's 3D rear axis less **the car's speed
  |V|** (the port: its speed along the nose in the ground plane), the window (0 to 25 m ahead, under 3 m aside) on the
  car's 3D axes measured from its CG (the port: from the car's origin, in the ground plane).
- **Autopit's exit at red**: its objects measured from the CG's floats with the nearest waypoint's direction, the
  first object's distance stored as a float (the port: from the car's origin, `race.c`'s direction).
- **Autopit's pull towards the stall**: the nearest waypoint's perpendicular alone (the port interpolates it with the
  neighbour's as the half offset).
- **The lane worker's wave** (`race.c` `aid_context`): the game tests its float time + the float 0.1 against the
  clock's float, the port counts the time since; the stall's heading from its matrix (`sub_60BE80`), the port's from
  its yaw.
- **Brake Help's V_ref**: the game interpolates whatever the neighbour's speed (the port's profile gives -1 where it
  has none and the port then keeps the nearest's).
- **Steering Help 3 in the lane**: its factor from the garage spot measured from the CG's floats; the car's AIW point
  `sub_595520` (Autopit's stop) not read; the wetness' cache (slot 2) not read; the jacks' points rotated in the
  game's order (z, y, x), the port's `PTO_WORLD` in x, y, z everywhere.
Port each with a harness test where one exists (`aids <veh> autopit`, `RIVAL`; `sh` with `LVL=3` in the lane), the
Vita's results measured as the PC's.

### The session clock: the vehicle's step instant, the formation's late joiners (both machines)

Read with the crossing's time (`spec_multicorps.md` §30; manual "Multibody in double precision on the PC", seventeenth
part) and left:
- **The step instant.** The game's vehicle step instant (+0x286C, the crossing's time's base) is the physics' own time,
  its count of steps of 1/360 s as a double (`sub_4625A0`, `dbl_698948`), which follows the session clock without being
  it; the port takes its tick's session clock. Measure where the two part (a long session, frames longer than a step)
  before porting a second clock.
- **The formation's late joiners.** `sub_486690`, in the formation's phase: past the phase's time +0xB4 + 4 s (an exact
  comparison of the double), every car of the list not in a file joins one (`sub_4823F0`, `sub_482250`) and the
  upkeep runs at once (+0x754 = -10). The port's files are made at the formation's start (`ai_form_begin`) and its
  `g_form_t0` is read by nothing: read what +0xB4 is (the phase's start or the formation's), find a car the files miss
  (one out of its garage late), and port it.

## Menu themes (a port feature)

Labels: code, ui

The menus, the monitor and the loading screen drawn by themes in Lua (`~Menu Theme`; manual "Menu themes (port
choice)"; [MODDING_THEMES.md](MODDING_THEMES.md)). The system and Pit Wall are done (see "Done"). What is left:

### The themes B to I

Paddock, Timing Board, Telemetry, Engineer, late-90s Retro and Computer desktop, each a folder of `themes/` (the user's
designs of 28 November 2026; "Y2K" set aside by the user). Each covers the 158 pages: its own layout for the pages that
matter to it, its generic layout for the others (Pit Wall's `generic.lua` as a start), the 3D car on its choice of the car,
the eight languages, every class of screen, its `themetest` clean.

### A theme's own on-screen keyboard and the car's menu of Escape

The port's keyboard (the PS Vita without its system dialog, a PC played with a pad) and the car's menu of Escape are drawn
as the port draws them under a theme: a theme draws neither yet (a theme can close the keyboard, `ui.typing(false)`).

### The car's whole sheet outside a session

`car.sheet()` gives what the vehicle page's own reading of the HDV and its engine gives (power, torque, mass, the tank,
the gears, the rev limit, the torque curve). The wheelbase, the tracks, the tyres' radius and the gear ratios need the
suspension's, the tyres' and the gear files' readers outside a session, cached by car: none does it yet (low priority).

## Code and content

Labels: code

### A device lost in the rain: the losses that remain (PC)

Seen by the user on 25 November 2026 (PC manual, "The first loss: a map's place outside the table", "The losses of
25 November in the evening, and the crash at the next load" and "The low address of the losses: what held it"): first
losses in the rain (rF3 at Brianza_ItalianGP, 3,440 x 1,440, 8 samples) of two kinds: an invalid read at a 53-bit
address (`0x0018...`: a texture read through something that is not a handle) and one at a low address (`0x4bcc000`).
With `Robustness=7` the first kind did not come back in three sessions; the low one did (`0x4bce000`, a write then a
read in one practice in the rain), which the bounds do not cover. In a race like it nothing is bound or let go of after
the load, and nothing was ever bound at that address. To do: the user plays with `Checkpoints=1` (and `Robustness=7`)
in `rfpc.ini`; the next loss names the object whose range held the address and when it was let go of, or says that
nothing held it (an address worked out from a base of 0, and the objects that large). The first session with both
(26 November 2026, main c155ae5: rF3 at Brianza_ItalianGP, Weather mode 6, 65 minutes of one practice, rain until
about t=2,500 s then the track drying, nine pit stops) lost nothing: 1.38 billion checkpoints, 2.76 billion checks of
the draws' addresses and maps, 0 wrong. Keep both on for the next sessions until a loss or several clean hours.

### A big mod's shaders and materials: what remains

Found by the test word `matsurvey` on rFactor Shift Street Ultimate Renewed's 1,330 cars (manual, "A big mod's
shaders: files below ShadersDir, every block, every define, entries named by a macro (the game's rule)"):

- A mod program's sampler `sN` reads stage N of the material's level, whatever the stage's type
  (`spec_shaders_restes` §3, point 4); the port binds a mod's maps through the seven roles of its own families (base
  and three detail maps, one specular, one bump, one cube): a second bump or specular map, or an eighth stage, gets
  no map (4 cars, 10 stages by `matsurvey` of 5 December 2026: the SSTR `GENERIC...T0S0N0CUBET1N1` blocks' second
  normal map, the Ferrari 458's and the three Gallardo LP560's; on the tracks, the SRPL
  skid and terrain blocks, with up to five specular or seven diffuse stages). Needs the maps of a mod material by
  stage, in `spin.c` and `track.c` and in `shader_bind_lit`.
- A picture (TGA, BMP) on a cube stage: the game reads it into the cube's face +X only (`sub_5F3BF0`), the other
  faces' content not observed (`spec_materiaux_textures` §9.2, M); the port keeps its black cube. 235 stages in 57
  of SSTR's 1,330 cars (`REFLECT.TGA`, `SPECULAR.TGA`, `BLACK.TGA`...), none in RallyWorld since a cube stage takes
  its name's 2D texture when a 2D stage made it first (see "Done", 28 November 2026). To look at in the real game
  first: a car of this list seen with the sky to its right (+X).
- A 2D DDS on a cube stage whose name no 2D stage made first, the game's filled cube (see "Done"): magenta of alpha 0
  for a DXT3 / DXT5 file, which no picture of the real game has shown yet. 105 stages in 51 of SSTR's cars (the 2000
  Impreza's `EMZONE_CROME.DDS`), 80 in 39 of RallyWorld's. To look at in the real game: one of them seen from outside,
  a magenta tint in its reflection?
- A 2D stage whose name's texture a cube stage made first (`sub_5D1B20` takes it as it is): 88 stages in 59 of SSTR's
  cars, 32 in 32 of RallyWorld's, counted by `matsurvey`; the port draws them with their own 2D map. What Direct3D
  gives a cube texture sampled with two coordinates is not measured.
- The Qashqai 2010's default skin is its first entry, `Skins\Qashqai_Black.dds` (a black map), its `DefaultLivery`
  `Qashqai_Solid_Red.dds` being in `Teams\`, not an entry (`spec_modeles_voiture` §6.4.2). To look at in the real game
  with a new profile: the Qashqai's skin in the showroom.
- The console: the mod's 468 blocks are made when the shaders are read, as on the PC; not tried there.

### A texture not found or refused: the game loses the whole GMT

Read on 5 December 2026 (manual, "Every texture file the game reads", `spec_materiaux_textures` §12.1): when a stage's
texture is not found, or D3DX refuses its file, the game's GMT load fails ("Error loading global material", then the
mesh freed): the whole GMT is not drawn, not only the stage. The port draws the GMT without that map, and `log.txt`
names the file once ("texture: ... not found" or "found, not read"). Cases: the stock Panoz `EspGTR1`'s `LEDLF`
(`ledred`, a name without extension, 15 cars; `panoz_common.mas` holds `LEDRED.BMP` and `LEDRED00/01.BMP`), and the maps `matsurvey` and `tracksurvey` list as not found or not read in the mods. To decide
with the user, after a look in the real game at one of them (does the Panoz lose its LED mesh?): follow the game (a
part disappears) or keep the port's way as a `port.h` choice. What an instance draws without that GMT is not read yet.

### The view distance against the real game

The rule of the vehicle cameras' far plane (Done, "The view distance of the track's SCN") is read in the executable
only. To look at in the real game: at Brianza_JR with the rTrainer (OWChallenge06), swingman, on the grid looking down
the main straight, the end of the straight and the trees around it must be drawn beyond 500 m (the SCN's 1,500 m, not
the `.cam`'s 500 m); at Orchard_Lake_RC (SCN 1,000 m) with RallyWorld 4.0's RS5 in its cockpit (10,000 m in its `.cam`),
nothing farther than 1,000 m. Also left: the grid walk of a cinematic script takes its `TrackingCam`'s planes and
`LODMultiplier` without Auto Detail Framerate's f in the game (`sub_55BAF0`, `spec_reglages` §4.4); the port's draw
applies f to every main view (no difference while `Auto Detail Framerate` is 0).

### The rain under the cars: what remains (PC)

Left by the cars' cover maps (manual, "Puddles, reflections, lamps in the rain and splashes (the port's own)", `~Rain
Car Shelter`; every car within 768 m of the eye since 27 November 2026, below in "Done"): a car beyond 768 m keeps the
wet look's first rule (its side windows under a pixel); in the rings, a band of up to four texels of the first map's
size on screen along a higher surface's edge (the bonnet at the windscreen's foot) is taken as covered; the user's look
at a wet race from the TV cameras, the field spread out.

### The colour grading: what remains (PC)

Left by the colour grading of 5 December 2026 (manual, "The colour grading, bloom and glare (port choices)"): the open
sky about the camera, which the weather mod measures (16 probes about the camera: 0 in a tunnel) and the port takes as 1
in `~Grade Light Colour`'s degree, and with it the mod's flash at a tunnel's exit; `~Grade Light Colour` at its PC
value 1, for the user to judge on the captures (the light's colour kept: the shade bluer under a low sun, the sunlit
faces orange); its costs at 3,440 x 1,440 and on a mid card, estimated only (PC manual, "The sky's effects: costs"). No
slider: the mod's realism, soft look, dazzle and style stay at its defaults.

### The reconnaissance's states 17 and 25 against the real game

Ported from the reading (manual, "The formation's states in the reconnaissance and the grid slot's branch"): the car
handed to the AI during a reconnaissance drives the formation's state, its file law reading the cars parked in their
garages. Record the real game as `spec_formation.md` §9.6 says (a follower, the pole, a formation race) and compare the
speeds and lines.

### The formation's first lap from the grid against the real game

At Brianza_JR with `~AI Parks On Its Grid Slot` at 0 (the game's formation, `spec_formation.md` §9.7), the port's pole
crosses the line 1.8 s later than the real game's recording 042 at the end of the first formation lap (102.8 s against
101.0 s), then laps within 0.5 s of it at Vf. Compare the start from the grid (the file law's first seconds, 18 to
21 m/s at 20 s against 16 to 19) with the recording, car by car.

### Names in another ANSI code page or a dictionary's locale

Left by the names with a byte above 126 (27 November 2026, below in "Done"; manual, "Names with a byte above 126: a stage's texture, a MAS member, a loose file (the game's rule)", "What
remains"): the game reads a loose name in the system's ANSI code page, the port in page 1252 on both machines (a
Windows with another page: none tested); a dictionary's `__OSC_LOCALE_STRING` would fold the bytes 128 to 255 in the
texture registry and the MAS members, where the port keeps the C locale's rules (no installed dictionary sets one).
How the PC would follow the system's page through `plat.h` (the Vita keeps page 1252) is in the manual's "What
remains": the conversion of a non-UTF-8 segment and of a listing's names in `CP_ACP`, and the comparison of listed names
with its index's key as a platform function (two-byte pages); to be checked on a Windows in another page.

### A car standing in a file's way at the formation's end

At Brianza_JR with `~AI Parks On Its Grid Slot` at 1, a car standing on a slot that the cars of its file still have to
drive through (the human player who stays on his slot, test word `nopad`: slot 10 in the inside file's way) is met by
them: the formation's states 24 and 25 avoid no car (the game's rule, `spec_formation_stop.md` §2). They push it
forward (18 to 29 m) at 4.5 to 9.7 m/s, one is set off its slot and put back, and the lights wait for the quarter's
rule (125 to 142 s instead of 115 s). Decide whether the port's profile (manual, "Formation before a standing start on
an AIW without the slots' branches: the real game and the port's choice", `park_speed`) should also stop a car behind
a car standing in its way, and check how the real game's AI behaves there on a track whose slots have their branches.

### The port's force feedback: what a wheel must confirm (PC)

Labels: PC, code

The port's model (manual, "Force feedback: the port's model" and "Force feedback: the wheel let go, the loop closed at
the device"; PC manual, §45) was checked by its curves and the harness's closed loop only: no device received a force in
the tests. What remains: the user's wheel (a direct drive Cammus) on the checklist of the PC manual's §45 (the feel at
the limit, the locks, the kerbs, the parking effort, the fades, the latency at the user's frame rate; the wheel let go at
rest and at speed, at every effects level; the `prof ffb:` line with a real USB device); the launcher's calibration on a
real wheel (PC manual, §46: measured only on the wheels on the desk; the half turn's reading, a real drive's dead zone
and filter, a maker's software spring, the table of peak torques); the steering per car on a real wheel (PC manual, §47:
the soft stop's firmness and its rebound, the drawn wheel 1 for 1, the power steering's feel; the AIs' drawn wheels
keep Steering Wheel Range); the calibration that adapts to the wheel's software (PC manual, §49: its travel of a quarter turn each way on a real base, its software's spring and damping taken off, the scenarios' loop stiffness and parking effort, "Your software's power"); the steering pack's values that are only deduced from a category or a likeness
(`packs/steering/README.md`: the GTR-1's rotation, the Howston, ZR, Rayzor, Venom, Rhez and rTrainer, the NSCRS cars'
ratio), for a better source; the target response on a real wheel (PC manual, §48: the report's graphs, a real
drive's curve, resonance, noise and updates; the rotation Windows gives, tried on no real wheel; the PXN client's
wheel, its machine gun reproduced only on the desk's PXN kinds); the force per car's feel from one car to another
(§48.3: automatic, the span 11/6 and the exponent 0.24 made from the base game's cars, to be judged in the hands);
a gear wheel's minimum force and friction compensation (a negative friction coefficient: whether the device's driver
takes it); the twist's yaw part (turn slip, the brush model) and the patch's stiffness against a measured tyre; a mod
whose HDV would describe a power steering (none of the 1,782 installed HDVs does: a modder's steering.ini can,
`docs/MODDING_STEERING.md`); the kerbs' feel at tracks whose TDF
gives their rumble strips no relief; the wheels pack on real wheels (PC manual, §51: the recognition of each brand's
bases, whose product names were seen only for a CAMMUS DDWB, a PXN VD6 and a Logitech G29; the values that come only
through a search's summary of a maker's page or a retailer; the bases with no identity in a source, the Logitech PRO,
the Thrustmaster T150, TMX, T-GT and T818, the Simucube 2; a sine-only firmware's vibration, a driver that refuses the
device's gain; the half turn taken by a wheel's button).

### The commands' last cases against the real game

Ported from the reading (manual, "Commands: where each acts in the car, in the pause, at the monitor and in an instant
replay, checked key by key"; `spec_commandes.md` §22): check in the real game the points of §22.7 (R with RECORD
REPLAYS Off and On, the cameras at the monitor, the aids in the pause, Pause at the monitor after the green). Left:
Restart Race pressed in the pause; why the game's dictionary leaves the box of Escape's lines in English (the user's
picture: a French game, its monitor in French; the port draws them in English since 27 November 2026, `spec_commandes.md`
§22.9). A race paused at the monitor after its green (the reading
refuses it, `sub_48F620`; the user's check, "Suspendu", was a practice's: the monitor says "Paused" only outside a race).
The pause and the box, the monitor's pause: done (below in "Done").
The pit speed limiter (manual, "Commands: the pit speed limiter, available or not (the game's rule)";
`spec_commandes.md` §23.9): the command on a car without a limiter and on one with, the ignition off. "Pit Speed
Limit:" shows 80 entering the lane, and Autopit and the limiter left on at the lane's exit are the port's (27 November
2026): done (below in "Done"). The speed it holds: about 76 km/h and a little more under the 80 km/h limit in the
real game, where the port's limiter, the game's law read again, holds the rF3 at 78.4 to 78.5 km/h in 2nd to 5th gear
(the rTrainer 78.1, the Formula IS 78.2, the Hammer 77.1; test word `limitdrive`, `spec_commandes.md` §23.9 point 8). To
settle what the 2 km/h are: the car and the gear of the real game's run, and a recording of the telemetry plugin in
the lane with the limiter on (revs, gear, the driven wheels' rotation, speed), against the port's same run.
The user's checks in the real game (27 November 2026): R with RECORD REPLAYS Off does nothing (as the port); the
monitor's cameras and its replay are as the port's; in the pause (P, or Escape in a session: the box "Exit To Monitor,
Instant Replay, Cancel", picture `captures/real_game_1127b`) the aids can be changed and the headlights switched, the
horn does not sound; the monitor can be paused after the green and even before it, its session's time reading
"Suspended" ("Suspendu", picture of a practice); the limiter never switches off by itself, but with the Autopit aid the
AI drives the car in the pit lane only and, out of it, gives it back to the player with the limiter switched off.

## Menus

Labels: menus

(The vehicle page and the player page of 21 November 2026 are done: see "Done".)

### The garage's BASIC page against the real game

The rows' "Custom" (Perso) and the first drag: done (27 November 2026, below in "Done"). Left: the estimates' model.
The user's pictures of the real game (27 November 2026, Brianza_JR, the car not named): 250 km/h, 1.15 g and 10.62 s
from 0 to 150 km/h at the page's opening, 266 km/h, 1.15 g and 11.32 s once the gear bias is at its far right. The
port's texts come from its own estimate on the prepared car (`physics.c` `phys_estimate`; the rF3: 193 km/h, 1.34 g,
11.31 s, then 228 km/h, 1.34 g, 11.38 s). The game's procedure is read (`spec_garage_moniteur.md` §5.5: the midpoint
integration, the 0.135 m/s steps, the lateral g on a 100 m radius); port its model of the car on the garage's current
settings (`sub_5B4910`: the driving force of the best gear, the engine's table `sub_5A9E80`, the wings, fenders and
radiator at their notches `sub_5B4460`, the driven tyres' grip with their load curve `sub_583FB0`, the drag and the
rolling resistance; `sub_5B45D0`: the four tyres' lateral force with the load transfer), name each field of the
garage's vehicle data it reads (the object at `dword_B1E7C0`), and check it against the real game's numbers with the
car named. Pictures kept outside the repository (`captures/real_game_1127`, the port's `captures/realgame_1127_port`).

### The showroom's sky against the real game

Labels: menus

The showroom's sky is drawn as every view's (28 November 2026, below in "Done"; manual, "The showroom's sky, drawn as
every view's (the game's rule)"). Left:

- To look at in the real game: the Shift Street showroom with the yellow Alpine A110 no. 22 (`110022.veh`), turned
  until the test track's trees are behind it: the sky's picture, colours and brightness against the port's (the `SKY`
  material's `BSKY.DDS` stages, `L2DiffuseT0lerpT1`, as the port draws them outside a session).
- A showroom view written `Clear=True` would be cleared to its `Color` by the game (`sub_5FF900`, `spec_ciel` §2.5);
  the port's showroom never clears its colour. No showroom a series uses says so (only SSTR's unused
  `LaFerrari_RS__temp\Vview.scn`): to port with the first one met.

### The showroom's level of detail against the real game

Labels: menus, game difference

The port's showroom draws a car part when its LOD range holds the turntable's distance (5 m, 0.5 to 20 m with the
mouse), the view's `LODMultiplier` left out (`spin.c` `draw_pass`). The game's formula multiplies LODIn and LODOut by
the view's multiplier (`spec_modeles_voiture` 3.8.4, item 3: LODIn·g·m < d ≤ LODOut·g·m; the turbine pack's view has 10) and
measures d from its own showroom camera. The test word `partsurvey` (5 December 2026) finds 24 parts of 20 Shift Street
GEN outside their range at 5 m with no other level of their instance drawn: steering wheels (`SLR_SWHEEL.GMT`,
`EVO8_SWHEEL.GMT` 0 m, `FERRARI_F50_STEERINGWHEEL_LODA.GMT` 0.5 m, `LOLASWA.GMT` 2 m), driver dummies (`SPINDUM.GMT`
1 m), `MONTREAL_SUSPENSION.GMT` (5 m) and the Morgan 3 Wheeler's rear tyre (`MORGAN_RR.GMT`, 0 m). Read in the exe
which multiplier and which distance the spinner's view uses (`sub_4E8190`'s scene, its first view), then port it; look
in the real game at the Mercedes SLR's steering wheel and the Morgan's rear tyre in the showroom.

### A series' own showroom that names `shared.MAS`, in the real game

Labels: menus

The turbine showroom installed as Shift Street's own `Vview.scn` (the game's path, the tester's case of 5 December
2026), like SSTR's own `VviewDEFAULT.scn`, names `shared.MAS` before the car's lines: Shift Street's `shared.mas` gives
its `WCCARBODY.GMT` of 6 triangles and its `GENERIC_CARBON.GMT` in place of the own meshes of 75 GEN (manual, "The
showroom picked (port choice)", its game's path). The port shows that, as it reads the exe's rule (`sub_4E8190`,
`sub_5DE270`). To look at in the real game: the turbine's `Vview.scn` and `Showroom.MAS` in its `Shift_Street` folder,
the Mercedes E500 in the showroom. Whole there: read the exe's order again and port it. Bodiless there too: the pack
(`Mods/Showrooms`) is the way to that scene with whole cars; a port choice could give the series' own scene the
pack's order (a difference from the game, the user's decision). The same scene there should paint the Ford Mustang
Homemade Gymkhana 7 1965 magenta (5 December 2026: `shared.mas`'s `SPECULAR.DDS` before its own `SPECULAR.TGA`, the
game's `.DDS` first over the whole window; manual, "The showroom picked (port choice)").

## Multiplayer

Labels: multiplayer

The port's multiplayer is being built (steps 2, 3 and 4 on the PC done on 1 December 2026; step 5 on 3 December 2026;
the cheating step's plausibility checks and re-simulation the same day; below in "Done"). Its plan, step by step, is
[MULTIPLAYER.md](MULTIPLAYER.md), from the project author's decisions and the game's rule read in `spec_multijoueur`
(step 1, done on 1 December 2026, below in "Done").
One item per remaining step; each step builds on the previous one and is tried as `docs/MULTIPLAYER.md` says ("How
every step is tried": two `rfpc` on loopback, a loss and latency simulator, fuzzing).

### The upgrade codes of the multiplayer

Labels: game difference

Done (1 December 2026, "Done" below: the step 2's rest): the codes in `JOIN` / `READY` and `VEHICLE`, the comparison of
a returning driver's code, Fixed Upgrades' class package (`spec_multijoueur` §9.4), each car's physics, body, cockpit
information and sounds those of its code on every machine, the results' `<UpgradeCode>` the same on all.

### Multiplayer step 3: mods downloaded when joining, passwords

Done on 1 December 2026 (MULTIPLAYER.md, "Step 3: what is built" and "Step 3: the rest"; the manual's "Multiplayer
(step 3)" and "Multiplayer: the rest of steps 3 and 4"; "Done" below). What remains: the trial on two PCs (the
author's tester: the LISEZMOI of the test package).

### Multiplayer step 4: the list on the Internet

Done on 1 December 2026 (MULTIPLAYER.md, "Step 4: what is built", "Step 4: the rest", "Step 4: the rendezvous", "Step
4: IPv6" and "Step 4: Windows' firewall"; the manual's "The Internet list (step 4)", "Multiplayer: the rest of steps 3
and 4" and "Multiplayer: the connection without setting anything"; "Done" below). What remains: the trial between two
Internet lines (the author and his friend: the LISEZMOI of the test package).

Done when (kept): a server behind an ordinary home router appears in another line's list and that player joins it
(tried on the loopback through simulated NATs; the Internet's trial is the author's).

### Multiplayer: downloads from several sources, before joining

Labels: multiplayer

The downloads' speed is done (2 December 2026, "Done" below); what remains of the author's list (MULTIPLAYER.md, "The
downloads' speed", "What remains"): the pieces of one archive asked in parallel to every player of the session who has
it (a link between two clients, introduced by the server and punched as in step 4), then to nodes of the DHT that
announce it under its SHA-256; a server's archives named in its answer to the list and a download made from the list
before joining (a connection for the files only); a probe of the path's MTU (segments of 1400 bytes, back to 1152 at a
black hole).

### Multiplayer step 5: host migration, reconnection, dedicated server, remote administration

Done on 3 December 2026 ("Done" below; MULTIPLAYER.md, "Step 5: what is built", "Step 5: the dedicated server and its
votes", "Step 5: in sync", "Step 5: no migration on a dedicated server", "Step 5: the two machines' return", "Step 5: the
host's own car" and "Step 5: the inventory"): host migration, reconnection, the administrators by a key, the commands
sealed, remote administration, the dedicated server and its votes, the cars in sync; a server of the dedicated program
never moves (the author's rule of 3 December 2026; the dedicated server as a player's server's backup dropped the same
day); two machines whose line was cut come back to the first server; the host's own car at a hot swap. What remains:
the trial on two or three PCs (the author's tester: `LISEZMOI_multijoueur.txt` of step 5, of the dedicated server, of
the sync and of its end).

Done when (kept): a dedicated server runs a day of sessions with players joining and leaving, and two machines whose
line was cut come back to one server (the second tried on the loopback; the day of sessions is the tester's).

### Multiplayer step 6: the PS Vita and Android in the same races

Labels: Vita, Android

What remains: MULTIPLAYER.md's step 6. The sockets of `plat.h` on the Vita (then Android), the pages on their
controls, the platforms' filter, the Vita's limits (`~Max Opponents`, `~Texture Max Size`, memory) applied and shown
before a download, the host's simulation-changing port choices imposed; a Vita or Android device joins, never hosts;
its own car runs on it, in its own precision, and the others show it like any remote car; Android's sockets in both
families (IPv6 is built on the PC: MULTIPLAYER.md, "Step 4: IPv6"; the Vita stays IPv4).

Done when: a Vita (Vita3K, then the console) races a PC host and a PC client on the LAN through a whole race, its car
shown on the PCs and theirs on the Vita within the game's extrapolation and springs under the simulator's ordinary
profile; whether the Vita's float physics of its own car is felt against a PC's is measured and written down; a
Vita's honest windows judged equal by a PC server's float copy of the physics (MULTIPLAYER.md, "Cheating: what
remains").

### Multiplayer later: incremental mod updates and BitTorrent

Labels: later

What remains: MULTIPLAYER.md's "Later". Each archive's manifest of members (path, size, SHA-256), the client fetching
only the new and changed members and rebuilding its archive locally (unchanged members copied raw, the old archive kept
until the new one is checked by the port's reader); a solid 7z converted to zip once; distribution by BitTorrent by
hash as an option. The same security rules as step 3.

Done when: a server with a newer version of a mod a client has sends only the changed members, the client's rebuilt
archive equals the server's member for member, and an interrupted update leaves the old archive usable.

### Multiplayer later: cheating, plausibility checks and re-simulation by sampling

Labels: later

Both parts done on 3 December 2026 on the PC ("Done" below): the plausibility checks (MULTIPLAYER.md, "Cheating: the
plausibility checks", "Cheating: how it was tried"; manual, "Multiplayer: the cheating checks") and the re-simulation by
sampling (MULTIPLAYER.md, "Cheating: the re-simulation", "Cheating: how the re-simulation was tried"; manual,
"Multiplayer: the re-simulation"). What remains (MULTIPLAYER.md, "Cheating: what remains"): a Vita's car judged by a PC
server (the copy of the physics in float, with step 6); what the copy cannot replay yet (a contact with a car or an
object, the port's water on the track, the pits, Brake Help, the tables' draws), each such window refused, confirmed by
the server's own view or counted; the trial of both parts on two PCs (the author's tester: `LISEZMOI_multijoueur.txt` of
the cheating step).

Done when: an honest Vita client is never flagged through a whole race on a PC server under the simulator's profiles,
its windows judged equal, and the trial on two PCs gives no report.

## PS Vita

Labels: Vita

### Corrupted textures and slow menu after a race

Cause found and fixed (26 November 2026, below in "Done"; manual, "Return to the menu after a session on the console"):
Vita3K no longer stops at the return to the menus and the menus come back whole after each of three sessions. To
confirm on the console: a short session, then the menus, two or three times in a row: the menus and the showroom's car
whole; in `log.txt`, each `mem 180 menu frames after leaving the session` line with `blocks waiting for the GPU 0`,
`buffers that gave their block back` above 0 and growing, and its `gpu free` near the one before the first session (the
run of 20 November lost about 43 MB); the `texture cache: 1 car models loaded in N ms` line after each session and the
`perf menu:` line of that block (its longest frame: the showroom loads its car in one frame, as the game; 9.6 s on 20
November).

### Body yaw jerks under Vita3K

Looked at in Vita3K on 26 November 2026 (manual, "Body yaw jerks under Vita3K"): at a steady 60 images a second no
jerk (the drawn heading within 0.08 degree of a steady turn); with the emulator slowed by the host (16 images a second,
up to 11 steps a frame) jumps of up to 1.1 degree where the car weaves, the simulation and the drawn pose smooth against
the ticks: the emulator's cadence; nothing changed. On the console: Brianza_JR, a car of the NSCRS, Toggle AI Control
just before the start, a trackside camera: the car turning smoothly; if it jerks, the `perf:` lines of those seconds
(images a second, steps a frame, the longest frame): jerks at an even frame rate would be the port's.

### The lit instruments on the console

Seen in Vita3K (26 November 2026; manual, "Lit instruments with the headlights (port choice)"): the EvoX's dials, needles
and screen and the Touareg's digital dash and navigation screen lit at night, black with `~Lit Instruments` 0; the
emulator cannot tell a cost apart. On the console: a night race with the headlights on in RallyWorld's EvoX or Touareg,
at the grid, the `prof car:` line (materials bound, binds, draw calls) and `prof pace:` (the GPU's time a picture) with
the choice (0.6) and with `~Lit Instruments="0"` in `rfvita_options.ini`; the dials readable, not glaring.

### The mod archives on the console

The mod archives (manual, "Mod archives (port choice)") are the same code on the Vita, `~Mod Archives` 1 (zip only)
there: a 7z block's decoder holds its dictionary (16.5 MiB for 7-Zip's level 5, 64.5 MiB at level 9) in a heap of
128 MiB. Measured on the PC only (the index's structures from the Vita's build: about 150 bytes a file, 2.9 MiB for
20,000 files). On the console: a `Mods` folder with a car and a track as zips (stored and deflate), the `mods:` lines
(the index, the mount's time), the first start's unpacking (the `unpacked into the cache` lines: the card's speed) and
the heap at the menus (`heap:`), then a 7z read with a test build at `~Mod Archives` 2: the dictionary's room and the
LZMA2 speed of the Cortex-A9, to decide whether the Vita's value can be 2.

### The headlight beams as light on the console

Seen in Vita3K (26 November 2026, `opt=Beam_Light=20000`; manual, "Headlight beams as light (port choice)"): the CG
programs compile with the console's compiler and the beams light the road and the guardrails from each car's two lamps,
in the mod's colour; in the emulator the beams' pass costs about 0.3 ms a frame more of the processor than the game's
projection. `~Beam Light` stays 0 on the Vita until the console has measured it: `~Beam Light="20000"` in
`rfvita_options.ini`, a race at night with the headlights on (RallyWorld's EvoX at Brianza_JR, a few AI cars, `~Max
Beams` 4), then the same race without the line; in each, at the grid and in the race, the `prof lights:` line (its pass
a frame), `prof pace:` (the GPU's time a picture), the `prof:` line's draw and the images a second of `perf:`. Each car
model with a projector takes 1.3 MiB more of the GPU's memory (the stencil's copy).

### The drone camera on the console

The drone camera (`docs/PORTING_PC.md`, "The drone camera (the port's own)") is common code, but `~Drone Camera` is 0
on the Vita: it is flown with a keyboard and a mouse, or a PC's XInput pad (`plat_joy_xpad`, which the Vita answers 0;
5 December 2026). To bring it there: the Vita's pad read as the drone's (its sticks, L and R for up and down, the cross
pad for the speed, a button for the lens), where the pad is the drone's and not the menus', as `drone_pad_frame` decides
on the PC, and its help in the seven languages; then `~Drone Camera` set to 1 on the Vita after a trial in Vita3K.

## Android

Labels: Android

### The Android version

Planned, not started (the user's wish, 26 November 2026; the site names it). The same game code as the PC and the
Vita, reached through `plat.h`, `gfx.h` and `jobs.h` like them: a platform layer for Android (the files of the
player's own rFactor 1 installation copied to the device, touch controls and gamepads, sound, the app's life cycle),
a renderer (Vulkan on Android, sharing what it can with `platforms/pc/src/vulkan`), its build and package (an APK),
and the handheld's compromises as named port choices with their Android values, as for the Vita. To do first: a plan
of the platform layer and the renderer, the devices aimed at, and their cost.

## Later

Labels: later

### Rain and storms: what remains

The dynamic sky, the Variable weather, the lightning, the thunder, the rain's sound, the sun's and the clouds' shadows,
the rain's streaks, the wet look, the drops on the ground and on the screen, a sky per session, the storms' look, the
reflections, the puddles, the lamps in the rain, the splashes and the shadows on the mods' own shaders are done
(manual, "Dynamic sky, clouds, weathers and storms (the port's own)", "Dynamic sun shadows, cloud shadows and
raindrops (the port's own)", "A sky per session: regimes and layers (the port's own)" and "Puddles, reflections, lamps
in the rain and splashes (the port's own)"). The rain's simulation was read again end to end and checked over long
Variable races, and the AI comes in for rain tyres and back to dry ones (the port's choice `~AI Weather Tyre Stops`;
manual, "AI: rain tyres at a stop (the port's choice ~AI Weather Tyre Stops)"; `spec_meteo.md` §16), and a slick loses
its grip in the wet as published measurements give it (the port's choice `~Slicks In The Wet`; manual, "Slicks in the
wet (port choice)"; for modders, `docs/MODDING_RAIN_TYRES.md`). Remain: sprays
where no TDF declares them in the game's own way (`spec_meteo.md` §4.3; the port's spray is drawn beside the game's),
the standing water's leftovers (manual, "Standing water, puddles and aquaplaning (port choices)", what remains: the AI
reading the water ahead if a track calls for it, a trailing tyre in its leading one's cleared path, the roofs off the
map's corridor, the rain's sound under a roof), the slicks' leftovers (manual, "Slicks in the wet (port choice)",
what remains: a measurement of a rolling, cornering smooth tyre in a known film, the treaded tyres' own speed term, the
compounds whose name does not say whether they are slicks), the splashes' leftovers (manual, "The rain's splashes: the
impacts, the distance and the veil (port choices)", what remains: the crown's reflectance and the splashes' look checked
against a recording of rain on a road, a backlit droplet's caustic at night), the spray's leftovers (manual, "The cars'
spray: drops thrown by the wheels (port choice)", what remains: the share of the texture's water a tyre throws, the
wake's shape per car, the user's look at a wet race, at the trackside cameras and in the replays, a lit rain light as a
lamp of the mist), the reflections' leftovers (manual, "White puddles at the walls' feet, no reflection at the monitor,
the roads of a mod (28 November 2026)", what remains: the user's own copy of his C1 track and its next log's "wet:"
lines, his look at the stock roads now mirroring as asphalt; Metropolitan Express's AIW without a lap is done, and
the white edges at the corridor's edges and its squares without a corridor, "Done" below), and the user's
test in the real game (a race in the rain at Brianza_JR, `spec_meteo.md` §16.6).

### The dry line and the sun's drying: what remains

The dry line drawn by the cars and the sun drying the track where it shines are done (manual, "A dry line drawn by the
cars, and the sun drying the track (port choices)"; "Done" below). Remain:
- the clouds' shadows in the drying: the simulation takes the game's uniform share of the sun (1 - c), not the drawn
  clouds' map (a visual choice of the launcher, smoothed frame by frame); a cloud field of the simulation's own, the same
  on every machine, that the sky would draw;
- the tyres' temperature and the AI's tables: the tyres heat against the game's single track temperature, not the
  cell's; the AI's speed tables hold its line's mean wetness, so a car meets a wet patch in the shade at the speed of
  the lap's mean (its tyre then reads the patch); per waypoint grips in the tables would anticipate it;
- the wet sounds still read the game's w_on: over a dry line the wet rolling sound stays (the spray reads the cells
  since 26 November 2026, `~Spray Drops`: "Done" below);
- under a roof the surface takes the rain as the game's wetness does (`~Rain Shelter` keeps the rain off the roofed
  cells' water and look, not off their wetness);
- the shade's casters: a tree's leaves, a net or a fence are solid for the sun (the alpha test's holes are not read);
  the ground's slope is not in the sun's angle on a cell; a scenery 150 m away or more casts no shade;
- the replay: a 63rd of the wetness; the playback could work the weather's drying out again and record only the
  tyres';
- the user's look and feel: a drying race at Brianza_JR and Sardian Heights from the cockpit and the TV cameras, the
  dry line's place, width and timing, and the shade drying later; the AI's back to its dry tyres in a long race.

### Telemetry for SimHub and other tools: the wheels' LEDs, dashboards, motion (PC)

Labels: PC

The user's wish (27 November 2026, for later): every wheel's rev LEDs, not only the G27's. The game lights the G27's
alone (the Logitech driver's escape, PC manual, "Commands and force feedback (step D1)"); SimHub (free) drives the LEDs of nearly every wheel
and rim (Fanatec, Moza, Simagic, Thrustmaster, Logitech, Arduino strips) and also dashboards, bass shakers, motion
rigs and Crew Chief, from the game's telemetry, which for rFactor 1 it reads from the shared memory the community's
rFactor 1 plugin writes. The port is 64-bit and cannot load the game's 32-bit plugins: a PC port choice where `rfpc`
writes that shared memory itself, in the same layout and at the same rates (telemetry and scoring), from the
simulation's read accessors (nothing written back), checked with SimHub. Also, if their driver takes the same escape
as the G27's: the other Logitech wheels with LEDs (G29, G923, G Pro), to try with one of them plugged in.

### Dynamic sun shadows: what remains (25 November 2026)

The vibration and the steps the user saw are fixed (manual, "Dynamic sun shadows, cloud shadows and raindrops (the
port's own)", its stable and sharp shadows), and their cost cut several times (28 November 2026: "The cascades kept and
the reading once a visible pixel"). Remain:
- the user's look at their own definition (3,440 × 1,440, 34° of vertical field), in a race at a low sun and with the
  hour sped up, and the choice of `~Dynamic Shadow Filter` (0.85 texel: smaller is sharper with the steps showing);
  measured there on 30 November 2026 (no FSAA, as the user plays; RTX 4090; Mills_Long at 17:00, time scale 10, a race
  of 10 AI cars): the shadows 0.44 to 0.61 ms a frame of 0.86 to 1.55, the cascades 0.13 to 0.15, the reading 0.23 to
  0.30; with 8 samples of FSAA (no prepass) the reading about 0.5 ms;
- a penumbra wider than the blockers' search (30 cm: a blocker more than about 65 m along the light, a stand's roof at
  a very low sun) is cut to it, sharper than the sun's;
- no temporal filtering: what still moves on a moving car's shadow edge is the map's texels under it (smoothed by the
  filter, not averaged over frames);
- the cost left (PC): the small cascades (8 and 24 m) are drawn whole at almost every frame while the eye moves (their
  margin is 0.5 and 1.5 m), their alpha-tested trees' fragments the bulk (a forest along a low sun's light is many
  cards deep); the reading still filters every shadowed pixel with its 16 gathers and 24 readings: a min and max map of
  each cascade's tiles (made with its draw, its moving casters' tiles again at every frame) would tell in one reading
  that a pixel is wholly lit or wholly in the umbra, the same result; the depth prepass leaves the covered fragments of
  the alpha-tested and blended draws reading (their own depth is not the depth programs'); none with a multisampled
  screen (FSAA: a resolve of its depth by the maximum would allow it).

### Headlight beams as light: what remains

Done: the beams as light and in the air (manual, "Headlight beams as light (port choice)"); the beams' exposure by the
scene's light and the rain lit as the road (30 November 2026, "Done" below; what remains of it: the rain's own streaks
keep the port's opacity, not a streak's share of the drop's time, so that the drops lit by the scene's light are as
visible as before; the user's look at a dark rainy day and a night in the rain with the lamps). Remain: shadows in the
beams (a car or an object between the lamps and what they light: the game has none either, and a depth map per lamp
would cost a pass per beam; meanwhile a car behind lights the inside of the car ahead through its body, without its
gloss since 27 November 2026); a lamp's colour and
intensity per car (xenon, LED, the long lights' main beams: one value for every car, the mod's stencil sets the
reach). Since the lamps'
places (26 November 2026, below in "Done"): the 47 GENs without the pair of head lamp meshes (RallyWorld's rallycross
cars among them) keep both lamps at the nose's centre (the game shows no lamp on them; ECE R48 gives limits, not a
place); the beams in the air march each lamp (16 steps a lamp, twice the marches of one lamp a car); the rain's streaks
and the splashes lit by the lamps take the mod's colour since 26 November 2026 (below in "Done"). The game's
projection's picture, its search and its registry, the air with three views and the gloss of a dry surface under the
beams: done on 27 November 2026 (below in "Done"); the gloss reads the vertex's normal (no bump map) and a mod's
shader by its family.

### A light dynamic sky on the Vita

Made (26 November 2026, below in "Done"; manual, "A light dynamic sky on the console (port choice)"): `~Light Sky`, the
clear air of the hour from a table the processor makes again as the sun moves, the sun's and the moon's discs; 0 on the
Vita until the console has measured it. On the console: `~Light Sky="1"` in `rfvita_options.ini`, a race at
Brianza_JR by day, then the same without the line: `prof pace:` (the GPU's time a picture), the `prof:` line's draw,
`prof sky:` (the processor's time a frame, the last table's); at sunset with a time scale (`RaceTimeScale`), when the
tables are made most often. What it lacks before it can be the Vita's value: the game's dome picture goes with its
painted clouds and, at night, its stars: a cheap cloud layer (the dynamic sky's flat middle and high layers of
`~Sky Cloud Layers` 0, without the march) and the stars.

## Installer and launcher

Labels: PC, tools

### Tidy a mod installed loose, for every mod

Labels: PC, tools

The launcher's tidy of a mod unpacked into `GameData` or `rFm` (the Mods page's card, the installation's box) is
hidden since 4 December 2026 (`ORF_MODS_TIDY` 0 in `platforms/pc/launcher/launcher.h`): the author found it not yet
usable as it is. Make it work for every kind of loose mod (a car's or a track's folder with its rFm files, an rFm
alone, files added to a folder of the game), tried on real mods, then set `ORF_MODS_TIDY` to 1 (PC manual, "The
Mods page (28 November 2026)").

### Tyres manager: intermediate and monsoon compounds

Labels: PC, tools, physics

The tyres manager makes a full-wet `Wet Compound` only (PC manual, "The tyres manager"). An `Intermediate Compound`
(and a `Monsoon Compound`) needs rules from sources, as the rain tyre's: the 70 % of land of an intermediate (FIA F1
art. 12.6.4) gives its dry grip by Schallamach's law (0.888 of the slick's), but nothing found yet gives what it keeps
against a full wet as the water rises, which the game's tyre (one wet term, `WetLatLong`) and the port's `~Aquaplaning`
(its tread depth) would need.

Searched again on 26 November 2026, still nothing that gives it: Pirelli publishes the water a tyre clears at 300 km/h
(an intermediate 25 to 40 litres a second, a full wet 65 to 85, by year and source) and the press the lap times at which
the teams change (slicks to intermediates near 112 % of the dry time, intermediates to full wets near 115 to 118 %); the
studies of road tyres give one tyre's friction against the water film's depth (1 to 3 mm already lower it; at 96 km/h
and more it falls with the logarithm of the depth), never an intermediate's against a full wet's.

### The graphics settings that only cost time: a measured rule

Labels: PC, tools

The launcher offers only the values the player's card can take for the settings that need its samples, its largest
picture or its memory (PC manual, "The launcher's limits from the graphics card"). The clouds' steps, the shadows'
distance and filter, the splashes cost only time: their rule must come from a measure. Proposed there (§44): `rfpc`
writes the last session's time of the card by zone (`perf drive:`, PC manual "The performance lines of the journal")
with the settings and the frame's target to a small file of its folder at the session's end, and the launcher shows it
beside those settings and proposes the next lower step when the card's frame was longer than the target. Waiting for
the user's choice (the target: the screen's rate or Max Framerate; the file `rfpc` would write).
### Mod archives: what remains

Labels: PC, tools

Made on 28 November 2026 (below in "Done"; manual, "Mod archives (port choice)"; PC manual §40.10), the rain tyres of
the cars in archives and the launcher's conversion of a 7z to a zip too (below in "Done"). What a car or a track in an
archive does not get yet:
- **The PS Vita page** (PC manual §40.9) copies the copy's folders, not its `Mods`: an archived series or track is
  neither listed nor taken to the console. To do: list the archives' series and tracks, copy the `.zip` files (the
  Vita reads zip only) into the folder's `rfvita/Mods`.
- **The menus of a series' archive at a change of series** (manual, "Mod archives (port choice)", its conflicts, and
  "Change of series (port choice)"): the series' archive is chosen at the start with the profile's series, before the
  menus read `UI.OSC` and its MAS files; a series chosen later in the menus reads again the catalogue, the sounds, the
  models, the MAS directories and, with `~Series Refresh`, the shaders (see "Done"), not the menus, which the game reads
  once: with `~Mod Menus` 1 the menus of the start's series' archive stay for the run (the player's choice of 28
  November being the game's menus, 0).
- **A mod's `OptionsDir` read by the port before the game reads it** (manual, "Mod archives (port choice)", the menus):
  the game shows `LegalNotice.jpg` while it reads its menus, before the profile's mod is loaded, from `Config.ini`'s
  `OptionsDir`; the port shows it after, from the rFm's (SSTR's `UIData\Shift_Street\`). The player decides later
  what the port should do with a mod's `OptionsDir` (its credits, pictures, dictionary). The rFm files are read once too: an archive whose rFm would
  replace another archive's rFm file of the same path is not read again either. To do, if the player wants it: the
  menus made again at a change of series (the shaders are, `~Series Refresh`).
- **A VEH's `.sfx` and `.cam` found 8 folders up at most** (`fsutil.c` `walk_find`, `sound.c` `car_sfx`, `race.c`
  `load_vehicle_cams`): the game finds them from the VEH's folder up to `VehiclesDir`, without a limit. No car of the
  installations at hand needs more (SSTR's deepest VEH lies 11 folders down, its files 4 above it), as the race model's
  10 did before ("A mod's cars surveyed one by one", manual).
- **The choice in a profile**: `~Mod Archives` is read at the start, before a profile (its `rfvita_options.ini` comes
  too late): on the Vita only the machine's value counts.

### Car Tool: create a car

Labels: PC, tools

Car Tool's home offers "Create a car", greyed and marked "Soon" (manual, "Car Tool (the port's own)"; `docs/CAR_TOOL.md`):
a new car of one's own for rFactor, from its body to its physics. To decide with the author first: what a new car
starts from (another car's files copied, or a template), what Car Tool writes (the VEH, HDV, GEN, the cockpit info,
the sounds' file, the TBC) and where (the copy's own folder or a mod's folder of `Mods`, `~Mod Folders`), and the
modules it takes before it (the steering, the sounds, the physics, the liveries, each a `CarToolModule` of Car Tool's
own files, closed since 5 December 2026: `cartool.exe`).

## Project and documentation

Labels: project

### The licence texts the build cannot take from a source at hand

Labels: licensing

The builds ship in `licenses/` the notice and licence of every component (`cmake/notices.cmake`), each taken from the
component's own files. Three are only named, with where their text is, because no file the build already has carries
it: glslang's complete `LICENSE.txt` (the Vulkan SDK has the DLL and its headers' notices only: `glslang-NOTICES.txt`),
and the licence texts of newlib, of the vita-headers stubs and of taiHEN's stubs (`VitaSDK-NOTICE.txt`). Fetch each at
the version the build uses, checked by its SHA-256 as the other dependencies are, and ship it beside the others.

## Done

Items closed since the roadmap was written, with where their evidence is, so that no one opens them again.

- **The dedicated server, a closed program of the releases** (5 December 2026, the author's rule of the same evening,
  before the first publication: the engine's sources are given, what is around it is given as a program;
  `docs/MULTIPLAYER.md`, "Step 5: the dedicated server, a closed program"; `docs/PORTING_PC.md` §61.5). The dedicated
  server left the public engine for `dedicated.exe`, a closed program beside `rfpc.exe` under the launcher's licence:
  the engine's objects and its own files (the program, its circuit list, pause, automatic advance and votes, the rules
  that need no session, its window). It serves as `rfpc +dedicated` served, with the same words; the launcher's
  Dedicated server page starts it, and Windows' firewall gets its rule beside `rfpc.exe`'s. The game's multiplayer stays
  whole in the engine, and everything a server hosted from the game uses with it; `rfpc +dedicated` now says in its log
  and in a box that the dedicated server is `dedicated.exe`, and ends. The network's identity is unchanged.

- **The pit crew for every player, whatever its graphics setting** (5 December 2026, the user's report of the same day:
  in one online race, one of three players had no pit crew, his `Pitcrew Detail` at 0; manual, "Animated pit crew (a
  port feature)", its table of the port's choices; port choice `~Pit Crew Full Detail`, 1 on both machines, hidden in
  the launcher). `Pitcrew Detail` is read as 2 by the crews' load and the grid's hostesses whatever the PLR or the
  graphics preset says: every player sees the crew, and the stops, which `~Pit Crew Sets The Minimum Stop` lengthens
  only when a crew is loaded, last as long for everyone.

- **The colour grading, bloom and glare of a weather mod, without its veil** (5 December 2026, the user's wish of the
  same day: the look of Pure LCS's grading, bloom and glare on the PC; manual, "The colour grading, bloom and glare
  (port choices)", the PC manual's "The sky's effects: costs"; port choices `~Grade Curve`, `~Grade Saturation`, `~Grade
  Sun`, `~Bloom`, `~Glare`, `~Grade Light Colour`, PC 1, Vita 0, switches of the launcher's Picture group in its 26
  languages). Made again after a clean-room behaviour specification of the mod's picture chain and the publications it
  names (Uchimura 2017, the minimal AgX, CIECAM02, CIE 146:2002, Jimenez 2014, Kawase 2003), grafted after the port's
  own GT7 curve as the mod's change with the scene's light (an index of the scene's light in place of the mod's
  exposure): deeper blacks on a clear day, a softer overcast, the night's shadows opened, the colours by tone (`~Sky
  Grading`'s Hunt effect shared out), the dazzle facing the sun drawn as contrast, the eye's scattered light about the
  bright points to an eighth of the picture at most, a faint 14-ray star about the brightest, the light's colour mostly
  kept; with `~Bloom` the lens's glare is left out. All off with `~Tone Mapping` 0: the game's picture to the pixel; a
  cloudless noon unchanged by the curve (0.18 step of 255 on average); no veil in any scene (the darkest tones where
  they were); 0.08 ms on an RTX 4090 at 1,280 x 720 (`captures/grading/` outside the repository).

- **The lens flare redone: no veil, light only from the sun seen** (5 December 2026, the user's report of the same day:
  a white veil over the whole screen; manual, "The lens flare redone", the PC manual's "The sky's effects: costs";
  port choice `~Lens Flare`, PC 1, Vita 0, now a switch of the launcher's Picture group). The veil was the lens's
  uniform veiling glare, 1.5 % of the whole picture's mean (sky and sun's disc included) added everywhere, switched on
  and off as the measure's readings caught the disc: in the user's scene the darkest regions at 15 to 40 instead of 0.
  Now a glare about the sun by each pixel's angle (1.5 % of the sun's light into the lens, ISO 9358; 1 / theta^2 to
  nothing at 30 degrees), the ghosts of a lens with a three-layer coating (13 of 30 drawn), both by the share of the
  disc seen (32 readings, smoothed over 0.12 s), the clouds' and the hood's (10 degrees out of the field): the darkest
  regions at 0 to 0.7 as without the flare, no jump between pictures, nothing under an overcast, in the rain or at
  night, the same in an ultra-wide picture and the cockpit (`captures/lensflare/` outside the repository).

- **Every texture file the game reads** (5 December 2026, a tester's white treads on Shift Street's Supra MA70; manual,
  "Every texture file the game reads (the game's rule)", `spec_materiaux_textures` §12): every kind `d3dx9_30` reads,
  measured as a black box, is read as it reads it (TGA grey, colour-mapped, 15 / 16-bit, RLE; BMP palettes, RLE, 16-bit,
  bit fields, the core header), every kind it refuses refused; an uncompressed DDS is never compressed and is drawn as
  the game's texture holds its rows; `Compressed Textures` chooses DXT5 / DXT1 from D3DX's format; `log.txt` names a
  map not found or found and not read once a file, `matsurvey` and `tracksurvey` count them apart. Shift Street's 11
  maps not found in 9 cars and 172 of RallyWorld's 173 were files of those kinds (left: the Aygo's
  `EVO9WRC10_BODY.DDS`, in no archive); the Supra pictured before and after. What remains: the item "A texture not
  found or refused: the game loses the whole GMT" above, and the PPM, PFM and HDR files no mod ships.
- **A server's archive of the same name that cannot be sent whole: only what differs** (5 December 2026, the user's
  real trial of the same day: his server's `rFactor SSTR.zip`, which holds a program, against his tester's newer one,
  refused by protocol 21; `docs/MULTIPLAYER.md`, "The members that differ (protocol 22, 5 December 2026)"; manual,
  "Multiplayer: same name, other content"; protocol 22). The server offers that archive's central directory (checked
  against its fingerprint, read by a bounded reader, kept in the cache); the client compares the whole archive member by
  member with its own of that name and downloads only the members that differ or that it lacks, kept apart in
  `Mods/Servers` (the player's archive never written), hides its own other members under `GameData` and `rFm` for the
  session, and finds the parts again at the next join. Programs and types off the allow-list never travel; a type the
  port reads that cannot travel refuses the join with its name. Tried on the loopback both ways (2.0 MiB of 71.3, then
  4.3 KiB of 69.3 MiB; a second join downloading nothing; the box refused; a client of protocol 21 refused). Left: the
  tracks' `.cin` and Bink videos (`.bik`), read by the game and off the allow-list (left out of a session when they
  differ); the archive's `UIData` is not compared (the player's menus); a host migration with such an archive not tried.
- **Car Tool's Export: the cars ticked, the zip named** (5 December 2026, the coordinator's brief, then the user's wish
  of the same day: choose the cars and the zip's name, to give a zip of wipers; manual, "Car Tool's Export: the cars
  ticked into a zip named"; `docs/CAR_TOOL.md`). The Export and the Undo of a mod's car's wipers left the launcher's
  "Wipers per car" (gone, with its screen and its texts) for Car Tool's step "Save and export": a button greyed says
  why in one sentence, the car's state names its zip. Export opens a window: the cars ready to tick (the loaded one
  ticked), the zip's name (`~Open-rFactor wipers` first, `.zip` added), Export and Cancel. The name is a Windows file
  name without a folder, never another archive of Mods than one of ours (refused, with the reason); one of ours is
  completed. A zip is ours by its members' note "Open-rFactor wipers", whatever its name, so a zip renamed by hand is
  still read and undone; a car is in one of them at a time. Tried in a marked test copy with the F1 (2000) RVR mod:
  Save, Export and Undo of one car; two cars into a zip named, one undone; a zip renamed by hand, seen and undone; the
  mod's archive's name refused; and in a root that is not Open-rFactor's, the buttons greyed with their sentence
  (captures `captures/cartool_export/` outside the repository).

- **The drone camera flown with an Xbox pad** (5 December 2026, the user's wish of the same day; manual PC, "The
  drone camera (the port's own)", 70.6). An XInput pad flies the drone beside the keyboard and the mouse: the left
  stick moves it, the right stick turns it, RT and LT raise and lower it, RB and LB zoom while held, the cross pad's up
  and down set its speed's step; XInput's dead zones then a squared curve for slow shots. The pad is the drone's only
  where its picture fills the screen and no menu navigates (the car, the monitor's full screen, the studio's bare
  picture); what it reads is taken from the commands meanwhile and from the menus' pad, held inputs waiting for their
  release, Spectator Cameras' element left to its command. Simulated pad test: 13 checks, none failed.
- **Shift Street's Mustang Gymkhana 7 not magenta in a showroom of your choice** (5 December 2026, the user's picture
  of the Ford Mustang Homemade Gymkhana 7 1965 in the turbine showroom, the whole car magenta; manual, "The showroom
  picked (port choice)", and the test word `partsurvey`). The pack's `shared.MAS` (Shift Street's `shared.mas`, already
  after the car's lines) still gave textures: the game looks a texture up as `<name>.DDS` over the whole window before
  `<name><ext>` (`sub_5D1B20`, `sub_5D0FD0`, `sub_5DE270`), and its `SPECULAR.DDS`, a 16 x 16 2D DXT5, took the place
  of the Mustang's own cube `SPECULAR.TGA`: the game's filled cube (`spec_materiaux_textures` 9.2), magenta of alpha 0,
  which its program `L2CmapAddAlphaReflectT0` adds to the car. The pack's MAS of another folder now come last for both
  names of a texture (`spin.c` `texture_files`). The survey of the series' 1,159 GEN: 14 textures of 14 GEN taken from
  that `.DDS` before (the Mustang's cube, the one magenta car; the specular map of 11 PMC cars; two brake discs), none
  after. The real game with the pack copied by hand into its `Shift_Street` folder should show the Mustang magenta: to
  be looked at there; the series' own showroom and the tracks never had it.
  Pictures before and after, and the surveys, outside the repository (`captures/sstr_magenta/`).

- **Shift Street's cars whole in a showroom of your choice** (5 December 2026, a tester's 20 pictures of the turbine
  showroom: Shift Street's cars without their body panels; manual, "The showroom picked (port choice)", and the test
  word `partsurvey`, section 5). The pack's `MASFile=shared.MAS`, which the pack does not hold, was opened from Shift
  Street's folder before the car's own lines: its `WCCARBODY.GMT` of 6 triangles, a carrier of the series' generic
  materials, took the place of the body of every car whose body bears that name, its `GENERIC_CARBON.GMT` the place of
  a car's own carbon parts (75 of the series' 1,159 GEN, the tester's 19 cars among them). The MAS a pack names and does
  not hold now come after the car's lines, the pack's own files keeping their place as the game's one window gives
  them; the game shows these cars whole in the series' own showroom. `partsurvey` loads each distinct GEN of a series as
  the showroom loads it and counts the meshes and parts not drawn, by cause: 0 meshes taken after the change; the rest
  is the mods' own (3 meshes named with an upgrade token the car does not define, as the game names them, and 1 not a
  GMT) and the showroom's level of detail (open, "The showroom's level of detail against the real game"). The real game
  with the pack copied by hand into its `Shift_Street` folder would show the same bodiless cars: to be looked at there
  (the tester's own log shows that path, the scene as the series' own, left as the game's: "A series' own showroom
  that names `shared.MAS`, in the real game").
  Pictures before and after, and both surveys, outside the repository (`captures/sstr_missing/`).

- **Car Tool, a closed program of the releases** (5 December 2026, the author's decision of the same night: the tools
  are the project's own creation, used with its launcher, their sources not given; `docs/CAR_TOOL.md`; manual, "Car Tool
  (the port's own)"; `docs/PORTING_PC.md` §40.17; `docs/RELEASING.md`). Car Tool's own files (the shell, its list of
  modules, the wipers' module) left the public engine for `cartool.exe`, a closed program beside `rfpc.exe` under the
  launcher's licence: the engine's objects and those files. The launcher's Tools page opens it as it opened `rfpc.exe
  +cartool`, with the same words. `rfpc.exe` is exactly what the public sources build: there `+cartool` and
  `+wipertool` say once in the log that Car Tool comes with the releases, and the game goes on. Nothing of the game
  changes. Tried: the public export built alone and its `rfpc.exe +cartool`; a marked test copy updated by the packed
  launcher, `cartool.exe` in it.
- **The servers' copies cleaned** (5 December 2026, the author's request; `docs/MULTIPLAYER.md`, "The servers' copies
  cleaned"; manual, "Multiplayer: same name, other content"; port choices `~MP Server Copies Days` and `~MP Server
  Copies Max`; the protocol unchanged). The copies protocol 21 keeps apart in `Mods/Servers` were never deleted. Each one
  now has a note beside it (`copy.ini`: the archive's name and fingerprint, its server, when it was downloaded and last
  read; a copy from before the notes adopted when its path and its recomputed fingerprint are a copy's), and `rfpc`
  deletes, at its start and back at the menus after an online session (never during a session, a join or a download),
  a copy whose archive the player now has under its name, a copy no session read for 30 days, and the least recently
  read while the copies take more than 10 GiB; only a folder with a valid note, each deletion logged; a copy deleted is
  downloaded again at its server's next session. The launcher's Mods page shows them and empties them after a question
  (not while the copy's game runs). Tried on a test copy (the right copies deleted for the right reasons, the player's
  files and a note that is no longer its archive's left, a copy from before the notes adopted) and on the loopback (a
  copy's note written by the download, its last read set by each session).

- **A server's track of the same name, other content** (5 December 2026, the user's trial with a tester on his
  dedicated server: "our two maps are called C1 but are different"; `docs/MULTIPLAYER.md`, "Same name, other content";
  manual, "Multiplayer: same name, other content"; protocol 21). The client chose by names: with another track of that
  name in another archive, in the series' archive, or the server's archive not sent whole, it drove its own C1, silently
  (4 of 7 cases measured on `main`), and an archive of the server's name was written over the player's. Now a server's
  archive is known by its name and its fingerprint (size and directory SHA-256), read first for the session (the
  player's own when the same, else a copy kept apart in `Mods/Servers`, never over the player's file), the other files
  compared by their content; a client that cannot have them does not join, and JOIN FAILURE PAGE names the archive or
  the file. Measured on the loopback: the server's C1 (its GDB's SHA-256) in nine cases, three refusals with their
  reason. Left: the tracks' `.cin` (read by the game, off the allow-list until its reader has a fuzz target); a file of
  rFactor's own read loose beside a covered archive is not compared.

- **The wet ground mirrors what the picture does not hold** (4 December 2026, the user's picture of Shift Street's
  Ferrari 360 Modena in the rain; manual, "Reflections past the picture: the wet ground's own view (4 December 2026)").
  The wet road's reflections depended on the camera: past the picture's edges, behind a car or the cockpit nothing was
  found and a guess was drawn (measured on main: out of the picture up to 60 % of the wet pixels low in front of a car,
  passed behind something up to 56 % in the cockpit, the horizon's light alone up to 26 % from a TV camera).
  `~Wet Mirror View` (PC 1, Vita 0; hidden in the launcher, a part of Wet reflections): a view of the wet ground's own,
  the main camera mirrored in the ground's plane at half the screen's size, its depth marched where the last picture
  finds nothing; the blur, the strength and the share unchanged; +0.26 ms a frame in the cockpit, +0.29 ms from a TV
  camera (RTX 4090, 20 cars, 1,280 x 720).
- **The cars' drops mirror their surroundings, not their own light; the glass's whole water wiped seen from outside**
  (4 December 2026, the user's report of the same evening on Shift Street's 360 Modena in the storm; manual, "Rain on
  the cars (the port's own, after a clean-room spec)" and "The race wipes as the tool does, the glass chosen, the
  blades from the cockpit"). The drops' far rims were white: the water's mirror read the last
  picture, which holds the car's own water, so a rim took its own light back frame after frame (and over a mod's
  programs the whole screen turned white). A ray sent into the surface now goes back up off the lacquer or the glass by
  their Fresnel term, and the mirror skips the car itself: the hood's 99th percentile from 0.356 to 0.109 under a sky of
  0.14, the sun's glints kept where it lights. Seen from outside, the glass's film and its settled drops now take the
  wipers' coverage as the drops did: behind each blade no settled drop, then the rain fills the arc again at the
  windscreen's pace, for every car with blades and the glass a wiper file's `[Glass]` chooses. Tried in a marked test
  copy on the 360 and the Golf (captures `captures/rain_drops_look_wipe/` outside the repository).
- **A key held in Car Tool types once** (4 December 2026, the user's report of the same evening; manual, "The race
  wipes as the tool does, the glass chosen, the blades from the cockpit", its paragraph on a key held; `docs/CAR_TOOL.md`).
  Car Tool's boxes had the menus' page modes, where a keypad digit and Backspace come every frame while held: they now
  repeat as the game's text boxes, once, then after the Key Repeat Rate's delay (`cartool_typing`).
- **The multiplayer's sound, the AI after a hit, the damaged cars seen by the others** (4 December 2026, the author's
  game of the same evening; `docs/MULTIPLAYER.md`, "The remote cars' sound and the AI after a hit (4 December 2026)" and
  "The damaged cars seen by the others (4 December 2026)"; manual, "Multiplayer: the sound, the damaged AI cars and
  their hubs"). The stereo was inverted in solo too (the listener's right was the image's left): now the image's right,
  measured on the image's side for every voice; every remote car has its tyres' sounds and its gearbox's inputs, as the
  game's remote cars (`spec_son` §3.5, §4.4). The server's AI after a hit counted against solo's (the same changes of
  state, the same crawl of a car with a rubbing hub, the same passes, no lasting queue): the author's extra damage came
  from the drivers' hits; the dedicated program now keeps its cars' hubs. Protocol 20: a car's dents (the game's class 1
  sub-type 7) and its hubs go to the others, reliably, and a joiner gets every car's hubs; a few hundred bytes a hit.
- **The race wipes as the tool does; the glass the rain falls on, chosen a part at a time; the blades seen from the
  cockpit; digits typed in Car Tool** (4 December 2026, the user's trial of the same evening on Shift Street's Ferrari
  360 Modena; manual, "The race wipes as the tool does, the glass chosen, the blades from the cockpit";
  `docs/PORTING_PC.md` §64.6; `docs/MODDING_WIPERS.md`; `docs/CAR_TOOL.md`). The race measured the turned pieces'
  wipers at the first rain frame, after the upload had freed their vertices: no wiper reached the glass, so nothing was
  wiped; they are measured at the load now. The wiper tool's new step 6, Glass, lists the transparent parts the rain
  could fall on (a mesh's primitive: its faces of one material, the unit the port's own finding takes or leaves), blue
  or orange, and a click gives a part the rain or leaves it dry; the wiper file's `[Glass]` keeps it (`On=` / `Off=`
  `MESH:PRIM`; without it nothing changes), the modder's file of the Export carries it. A wiper file's blades
  are drawn from the cockpit too, an addition of the port's under `~Wiper Files` (the game draws its wipers outside
  only, and a car whose own files turn them keeps that rule). Car Tool's boxes take digits on any keyboard (the top
  row whatever the layout and Shift, the keypad whatever Num Lock), no shortcut firing while a value is typed. Tried in
  a marked test copy on the 360 and the Golf (captures `captures/wiper_race_glass/` outside the repository).
- **The launcher steps aside while the game runs; rfpc.exe's icon** (4 December 2026, the user's request of the same
  day; `docs/PORTING_PC.md` §61.3 and "Installer and launcher"). Play and Car Tool's Open Car Tool hide the launcher's
  window once `rfpc.exe` has started; it comes back in front within a second of the game's end. Hidden, not closed:
  its dedicated servers and its updates go on. `rfpc.exe` carries the launcher's icon (its file, its window, the
  taskbar) when it is built with the launcher.

- **Showrooms of your choice; the launcher's cards fold** (4 December 2026, the user's wish of the same day;
  `docs/MODS.md`, "Showrooms"; manual, "The showroom picked (port choice)"; `docs/PORTING_PC.md`, "The Mods page: the
  showrooms" and "The cards folded"). A zip, a 7z or a folder of `Mods\Showrooms` holding a `Vview.scn` is a showroom
  pack, never a mod (offline, online, on a dedicated server); the one ticked on the launcher's Mods page (`~Showroom`,
  `rfpc.ini`'s `Showroom=`; the Vita: a profile's `~Showroom=`) is staged in place of each series' showroom, its folder
  and its MAS files read first, then the series' window, a MAS it names and does not hold taken from the series' folder
  or left out with a log line; the car in the menus sees the pack's files, as the game's one window gives them. A
  showroom left at the top of `Mods` is a mod as before, with a sentence under it on the Mods page. Every card of the
  launcher's pages folds and unfolds by its title (mouse, keyboard, screen readers), the first open by default, the
  player's choice kept, "Expand all" and "Collapse all" on each page, a home page's chip unfolding its card. Tried in a
  marked test copy with the user's turbine showroom (copied) and a folder pack, on Shift Street and `OWChallenge06`
  (captures `captures/showrooms/` outside the repository).
- **Car Tool: the wipers' studio becomes the tool for the cars** (4 December 2026, the user's wish of the same day;
  manual, "Car Tool (the port's own)"; `docs/CAR_TOOL.md`; `docs/PORTING_PC.md` §40.13; `docs/MODDING_WIPERS.md`). The
  wiper tool's studio is Car Tool, a mode of `rfpc` (`rfpc +cartool`; `+wipertool` still opens a car's wipers
  directly), its name the same in every language, its texts in the game's 7. Its home offers "Create a car" (greyed,
  "Soon": still open above) and "Edit a car": the copy's cars, mods included (their ZIP files and folders), in the
  launcher's list (its series, the search, each car's state; `game/carlist.c` rebuilds the launcher's rule from the
  game's catalogue, its tree `cartree.c` moved to `game/`), then the car's page with its modifications (the wipers,
  the first module, and a line saying that others will come), a way back at the top, Back, and a question before
  leaving work not saved. A module is a `CarToolModule` (`game/cartool.h`): the next one needs no change of the shell.
  The launcher's card "Wipers" is the card "Car Tool" ("Open Car Tool"); its "Wipers per car" kept the Export and the
  Undo until 5 December 2026 (now Car Tool's), whose code (`orf_wiperarc.c`, over the launcher's view of the mods and
  its archive of the rain tyres) is the closed launcher's and cannot be linked by `rfpc`. Tried once each in a marked
  test copy: the launcher's button, the home, the list (a series, a search, a ZIP's car and a folder's car), the car's
  page, the wipers, a change, Back's
  question and Save, the Export and the Undo, `+wipertool` with an older script, "Try in a race" and the return.
- **The cars in use, said before a driver loads** (4 December 2026, the user's wish of the same day;
  `docs/MULTIPLAYER.md`, "The cars in use (4 December 2026)"; manual, "Multiplayer: the cars in use"; protocol 19). With
  a server's `Unique Vehicle Check`, CLIENT TEAM SELECT (the page the join opens, where the player chooses his car)
  draws a car another driver has on the server in red with his name in its price's place, a team whose cars are all
  taken in red, and refuses such a car, by a click or by LOAD CIRCUIT, with a message on the page's line in the game's
  seven languages: the track is not loaded, the driver is not kicked. The server says its cars in use to a query of the
  JOIN tab and to its clients at each change; a held car (`~MP Car Hold`) stays its own driver's; two drivers on one
  free car at once: the server's check, the game's, then the driver back on the page to choose again. Port choice `~MP
  Used Cars` (PC 1, Vita 1, hidden; 0 the game's). Tried on the loopback: a car marked and refused, another joined, the
  mark gone when its driver left and back with him, a held car given back, the choice off and a server without the check
  as the game's, the server's own refusal brought back to the page; the protocol's fuzzer 240 s, no fault.
- **More than 64 cars owned in a career** (4 December 2026, a tester could not buy a car of Shift Street with the credits for it; `docs/PORTING.md`, "Player", the owned cars without a bound). The career's list of owned cars has no bound any more, as the game's: the 65th purchase was refused without a message, and a `.cch` of the game with more cars lost the others at the port's next save.
- **What's new in each version, before the update** (4 December 2026, the author's brief of the same day;
  `docs/RELEASING.md`, "What's new in a version"; `docs/PORTING_PC.md`, section 68). Each version's news are written
  in plain words, one file per version (`platforms/pc/launcher/news/`, English required, French written, the other
  languages welcome), and signed with the release. When the launcher has downloaded and checked a new version, a window
  "Version X available" lists what changed since the player's own version, the newest on top, in his language or else
  in English, with "Update now" and "Later": "Later" never skips a version, it is put in place at the next start,
  before the window, after every file is checked again. After an update, "What's new" under the status line; the page
  About shows the installed version's news. A news file changed after the signature refuses the release;
  `tools/publish_release.py` refuses a release without its English news and writes them in the release's text. Tried
  once each on 127.0.0.1 with test builds 0.1.0, 0.1.1 and 0.1.2: Update now, Later then the next start, the window
  closed, a version skipped, a language without news, the news changed after the signature, automatic updates off
  (captures `captures/update_news/` outside the repository).
- **No console beside the game and the launcher; the loose mods' tidy hidden** (4 December 2026, the user's wish of
  the same day; `docs/PORTING_PC.md`, "Machine, settings, journal" and "The Mods page (28 November 2026)"). `rfpc.exe` and `Open-rFactor.exe` are window
  programs (`-Wl,--subsystem,windows`: zig cc ignored the `-mwindows` of CMake's `WIN32`), so no console window opens
  when they start; their output still goes to a file or a pipe, or to the console they are started from. The tidy
  of a mod installed loose is hidden from the launcher until it works for every mod (`ORF_MODS_TIDY`; the open item
  in "Installer and launcher").
- **The wiper's trace in the rain follows its blade** (4 December 2026, the user's trial on Shift Street's Ferrari 360
  Modena: the trace the blade left in the rain did not meet the blade at the start and the end of its pass; manual,
  "The wiped surface follows the blades"; `docs/PORTING_PC.md` §64.5; `docs/MODDING_WIPERS.md`). The surface the rain
  wipes is tested on the graphics card every frame against the wipers as they are (no map of it fixed when the glass's
  maps were made: a change of pivot, axis, angles or reach in the wiper tool wiped only within the old sweep), and its
  edges follow the blade's own line, not a radius from the pivot: one rule (`spin.c` `wiper_line`, the blade's
  vertices within its reach, nearest the glass, where the piece is drawn) for the cockpit's glass, the other cars'
  glass and the tool's blue surface (which took the piece's box before, the rain the mean of every vertex of the body
  the blade was cut from). The port's drawn blades stay along their radius. Tried in a marked test copy on the 360
  (the user's file, the angles changed, the pivot moved 10 cm; the blade posed at both ends; from above and from the
  cockpit, Play and Rain) and the Golf (its course unchanged) (captures `captures/wiper_trace/` outside the
  repository).
- **The drone camera, for videos** (4 December 2026, the user's wish of the same day; `docs/PORTING_PC.md`, "The
  drone camera (the port's own)"; manual, "Cameras"). With the port choice `~Drone Camera` (the launcher's Display
  page, group Camera; off by default, nothing changes then) the Spectator Cameras command opens a free camera from the
  view shown, flown with W A S D by their place (Z Q S D on a French keyboard), E and Q up and down, Shift faster, the
  mouse turning the view while its right button is held, the wheel setting its speed in 18 steps (kept in the
  profile) and, with the right button, its lens; pressed again it comes back behind the watched car, any other camera
  leaves it; its keys are its own while it flies. Very smooth and the same at any frame rate: inertia, a lagged view
  without roll, a soft floor over the ground (`~Drone Smoothing`, `~Drone Min Height` in `rfpc.ini`); the mouse's look
  follows the speed's step, slower and smoother when the drone is slow (`~Drone Look Follows Speed`, the user's wish
  after trying it); at its slow steps it gathers its speed and stops over seconds, 98 % of its speed in 5 s at the
  slowest, with no jolt (`~Drone Slow Ramp`, the user's wish of 5 December). In the car, at
  the monitor, in the replays (paused or slowed down too) and in multiplayer as this machine's camera only. Tried in a
  marked test copy: the choice off unchanged; one scripted flight at 60 frames a second and without a limit, the
  paths 0.7 mm apart, no spike; the keys, the mouse, the wheel, the return and the exit in a race behind an AI; the
  instant replay (captures `captures/drone_camera/` outside the repository).
- **The wiper tool: the pivot's axis taken on the glass, and tilted by hand** (4 December 2026, the user's trial on
  Shift Street's Ferrari 360 Modena: the axis stood up from the scuttle, 21.8 degrees off the windscreen, and could not
  be tilted; manual, "The wiper's pivot axis taken on the glass"; `docs/MODDING_WIPERS.md`). The axis is the normal of
  the blade's own glass at its point nearest the pivot, averaged over 6 cm and turned out of the car, never the body's
  under the pivot; a Ctrl+click on the glass takes that glass's normal there, and works on the red point itself. Two
  rings on the pivot tilt the axis forward or back and to the side (Shift finer, one undo step each), the arc and the
  wiped surface following; the axis drawn as a line through the pivot; "N deg from the glass" beside the Axis fields,
  green under 5 degrees, orange above; the wizard's step 3 says where to click. On the way, a piece detached from a mesh
  had the whole mesh's box (its reach and the wiped surface's start were the body's): its own triangles now, the reach
  measured again at a Ctrl+click. Tried in a marked test copy on the 360 (the user's file and a fresh blade: axis
  (0.146, 0.922, -0.358), 0.0 degrees, the sweep by hand on the glass, Rain and Play, the rings tilted, undone and
  redone) and the Golf (its second version's workflow, saved for the Export) (captures `captures/wiper_pivot_axis/`
  outside the repository).
- **A mod as a folder, for modders** (4 December 2026, the user's wish of the same day; manual, "A folder of Mods as
  a mod"; `docs/PORTING_PC.md`, "The Mods page: a mod as a folder (4 December 2026)"; `docs/MODS.md`, "A mod as a
  folder (for modders)"; `docs/MULTIPLAYER.md`, "A mod as a folder: offline only"). A folder at the top of `Mods`
  (`Mods\<name>\`) is read as its zip would be: the same roots, VEH, GDB, rFm and talents, ordered as `<name>.zip`,
  its files read as they are at each opening (a change seen at the next load), nothing ever written in it; an archive
  of the same name is left for it, a car never listed twice (port choice `~Mod Folders`, PC 1, Vita 1). Offline only,
  the user's decision: the multiplayer and the dedicated server mount the archives alone, and a series that only a
  folder holds cannot be hosted ("This mod is a folder: Repack it on the Mods page to play online."); the protocol is
  unchanged. The launcher's Mods page marks a folder, unpacks an archive to edit it and packs a folder again (MAS
  stored), each file checked, the original set aside, never deleted. On the way, a crash of a second mount with
  conflicts (`modfs.c`'s counts kept) fixed. Tried in a marked test copy with a part of a large mod (1,660 files):
  a race, a hand edit seen at the next race, the folder beside its zip, Repack and Unpack, the loopback with the
  folder and its zip, the folder-only refusal (captures `captures/mod_folders/` outside the repository). Left: the
  PS Vita reads the same code, not tried on the console.
- **The wiper tool, second version: an editor, a wizard, eight blades** (4 December 2026, the user's trial of the
  first version: "not intuitive enough"; manual, "The wiper tool's second version: an editor, a wizard, eight blades";
  `docs/PORTING_PC.md` §40.13; `docs/MODDING_WIPERS.md`). `rfpc +wipertool` opens the car alone in a studio (a floor,
  its grid and the car's shadow, a soft light, the port's rain at the press of a button) in about 2 s instead of 12:
  a toolbar, the wizard and the parts list on the left, the blades on the right, Play / Pause and slow motion at the
  bottom with a help line for the mouse. The wizard per blade (choose, detach, pivot, sweep by hand, speed, try, save
  and export); a piece selected in the list or the view, lit under the pointer, moved and turned by a 3D handle, the
  keys or typed values; everything live (no Apply); Ctrl+Z / Ctrl+Y, F1, a warning before quitting unsaved. Up to 8
  blades (`[Blade1]`..`[Blade8]`, the old file still read): two become the game's `WIPERLEFT` / `WIPERFIGHT` at a
  mod's export, the others turn in Open-rFactor through the modder's file shipped beside the GEN (a rear wiper). The
  launcher's "Wipers per car" (gone on 5 December 2026) is the steering's screen and list (series, search, each car's
  mark). Tried in a marked test copy: Shift Street's Golf through the whole wizard, its rear wiper added and exported,
  an rfpc race in the
  monsoon; the Panoz pace car with the port's drawn blades, set and saved, not drawn: a roadster, its glass open to
  the rain's open-cockpit rule (captures `captures/wiper_tool_v2/` outside the repository). The rear window is not in the cockpit's mirror (the game draws the own car's body there only with
  `Self In Cockpit Rearview` & 2).
- **The wiper tool** (4 December 2026, the user's wish of 3 and 4 December; manual, "The wiper tool (the port's
  own)"; `docs/PORTING_PC.md` §40.13; `docs/MODDING_WIPERS.md`). The launcher's Tools page has a card "Wipers": a car
  chosen, `rfpc` starts on it alone in the rain with the tool's panel (`rfpc.exe +wipertool`): the car in 3D, outside
  and from the seat; its blades chosen with the mouse (an instance, faces or a whole piece detached from a mesh), their
  pivot, axis, angles and speed, or the port's drawn blades placed; the wiped surface laid on the glass; the blades seen
  turning in the rain. Its file, one per car model (`Wipers\<key>.ini`, port choice `~Wiper Files`), turns them in
  every race; a car of the game itself is never touched. For a car of a mod archive the launcher's Export (Car Tool's
  since 5 December 2026, into a zip the player names) puts the game's own wipers into its files (the GEN with
  `WIPERLEFT` / `WIPERFIGHT`, the cockpit info's `WiperAngles` /
  `WiperRates`, the re-pivoted meshes) in its own archive `Mods\~Open-rFactor wipers.zip`, made over the mod's files;
  Undo takes them out. Tried in a marked test copy: Shift Street's Golf exported and turned by the game's rule in an
  rfpc race, the Panoz Esperante coupe's drawn blade from its file (captures `captures/wiper_tool/` outside the
  repository). Left: an instance made by an upgrade's tokens is not exported (MODDING_WIPERS.md).
- **The launcher's signed updates** (4 December 2026, the release plan of 1 December 2026, "signed auto-updates at
  launch"; `docs/PORTING_PC.md`, section 68; `docs/RELEASING.md`, "Signed updates"). At each start `Open-rFactor.exe`
  reads the public repository's latest release, checks its manifest's Ed25519 signature (a main and a backup key built
  in, `platforms/pc/launcher/update_keys.txt`), each file's size and SHA-256, never goes back to an older version,
  replaces itself and restarts, then updates the game of every copy it knows as "Repair or update" does, a copy whose
  game runs once it has closed, each copy put back as it was on any failure; a status line under the pages in the 27
  languages, the switch "Automatic updates" on the Advanced page (on by default). The author's tools: `tools/orf_sign`
  (keys sealed by a passphrase, signature, check) and `tools/publish_release.py` (the draft release prepared, created
  only when asked). Tried once each on 127.0.0.1 with a test build (`ORF_UPDATE_TEST`): the good update, a false
  signature, a false SHA-256, an older version, the backup key, no network, a game running, a file in use (captures
  `captures/signed_updates/` outside the repository). The keys are the author's to make: until `update_keys.txt` holds
  them, no launcher updates itself.
- **Ready for a public release** (4 December 2026, the author's brief of the same day). The engine is published under
  the GPL with the additional terms of `NOTICE` (its section 7: every copy keeps the mention "Open-rFactor, by
  retromodding90" and the project's address, and a modified version says it is modified; `game/project.h`, the
  mention in `rfpc`'s `log.txt`); flaws are reported privately (`SECURITY.md`), problems by the issue forms, and the
  project takes no pull request for now (`docs/CONTRIBUTING.md`). The launcher `Open-rFactor.exe` stays a closed
  program, its window under Slint's Royalty-free licence 2.0 (its page About shows `AboutSlint`), the version, the
  licences and "A problem? Open an issue"; the PS Vita and Android versions are in progress and come soon. Checked:
  the public tree builds `rfpc.exe` alone, without Rust, and its smoke run and physics bench give `main`'s results
  (`docs/PORTING_PC.md`, "The engine alone").
- **The server list shows a server's name alone** (4 December 2026, the user's request of the same day;
  `docs/MULTIPLAYER.md`, "The server list: the name alone"). No "[direct]", "[rendezvous]", "[rendezvous, connecting
  N s]", "[your server]", "[protocol N]" or "[another build]" after a name any more: the log only, as the game shows the
  name alone. This machine's own server is not listed; a server of another version is listed by its own name, series,
  circuit and players (the head of its information, alike in every version) and its join gives "Incompatible game
  versions.". Tried on the loopback against a server of protocol 17 (capture `captures/modern_net_rate/list_name_alone.png`
  outside the repository).
- **The modern network: one rate, each line measured** (4 December 2026, the user's request after his trial with a
  friend the same day: the game's connection types gone for one modern and fast option, his 2048 kbit/s had changed
  nothing; then his choice: no switch back to the game's rule; `docs/MULTIPLAYER.md`, "The modern network (4 December
  2026)"; manual, "Multiplayer: the modern network"; `spec_multijoueur` §10 keeps the game's rule for the record;
  protocol 18). `Net Connection Type`, `Upstream` and `Downstream Rated KBPS`, `/set upload` and `/set download` are
  ignored (said in the log), the game's Connection Type row hidden, the launcher's rate rows gone, `~MP Modern Rates`
  removed. One port rate, `~MP Net Rate` (PC 60, Vita 30, hidden), the lower of both machines' for each stream; each
  stream measures its line (the reliable layer's acknowledgements: losses, round trip, queue; `netflow.c`'s meter) and
  drops, then comes back; the game's order when the bytes run short. Tried on the loopback (`tools/netsim.py`: 50 ms, 10
  ms of jitter, 1 % lost): each other car at 60 a second to the client (32 before), the AI cars on the client 0.019 to
  0.029 m off on average (0.045); a line held to 64 kbit/s: 6 to 20 a second without a lasting loss, 60 again within 10
  s of its release (`captures/modern_net_rate/` outside the repository). Left: a trial on two machines.
- **The sky's effects, and clouds without a repeated pattern** (4 December 2026, the user's request of the same day:
  clouds without a pattern, a grade from the sky, the lens's flare, the air's veil and a more detailed sky, the sun's
  shafts through the clouds, an automatic exposure; the manual's "The sky's effects (port choices)", the PC manual's
  "The sky's effects: costs"; port choices `~Sky Grading`, `~Lens Flare`, `~Sky Haze`, `~Sun Shafts`, `~Auto
  Exposure`, PC 1, Vita 0, hidden in the launcher). The overcast's grid of cells came from the noise volume read along
  the world's axes with strong contrast factors on top: every reading now goes through turned, warped axes with no
  common period, the coverage's mask is gone and a dark deck's light varies by its optical depth; pannus under heavy
  rain, layers leaning with the wind's shear, cells living their genus's life. The effects come from `sky.c`'s air, sun,
  clouds and light of the frame or from published laws (Hillaire 2016 and 2020, Mitchell 2007, Wronski 2014, Brock et
  al. 2016, Hullin et al. 2011, ISO 9358, Vlachos 2008, Pattanaik et al. 2000, Watson and Yellott 2012, CIECAM02, CIE
  191): the air at half the screen's size, the measure on 64 x 32 cells, one combined pass at the screen's size, about
  0.09 ms on an RTX 4090 at 1,280 x 720 with 8 samples. The simulation does not change.

- **The dedicated server starts as a server, stops at any moment, and has its own window** (4 December 2026, the
  user's report of the same day: "a server must start, not the game", then the window of the real dedicated program;
  `docs/MULTIPLAYER.md`, "Step 5: the dedicated program, its stop and its window"; `docs/PORTING_PC.md` §61.4;
  `spec_multijoueur` §7.4, read in `rFactor Dedicated.exe`). `rfpc +dedicated` opens no video, no sound device, no
  controller and no game menu, as the real program, whose imports have no Direct3D, DirectInput or Bink: the F1 2000 RVR
  server open at 7.84 s instead of 267.88 s. `dedicated.stop` is read from the start (0.35 s during the start, 2.27 s
  during a circuit's load); the launcher offers "Force stop" 10 s after Stop (that server's process only) and refuses
  to start a server on a copy whose version is not the launcher's. A server has its own window (the game's information,
  the drivers and the AI, Boot, Ban, Add AI, Add 5 AI, the restarts, the next session and circuit, a chat line; closing
  it stops the server), `+nowindow` none, and a switch per server on the launcher's page.
- **Rain on the cars: closed cockpits taken for open ones** (4 December 2026, the entry of 3 December; manual, "Rain on
  the cars (the port's own, after a clean-room spec)", its paragraph on the sky over the driver). Shift Street's Lancia 037, Charger 68,
  Bentley Arnage, Aston Martin DB5 and others took no wiper and showed the lens's drops in their cabin: the roof test's
  five rays rose from 0.3 m above the middle of the cockpit view's parts, which lies ahead of the driver under the
  windscreen (the dashboard's vertices), so they started above the glass and ahead of the roof. Now the sky is sought
  over the driver's eye (the cockpit camera's at rest, `race.c` `race_vehicle_eye`): closed when three quarters of 61
  directions within 30 degrees of the vertical meet the model, a head's shell around the eye looked through. Survey
  (`matsurvey matrainonly`): Shift Street 150 open before, 116 after (66 cars closed, 32 opened: convertibles, roadsters,
  pre-war cars); RallyWorld 261, 79 (186 closed, the 918 Spyder opened); rFactor 72, 73 (its pace car, a roadster).
  Left, three open models classed closed by their own cameras (inside the body or under a cover: the Red Bull of
  Shift Street's F1 2016, its Lola B2K10, RallyWorld's hill-climb WSL); Shift Street's `ALFA23`, reported closed, is
  open by its model (nothing over the eye). The 307 CC (roof down), the 911 Targa (panel on), the sprint car (its wing)
  are the user's to judge.

- **Several dedicated servers, and the game beside them** (3 December 2026, the user's request of the same day;
  `docs/PORTING_PC.md` §61.3; `docs/MULTIPLAYER.md`, "Step 5: several dedicated servers, and the game beside them";
  `spec_multijoueur` §7.3, read in `rFactor Dedicated.exe` and `rFactor.exe`). The dedicated program takes no named lock
  (its locks are unnamed): `rfpc +dedicated` no longer takes the game's single instance, so the game starts while a
  server runs and joins it, each server on its own run folder (log, player key, list port, status) and profile (the
  game's word `+profile "<name>"`), its ports in its status. The launcher stays open after Play (Play greyed while the
  copy's game runs, a setting changed meanwhile said to apply at its next start, a copy in use neither repaired nor
  uninstalled, what runs read from the system so that a launcher opened again finds it). The page keeps several saved
  servers (`rfpc\DedicatedServers.ini`: create, duplicate, rename, delete into `DedicatedServers.deleted`; the one
  there was kept as the first) and runs several at once, each with its card (state, ports, Start, Stop, log, Show); a
  new server gets free ports, a port taken is said before the start.

- **Rain on the cars: every material, the wiped arc** (3 December 2026, the user's reports of the same day: no drops on
  the Golf 2 of Shift Street, neither on its windscreen nor on its body; the wipers that do not really clear the glass;
  manual, "Rain on the cars (the port's own, after a clean-room spec)"; PC manual §66). The rain on the cars lived in
  the lit programs of the port's own families: a part drawn by a mod's own HLSL shader (the Golf's body, windows, lamps
  and cabin) or by a program lit by no light stayed dry, and the windscreen's water was never drawn over a mod's glass.
  Now drawn over each such draw by the port's own program (the same terms, where the material draws, through the fog), a
  mod's program given the view's frame and the part's model-view for it; a lamp's glow or a part adding its light takes
  no water. The test word `matrain` (with `matsurvey`) reports each race model's materials by how they take the rain:
  over rFactor's 308 cars, Shift Street's 1,330 and RallyWorld's 1,977, the
  materials dry before and now drawn over: Shift Street's mod shaders on 857 cars (4,145 materials), the programs lit by
  no light on 185 cars (226: mirrors, faces); none left without the rain; the dry parts facing up and the glass
  without water left are the models' own (engine bays, inner panels, small screens). The wiped arc: the blade wiped, but the spec's landings covered the arc again within a tenth of a
  second and the fog's veil was never wiped; the arc behind a blade now fills again at the pace of the other cars'
  wiped arcs (2 s of heavy rain) and the blade takes the film and the fog. Its cost: 0.03 to 0.05 ms from the chase cameras and 0.23 to 0.25 ms from the Golf's cockpit
  on an RTX 4090 at 1,280 x 720 with 8 samples (the water now drawn on its glass). Left then: the cockpits
  of a few closed cars taken for open ones (their roof not found: Shift Street's Lancia 037, Charger 68, Bentley Arnage, Aston Martin
  DB5, Alfa 33: no wiper, the lens's drops in their cabin), corrected the next day (above, "Rain on the cars: closed
  cockpits taken for open ones").

- **Rain on the cars, Part 3: the lens, the mirror and the drips** (3 December 2026, the user's request of the same day;
  manual, "Rain on the cars (the port's own, after a clean-room spec)"; PC manual §65). Not the game's: it puts no
  water on a camera, a mirror or a car. After a clean-room behaviour spec of a known rain effect: drops on the camera's
  lens (near and out of focus on the car's cameras, small on the track's, none in a closed cabin), four layers of drops
  running across the rear view's mirror, and the drops leaving the wet cars within 20 m (their body, their wings' and
  roof's edges, their wheel arches out of a puddle, an open car's windscreen read back from the graphics card), carried
  by the near cars' air, gone in their wheels, a ring where they land on the wet road; the tyres' own spray stays
  `~Spray Drops`' (`~Rain Lens Drops`, `~Rain Mirror Drops`, `~Rain Car Drips`: PC 1, 1 and 2,000, Vita 0; the
  launcher's Weather page, 27 languages). Its cost on an RTX 4090 at 1,280 x 720 with 8 samples: 0.02 to 0.17 ms a
  frame (estimated 0.2 to 0.5 ms at 3,440 x 1,440). Left: the user's look in a wet race; the water on the glass of the
  Golf of Shift_Street (Part 2).

- **Rain on the cars, Part 2: the glass and the wipers** (3 December 2026, the user's request of the same day; manual,
  "Rain on the cars (the port's own, after a clean-room spec)"; PC manual §64; `spec_meteo` §4.2). Not the game's: its
  wipers sweep nothing. After a clean-room behaviour spec of a known rain effect: the glass of the car the camera
  follows unwrapped (the port's own unwrap, cached), its water simulated in the unwrap on the graphics card (40,960
  drops' places landing, clinging, running, merging, blown by the air, the spray of the car ahead), its film, the
  breath's fog, the view through the drops bent from the cockpit, the wipers (a car's own `WIPERLEFT` and `WIPERFIGHT`
  as the game turns them, else the port's from its windscreen, switched with the rain) wiping the water and leaving
  their traces (`~Rain Windscreen`, `~Rain Glass Refraction`, `~Rain Breath Fog`, `~Rain Wipers`: PC 1, Vita 0; the
  launcher's Weather page, 27 languages). Its cost on an RTX 4090 at 3,440 x 1,417 with 8 samples: 0.25 to 0.3 ms from
  the chase cameras, 0.45 to 0.65 ms from the cockpit. Left: Part 3 (the lens, the mirrors, the drops a car throws);
  the water on the glass of the Golf of Shift_Street (found, not shown).
- **Multiplayer cheating, the re-simulation by sampling** (3 December 2026, the cheating step's second part;
  `docs/MULTIPLAYER.md`, "Cheating: the re-simulation", "Cheating: how the re-simulation was tried", "Cheating: the
  inventory"; manual, "Multiplayer: the re-simulation"; `spec_multijoueur` §12.1, §12.2; protocol 17). The game runs no
  other machine's car and no command travels (`sub_532800`, `sub_5217C0`, `sub_533AC0`): a car made stronger within what
  a car can do is not seen. The port's server (under `~MP Cheat Checks`) asks each PC client now and then for a past
  span of 2 to 3 s of its driving (`RPASK`, every 15 to 30 s), replays the window the client sends (`RPWIN`: the car's
  state, each call's environment and the commands of each step, deflated, 12 to 15 kB at a tenth of its upload) on its
  own copy of the player's physics (`physrp.c`, `physrp_mb.c`, the PC's only) and compares each state the client sent
  and the car's hash at the end; two windows apart among the last four, a report (the first part's channel); contacts
  with cars and objects, the tables' draws, the port's water, the pits and Brake Help refused, confirmed by the server's
  view or counted (six in a row, a report). Tried on the loopback: the replay exact to the bit (151 windows of 151
  alone, 56 of 56 through 150 ms of latency, jitter and losses with Escape, 59 contacts and three driver changes: no
  report); the engine × 1.2, the tyres × 1.5, a car 0.8 times as heavy and made-up commands each reported, 43 to 78 s
  after the cheat began; at the game's 64 kbit/s a window takes 24 s, the cheat reported after 115 s; a window replayed
  in 48 ms (sliced at 1.5 ms a frame), the recorder 22 µs a call; the readers fuzzed. Left: a Vita's car (the copy in
  float, step 6), what the copy cannot replay, the trial on two PCs ("Multiplayer later: cheating" above).

- **Multiplayer cheating, the plausibility checks** (3 December 2026, the cheating step's first part;
  `docs/MULTIPLAYER.md`, "Cheating: the plausibility checks", "Cheating: how it was tried", "Cheating: the inventory";
  manual, "Multiplayer: the cheating checks"; `spec_multijoueur` §12.1, §12.2; protocol 16 unchanged). The game takes a
  received car's state when the sender drives the slot and it is newer, and checks none of its values (`sub_532800`,
  `sub_5217C0`, `sub_533AC0`); it has no rule against a cheater (`/kick`, `/ban`, the votes). The port's server
  (`~MP Cheat Checks`, PC 1) checks each state a client sends of its own car and each line it crosses (`netcheat.c`): a
  move its speeds cannot make to no place the game puts a car, a speed past its gearing's, positions against speeds, a
  car over no ground, a clock ahead, the lap's line far from the line, a lap far too short or too fast, numbers no car
  has; Escape, the pits, contacts, rollovers, swaps and take-backs allowed. Each report in the server's log, on the
  host's screen and to the administrators with its numbers; a kick only with `~MP Cheat Kick` (0: never). Tried on the
  loopback: each cheat (a jump of 300 m, speeds sent × 1.5, a clock 25 % fast, a faked lap line) reported within 4.4 s
  or at its first false crossing, a kick at 3 reports 13 s after the cheat began; the honest runs (a 25-minute session
  through 150 ms of latency, jitter and losses with Escape and a line cut, 110 contacts, three driver changes of the
  host's car, the AI driving with stops) never reported, the largest share of a bound 0.69; the checks fuzzed. Left: the
  re-simulation by sampling ("Multiplayer later: cheating" above) and the trial on two PCs (the author's tester).

- **Rain on the cars, Part 1: the bodywork** (3 December 2026, the user's request of the same day; manual, "Rain on the
  cars (the port's own, after a clean-room spec)"; PC manual §63; `spec_meteo` §4.2). Not the game's: rFactor keeps its
  cars dry, and its wipers, when a car declares them, sweep without end whatever the weather (read again: no control, no
  weather input). Made after a clean-room behaviour spec of a known rain effect: the weather's intensity, wetness,
  standing water, dryness and soft start; each car model's vertices' exposure to the sky and heat (made once, cached);
  each car's 32 x 32 wetness map seen from above (the open sky, the drying, its wheels' water); the wet materials
  (darker, glossier, a film of water, the sky and the scene mirrored); the drops and the streaks on the body and the
  glass seen from outside, turned with the speed (`~Rain Car Wetness`, `~Rain Car Drops`: PC 1, Vita 0; the launcher's
  Weather page, group "Rain on the cars", 26 languages). Its cost on an RTX 4090 at 3,440 x 1,417 with 8 samples: 0.3 to
  0.65 ms a frame (the maps 0.12 ms, the programs the rest). Left: Part 2 (the glass: its unwrap, the water on the
  windscreen, the wipers, the view through it) and Part 3 (the drops on the lens and on the mirrors, the drops a car
  throws).

- **Multiplayer step 5 closed: the two machines' return, the host's own car, no migration on a dedicated server** (3
  December 2026; `docs/MULTIPLAYER.md`, "Step 5: no migration on a dedicated server", "Step 5: the two machines'
  return", "Step 5: the host's own car", "Step 5: the inventory"; manual, "Multiplayer: the two machines' return and the
  host's own car"; protocol 16). A server of the dedicated program names no backup and never moves (the author's rule of
  the same day, `mg_on`): when it stops or dies its clients read "Connection lost" and go to the main menu, as the
  game's (§8.8.1); the dedicated server as a player's server's backup dropped ("no, we never migrate to a dedicated
  server"). Two machines whose line was cut come back to one server: the server a lone backup took asks the first one
  each 2 s (`PROBE`), the first answers signed by its session key to a backup it named only (`HOME`), the lone one
  closes (`BYE` 8: its clients follow) and its machine joins the first again, its held car taken back (a line cut 40 s
  in a race: back in the car 8.3 s after the line). The host's own car at a hot swap as the game's host's (`sub_461870`,
  `sub_528A10`, `sub_52D580`, `sub_560670` test nothing of the host): ridden, handed over in motion or at a stop, given
  back. Every new reader fuzzed. Left: the trial on two or three PCs (the author's tester).

- **The launcher's Dedicated server, Tools and Debug pages** (3 December 2026, the user's request of the same day;
  `docs/PORTING_PC.md` §61.2 and §40.13; `docs/MULTIPLAYER.md`, "Step 5: the dedicated server's page";
  `spec_multijoueur` §7.2, read in `rFactor Dedicated.exe`). A page "Dedicated server" just under Home sets everything
  the game's dedicated program sets (its four pages and its files: the server, the connection, the series and its
  classes, the circuits in their order, each session, the start and race control, the rules, the aids allowed, the AI,
  the drivers and spectators, the votes, the automatic advance, the port's network choices), with the game's values,
  bounds and defaults, in the dedicated server's own profile (`UserData\DedicatedServer`: `DedicatedServer.plr`,
  `Multiplayer.ini`, `Dedicated<rFm>.ini`, `rfvita_options.ini`), which `rfpc +dedicated` now starts on, as the game's;
  Start, Stop, its state and its log; the administrator's commands through two files of its run folder. A page "Tools"
  under Mods holds the rain tyres and their manager and the steering per car (from Controls); a page "Debug" under
  Advanced the force feedback's recorder (from Controls) and the diagnostics (from Advanced).

- **Multiplayer step 5: in sync** (3 December 2026, from the author's trial with a friend the same day; `docs/MULTIPLAYER.md`,
  "Step 5: in sync"; manual, "Multiplayer: back at the first try, the remote cars in sync", "The remote cars without
  jumps", "The remote cars' effects", "The remote cars' pit crews"; protocol 15). The AI holds a departed driver's car
  in a race only (`~MP Car Hold`; in the other sessions the game's rule at once, `sub_52A480`, `sub_530820`). A driver
  back joins at the first try: the join's rendezvous for the whole join wait, the reflection asking other nodes, the
  old connection closed at once on the slot's secret or the player key (10 returns of 10 at the first try on the
  loopback with loss; before, none). The remote cars without jumps: the port's choices `~MP Modern Rates` and `~MP
  Smooth Cars` (the client's clock spread, the sends on their due times, the carry by the shown car's velocity) and the
  springs' pose carried to the tick's time (a port defect, fixed); the server's car on the client 0.448 to 0.027 m of
  mean gap, 33.1 to 1.7 jumps past 25 cm a minute. The remote cars' effects as the game's class 1 events (`NET_EV_FX`,
  `spec_multijoueur` §9.1, §10.4, passed as a replay passes them, `sub_59B9E0`): smoke, dirt, spray, sparks, flames,
  backfires and skids on the other machines, from the car's own wheels under the temporary vehicle. The remote cars'
  pit crews (`NET_EV_STOP`, the game's class 5 subtype 2 event, `sub_562E30`, `sub_491C60`): each crew served the car on
  both machines at the same times to the hundredth. Left: the trial on two PCs.

- **Multiplayer step 5: the dedicated server and its votes** (3 December 2026; `docs/MULTIPLAYER.md`, "Step 5: the
  dedicated server and its votes"; manual, "Multiplayer: the dedicated server and its votes"; `docs/PORTING_PC.md` §61;
  `spec_multijoueur` §5.2.1, §7.1, §8.6, read in `rFactor Dedicated.exe`; protocol 14). `rfpc --Headless 1 +dedicated`
  (the launcher's "Dedicated server"): a server without a player and without a window on the profile's series, its
  circuit list (`Dedicated<rFm>.ini`, the game's file; the circuits as the menus' catalogue lists them) and its
  `Multiplayer.ini`; the loop at `Dedicated Target Rate` (`sub_50CA70`); `Pause While Zero Players`, the session's end
  and the automatic advance as the dedicated program's (`sub_502810`, `sub_501120`: `Allow Hotlap Completion`, `Delay
  Between Sessions`, `Delay After Race`, the next circuit after the race, the weekend again without a human car); the
  votes as its (`sub_500870`, `sub_5005C0`, `sub_508EE0`: every command and button, the ten checks, 45 s, the yes
  needed, the actions), one vote per player proved by his connection, slot or key, never his name; the next circuit by
  closing and opening the server, its clients joining again by themselves (`BYE` 7, the port's way); `/shutdownserver`,
  the launcher's Stop. The two machines' limit done the same day (above). Since the same day a server of the dedicated
  program never moves (the author's rule: no backup, its clients' "Connection lost" when it ends, as the game's).

- **Mods folder only: rFactor's own content and the archives of `Mods`** (3 December 2026, the user's wish of the same
  day: only the mods of the `Mods` folder count, offline, online and on the dedicated server, rFactor's own content
  staying; the manual's "Mods folder only (port choice)"; PC manual §40.12; `docs/MODS.md`; `docs/MULTIPLAYER.md`,
  "Mods folder only: what a host offers"; port choice `~Mods Folder Only`, PC 1, Vita 1). The game's own content is a
  clean rFactor 1.255's names (290 folders and 2,063 files under `rFm`, `GameData\Vehicles`, `GameData\Locations` and
  `GameData\Talent`: `game/stocklist.h`, written by `tools/stocklist.py`; names only, no byte of a game file); a mod
  installed loose there is left out of every file call (`modfs.c`), one line of the log each, and no longer comes
  before an archive's file. A host offers only that catalogue; a client that has the server's mod only loose downloads
  it as a zip. The launcher's Mods page lists the loose mods with **Tidy** for each (a copy only) and the switch; the
  installer names the loose mods of the installation it copies and tidies them into the copy's `Mods`, ticked by
  default; the PS Vita page never takes a loose mod. The smoke's `sim` lines unchanged (`f7f077e0a266`).

- **The flat clouds over the volumetric ones** (3 December 2026, the user's report: the old flat clouds still drawn with
  the new volumetric clouds; the manual's "The middle and high layers remade (port choice)" and "The track's painted
  clouds under the dynamic sky (port choice)"; port choices `~Sky Cloud Layers`, PC 1, Vita 0, and `~Sky Track Clouds`,
  PC 0, Vita 1): the flat, tiled clouds were the dynamic sky's own middle and high layers (`~Sky Variety`'s
  altocumulus, veil and cirrus, one textured surface each, the altocumulus' cells repeating every 2.9 km), found with
  the test words `skylayers=` and `skylayer=` at Montreal_GP and Brianza_JR, whose `SKYBOXI` holds only their distant
  scenery; some mods' tracks (MetropolitanExpress, RallyWorld's rondecevenole) also paint cloud domes in their
  `SKYBOXI`, which were drawn over the dynamic sky. The two layers are thin volumes now (the middle one marched in
  three samples, the high one in one), lit as the low clouds, from octaves turned against each other and the weather's
  map: no tile to the horizon, their shadows and the camera's sun from the same depth; the track's painted layers are
  left out under the dynamic sky, its horizon and mountains kept. At most 0.04 ms a frame at 1,280 x 720 on an RTX
  4090 (the PC manual's "The middle and high layers and the track's painted clouds: their cost"); off, the pictures
  as before, pixel for pixel. The same day the user asked for the clouds' new systems to stay as they are, with no
  switch: `~Sky Cloud Map`, `~True Cloud Shadows`, `~Sky Cloud Layers` and `~Sky Track Clouds` left the launcher's
  Weather page (`section = hidden`, the PC's values; the PC manual's "Installer and launcher", §60.4 and §62.4).

- **Multiplayer step 5: the server that moves, the driver who comes back, the administrators by a key** (3 December
  2026; `docs/MULTIPLAYER.md`, "Step 5: what is built" and "Step 5: how it was tried"; manual, "Multiplayer: the server
  that moves and the driver who comes back"; `spec_multijoueur` §5.1, §8.8, §8.8.1; protocol 13). The game's server
  closes with its host (`sub_4BDA30` → `sub_522940`): port choice `~Host Migration` (PC 1, Vita 1) moves it to a backup
  named in advance among the clients that passed the checks (a PC first), signed with the session's key, fed the
  server's state each second, which takes over within a second of the host's silence (1.00 s measured, the other client
  following 1.004 s after its last packet) or at once when the host leaves on purpose; the AI cars driven on from where
  they were shown, one line on every screen, no menu; `/close` closes for everyone. The game unloads a departed driver's
  car (`sub_52A480`, `sub_530820`): port choice `~MP Car Hold` (5 minutes, the author's answer; `/carhold`) has the
  server's AI drive it until he comes back, proved by the 128-bit secret sealed to him at his join or his player key,
  never his name; his laps marked `ControlAndAids` as the game's mixed control. `/admin` sealed with every command
  (`NET_SEAL`), the administrators by their player key (`admin_keys.txt`, `/adminkey`, `/mykey`), remote administration
  from a client's commands and monitor buttons, the rights kept by a migration. The dedicated server and its votes
  came the same day (below).
- **Multiplayer: the host who leaves, his own server, the failure page, the client's car that blinked** (2 December
  2026, the user's trial between two PCs: after he left, his friend got "server closed" and his own join "Join timed
  out." on a page with no way out; the friend's car hidden every 2 s; `docs/MULTIPLAYER.md`, "The host who leaves, his
  own server, the boxes and the client's car"; manual, "Multiplayer: the host who leaves and his own server";
  `spec_multijoueur` §8.8.1). As the game, leaving the session closes the server (`sub_4BDA30` → `sub_522940`, no
  confirmation) and the clients say "Connection lost" and go back to the main menu 5 s later (`sub_533310`); the port
  had kept the server running at the menus. His own server is known by its identifier, not its address: shown "[your
  server]", LOAD GAME back to its monitor (the game's JOIN tab), an old one never listed. The failure page's Back opened
  the IRC lobby's list page, which the port hides: it opens the list now, and `~MP Box Keys` gives Enter / Cross and
  Escape / Circle to the multiplayer's boxes, in the game's menus and the seven themes. The car states: the menu of
  Escape paused a client's session online and the monitor's replay made it wait; the session goes on now (`~Online
  Monitor Replay` 0): 10.2 states a second under the menu and at the monitor (0.4 to 2.6 before), never hidden. Protocol
  12 unchanged; the host's migration stays in step 5.

- **Cloud shadows that follow the clouds** (3 December 2026, the user's report of 2 December: the clouds did not seem
  to cast shadows, "the light just drops"; the manual's "Cloud shadows that follow the clouds (port choice)"; port
  choice `~True Cloud Shadows`, PC 1, Vita 0): the scene's sky light no longer follows the clouds over the camera's own
  sun (it rose by up to 0.23 for the whole picture when a cloud hid it) but the share of the sun on the ground about the
  camera; the clouds' shadow map marched through the view's extinction in 40 samples; its edge softened by the sun's
  disc at the clouds' height (14 m of radius at 13:00, 52 m at a 10 degree sun). Under a cloud's shadow only the sun's
  direct light drops; a cloud's shadow is seen crossing the track. Off, the programs and the light as before.

- **Clouds that do not repeat** (3 December 2026, the user's report of 2 December: the clouds "are patterns that
  repeat"; the manual's "The clouds' weather map (port choice)"; port choice `~Sky Cloud Map`, PC 1, Vita 0): the low
  layer laid out by a map of the weather made once a run (81.92 km: the coverage's clear spells and clusters, the cells'
  strength, a warp of the noise volume's reads by up to 2.5 km), the volume read 1.6 times smaller through the warp: no
  clump of clouds comes back at a spacing to the horizon; cumulus with flat, level bases and sharp edges, towering and
  flat ones side by side. The view, the clouds' shadows and the camera's sun read the same volume; off, the program's
  text and the picture as before.

- **Ambient occlusion** (3 December 2026, the user's request of 2 December: an occlusion like NVIDIA's HBAO+, written
  for the port from the public papers, nothing of HBAO+ copied; the PC manual's "Ambient occlusion (port choice)"; port
  choice `~Ambient Occlusion`, PC 1, Vita 0): the sky's light in the main view darkened where the scenery and the cars
  hide the sky (under the cars, the wheels, the cockpit's corners, the foot of the walls, the stands' corners): GTAO's
  horizons (Jimenez et al. 2016) in the main view's depth prepass, 2 slices of 6 points on each side interleaved over
  4 x 4 pixels (Bavoil and Jansen 2013), a 4 x 4 blur that keeps the edges, full resolution, with FSAA's 8 samples;
  only the ambient's sky part, never the sun, the lamps, the headlights or the glows; off, the picture to the pixel.
  0.09 ms a frame at 1,280 x 720 on an RTX 4090 (about 0.5 ms at 3,440 x 1,440).

- **Directional light** (3 December 2026, the user's report of 2 December: the light looks "global", the cars and the
  scenery flat; the manual's "Directional light (port choice)"; port choice `~Directional Light`, PC 1, Vita 0): the
  port's lit programs light in linear light: the sun on each face by the cosine of its angle (before, every face within
  some 40 degrees of the sun was held at white: 41 degrees at 13:00 at Brianza_JR), the sky's light by the surface's
  direction from the dynamic sky's atmosphere (bluer from above, the ground's bounce from below, the overcast sky's
  from above), the ambient held to the sky's share of the light at the sun's height (at 17:30 the GDB's ambient, 77 %
  of level ground's light, held to 45 %); the night, the lamps and the glows the game's; off, the programs to the byte.
  The day's four choices cost the card 0.2 to 0.4 ms a frame at 1,280 x 720 with 8 samples on an RTX 4090, up to
  about 1.7 ms at 3,440 x 1,440, where the scenes measured stay over 190 frames a second on the card (the PC
  manual's "The light, the sky and the clouds of 3 December: their cost").

- **The themes: the profile's Create and Delete, Pit Wall's Customize and its tabs** (2 December 2026, the user's
  report: in some themes Create and Delete lie over the player page, and Pit Wall's Customize and its sub-menu are
  misplaced; `docs/MODDING_THEMES.md`, "A generic layout: every page" and "Testing a theme"). The player page puts
  Create and Delete (and an empty frame around them) over the right end of the profile spinner's rectangle, which the
  game's art leaves to them; Pit Wall, Telemetry, Retro and Desk right-aligned the spinner's box over that end. Their
  generic layouts now end a spinner's box before the buttons over its right end and start its caption after those over
  its left, and draw an empty frame holding buttons as an outline or a group box. Pit Wall drew the open branch's tabs
  from the navbar's top, over Customize's button, so a press on the button hit a tab and never folded the branch: the
  tabs now hang under the button, in the room the game gives them; Telemetry's dropdown (over the page) and Retro's
  glass menu (under the panel, over the circuit's card) became rows of keys or pills beside their branch, the page
  making room. The delete confirmation was in place in the seven themes. Test words `themeinputon=tab:B:I`,
  `themeinputshot`, `themeinputbranch=N`: the mouse folds the branch, the pad's Cross opens it on the main menu, in the
  four themes.

- **The themes: lists that scroll, the pad's Cross that clicks, every text in the 8 languages** (2 December 2026, the
  user's report: the lists do not scroll, the pad moves the cursor but A does not click, each theme translated in all
  the game's languages; `docs/MODDING_THEMES.md`, "The theme's life", "ui", "lang" and "Testing a theme"). The lists:
  every theme drew its rows from the game's `first`, put back on the selection each frame and counted in the game's
  rows, so the wheel and the bar moved nothing it showed; `ui.first(id, shown [, keep])` keeps the theme's own view
  (the wheel, `ui.scroll` and the bar move it, the selection brings it along only when it changes) and the seven
  themes' lists and monitors draw from it, the wheel a theme leaves scrolling the list under the pointer. The pad: its
  Cross reached a theme only as a `"pad"` event without a default (on the Vita the cursor's left button): it is the
  left button at the pointer now, unless the theme moved a focus of its own with the d-pad, and Circle, Start, the
  d-pad, L1 / R1, L2 / R2 and the right stick have the game's menus' meanings when the theme leaves them (test word
  `themeinputtest`: Pit Wall and Timing Board, the list scrolled and the Cross opening the page). The languages: the
  texts left in English found by a check of the 8 lang files, the dictionary words and the fonts' letters (Pit Wall's
  standings and car words, Paddock's French replays, Timing Board's car buttons, map mark and branch names, Telemetry's
  labels in its monospaced face, which has no Czech letters, and its race length, Race Engineer's pit mark and warm-up,
  Retro 98's units); the Czech and Spanish dictionaries lack the navigation bar, which the themes now say in their
  words (`game.<text>` lines); a capture per theme in German or Czech.

- **Puddles without an AIW, white edges** (2 December 2026, the user's report: Metropolitan Express in the rain, big
  white squares, and puddles' edges still white on the tracks that work; manual, "White squares on a map of the ground,
  white edges at the corridor's"): both were `~Dry Line`'s surface, its texels' wetness written on the cells without a
  ground while their weight was 0, so that the drawing's R / A rose past 1 beside them (up to 20): at every corridor's
  edge (Brianza_JR's barriers' feet, Bryce Canyon's run-off) and all over Metropolitan Express's decks (their cells
  under two levels). R is weighted now. A map of the ground (no AIW's corridor) keeps no depression deeper than 25.5 mm
  as a pond, and none at all at cells wider than the choice's (Metropolitan Express: 1.53 m, its 26 ponds gone; manual,
  "Standing water, puddles and aquaplaning (port choices)"). The tracks with a corridor keep their maps and their
  simulation, dry and in the rain.

- **The 370Z's steering wheel: a car's GEN as the game's copy holds it** (2 December 2026, the user's report: in Shift
  Street the Nissan 370Z Nismo's steering wheel does not load; manual, "A car's GEN as the game's copy holds it: the
  370Z's steering wheel (the game's rule)"; `spec_petits_systemes` §7.2, `spec_modeles_voiture` §3.1): the game reads
  a car's GEN from the copy `sub_58C300` writes, whose lines have no trailing tab, so a `}` followed by a tab closes
  its block there (the tracks' scenes keep the tab); the 370Z's `WHEEL` stayed under the head lamp `HlightDS`, which
  the cockpit's view does not walk. Its four VEHs draw their steering wheel in the cockpit and turn it, the OMP and
  MOMO levels too; in SSTR the steering wheels not drawn in the cockpit go from 14 to 0 (the 370Z, the Mazda RX-8 2011,
  the Subaru WRX GDC, the Toyota Supra MK4), RallyWorld's Focus ST from 2 to 0, the stock game unchanged. Also: the
  upgrade marks write `//` in a race model, a token defined twice takes both values, and the 360 Modena's parts after
  its steering wheel are the root's, as the user saw.
- **Multiplayer: the DHT made reliable** (2 December 2026, the author's trial with a friend: the server's address found,
  its announces and the friend's rendezvous deposit kept by one node or none; MULTIPLAYER.md, "The DHT made reliable";
  the manual's "Multiplayer: the DHT made reliable"; protocol 12): lookups that keep 48 candidates and drop the failed
  ones first, late answers taken, spares for the announces refused; every store read back and announced again in 90 s
  until 4 nodes hold it; the server's rendezvous keys watched at their 12 closest nodes every 2 s; BEP 42 by a clear
  majority, once; the strangers of the DHT left out (a server's own address under its key, given by a node that does not
  give it for every key); BEP 44's signed records, the players who met remembering each other (their keys, their last
  addresses, a server opening its router's way towards them); a server shown within seconds from its signed record
  (BEP 44, tied to its address) before it answers, the rendezvous begun with the list; the node started at the main menu
  (`~DHT At Start`), its cache refreshed; a join through a router of two public addresses. Tried on the loopback, 10 trials each (a DHT with
  the real one's faults, the author's box, a line of two addresses): `main` joined 1 of 10, this change 10 of 10, the
  server shown in 2.4 s (median; 6.1 s at worst), in the session 2.5 s after JOIN. What remains: the trial between the two
  lines.

- **Tone mapping: Gran Turismo 7's curve** (2 December 2026, the user's request; the PC manual's "Tone mapping (port
  choice)"; port choice `~Tone Mapping`, PC 1, Vita 0): the 3D world drawn into an R11G11B10F picture where the real
  sources of light pass white (the sun, the specular and the reflections, the lamps, the light the blends add), brought
  to the screen by GT7's tone curve in its SDR mode (Polyphony Digital's sample, MIT, in GLSL in
  `platforms/pc/src/vulkan/vk_tone.c`), baked into a 48^3 table with a dither; the interface drawn over it as before;
  the showroom over the page; the rear view in floating point; off, the game's picture to the pixel. About 0.02 ms a
  frame at 1,280 x 720 with 8 samples.

- **Multiplayer: the downloads' speed** (2 December 2026, the author's trial with a friend: a mod of 689 MiB at 5.6
  KB/s, 35 hours; MULTIPLAYER.md, "The downloads' speed"; the manual's "Multiplayer: the downloads' speed"; protocol 11):
  the files' bytes in a flow of their own outside the race's budget (`game/netflow.c`: LEDBAT's delay target with TCP's
  slow start and loss recovery, SACK's runs, a sender thread paced, quiet while somebody races, `~Download Rate Limit`);
  an archive of the server's `Mods` sent whole and the same, byte for byte (`game/netzip.c`, `game/netarc.c`: its layout
  and rules checked without unpacking, a map of pieces each with its SHA-256, the whole file's SHA-256, the maps cached);
  never sent what the client has in any of its archives (an index of its `Mods`); an archive with a program, or a mod in
  folders, item by item with a zip's deflated members as they are; a download that stops goes on; the box's speed and
  time left. Tried on the loopback: 5.6 KB/s before; 47.2 MiB/s at 30 ms and 1 % lost, 18.6 at 60 ms and 5 %, 172.6
  without delay; an update of three members 0.1 MiB received of 176.4. What remains: "Multiplayer: downloads from several
  sources, before joining" above.

- **Multiplayer: the connection without setting anything** (1 December 2026, the author's request: play with a friend,
  each at home, no port to forward, no address to type, his box refusing UPnP; MULTIPLAYER.md, "Step 4: the
  rendezvous", "Step 4: IPv6", "Step 4: Windows' firewall"; the manual's "Multiplayer: the connection without setting
  anything"): the rendezvous through the DHT without a third player (`~DHT Rendezvous`: the client's address announced
  under the server's key, the server reading it and both sending at once, for the list and the join; the ways' order
  said in the log and the list; `~NAT Keepalive`); IPv6 on the PC (`~IPv6`: the sockets in both families, BEP 32, a
  server listed once, IPv6 first, the IPv6 firewall's pinholes by PCP or UPnP, the Hosting Test per family; protocol
  10); the launcher's rule in Windows' firewall for the copy's `rfpc.exe` (one confirmation, removed with the copy). Tried
  on the loopback: the list reached by the rendezvous in 4.5 s, the session entered 2.9 s after JOIN, in IPv4 and in
  IPv6; a symmetric NAT's failure said; netfuzz 58 million inputs, no fault.

- **The launcher: the force feedback's settings Real Feel does not read, greyed** (1 December 2026, the user's
  request; PC manual §57): with "Force feedback model" on Real Feel (now first in the card), the 21 settings only the
  port's model reads (its thread's: the minimum force, the damping, the loop, the calibration's corrections, the update
  interval; the column's friction, but for a pad whose steering the force feedback drives) are greyed, their values
  kept and nothing written, with "Not used with Real Feel." in the 26 languages; active again at once with another
  model. The wheel's rotation, the clipping shown and the three settings that still set when "FFB CLIP" shows stay
  active. `rfpc` unchanged.

- **Menu themes: the system and the example theme Pit Wall** (1 December 2026, the user's request; the manual's "Menu
  themes (port choice)", MODDING_THEMES.md): `~Menu Theme` (0 by default: the game's menus, the same pixel for pixel)
  and `~Theme Screens`; Lua 5.4.8 in a sandbox (base, string, table, math, utf8; its memory and its time per call
  limited); the interface of `theme_api.c` (drawing, TrueType text through stb_truetype, the screen's classes, the
  languages, the model of each page read through the main loop's own drawing and actions, the 3D car without the
  showroom's scene); a theme in error, looping or out of memory gives the game's menus back with its file and line in
  `log.txt`; the launcher's theme on the Mods page (26 languages); the inventory of the 158 pages; the test word
  `themetest` (every page drawn by the theme, its widgets pressed through the theme's input). Then, for the themes of
  the other designs: the readers of the session and of the car (`game.setup`, `laps`, `map`, `trace`, `inputs`, `next`,
  `records`, `controllers`, the HUD's and the standings' figures, `car.sheet`, `car.upgrades`), the credits' lines,
  `sys.save` / `sys.load` (a theme's own store, its reader fuzzed), `themeflow` (the whole way through the theme's input)
  and `themesizes` matching the screen. What is left: "Menu themes (a port feature)" above.

- **The multiplayer, the rest of steps 3 and 4: the vote page's Setup, the server's fixed setups, the server's replay
  on request, the last readers fuzzed, the router's public port, BEP 42, the port's texts in the game's language**
  (1 December 2026; MULTIPLAYER.md, "Step 3: the rest" and "Step 4: the rest"; the manual's "Multiplayer: the rest of
  steps 3 and 4"; `spec_multijoueur` §3.6, §6.3, §14 read again in the executable): protocol 9's `NET_SVM` (a setup's
  text in parts of 1 KiB, its SHA-256 in each, read by `netsvm.c`'s bounded reader), `Keep Received Setups` and the
  `Received` folder; Fixed Setups' setup sent to each client's car, the garage held only on the network as the game; the
  Request Replay button and the server's last replay through the downloads (the box, the SHA-256), kept in the port's
  replays; `tools/filefuzz`'s SCN, AIW, cockpit and HLSL targets and every reader's target in the Linux CI; PCP asked
  again with no preference, UPnP IGD v2's AddAnyPortMapping, the mapping read back from the router's table, the public
  port probed before it is announced; BEP 42's identifier made from the public address; `porttext.c` (40 texts, the
  game's eight languages, `~Translated Port Texts`); a test run never asks the real router. Tried on 127.0.0.1 only,
  through `tools/netsim.py` (+300 ms, 10 % loss: the setups, the fixed setup and the replay through, the replay played;
  every setup and the replay changed on the way refused) and `tools/natsim.py` (`--igd 2 --range`). IPv6 left for step
  6 (MULTIPLAYER.md, step 6, "IPv6").

- **The multiplayer, step 4: the Internet list by BitTorrent's DHT alone, the routers' ports, the Hosting Test, hole
  punching through a port node, the list's sorts; mod downloads on by default** (1 December 2026, the project author's
  request after a race with a friend: "the list must fill by itself"; MULTIPLAYER.md, "Step 4: what is built" and "Step 4:
  the inventory"; the manual's "The Internet list (step 4)" and "The downloads"; `spec_multijoueur` §3.2, §3.3, §10.5
  read in the executable): the port's own DHT node (`netdht.c`, BEP 5) on every server and player, its caches of nodes
  and of servers seen, the public bootstrap nodes at a first start only; a server announced under a shard of its
  version's key and under the key of every version, again every 15 minutes; the list's lookups, the servers seen, the
  LAN and the favourites at once, `Concurrent Server Updates` at a time (on a local DHT of 60 nodes 20 to 150 ms apart:
  the first server shown in 270 ms at a first start, 1 ms from the caches); the router asked by PCP, NAT-PMP or UPnP IGD
  (the default gateway only; `netgate.c`; the creation page's box, ticked by default), its ports given back at the
  server's end; the game's Hosting Test made by another port node; introducers and hole punching, their failures said in
  the list; the sorts by the game's toggle, Stop, the status texts, the platforms a server takes, another version's
  servers shown with their version; protocol 8; `~Mod Downloads` (the author's addition), and a fault of step 3 fixed
  (the first join closed the music's file handle, which later closed a download's archive). Tried on 127.0.0.1 only:
  `tools/netdht` (a local DHT), `tools/natsim.py` (NATs and routers), `tools/netfuzz`'s new targets.

- **The multiplayer, step 3: two defects of step 2, a server of another version in the list, the passwords, the
  downloads and their allow-list** (1 December 2026, the project author's request; MULTIPLAYER.md, "Step 3: what is
  built" and "Step 3: the inventory"; the manual's "Multiplayer (step 3)"): a car's status and laps the same on every
  machine outside a race (no simulated end on the network, the crossing's own time, the host's car's laps in its
  record, a joiner's laps and standings); another protocol's server listed by its header; the passwords proven by an
  HMAC of an Argon2id key sealed in an X25519 channel (Monocypher 4.0.3), three failures then a growing wait; the files a
  client lacks offered with a manifest, one box, chunks in the client's budget, each file's SHA-256, kept as zips in the
  port's own Mods folder, the archives mounted again and the lists read again; the allow-list, the paths' rules, the
  types' limits, the free space; `tools/filefuzz` (the readers of a downloaded file; it found four faults, fixed) and
  `tools/netfuzz`'s FILES. Left: the setups sent and fixed, the server's replay (Multiplayer step 3's item above).

- **The steering per car with every controller: the car's rotation drawn without a wheel, the pad's column given the
  car's rotation and power steering** (1 December 2026, the user's report: with his pad the Ferrari 360 Modena's wheel
  turned through 270° instead of its 900°; manual, "The steering wheel's rotation and the power steering of each car"
  11. and "The pad's steering by the force feedback (port choice)", its third change; PC manual §47 6., §48.5, §55.7):
  a real wheel is the steering on one axis of a controller whose force feedback type is not "Game Pad" (`FFB Device
  Type` 3), or a wheel the calibration measured (`steering_real_wheel`); without one (a pad, the keyboard) the car is
  driven and drawn at its own rotation (the cockpit and the replays: the Ferrari 360 at 900°, pictures before and
  after), the axis never scaled; with a wheel nothing changes (the same `sim` lines). The pad's column takes the car's
  power steering by the wheel's rule, its level 1 what the hands hold at the grip limit, (1 - a) R: on the bench the
  Ferrari 360 at 60 % keeps its parking, hairpins, full stick and drift, and gets a firmer centre (the stick at 0.3 at
  80 to 200 km/h 25 to 37 % less wheel angle; the straight line's heading 0.40 to 0.54° rms against 0.60 to 0.66°, its
  offset 0.52 to 0.99 m against 0.43 to 0.87 m); the wheel's own levels over R, tried, made the stick reach the grip at
  a fraction of its travel (3.8° instead of 1.0° at 200 km/h, a weave once released): not taken. Left: the feel on the
  user's pad (the centre's firmness with a strong assistance), the AIs' and the remote cars' drawn wheels (the game's
  rule, `Steering Wheel Range`), a pad whose controller file says "Wheel" (taken as a wheel, as the game's presets say
  "Wheel" even for the keyboard).

- **The multiplayer, step 2's last points, and step 2 closed: the hot swap in motion, the swap at a pit stop, a
  co-driver of another car, Display Laggy Labels, Show Seating, Delay Vehicle Graphics, the laps after a swap** (1
  December 2026, the project author's request; MULTIPLAYER.md, "Step 2: the last points" and "Step 2: the inventory";
  manual, "The last points of step 2"; `spec_multijoueur` §2, §6.2, §11.4 read in the executable): the protocol's
  version 5; the co-driver takes the car where his machine shows it, at its speed, with the game's 120 bytes of inner
  state (tyres, discs, wheels' damage, fuel, aero damage, engine's life) and the car's scoring, every other machine
  keeping it without a jump; the pit menu's DRIVER line swaps at the stop's end without `Allow Hotswaps`; the
  co-driver's machine loads the slot's car whatever car he chose; the laggy labels (`NetProblem.bmp`, the latency "
  [n]"), the seats and the status, the game's temporary vehicle (`MultiplayerVehicle.SCN`) for a car added while the
  player drives; the car listed once with all its laps, times and best lap on every machine after a swap, named after
  its participant; a spectator's standings without a row of its own. Tried with three `rfpc` on one PC through the
  loopback, a whole weekend among them through the network simulator (the manual's figures); every new reader fuzzed;
  the harness and the smoke unchanged. Nothing of step 2 is left; the trial on two or three PCs is the author's
  tester's, with the package's `LISEZMOI_multijoueur.txt`; the host's own car at a hot swap was done in step 5 (3 December
  2026). Closes "Multiplayer step 2".

- **Real Feel recreated, the PC's force feedback** (1 December 2026, the user's request after the PXN tester's "soft
  locking every transition" with the port's model; manual, "Force feedback: Real Feel"; PC manual §56): the rFactor 1
  plugin (and LeoFFB's standstill model) read statically for its behaviour, nothing copied: the rack force of the
  player car's telemetry (one step in four) over each car's `MaxForceAtSteeringRack`, its smoothing, front grip effect,
  growth limit ("damper"), mix with the game's value, standstill model and keys, read from the player's own
  `RealFeelPlugin.ini` in the game's folder, never written. Port choice `~Force Feedback Model` 2, the PC's default;
  the port's model (1) and the game's (0) chosen in the launcher's new row (the 26 languages). The tester's four
  recordings replayed with his file: Real Feel opposes the simulation's own steering torque by more than 20 N m 0.1 to
  0.34 % of the driving time (the port's model 2.4 to 7.6 %), with no sudden change while that torque is steady; the
  game's force gives his car (`SteeringFFBMult` 0) nothing.

- **Open tracks and rally stages: the timing triggers' planes, the AI's whole path, a ground triangle of no number** (1
  December 2026, the user's "invisible collisions that block the way, tracks that look incomplete, starts in the wrong
  places" at JouxVerte, Targa_rally and LaSerraDalmos; manual, "Open tracks and rally stages"; `spec_circuits` §14,
  `spec_collisions_joueur` §27, `spec_sol_hat` §8, `spec_placement` §8): a track survey (test word `tracksurvey`,
  `tools/tracksurvey_diff.py`) of the user's 142 scenes, from his archive and from RallyWorld's folder. The game finds
  the five timing triggers by name and tests every plane of them, never a wall: RallyWorld's two-plane triggers kept
  a plane as an invisible wall in 269 instances of 90 scenes (LaSerraDalmos's three on the stage, Targa_rally's 16 or more); the game
  keeps every point of the AIW: Targa Florio's 14,773 were cut at 8,192, its grid off the path and the AI moved to their
  stalls at the start; a ground triangle of no number is left out: BalcondeBizkaia/Goiuriaoiz's load no longer ends in
  a stack overflow.
  As the game: the session's VisGroups keep their instances' collision, Targa_rally's practice hides its spectators,
  JouxVerte's AIW is another scene's, the archive is the folder file for file.

- **The pad's steering by the force feedback, second version** (1 December 2026, the user's feel of the first: the
  straight line hard to hold, too much understeer; manual, "The pad's steering by the force feedback (port choice)",
  its second version; PC manual §55.5): measured on the harness's new `straight` scenario (a simulated driver with a
  human's 0.2 s delay and the stick's noise, four cars, 100 to 200 km/h) against the reference's law and the game's
  rule: `~Pad Stick Force` 2 doubled the column's gain at the centre (the driver's loop diverged at 150 km/h), the
  car's torque counted half the reference's (the level 1 at 2 R), the column's inertia made the light single-seaters
  weave. Now the level 1 at R, the column of the first order, the stick force through the game's axis curve with the
  centre's slope fixed: the reference's figures within 0.02° on the AE86, the rF3 and the BMW (0.62° rms against 0.88°
  at 150 km/h). The front's grip limit, port choice `~Pad Grip Limit` (on; the launcher's slider, the 26 languages):
  the physics gives the column each front tyre's slips and peak slip (`PhysPadStep.room`), the hands stop at the
  command where the front reaches its peak: the stick fully over at 1.00 to 1.16 × the peak and the car's best lateral
  acceleration instead of 1.3 to 5 × (the AE86 no longer spins); counter-steer, drift and manoeuvres unchanged. The
  test word `padline`, a simulated driver of the pad round Brianza_JR. Left: the feel on a real pad (the user's); the
  Ka stays the most sensitive car on the straight (as with the reference's law); a faster simulated driver.

- **The multiplayer, step 2's rest: Fixed Upgrades, the rules page's server options, Edit Grid, the penalty mass,
  passengers and driver swaps** (1 December 2026, the project author's request; MULTIPLAYER.md, "Step 2: the rest" and
  "Step 2: the inventory"; manual, "The rest of step 2"; `spec_multijoueur` §3.4, §3.6, §4.3, §6.2, §8.7, §9.1, §9.4 read
  in the executable): the protocol's version 4; the ready code the installed levels or, with Fixed Upgrades, the class
  package's (the host's too), the machine's own car loaded with them; the rules page's allowed aids and Forced Driving
  View written in `Multiplayer.ini`, the host applying its own information (aids, Forced Driving View, Must Be Stopped);
  Edit Grid's page; `/setmass` in the physics as the game (0 off line: the simulation unchanged to the bit) and the
  results' `<PenaltyMass>`; Passenger Select, the riding view, the co-drivers, Driver Hot Swap with its countdowns, the
  car's state and its setup (`Driver Swap Setups`); spectators given every car's record. Tried with two and three `rfpc`
  on one PC through the loopback (the manual's figures); every new reader fuzzed; the harness and the smoke unchanged.
  Also closes "The upgrade codes of the multiplayer". What remains: "Multiplayer step 2" above.

- **The multiplayer, step 2's end: the garages, the contacts, the safety car and the weather of the server** (1 December
  2026, the project author's request; MULTIPLAYER.md, "Step 2: the end"; manual, "Multiplayer (step 2)", "The end of step
  2"; `spec_multijoueur` §8.10, §9.4, §11.5 read in the executable): the protocol's version 3; every car's garage the
  server's on every machine (the game searches it on each machine at the car's load and again at a multiplayer race's
  start, and sends nothing: the port's server keeps that search and its result travels in the vehicle record), also for
  a joiner during a session and the host's AI cars; an AI car meets a remote car at every pass (the AI against AI rate
  filters only two AI cars), each machine judging and logging its own cars' contacts, the position correction's share
  given to the shown car; on a client the server's safety car (shown from its states as slot 104, switched by the race
  control, its crossings the server's) and the caution's rules judged on its own car against it; the server's weather
  (its session's seed, mode, start, scale, mode 4 file and clouds' maps, then its state): the same Variable weather,
  storms, sky and rain at the same time on both machines. Tried with two `rfpc` on one PC through the loopback, a whole
  weekend with the host's AI cars, also under `tools/netsim.py` at 300 ms and 10 % of losses (the manual's figures);
  every new reader fuzzed (`tools/netfuzz`); the harness and the smoke unchanged. What remains: "Multiplayer step 2"
  above.

- **The multiplayer, step 2's second part: the session under the server** (1 December 2026, the project author's
  request; MULTIPLAYER.md, "Step 2: the session under the server"; manual, "Multiplayer (step 2)"; `spec_multijoueur`
  §8.9, §4.3, §11.2 read in the executable): the protocol's version 2 (the server's weekend, serial and rules in its
  information; race control, the grid, the standings, a car's status, the administrator's penalties and laps as events);
  a client's weekend and rules the server's, each change of session followed from its start (the next one, Restart
  Race, Restart Weekend, the automatic advance of `Server Session End Timeout`, `/restartwarmup`); the race's start on
  the server's clock and times (the presentation, the formation at 35 s, the standing start's lights after 32 s, the
  green) on every machine, the grid the server's, a player getting in before the green on his slot; the server's
  standings and the cars' statuses on every machine; the administrator's commands of §4.3 (`/setmass` aside); the AI
  path's bend of the extrapolation (`Path Prediction`), a contact with a remote car faded by its state's age and 75 %
  of its change of velocity given to the shown car, `Remote Vehicle Collision`, the remote cars' engine sounds; `CLIENT
  TEAM SELECT`, the password typed on the join page, the favourites (`bookmarks.xml`), the nationality's index,
  spectators. Tried with two and three `rfpc` on one PC through the loopback (a whole weekend with the host's AI, chat,
  a Boot, a car silent and back, the administrator's commands), also under `tools/netsim.py` at 300 ms and 10 % of
  losses (the manual's figures); every new reader fuzzed (`tools/netfuzz`); the harness and the smoke unchanged. What
  remains: "Multiplayer step 2" above.

- **The pad's steering by the force feedback** (1 December 2026, the user's request, the feel of Assetto Corsa's
  "joypad assist" and CarX; manual, "The pad's steering by the force feedback (port choice)", PC manual §55): the port
  choice `~Pad FFB Steering` (off by default; the launcher's switch, Controls page, with `~Pad Stick Force` and
  `~Pad Steering Feedback`; the 26 languages), only when the controller file's force feedback type is the game's
  rumble pad (`FFB Device Type` 3, "Game Pad": never a wheel) and the steering one stick's axis. A virtual steering
  column (`padsteer.c`, at each pass of 1/360 s) between the stick and the rack: the stick pushes it like the hands, the
  car's own torque (the port's force feedback model at full strength, the level 1 at twice the car's reference) and a
  drift car's yaw term push it too; damped by the hands and the controller file's steering damper, a steering wheel's
  inertia, integrated implicitly. Speed Sensitive Steering left out; the rumble pad's steering motor plays the
  torque's quick part, the game's jolt and rumble strip made again for it. The reference's script read for its
  behaviour only, nothing copied; its law measured beside the port's on the bench (`sim padsteer`): AE86's 21° slide
  caught in 1.27 s and 42° by the column, stick released (the reference's 1.18 s, 38°; the game's straight wheels
  1.92 s, 75°); the switch on with a wheel's type, the simulation identical to the bit. Left: a damped weave when the
  stick is released at 150 to 200 km/h in an rF3 (the reference's law the same), the clutch help of the script not
  taken, the feel on a real pad (the user's).
- **The multiplayer, step 2's first part: a race on the loopback** (1 December 2026, the project author's request;
  MULTIPLAYER.md, "Step 2: what is built"; manual, "Multiplayer (step 2)"; PC manual, "The network (multiplayer)"): the
  machine's UDP sockets in `plat.h` (Winsock on the PC, none yet on the Vita), the port's protocol (`netproto.c`: a
  versioned header, every field bounded), its reliable layer over UDP (`netrel.c`, the author's choice), the handshake
  with a stateless cookie, the network identity ("unofficial build" from the sources) and the game's refusals; the
  cars as in the game: each machine simulates its own and sends its state at the game's rates, the server relays with
  the game's budget, interval, car rates and order, every machine shows the others as remote cars (`ai.c`'s field cars
  marked remote: the game's extrapolation and springs, `netcar.c`) with their own machine's line crossings; the clock
  of §11.1, the session followed, chat, Quick Chat, `/w`, `/ping`, `/set`, `/admin`, Boot, the timeouts, the SHA-256
  file check with the game's mismatch policy, the aids capped, the Connect tabs' pages (the server list with its LAN
  search, Add server, LOAD GAME, the creation page, the rules page's LOAD CIRCUIT). Two `rfpc` on one PC through the
  loopback, one hosting with two AI cars, under `tools/netsim.py`'s profiles (0 to 300 ms of round trip, 0 to 10 % of
  losses): see the manual for the gaps measured; every reader fuzzed (`tools/netfuzz`, 15 min, no fault); the harness
  and the smoke unchanged. What remains: the item above.
- **The multiplayer's rule and plan** (1 December 2026, step 1 of the multiplayer, the project author's request;
  `spec_multijoueur`, [MULTIPLAYER.md](MULTIPLAYER.md)): the game's multiplayer read in the executable and the player's
  files, without starting the game: its pages and commands, `Multiplayer.ini`'s keys, the session over the network,
  the messages (the replay's event messages), the rates from the declared connection (a client's car at 4 to 35 Hz, the
  server's relay nearest cars first at 6 to 32 Hz by the client's class), the remote cars' extrapolation and springs,
  who decides what (each driver's machine its car, the server the session), the checks at the join, the file transfer
  and the timeouts. The port's plan in six steps from the author's decisions; the open items above ("Multiplayer").
  No code.
- **A 32-bit BMP's alpha channel; the cockpit's needles** (30 November 2026, the user's reports: the Shift Street Dodge Viper GTS ACR 1999's
  rear badges in an opaque grey rectangle; manual, "A 32-bit BMP's alpha channel (the game's rule)",
  `spec_materiaux_textures` §9.8): `d3dx9_30`, measured as a black box, reads a 32-bit `BI_RGB` BMP as A8R8G8B8 (its
  fourth bytes the alpha) as soon as one fourth byte is not 0, X8R8G8B8 only when all are 0, and the game makes its
  texture in that format (`sub_5EF800`, `sub_5CD150`); the port read every BMP without alpha. `image.c`
  (`bmp32_alpha`), the Vita's texture cache at version 3 with the file's alpha in its entries. 632 materials of 126
  cars change (Shift Street 112, RallyWorld 14: badges, emblems, decals, grilles, lamp glass, labels), none of the stock
  cars or of any track; the Viper, the BMW 3.0 CSL, the 1969 Shelby GT500 and the Clio R3 2013 pictured before and
  after, the stock cars and tracks the same to the pixel. The same evening (the user: the Caterham R300's rev counter
  under a dark band): a needle's picture is a keyed texture never made DXT (`sub_5D2550`, flags 0x204 and 0x1), and a
  24-bit picture's texture is A8R8G8B8 (`sub_5CCB60`): its black goes (`cockpit.c`, `image_format_alpha`); 20 needles
  of 24 bits in Shift Street and RallyWorld, 140 of 32 bits with black or magenta texels, the stock Panoz's two (their
  hubs' black centre). Left: one of these cars and the Panoz's needles seen in the real game; 51 materials of 16 cars
  whose BMP is in another folder's MAS, which the survey did not resolve.
- **The force feedback's transitions: the car's torque behind the coupling, bounded** (30 November 2026, the PXN
  tester's eight recordings: his wheel knocking and swinging in drifts' transitions; PC manual §53, manual "Force
  feedback: the car's torque behind the coupling, bounded"): replayed on the desk (`ffbrec.py replay` with the cars and
  the resets, `sim ffbreplay`), the loop's torque had the other sign than the car's 5 to 10 % of the driving, up to four
  times the car's whole force, and the level went end to end within 10 ms up to 46 times a recording: the car's tangent
  continued over the coupling's twist (half a command and more on his slow light wheel), with a stiffness past the
  aligning peak and one rising by 1,000 N m a command as the front gripped again. What the car gives the coupling is now
  held between its torque at the steps and at the wheel's angle (the lead within the tyres' peak moment, the car's
  reference) or nothing, the steps' stiffness goes through their own low-pass, a reading no motion makes restarts the
  loop, a minimum force past half the slider's force grows with the force it fills, and a direct drive gets no minimum
  force from the calibration (his 29 % was the card's slider: the calibration's 25 values identical before and after).
  The eight replays: the other sign 0.2 to 1.7 % of the driving (the lead's, within the car's reference but at a
  standstill just after a reset), the largest torque at most 0.95 of the level 1, inversions 0 to 3 but the 0.2 s at 75
  % with 29 % (14); the twelve desk wheels the same in the five scenarios at the four sliders but the fill spread past
  half the slider (the PXN tester's at 2 %) and a livelier drift at 100 % on the PXN tester's desk wheel (its fastest
  178 → 238 degrees a second). Left: the coupling's share K / (K + k) of a stiff car's steady torque on a slow wheel
  (the loop's price), a standstill just after a reset with the wheel held far from the centre, the tester's try.
- **The force feedback's recorder; the game's slider carried by the levels** (30 November 2026, the PXN tester's
  report "force peaks that make it oscillate and knock violently", "at 2 % it feels more violent than at 100 %" and the
  user's request "a way to record everything that happens in his wheel"; PC manual §52, manual "Force feedback: the
  game's slider carried by the levels"): `rfpc.ini`'s `FFBRecord` (the launcher's card "Force feedback", off by
  default) writes a file a session in `run/ffbrec`, 16 MiB at most (the session's start and its last minutes), numbers
  only: the program's revision, the wheel and its settings, every tick of the force feedback's thread stage by stage
  with the device's answers and times, every step of the car's torque, every frame, the events and the marks (a key, a
  button of the wheel); copies only in the thread, a thread of its own compresses and writes. `tools/ffbrec.py`
  (summary, peaks and swings, pictures, a window) and the harness's `ffbreplay` (the recording replayed: the levels come
  back; on a desk wheel). The cause found on the desk (`OrfWheel`'s firmware gain, `ffbloop`'s `FW_GAIN`, `SCEN kerb`,
  `ffbloop rim:`): a firmware that does nothing with DirectInput's gain got every force whole and the wheel's own
  corrections divided by the gain (at 2 % the dead zone's fill at half the force: 35 knocks a second on the tester's
  desk wheel). Now the device's gain is asked at full and the game's carried by the levels and the effects' values:
  the forces of the PID's rule on every firmware (the twelve desk wheels, 1,440 runs; unchanged where the firmware
  applied it). Left: the tester's recording.
- **The weather's look: the cars' reflections, the headlights by a dark day, the rain in the lamps, the water without
  the AIW's corridor** (30 November 2026, the user's reports and requests; manual, "Dynamic sun shadows, cloud shadows and
  raindrops (the port's own)" (on a mod's own shaders, the light of the day in a mod's c1), "Headlight beams as light (port choice)" (the weather's light, the rain in the
  lamps' light), "Standing water, puddles and aquaplaning (port choices)" (without the AIW's corridor)): the mods'
  shaders read c1 two ways, the sun's light and their measure of the day: the day's uses (an environment map's
  reflection, a night lamp's glow) now take the sky's light, not the sun's share at the pixel (a car under a closed
  deck or in a building's shade kept no reflection), and a highlight the day scales takes the share itself; the beams'
  exposure follows the light the scene is drawn with (r^(1 / (1 - a)), r the scene's light against a clear sky's: Mills
  in the rain at 13:00, the beams 0.1 % of the road's light before, 3.9 % after); the lamps light the rain as they light
  the road (their photometry and profile, the exposure, the drops' phase function, a streak's share of the drop's time:
  at night in the rain the cockpit's lamp-lit streaks 0.58 % of the windscreen's pixels before, 0.30 % after, the
  brightest gone); Metropolitan Express's paths, linked one point back, join the file's next point, and a track whose AIW
  gives no corridor over its ground takes the map over its paved ground (1,494,337 cells of 1.53 m in place of its
  stalls' 4,942). The sun's shadows were looked at as the user plays (3,440 x 1,440, no FSAA, an RTX 4090; Mills_Long at 17:00, time
  scale 10, a race of OWChallenge06, the TV cockpit, the swingman and a trackside camera, `steps=1`): the shadows 0.44
  to 0.61 ms of the card's 0.86 to 1.55 ms a frame (the frame less the frame without them), the cascades 0.13 to 0.15,
  the reading 0.23 to 0.30 (the probe); with 8 samples of FSAA (no depth prepass then) the reading about 0.5 ms;
  a car driven by the AI followed at 60 frames a second shows its shadow's edges soft, changing with the car's own
  motion, no texel crawling from frame to frame at 1,280 x 720. Nothing changed there; what remains is in "Dynamic sun
  shadows: what remains" with these figures.

- **More than seven forward gears** (30 November 2026, the user's request: "allow any number of gears a car has";
  his decision: a permanent extension of the engine, not a port choice; `spec_transmission_joueur` §2.5; manual, "More
  than seven forward gears (an extension of the engine)"): the game reads `ForwardGears` without a bound but its tables
  hold seven gears (an eighth breaks: no ratio for the player and his rev limit moved, the final drive alone for the AI,
  the pit stops' steps overwritten, ':' for a tenth on the HUD). A car now has the gears its HDV declares, up to 40 (the
  replay's car states), in the player's and the AI's drivetrains and tables, the automatic gearbox and clutch, the pit
  limiter, the sounds, the telemetry, the garage (`Gear8Setting` and up, the `.svm` written and read, the chart), the
  replays, the HUD and the cockpit ("10"); the GENERAL page's seven gear spinners scroll as a select box (the theme's
  bar, the wheel, the pad, the keyboard). A test copy of the Formula IS with ten gears: the simulated player (test word
  `geardrive`), the AI cars and the player's car under the AI through the ten gears, a setup saved and read back, a
  replay at "gear 10"; the harness and the smoke unchanged for the installed cars (seven gears or fewer).

- **A change of series reads everything again** (30 November 2026, the user's report and decision; manual "Change of
  series (port choice)", `spec_reglages` §4, `spec_shaders` §1.4): started on F1 2000, Shift Street chosen in the menus,
  its cars lost their reflections: the port read the shaders once, from the first series' `ShadersDir`, as the game
  does (`VidMan::Enter`, `sub_48E5E0`, once at the start). Port choice `~Series Refresh` (1 on the PC and the Vita): at
  a change of series every car model, shader block, mod shader and program is let go of (the programs given back to
  the backend, `gfx_prog_free`) and read again from the new series as a start on it would, the menus' sounds of its
  `OptionsSounds`, its pictures and animations too; the talents and the flags read again (the game's rule). Checked
  against a start on the new series for F1 2000 and Shift Street both ways, OWChallenge06 to RallyWorld 4 and the SSTR
  archive against F1 2000's 7z: the showroom the same to the pixel, the race's pictures apart only by the frame they
  take, the same shaders, programs, textures and materials in the logs, and four round trips with the same GPU figures
  at each return (no leak). Left: the menus of a series' archive with `~Mod Menus` 1 (above).
- **The wheels' makers, the half turn taken by a button** (30 November 2026, the user's requests; PC manual §51,
  `packs/wheels/README.md`): the wheels pack, 64 models of 12 makers (the makers' torques, rotations and drives, USB
  identities from Linux's drivers or the port's logs, every value with its source; the old table of torques moved there,
  no wheel named in the code); `rfpc` and the launcher say the wheel recognised and its maker's program missing; the
  calibration starts from the pack (rotation, torque, drive; the source of each in its report); the firmware's
  particularities of Linux's drivers read for Windows: periodic effects as sines (PXN, Simagic, or a waveform refused),
  the device's gain carried by the effects when refused, the calibration's friction effect along its axis (port choice
  `~Wheel Firmware Fixes`); the makers' interfaces (MOZA's, Logitech's SDK: not usable, their reasons; Fanatec's under an
  agreement). The half turn taken by any button or Enter, or held within 4 degrees for 1.5 s: 90 of 90 first-time
  readings on three desk wheels with a trembling, overshooting, pausing hand (main's rule: 15 of 90).

- **The PXN tester's wheel: the steering's band, the game's slider, the passes** (30 November 2026, the PXN tester's
  reports and the user's requests; manual, "Force feedback: the game's slider, the steering's band and the passes",
  PC manual §50): his wheel on the desk (`ORF_WHEEL_PXN_TESTER`, main's calibration reads his report on it); his "8 Hz
  resonance" was his friction (the sweep's probe stuck and broke free): a resonance is now a rise of three, nothing is cut
  under 20 Hz (the notch's lag swung the drift's transition at 4 Hz: the motor's 3 to 20 Hz 0.174 → 0.095 N m rms on the
  harness's 180SX); the game's force slider scales the whole loop as in the game (the 180SX's corner 4.5 times stronger
  at 100 % than at 10 % on his wheel, now 8.4); the calibration in passes planned from the last until two agree, its force curve only
  where it was read, its levels never past the game's, the peak torque from the makers' table (PXN VD6, VD10) or the
  wheel's box, the half turn read held still at its farthest (1,058 degrees for 900 reproduced and gone). Left: a monitor
  of a swing while driving (the coordinator's idea, to decide); the real wheels (the tester's, the user's).
- **The monitor's camera buttons hidden in full screen** (30 November 2026, the user's request; manual, "Cameras", the
  monitor's camera buttons): the port's buttons stay on the monitor's window; Enter's full screen
  (`REPLAY_FULLSCREEN`) shows the picture alone, as the game does.

- **The upgrade file read once, the upgrades bought as in the game, a replayed car's levels** (30 November 2026, the
  user's report: "one has to buy level 1 to be able to buy the next level"; the items "The upgrade file's braces for the
  physics and the cockpit" and "A replayed car's upgrade levels"; `spec_physique_inventaire` §3.3 to §3.5; manual, "The
  upgrade file read once, the upgrades bought as in the game, a replayed car's levels (the game's rule)"): any level of a
  type is bought directly for its whole price, an `Incremental` type's in order, the level bought installed, a sale at
  the type's `ResaleValue`; the upgrade file is read the game's way (no brace counted) once for the physics, the cockpit
  info, the sounds, the race models' GEN and the menus (`upfile.c`); a replay records each car's upgrade code and gives
  its vehicles the levels of their codes; the results' `UpgradeCode` and the setup's `UpgradeSetting` use the game's
  code. Port tool `upsurvey`, `tools/upsurvey_diff.py`: 1,534 of the installation's 3,966 cars merge another HDV
  (Shift_Street 559, RALLYWORLD4.0 952, F1_2000_RVR 16, the stock Rayzor's AI class 7). The same day: the garage's
  "CLASS PACKAGES" and the tree's " *" (the showroom's levels), each replayed AI car with its own entry's code, and the
  item "The AI cars' upgrade levels on screen" (each opponent's model with its own levels, a model per GEN and set of
  GEN tokens; its cost on the PS Vita not measured on the console). What remains: the multiplayer's codes (above, "The
  upgrade codes of the multiplayer").
- **The power steering driven by the engine** (30 November 2026, the user's request: the assistance only while the
  engine runs, as in a real car; manual, "The steering wheel's rotation and the power steering of each car", 7.;
  `docs/MODDING_STEERING.md`): the assistance's share times min(1, engine speed / the bottom of its idle), recorded
  with each step of the player's car; none with the engine stopped. The simulation unchanged (display only).

- **A car's sounds from its upgrades** (30 November 2026, the user's report: a car sound not found or not played on
  some cars, the Shift Street 180SX the first, in "All Tracks and Vehicles" too; `spec_son` §19; manual, "A car's sounds
  from its upgrades, default.sfx's folder, an empty value (the game's rule)"): the game reads a car's `.sfx` and the
  `SFX=` lines of its upgrade levels as one file (the 180SX's engines, rpm tables and horns are only there), its upgrade
  file without counting braces, `<VehiclesDir>default.sfx` until one is read, and an empty value keeps the sound; the
  port now does, for the player's car and the AI cars, in every series, from folders and archives. Port tool
  `soundsurvey` and `tools/soundsurvey_diff.py`: of the installation's 3,966 cars, 2,084 sounds of 329 cars play now
  (silent before), 4,460 of 775 cars play their upgrade's sample, 1,858 of 314 cars fall silent as in the game (no
  default.sfx in Shift_Street's and RallyWorld's `VehiclesDir`); what the port does not play after is what no file
  holds. The physics' and the cockpit's reading of the upgrade file and a replayed car's levels were done the same day
  (below).
- **The car's real force only** (30 November 2026, the maintainer's decision after trying both on his direct drive
  wheel; manual, "Force feedback: the same force from one car to another"; PC manual, §48.3): the port choice
  `~FFB Car Force` and its launcher row "Force per car" removed with the automatic scale (`ffbm_car_share`); every car
  has its real force, bounded for the heavy cars of old mods (`FFB_REAL_MAX_NM`). The simulation unchanged.

- **The calibration that adapts to the wheel's software** (30 November 2026, the user's request: the calibration takes
  the wheel's software as it is, never asks to change it; a false spring found on his rimless Cammus; PC manual, §49;
  manual, "Force feedback: the wheel's software taken as it is"): the cause (its motor's cogging and its simulated
  inertia read from two holds; the steps' bias taken for a dead zone) reproduced on the desk's
  `ORF_WHEEL_DD15_BARE` and gone; a travel of a quarter turn each way at three watched speeds (spring, friction and
  damping against the speed, cogging, each retained past three times its uncertainty); the software's spring
  cancelled, its damping past the column taken off within the loop's stability, its simulated inertia taken into
  account; driving scenarios replayed on the wheel's model setting the loop's stiffness, the clip's margin and the
  parking effort; the real force per car bounded (15 N m, the wheel's force); the dead zone's fill and the friction's
  compensation the same at any game's force (the PXN tester's 10 % against 100 %); a new calibration starts from
  nothing; a slider for every setting it makes, the calibration's row first; the steering per car of a mod with its
  own `VehiclesDir` read. What remains: a real wheel; the rF3's tyre without a pneumatic trail (a proposal).

- **The force feedback's target response, the same on every wheel** (29 November 2026, the user's request: one target
  for every wheel, the calibration correcting each one towards it, shown on a graph; a PXN client's machine gun found
  and fixed; manual, "Force feedback: the same response on every wheel"; PC manual, §48): the target linear to 0.6 of
  the range, flat to 40 Hz, no resonance, no noise past a clean 16-bit axis's, the loop's margin the same; the
  calibration measures the axis's noise, the device's friction effect, the drive's curve, the updates and a sweep to
  90 Hz, and the report draws measured, target and corrected. The machine gun's cause, the axis's noise through the
  loop's dampings (with the firmware's friction, the cut at each update, a slow driver): on the desk's PXN kind direct
  drive 36 knocks a second → 2.7 (72 → 8.3 calibrated), the belt's 18 → 0, the gear's buzz 0.23 → 0 N m rms; the old
  wheels unchanged. What remains: a real wheel ("The port's force feedback: what a wheel must confirm").

- **The same force from one car to another** (29 November 2026, the user's request; manual, "Force feedback: the same
  force from one car to another"; PC manual, §48.3): the game's `SteeringFFBMult` (spec_pc_entrees 5.4, 5.5) now
  multiplies the port's model's force; port choice `~FFB Car Force` (PC 1, the launcher's "Force per car"): automatic,
  each car's reference brought to the same share of the wheel, its character kept within 11/6 (the heaviest over the
  lightest 1.77, 4.2 to 7.7 before), or real, the car's newton metres times the multiplier.

- **The wheel's force as a share of the wheel** (29 November 2026, the user's request: no gauge to 30 N m that a wheel
  cannot give; PC manual, §48.4): "Wheel force" 10 to 100 % of the wheel's own maximum, everything sent held under it;
  the wheel's newton metres from its maker's figure only (PXN V12 Lite added); the old N m setting taken over.

- **The wheel's rotation from its software** (29 November 2026, the user's request; PC manual, §48.5): Windows'
  `RacingWheel.MaxWheelAngle` read when the wheel offers it, else the player's choice of what his software shows; the
  half turn checks it (15°) and the box says when they disagree. Per maker: no other public interface that reads it.

- **The game's cars' steering from their real cars** (29 November 2026, the user's request: the rotation and power
  steering of every car of the game, not the mods, from its real equivalent, added by the launcher at the installation
  and the update; manual, "The steering wheel's rotation and the power steering of each car", 10.; PC manual, §47;
  `packs/steering/README.md`): the steering pack, 31 HDVs, the real cars identified, sourced and graded, read by the port
  for the game's own cars only (after the player and a modder, before the HDV's words and the game's rule), shipped in
  `steeringpack\` by the build, the installation and the updates; the launcher's page names the real car. The Panoz road
  car's corner 59.9 → 5.6 N m on the harness, never past a 15 N m wheel; the player's settings kept by an update.

- **Each car's steering wheel rotation and power steering** (29 November 2026, the user's request: each car with its own
  rotation, the player's wheel and the drawn one turning as the car's, and a power steering that lightens the steering
  and gives the force back for a correction, a small file per car made and adjusted from the launcher; manual, "The
  steering wheel's rotation and the power steering of each car"; PC manual, §47; `docs/MODDING_STEERING.md`): port
  choice `~Steering Per Car`; a car's rotation from the player's file (the launcher's "Steering per car"), a modder's
  `steering.ini`, its HDV's comment (501 of the installation's 1,683 cars), else Steering Wheel Range (the game's rule,
  every car of the base game); the steering's axis scaled to the car's rotation inside the wheel's own, a soft stop by
  the force feedback (damped both ways: no rebound), the drawn wheel 1 for 1; the power steering an assistance that
  grows with the driver's effort, none around the centre. The harness's soft stop, closed loop and power steering's
  curves on the calibrated wheels on the desk.

- **The wheel's calibration from the launcher** (29 November 2026, the user's request: a button that measures each
  player's wheel and sets the force feedback for it, so that effects level Full feels right, from a profile left as it
  is; PC manual, §46): the card "Force feedback"'s "Calibrate…": the player turns the wheel by half a turn (its rotation,
  and the steering's device and axis), lets it go, and the launcher measures it with small forces of its own (the delay,
  the acceleration a level gives, its frictions and dead zone, its own damping, a spring and a filter of its software),
  shows what it found and what the settings become, and writes them for that wheel (the rotation the force feedback
  works through, the loop's wheel, the minimum force, the friction compensation, the damping, the peak torque its maker
  gives), with the previous settings kept to put back; its safety: the wheel free and ticked, a countdown, small
  forces, angle and speed limits, Stop at once, every force released at the end; in the 26 languages. The harness's
  `ffbcal` mode finds each wheel on the desk's values (a gear wheel to a 25 N m direct drive, a software spring, a
  filter); on a direct drive in newton metres the column's friction and damping a share of the car's range on it.

- **The port's force feedback: no swing of its own on a direct drive wheel, nothing added twice at level Full** (29
  November 2026, the user's report: his Cammus direct drive swung on its own and vibrated at effects level 4; manual,
  "Force feedback: the wheel let go, the loop closed at the device"; PC manual, §45): the thread reads the wheel every
  2.5 ms and closes the loop there, the steps giving their stiffness (the static anchor included) and their damping;
  the car sits behind the steering's compliance, a spring and a damper made for the wheel's acceleration and the loop's
  delay (hidden `~FFB Wheel Acceleration`, `~FFB Wheel Latency`, for the calibration to come); the column's damping
  from the game's damper coefficient at every level, the launcher's `~FFB Damping` (26 languages); at level 4 the
  engine's and the brakes' vibrations no longer go to the steering of pedals without a motor, no spring doubles the
  car's centring, no device damper doubles the column's; two locks, so that the frame never waits for the thread's USB
  write. The harness's `ffbloop` mode: three cars, rest to 180 km/h, six wheels, the swings of 2 to 9 Hz and the weaves
  of 28 November gone. The simulation is unchanged.

- **The port's force feedback: a model from each front wheel's physics** (29 November 2026, the user's request: a far
  more realistic force feedback than the game's, in the spirit of RealFeel and better, with no switch back; manual,
  "Force feedback: the port's model"; PC manual, §45): the torque at the steering wheel computed at every step of the
  player's car from each front wheel's tyre and the HDV's geometry (the pneumatic trail that collapses past the slip's
  peak, the caster and the kingpin's inclination, the scrub radius with the braking and driving forces, the contact
  patch's twist at rest and its relaxation as the car rolls, the steering ratio from the rack's bars and Steering Wheel
  Range), a low-pass at the car's front wheels' vertical mode, a reference per car (no hand-set constant), soft
  clipping, a thread that sends it every 2.5 ms interpolated; four launcher settings (a direct drive wheel's torque, a
  gear wheel's minimum force and friction compensation, a clipping indicator) in the 26 languages; the harness's `ffb`
  mode and `tools/ffb_plot.py` draw the curves against the game's force and a RealFeel-like one. The simulation is
  unchanged (the harness, the smoke at 0 and 2 workers and in the rain with the model playing, `simscan`).
- **The wheel's centre: the tyre instance's origin, for the physics and the drawn wheel** (29 November 2026, the user's
  look at the real game on 28 November: SSTR's Dodge Viper GTS ACR 1999 with its rear wheels under their arches;
  `spec_placement` §3.1; manual "The wheel's centre: the tyre instance's origin, for the physics and the drawn wheel
  (the game's rule)"): a race model's wheel centre is its tyre instance's origin after the game's centring (its pose,
  the box of its meshes in their own frame, `WheelOffsets`), one point for the physics and the drawn tyre and spindle:
  the Viper's rear wheels under their arches; SSTR's Red Bull F1 of 2014 to 2016, whose physics had their wheels at
  the car's middle and could not start a session, drive; 114 of the 308 stock VEHs move by 1 mm to 4.9 cm across the
  car (Panoz, NationalStockCar by its `WheelOffsets`, Hammer, the pace car). The simulation changes (the smoke
  `f7f077e0a266` at 0 and 2 workers, in the rain `701f7709247f`; the bench and the walls the same). Also seen in the
  real game that evening, as the port draws them: the stock Panoz Esperante's calipers, SSTR's Laurel C33 and S13
  without pink, and the 360 Modena 1999's parts in place when it steers (the item "A parent's pose" closed: each
  block is drawn in its own pose).
- **The showroom's sky drawn as every view's** (28 November 2026, the user's picture of the Shift Street showroom: the
  menu's orange picture through the sky behind the trees; manual, "The showroom's sky, drawn as every view's (the
  game's rule)"; `spec_ciel` §2.3, §2.5): the showroom is drawn by the engine's view drawing, its sky's buckets (the
  materials with 0x100) first without the depth test between 1 m and 10,000 m whatever the view's `ClipPlanes`;
  SSTR's showroom cut its 1,336 m dome at its 850 m far plane. The game's showroom, RallyWorld's and the tracks the
  same to the pixel. The dark band at the left of the showroom (24 November 2026) is the game's own overlay, in the
  real game's picture too.
- **SSTR's pink trims, the M4's tail lights, the Viper's rear, the Panoz's caliper** (28 November 2026, the user's
  pictures of rFactor Shift Street Ultimate Renewed and of the stock Panoz; the game's rules: `spec_materiaux_textures`
  §2.1, §9.3, `spec_modeles_voiture` §3.6, §3.9, §5.2, `spec_placement` §3.1; manual "The SSTR cars of 28 November
  2026 (evening): pink trims, the M4's tail lights, the Viper's rear, the Panoz's caliper (the game's rules)"): a PNG
  map read as D3DX reads it (the BMW M4 F82's lamps, badges and rims; 32 maps of 5 cars); a cube stage takes its
  name's texture as the registry by name made it first, a 2D one sampled at the direction's (x, y), not the filled
  magenta cube (the Silvia S13 InitialD's and the Laurel C33's trims; 385 stages of 164 SSTR cars, 64 of 50
  RallyWorld cars); each mesh drawn in its instance's pose, its last `MeshFile`'s header, the root's in the car's, a
  spindle in its tyre's frame (the Dodge Viper GTS ACR's calipers and rear wheels in the showroom, the stock Panoz
  Esperante's left rear caliper file drawn at its front right wheel as the game draws it, the 675LT's brakes in its
  wheels, the Red Bull F1 2014 to 2016's tyres in the showroom); the wheels and spindles by their exact names. What
  the load reads from the meshes keeps their own layout: the bench, the walls and the smoke the same. Left: the
  physics' wheel centre and a parent's pose (above, "A big mod's shaders and materials: what remains").
- **Puddles and reflections: no white mirror at the walls' feet, the monitor's reflections, the roads of the TDF** (28
  November 2026, the user's picture of a mod's expressway in the rain at the monitor: white streaks at the barriers'
  feet, no reflection on the road; manual, "White puddles at the walls' feet, no reflection at the monitor, the roads of
  a mod (28 November 2026)"): the monitor's view takes the reflections' copies (it mirrored the horizon's light alone, a
  flat colour); a puddle only over a pond's cells and never higher than its water (the runoff's full texel and the rim's
  noise made mirrors along every kerb, wall and barrier, at any height); where the reflected ray leaves the picture,
  what the picture shows nearest in the ray's azimuth in place of the horizon's light (far brighter than the sky in a
  dark rain); a material the TDF names a road mirrors as asphalt whatever its colour (the colour's rule took every stock
  road for grass under the rain's light); "wet:" lines in log.txt tell a tester's cause (the roads and their programs at
  the load; every 5 s the ground under the car and what the screen's reflections found). The dry pictures the same to
  the pixel (`coreasmod` included), the simulation the same.
- **The tracks in a folder whose name holds a blank load** (28 November 2026, a tester's log: 9 tracks of `World Circuits - Endurance 24H`, `Cruise Courses` and `Simraceway Tracks` loaded no mesh; manual, "Generated feelers", its paragraph on the race models that did not load; `spec_shared` §2.2): a track's `SearchPath=` and `MASFile=` are read as the game reads them, the rest of the line, as a car's GEN already was; checked on RallyWorld's `Era Del Cardon\LasVallas` (0 of 1,598 meshes before, all of them after).
- **The sun shadows several times cheaper, the picture kept** (28 November 2026, a tester's RTX 3060 at 2,560 × 1,440:
  36 to 50 frames a second at Bryce Canyon with `~Dynamic Shadows`, 500 without; manual, "The cascades kept and the
  reading once a visible pixel"; PC manual §36, §43.2): the perf lines give each cascade's time, the main view's depth
  prepass, the shadows' reading (a probe every 2 s) and the processor's wait for the card; the cascades keep their fixed
  casters from one frame to the next (the eye within a sixteenth's margin, the sun turned by less than half a texel, the
  same lots), only what moves drawn again at every frame; the compared readings at the map's level (three times cheaper,
  the same texels); a lit fragment the depth prepass shows covered reads nothing. On an RTX 4090 at 2,560 × 1,440, the
  tester's session (the monitor, 19:00, time scale 10): the shadows 2.42 ms a frame before, 0.49 after with the sun
  turning as at 60 frames a second, 0.24 at its own rate (856 frames a second); a race of 10 AI cars 4.25 → 1.12, in the rain 4.13 →
  0.85; the pictures the same to the pixel for the reading's changes, sub-texel differences for the kept maps (shown and
  measured: at most 0.8 % of the pixels by more than 2 levels of 255, nearly all of them by 1 or 2; the cars' shadows
  the same).
- **Rain treads: the same pattern on both sides, and their relief** (28 November 2026, the user's report "the left ones
  have the groove the other way round from the right" and request for bump maps; manual, "Rain treads (port choices)";
  PC manual §40.11; `spec_objets_etat` §3.2, §3.3): ten stock cars' right wheels are the left ones turned half a turn
  over one texture, so the front left's chevron showed backwards on them (and on the Formula IS's left lower level); the
  installer's rule now draws a chevron only where every wheel reads the texels the same way round (rTrainer, Hammer: its
  tip leading), an S where a wheel turns them (ten cars), both chevrons where both kinds meet (Formula IS). The six
  cars whose tread already reads a bump map (`L2BumpSpecMapT0`, `L1BumpSpecMapT0`) get its file 00 byte for byte and a
  file 01 with the grooves' walls, the bump stage following the compound's image as the game's stages all do; the
  port now loads a stage's images by number and shows each its own order's file at the counter (`spin.c`, the game's
  rule, `sub_5D1350`). The dry tread unchanged in a copy; a copy made by the previous version gets the new treads at its
  next update (its ledger).
- **The stock cars' rain tyres always installed, their treads on every update** (28 November 2026, the user's
  request and report; `installer/README.md` step 8, PC manual §40.11): the setup page no longer offers the rain tyres
  (always put in; `--no-rain` for tests); an update or a repair without them (the window's) now brings the stock cars'
  treads in line with the copy's rain tyres (`tread_sync`), so a copy made before the treads gets them, and one
  whose rain tyres were taken off keeps none. Seen on a copy made by 8b21359 and updated by 7ebaf3b: no treads; with
  the fix, 13 written.
- **Rain treads on the stock cars' rain tyres** (28 November 2026, the user's request; manual, "Rain treads (port
  choices)"; PC manual §40.11; `spec_objets_etat` §3.1): the game's own mechanism, read again (the materials `TREAD`,
  `TREADMED` and `TREADLOW` show the image of the compound, entry k of the texture's reading order; never blurred; global
  by name), and the copy the installer makes gives the wheels of the 10 stock cars' rain tyre levels (13 MAS) such a
  material: image 0 their own tread byte for byte, images 1 to 3 grooves of a design of their kind, written in the
  car's MAS and checked by SHA-256, put in and taken out with the rain tyres (installation, update, the tyres manager,
  `--stock-rain`). Two port choices: `~Tread Per Car` (each car keeps its own tread in a mixed field) and `~Tread Per
  Wheel` (a front and a rear compound shown apart), PC 1, Vita 1. The dry and the simulation unchanged (pictures to the
  pixel, harness, smoke).
- **One click in Open-rFactor.exe, its questions answered with the mouse** (28 November 2026, the user's report: every
  button needed a double click, and the questions of "Convert to zip" and of the uninstallation could be neither
  confirmed nor cancelled; PC manual §40.6, §40.8): each control's keyboard scope took the press that gave it the focus,
  so the first click only focused it; a question's scope, over its box, took every other click and kept Escape from
  its buttons; the installation's other folders were made again every 400 ms while their sizes were counted, losing a
  click under way. One click works every control, each question is answered or cancelled with a click or Escape:
  checked with clicks posted to the window (a survey of 102 steps before and after, the installation, its update and
  the uninstallation through the window), the files written the same as `main`'s.
- **The car repaired back at the monitor** (28 November 2026, the user's report: the SSTR's 360 Challenge Stradale came
  back to the monitor crushed, the real game's 360 Modena whole; `spec_deformation` §5, §12; manual "The car repaired
  back at the monitor (the game's rule)"): the reset of a car with 0 (the return to the monitor, the getting in) posts a
  message the game's loop handles at once, live, the full repair of its body (type 2) and its hull; the two repairs'
  types were the other way round in the port, so a stop's repair now only trims the dents to 7.5 cm; a repair joins
  only a list that holds an operation. The Hammer and the 360 at Brianza_JR, a wall then the monitor: crushed in the
  car, whole in their garage; the monitor's instant replay and the `.Vcr` show the dents until the return, the car
  whole after.

- **The SSTR 360's paint and dials, and a cube stage's 2D file** (28 November 2026, the game's rules:
  `spec_shaders` §13.2, `spec_aiguilles` §1.1, `spec_materiaux_textures` §9.2; manual "The SSTR 360's paint and dials,
  and a cube stage's 2D file (the game's rules)"): the showroom's light direction a unit vector, as the game's setter
  makes it (the Ferrari 360 Modena's door 56, 60, 64 before, 84, 90, 96 after, the real game's 99, 112, 125); a dial's
  face keeps its picture's alpha, so the art behind a transparent face shows (the 360's and the Qashqai's dials, the
  small gauges of the NSC and the AE86 without black squares); a 2D DDS on a cube stage fills the cube with the game's
  constant (magenta of alpha 0, transparent black in a DXT1): SSTR 353 stages of 129 cars, RallyWorld 139 of 76. The
  user's check of the real game confirmed the showroom's shadow rule and the Qashqai's black, glossy body.
- **A head lamp with no face in the body's front half: the port's lamps at the nose** (28 November 2026, the player's
  answer: SSTR's Dodge Charger Daytona lights in the game, closed lights included; spec_phares 6.1; manual "Headlight
  beams as light (port choice)"): its closed lights put a mesh of its tail lamps alone in both head lamp instances, and
  `~Beam Light` lit the road from its tail; now from its nose. 11 cars of the series with head lamps behind the centre
  before (the Charger, 10 Formula 1 cars without a projector), 0 after; the other lamps of the 73 cars without their
  glow mesh's name (61 since the meshes kept undrawn are read: 12 glows `Render=False`) are the game's rule (their
  upgrade's level 0 or their GEN names another mesh).

- **The beam only with both head lamp instances; the lamps' pairs by their instances** (28 November 2026; spec_phares
  1.1, 6.1; manual "Headlights (the game's rule)"): the game switches a car's projector with its headlights only when
  `HLIGHTDS` and `HLIGHTPS` both exist (`sub_58D890`), else keeps its `Active=` (off in every GEN); an instance counts
  whatever its meshes (`Render=False`, empty). SSTR: 8 cars lose a beam the game never shows, 14 switch glows the port
  left off; RallyWorld 4.0's 34 GENs without head lamp instances lose their beam; the stock game unchanged.

- **An engine layer whose sample is not read is a silent layer** (28 November 2026, the player's answer: SSTR's
  Saleen Raptor sounds right in the game; spec_son 4.2; manual "A mod's cars surveyed one by one (port tool
  `carsurvey`, 28 November 2026)"): the game counts a set's layers by the samples the `.sfx` names, read or not
  (`sub_5AF900`, `sub_5AF2C0`); the port stopped at the first one not read. 110 cars (104 of SSTR's series) had fewer
  engine layers than the game, 0 after; the Raptor's cockpit under throttle: no engine voice before, its layers 4 and 5
  after (`soundlog`).

- **The game's menus whatever the series** (28 November 2026, the player's choice; manual "Mod archives (port
  choice)", the menus; PC manual §40.10; `docs/MODS.md`): port choice `~Mod Menus`, 0 by default, read at the start:
  every file under `UIData` read as without a series' archive, the game's menus with SSTR's series too (its `UI.OSC`
  of "xUI HD" not read); 1 the series' archive's menus, as the game with the mod unpacked over its folder. The game's
  rule read for it: `ui.osc` from `Config.ini`'s `OptionsDir`, read once before the profile's mod is loaded
  (`sub_4EF050`, `sub_510150`, `sub_4ED750`). `modcheck` with `rfm=Shift_Street.rfm`: `UIData/UI.OSC` read from the
  game's folder at 0, from the archive at 1; the launcher's switch on the Mods page, its texts in the 26 languages.
- **The SSTR showroom: the materials of the meshes kept undrawn, and the shadow's word `DYNAMIC`** (28 November 2026,
  the game's rule: `spec_materiaux_textures` §1.1, `spec_ombres` §1.2, §2.4, §6.2; manual "The SSTR showroom: the
  materials of the meshes kept undrawn, and the shadow's word DYNAMIC (the game's rule)"): a mesh the game loads without
  drawing it (`Render=False`, a switched-off instance, a kept `ShadowObject`) registers its materials by name in the
  GEN's order (the Ferrari 360 Modena's headlights and dials take the clear `GENERIC_GLASS` of `wccarbody.gmt` in place
  of its own red discs); the showroom's moving receivers (the floor, the car's own receiving parts) take the car's
  shadow only when it is written `DYNAMIC` (the Nissan Qashqai 2010 and the Mercedes C63 AMG Black Series, written
  `Static` / `True` with receiving bodies, no longer darkened by their own map and blob). SSTR's spinner GENs: 48
  written `TRUE` / `STATIC` (39 with a receiving body), 480 `DYNAMIC`; none of the stock cars, RallyWorld or rF3.
  Materials drawn with an earlier GMT's definition in the series: 2,385 (687 cars) before, 3,846 (1,044 cars) after;
  the installed series unchanged.

- **A big mod's shaders: files below ShadersDir, every block, every define, entries named by a macro** (28 November
  2026, the game's rule: `spec_shaders_restes` §2, points 11 and 12; manual "A big mod's shaders: files below
  ShadersDir, every block, every define, entries named by a macro (the game's rule)"; test word `matsurvey`): a shader
  file is opened by the game's file opener, sub-folders included, from the game's folder then below `ShadersDir`; the
  blocks have no bound (the port's table held 256), a stage's defines no length (255 bytes), and the compiler's
  preprocessor replaces the macros before the entry is looked for. rFactor Shift Street Ultimate Renewed's 1,330 cars:
  materials fallen to a lower level 41,224 (1,329 cars) before, 291 (67 cars, names no GFX of its `ShadersDir`
  defines) after; its 468 blocks all compiled; materials drawn with the reflection they ask for 197 of 20,052 before,
  19,949 after. A mod program's sampler takes its block's `SamplerState` addressing (`spec_shaders` §1.3, point 5): the
  SRPL and SSTR paints' clamped lookup table, repeated before (a white body: the Ferrari 458 GT3; 1,017 materials of 454
  cars). Also: a car's game folder is the port's root when the car is below it (`find_root`).
- **The mod of the series chosen wins its conflicts** (28 November 2026, the player's rule: "the mod selected should
  win; it changes when the series changes"; manual "Mod archives (port choice)", its conflicts; PC manual §40.10;
  `docs/MODS.md`): the archive that holds the rFm of the series in use is read before the game's folder and the other
  archives (`modfs.c` `modfs_select`: at the start with the profile's series, before the menus, the shaders and the
  catalogue read their files, then at each `open_mod`), the launcher's rain tyres still above the file they were made
  over; a change reads again the catalogue, the sounds, the models and physics kept and the MAS directories (`apps.c`
  `series_files`, `mas.c` `index_fresh`): 0.4 to 0.9 ms for the choice and about 210 ms for the catalogue with SSTR.
  The launcher's Mods page, its tyres manager and rain tyres read the copy the same way for the profile's series
  (`orf_modview.c` `mv_profile_series`, `mv_select`). SSTR's 698 names the game's folder has: with its series, 92
  different files read from the archive (its `46V8FPEngine`, `RCEngine` and `Ambient` sounds, `coreshaders.mas`,
  `UI.OSC`); with `OWChallenge06`, the game's (`modcheck`). The smoke without an archive `8dbc545ff42e` as before.
- **A mod's cars surveyed one by one** (28 November 2026; manual "A mod's cars surveyed one by one (port tool
  `carsurvey`, 28 November 2026)"): test word `carsurvey`, every car of every series loaded as for a session without a
  texel or a sample, its files, lamps, mirrors, cameras, sounds and log lines, a block a car. SSTR's 1,687 cars: two
  causes were the port's, a car folder 11 deep where the race model's loader climbed 10 to find the game's folder
  (`spin.c` `find_root`, the port's game root first since the shaders' work: 2 cars without a model, then 0) and the
  projector's head lamps behind the car's centre when a
  glow mesh holds the other end's lamps too (`lamp_faces`: 165 cars, then 14 that are not lamps at the front); the rest
  are the mod's own files, as missing in the game (7,923 samples, 6 GMT, 2 texture images, 78 liveries in 1,330 cars).
- **Convert to zip, on the launcher's Mods page** (28 November 2026, the player's choice: keep reading the 7z, and
  convert it; PC manual §40.10, its Convert to zip; manual "Mod archives (port choice)"; `docs/MODS.md`): a 7z, or a zip
  whose MAS files are compressed, is written again as a zip with its MAS files stored (read in place, never in the
  cache, read by the PS Vita), by the packer's writer from the port's own reader: the same entries in the same order,
  its folders, each member's date. Asked first, with the sizes; written beside it, read back whole and checked member by
  member (size and SHA-256, the same mounts) before it takes its name; the archive then moved to `Mods\Set aside`, never
  deleted. The zip's name keeps the archive's place in the alphabetical order, so that the conflicts come out the same
  (`X.zip`, else `X.7z.zip` when the content does not depend on the name, else not converted and the question says
  why); an archive turned off stays off under its new name (`DisabledMods` written at once); the launcher's
  `~Open-rFactor rain tyres.zip` is never converted and its rain tyres keep applying (the tyres manager names a
  converted archive turned off by the file it was made over). **Convert all…** for every archive concerned. In an
  Open-rFactor copy only, as Pack and Tidy: the player's own installation, its `Mods` folder included, is never
  written (the rows greyed there, the command line refused). Identity: rTrainer and Brianza as 7z at 7-Zip's level 9, then
  converted: the smoke's `sim` lines `8dbc545ff42e` at 0 and 2 workers both times; the port's cache 83.6 MiB, then
  2.2 MiB (the small compressed files opened); the first start's catalogue 1.5 s, then 0.25 s. The texts in the 26
  languages, `--check-fit` 0 at 100 % and 150 %.
- **The rain tyres of the cars in mod archives** (28 November 2026, the player's wish: "the tyres manager does not see a
  car in an archive yet"; PC manual §40.4 (the cars in mod archives), §40.3, §40.10; manual "Mod archives (port choice)"):
  the tyres manager and the stock cars' rain tyres see the copy as `rfpc` mounts it (`shared/orf_modview.c`: the
  port's reader `modarc.c`, its roots, `~Mod Archives`, `DisabledMods`, a loose file first, then the archive last in
  alphabetical order), each TBC with where it is read from. An archive is never written: the rain tyre of a TBC read
  from one goes into the launcher's own archive, `Mods\~Open-rFactor rain tyres.zip` (`shared/orf_rainarc.c`), written
  whole at each change and read back by the port's reader before it takes the old one's place, removed when empty;
  `GameData` stays clean. Each of its files is made over one file (its CRC-32 and size in the member's field, which
  `modfs.c` honours: mounted only over that very file), so an updated archive is never hidden ("Changed", **Make it
  again**), and an archive turned off or removed takes its rain tyres with it (listed as not applied, **Remove**). A stock
  car only in an archive gets its stock rain tyre there, checked by the same SHA-256; one also loose has its loose file
  changed, as the port reads it. Identity: rF3 and rTrainer in archives with the manager's rain tyres, and loose with
  the same: the rain's smoke's `sim` lines `efac0b44e23c` in both, as `main`'s on the installation; the garage and the
  pit menu list the rain compound (`tyrelist`). Without an archive nothing changes (the smoke `8dbc545ff42e` at 0 and 2
  workers, the harness, the rain's smoke as `main`'s). The texts in the 26 languages, `--check-fit` 0 at 100 % and 150 %.
- **The performance lines of the journal** (28 November 2026: a tester's 17 frames a second with a very large mod, his
  log without a measure of the session): without any test word, `perf drive:` with each block of measures in the car,
  `perf monitor:` every 5 s at the monitor (nothing was measured there), `perf menu:` with the loop's sleep (Inactive
  Sleep Time: the tester's menus at 37 frames a second were the window in the background) and the graphics card's time;
  the card's time by zone (the sun shadows, the sky and clouds, the rear view, the reflections) from Vulkan timestamps
  on a sample of the frames, read without waiting; one line per period (0.3 MB an hour in the car); its cost inside the
  passes' spread. PC manual, "The performance lines of the journal" (§43).
- **The launcher offers only what the graphics card takes** (28 November 2026, the user's request): FSAA only the
  samples the card has (the tester's 16 kept with "no anti-aliasing, as in the game" and the highest proposed; `rfpc`
  unchanged), the shadows' and the crew's sizes within the card's largest picture and a quarter of its memory; the card
  read as `rfpc` reads it; the texts in the 26 languages, `--check-fit` 0 at 100 % and 150 %. PC manual, "The
  launcher's limits from the graphics card" (§44).
- **Mods as archives, and the launcher's Mods page** (28 November 2026, the player's wish of 27 November): the `.zip`
  and `.7z` files of the game's `Mods` folder are mounted as if unpacked under the game's folder (`~Mod Archives`: PC 2,
  Vita 1 zip only), by one layer under `fsutil.c` and `mas.c` (`modfs.c` is `plat.h`'s reading functions over the
  platforms' `plat_sys_*`; `modarc.c` the formats, the LZMA SDK 26.06 for 7z, public domain): the game's loose files
  first, then the archive last in alphabetical order, the log listing the conflicts; a stored member read in place, a
  compressed one unpacked once into the port's cache, remade when the archive changes, removed when it is gone; RAR
  named, not read (its licence); nothing written in an archive. Without an archive nothing changes (the smoke
  `8dbc545ff42e`, the harness, the rain's smoke). With rTrainer and Brianza as stored zip, deflate zip and 7z under four
  roots: the smoke's `sim` lines identical to the loose mods' at 0 and 2 workers; a patch archive gives the loose
  patch's lines. The launcher's **Mods** page (the archives, what they bring, their conflicts, a switch: `rfpc.ini`'s
  `DisabledMods`), **Pack a mod from a folder** and **Tidy a mod installed loose** (an Open-rFactor copy only; the loose
  files set aside, never deleted), its texts in the 26 languages, `--check-fit` 0. Manual, "Mod archives (port choice)";
  PC manual §40.10; for players `docs/MODS.md`. What remains: "Mod archives: what remains", "The mod archives on the
  console".
- **The view distance of the track's SCN** (28 November 2026, both machines; `spec_reglages.md` §4, manual "The view
  distance of the track's SCN"): a vehicle camera's far plane is the SCN's `View=mainview` one, which `CamMan::Init`
  copies into the cameras of every vehicle and of the camera set before the first frame (`sub_475FD0`, `sub_434370`),
  the `.cam` giving only the near plane; the port took the `.cam`'s (500 m for the rTrainer, 700 m for the AE86's
  cockpit, 10,000 m for 90 RallyWorld 4.0 `.cam`), the reading of 12 November having missed the copy. `track.c`
  `track_main_view_far`, `race.c` `vehicle_cam_far`; the track cameras, the rear view and the showroom keep their
  planes. The 37 tracks checked at run time (the `view planes` lines: 1,500 m at 30, 1,000 m at 3, 800 m at 3, 700 m at
  Joesville); the rTrainer at Brianza_JR draws 27 to 30 % more triangles in the main view (+36,000, GPU +0.02 ms on the
  PC, about 1.2 ms of the Vita's GPU by its 33 ms per million).
- **The launcher chooses the language of the game** (27 November 2026, the user's request): a row of the Display
  page lists the dictionaries of the copy's `LanguagesDir` by the names of their languages and writes `LanguagesFile`
  in the copy's `Config.ini` (a copy only; greyed with why in the player's installation); a missing dictionary and a
  series that names its own are said beside it; its texts in the 26 languages, `--check-fit` 0 at 100 % and 150 %.
  PC manual, "Installer and launcher" (§40.5, §40.8).
- **A copy always has a `Config.ini`** (27 November 2026: a player who never started the game had none, and so had his
  copy): the game writes one at its start when it cannot open it, with its defaults (`spec_pc_video` §1.9, read in the
  exe); the installation gives the copy that file, an update repairs a copy without it, `rfpc` writes it at its start
  in a copy that has none (never in the player's installation), the launcher starts from it. PC manual, "Installer and
  launcher" (§40.2, §40.8).
- **The copy takes none of the game's programs** (27 November 2026, the user's request): `rFactor.exe`,
  `rF Config.exe` and `rFactor Dedicated.exe` are no longer copied, and an update takes them out of an older copy; the
  cursors stay the game's: the installation writes the four cursor resources of the original's `rFactor.exe` as
  cursor files the copy's `rfpc` reads (the same cursors, compared). PC manual, "Surface, mouse, cursor, focus"
  (§7.2), "Installer and launcher" (§40.2, §40.8).

- **An Open-rFactor copy uses its own UserData and ReplayFridge** (27 November 2026, the user's request: "the
  ReplayFridge and the UserData folder are in rfpc/run, when the game's at the root should simply be used"): in a copy
  marked `OpenRFactor.install`, the port's own root is the copy's root (`plat_own_root`), with no map over it: the
  profiles, the replays and the folders the copy's `Config.ini` names are the copy's, as the game's; `rfpc\run` keeps
  `log.txt` and the cache. A copy started by a version before gets its `run\UserData` and `run\ReplayFridge` back at
  its root at the next start, nothing removed (their files win, a root file they replace kept in `<folder>.before-<date>`,
  `run`'s folders renamed `<folder>.moved-<date>`); the launcher reads and writes the profile where rfpc does. The
  player's own installation is unchanged (`run`, its copy of `UserData`; the smoke the same). Checked on a copy made by
  main's program with profiles and a replay in `run`: every file there at the root, the two the root had otherwise
  (the player file, `KnownRFMs.ini`) kept aside, a file only at the root kept, the launcher's change made before the
  start kept. PC manual, "Roots and data" (§6.2) and "Installer and launcher" (§40.1, §40.5).

- **The messages in the car through the game's dictionary** (27 November 2026, both machines; `spec_aides.md` §1.3,
  `spec_hud.md` §7.5, `spec_cameras.md`, `spec_drapeaux_joueur.md` §3.9, `spec_petits_systemes.md`; manual, "Language
  of the game (the game's rule)"): the 11 aids' messages (F1 to F11 in the stock controller file) are the label, one
  space and the state or "Disallowed", each looked up (`sub_4610D0`: "Antipatinage: Faible" with `FRENCH.DIC`), and a
  switch sets the PLR's `Difficulty` to Custom; the MFD's aids page draws its twelve labels through the dictionary
  (`sub_51C600`); "Trackside Camera Group" and "CYCLE" are looked up and the group's older message taken out
  (`sub_43B8E0`); "Laps" of the qualifying's disqualification (`0046B3EF`); the queue's instruction takes out both of
  its texts and is looked up whole (`sub_467F50`); the learning AI's four chat lines stay in English, as the game
  prints them (`sub_4316E0`, `sub_423430`). Every other message of a session compared with the game's calls: already
  as the game; the box of Escape stays English (observed).
- **A line's crossing within its tick, the formation's and the caution's readers of the clock, the AI's reset's grace**
  (27 November 2026, both machines; `spec_multicorps.md` §30, `spec_collisions_joueur.md` §26): the scoring times a
  line at the vehicle's step instant less the part of the tick before it (`sub_595580`: the larger of the times since
  the cut segment's end and since the point R crossed the plane at their velocity of the pass, held to 0.025 s, the
  line's first cut in the game's order, `sub_5DC880`); the port took its tick's clock. `track.c` `track_trigger_cuts`,
  `physics.c` `trig_part_of`, `ai.c` `cross_t`, `race.c` `timing`; an hour's race at Brianza_JR: the simulation
  identical to the byte, the 1,944 crossings spread over the tick (five bins of 5 ms: 381, 391, 412, 387, 373; main
  all on a tick), as the real game's 024 (12, 7, 11, 7, 7). The formation's and the caution's functions of `ai.c`
  (`sub_486690`, `sub_48B200`, `sub_4863B0`, `sub_48A3B0`, `sub_488180`) take the tick's double, each operation on it
  rounded (`CLK24`), the lights' green in the game's order ((first light + 2r) + 5, `sub_4844A0`): a formation, a
  rolling start, a caution identical to the byte. The slow-car tests' last good instant +0x57E4 is 0 at a placement
  (`sub_4304B0`) and the double + 5 s at the AI's reset (`sub_42D560`: Toggle AI Control, the green's reset, the
  rolling start's skip); the rolling start skipped at Brianza_JR parts 2 s after the skip. What is left (the step
  instant's own clock, the formation's late joiners) is above. Manual, "Multibody in double precision on the PC",
  seventeenth part.

- **The aids' floats with their operands, their headings and the jacks' anchor on the PC** (27 November 2026, PC):
  read where the game uses each (`spec_multicorps.md` §29: `sub_57BE30`, `sub_568BE0`, `sub_56B0D0`), Brake Help's
  floats (1 / 3, 3.1666667, 0.95, 269.99994, 0.8, 1 / 13) with its speed and its guard's operands (the CG's and the
  nose's floats, the crossing as `sub_568BE0`, t_min a float), Autopit's 0.2 and its exit's (delta + 10) x the double
  0.2, Repeat Shifts' (n + 1) x the float 0.05 and the override as the game's sums, the aids' line point (the cache's
  double and its 0.1 x 0.1, the CG in double or float as the cache held, p and the offset floats), Steering Help's and
  Spin Recovery's headings as the game's two arctangents brought into the half turns with the float pi and 2 pi
  (Steering Help times 1 / L), the jacks' anchor summed in the game's order. The float build to the bit (`PR_F32`); the
  harness 32 identical in both builds (`refs.sh` runs the aids off), its aids' tests by rounding (Steering Help, Brake
  Help 2, Autopit); the smoke identical (its profile has no aid), with the aids on by rounding. The rules read on the
  way (Autopit's traffic and exit from the CG, its pull, the lane worker's wave, V_ref's unknown speed) are above, for
  both machines. Manual, "Multibody in double precision on the PC", sixteenth part.
- **The session clock's double where the game reads it: the AI, the results, the replay** (27 November 2026, both
  machines): read in the exe (`spec_multicorps.md` §28), the AI controller keeps the float of the clock (+0x5838,
  `sub_425CC0`), as the port's `g_clock`, but reads the double in its marks' poster (`sub_4325A0`), the first mistake's
  schedule (`sub_4304B0`) and the lights' phase (`sub_430FC0`, `grid_throttle`); the scoring takes a lap's time as the
  crossing's double less the lap's float start (`sub_46C6F0`), the stall its jacks and fuel on the double, the results'
  stream its et (`sub_486760`). `ai.c` keeps the tick's double (`g_clock_s`) beside the float copy, `results.c` and the
  replay's timing event take the double, the port's camera paths too. Smoke fcb2a1b1a712 (the AI lines from 2 s, the
  grid's revs); a race of an hour (72 laps of Brianza_JR): no drift, each lap the double's difference within half a
  float step; Montreal within the runs' spread. What is left (a crossing's time within the tick, the frame's readers in
  `ai.c`, the placement's grace) is above. Manual, "Multibody in double precision on the PC", fourteenth part.
- **The AI's dry weight as its preparation makes it** (27 November 2026, the PC): the game's double 9.81 (`sub_5A1630`)
  with the HDV's Mass and the CG settings in double, the shares kept in the register (the rear left's from its float);
  the port took the float `GRAVITY` and the float shares (`physics.c` `AI_PREP_GRAVITY`, `simreal.h` `AI_D`; in float
  the port's to the bit). Harness with the PC's definitions: `aispin_ae` in its last digits; smoke 8dbc545ff42e (from
  17 s), in the rain efac0b44e23c. The double's two other users (`sub_5B45D0`, `sub_5B4910`) are the garage's
  estimates, a model the port does not port. Manual, "Multibody in double precision on the PC", fifteenth part.
- **A GMT's mesh name is its MeshFile's; the lamps' glows found by it** (27 November 2026, manual, "A GMT's mesh name:
  its MeshFile's, and the lamps' glows (the game's rule)"; `spec_modeles_voiture.md` §4.1, `spec_phares.md` §1.1): the
  game reads the header's name whole and in capitals, then renames the mesh after the `MeshFile` that loaded it, in
  capitals without its extension, whenever the two differ (`sub_5D4A10`, `sub_5D78E0`, `sub_5D26E0`); a lamp's glow is
  the first mesh of its instance named `HLGLO_DS`... exactly (`sub_5D2A10`), switched alone. The port compared the
  header's name, cut at its first byte outside 32..126, without case, and switched every mesh of that name. Survey:
  141 lamp lines of 112 RallyWorld GENs change, 140 glows now lit as in the game (the other side's brake lamp or
  headlight of 113 lines, a copy of the first side's mesh exported under its name; spots; four cars' headlights) and
  one no longer (ROC3's F355C with its second spots upgrade: the passenger side's instance's glow lights instead);
  RallyWorld's `fabiacockpìt.gmt` is named whole; the rF3 has no lamp, its 30 "unrelated" names were encrypted
  bytes of GMTs the port does not decrypt and no scene loads.

- **The braking of Montreal's turns 3-4: its onset is the game's** (27 November 2026): the "0.6 m early" of this roadmap
  was the onset as its tables counted it, the last AI tick without brake, which takes any place of the 1.76 m before the
  brake's start with the tick's place on the lap: the port's laps spread evenly over s 647.6 to 649.5, the game's eleven
  fell eight times in the top 0.4 m. On the brake's ramp (the first braking tick's brake against its distance, about 0.6
  per m) the game's starts at s 649.31 and the port's at 649.34 on the PC and 649.35 in float (main 9c58346), and at the
  same distance the AI ticks' throttle and brake requests are the game's. The walk read again (`sub_429D50`,
  `sub_59A800`, `sub_420DE0`, the passing memory of `sub_425CC0`) is the port's (`spec_speed.md` §9.1). Manual,
  "Player's car under the AI compared with the real game: the brake's ramp at turns 3-4, the slip reaction's 50 N lock,
  the exits' throttle (the game's rule)".
- **The slip reaction's 50 N lock, one tick longer** (27 November 2026, both machines): the game freezes the oversteer
  branch, the front-wheel drive's cut and the front predictor while its clock is at or below the deadline the last tick
  with a wheel under 50 N set (that tick's clock + 5 dt, `sub_426D90`): the detecting tick and the five after it, its
  test made in the placement's second too, the deadline −1 at a placement (`sub_4304B0`). The port froze the detecting
  tick and the four after it, and tested only after the placement's second. `ai.c` `slip_freeze_mark`; smoke
  e6a11666b168 (from step 780, an AI car on its way out of the lane); at Montreal within the runs' spread (turns 8-9's
  late laps 146.3 km/h on the PC and 146.2 in float against 145.8 and 146.0, the game's 146.6; its laps 5 to 7 147.5 and
  147.5 against 146.5 and 147.0, the game's 146.4); `spec_speed.md` §9.2; manual, "Player's car under the AI compared
  with the real game: the brake's ramp at turns 3-4, the slip reaction's 50 N lock, the exits' throttle (the game's
  rule)".
- **The brake discs in kelvins, the player's and the AI's** (27 November 2026, both machines): the game keeps the
  player's disc in a double in kelvins (from the air + 273.16, its bounds each + 273.16, the ambient ((track + 273.16) +
  (273.16 + air)) / 2, the wear (P (T T T w)) h, T + h (flux / e), Brake Help's 1148.16: `sub_57F6F0`, `sub_569330`) and
  the AI's object in floats in kelvins (`sub_59B790`, from the air + the float 273.16: `sub_5A1630`); the real game's
  telemetry gives 299.1 to 300.0 at the start of each Montreal session (`spec_multicorps.md` §27). The port held both in
  deg C; now in kelvins, the Vita in float, the probe and the glow in deg C as before. The harness in float by the
  fade's rounding in float kelvins (`collide`, `slow_rt`, `tdrive_ham`), with the PC's definitions `tdrive_ham`; the
  smoke's lines unchanged by it. Manual, "Multibody in double precision on the PC", thirteenth part.
- **The player's double code with the game's own constants** (27 November 2026, PC): read where the game uses each
  (`spec_multicorps.md` §27), the tyre's pi, pi / 2, 2 / pi, sqrt(2) and the reader's degree, the head's limits, Steering
  Help's angle and Spin Recovery's 18 degrees, Autopit's pi and its stall's offset in double, the steering lock's law
  (v / V_r) pi, the oil's pressure and heating, the wheels' fmod by 2 pi and the double 9.81 (the bodies, the head, the
  tank's sag, the static placement's weights in their order, the jacks) replace the port's float spellings; the float
  build to the bit (harness 32 identical, `tools/simreal_check.py`). With the PC's definitions 10 of the harness's
  outputs by rounding (`wall` -222.27, -222.36 before); the smoke's player's line from 5.7 s, the AI's identical to the
  byte. Manual, "Multibody in double precision on the PC", twelfth part.

- **The weather's steps before the first one** (27 November 2026, both machines): found while reading the update
  (`spec_multicorps.md` §25), the game's pointer starts at the first step and moves on only when the time reaches the
  next, so that the 30 updates before the start (from -300 s) carry the line of the first two steps back; the port held
  the first step's values. Ported (`weather.c` `steps_at`): the harness's block with steps starts its track 0.5 deg C
  warmer at 5 min (24.46 instead of 23.97), the blocks without steps and the modes 0 to 3 unchanged. Manual,
  "Multibody in double precision on the PC", eleventh part.
- **The session clock in double, its operations in the frame at 24 bits** (27 November 2026, both machines): the game's
  clock (`dbl_9D5C80`) is summed at 53 bits by its end of frame (`sub_48F620`), and its phases (`sub_488900`) work on it
  at 24 bits (`spec_multicorps.md` §26). The port's clock was a float, which lost seconds over a session (2.8 s behind
  at an hour of steps of 1/60 s); now a double, with each of the frame's operations on it rounded to a float
  (`CLK24`). The harness's weather mode (on race.c's clock) by 0.1 s at 10 min of its steps' ramp; the smoke's AI lines
  from 2 s (their grid revs follow the clock). Manual, "Multibody in double precision on the PC", tenth part.
- **The weather's update at the game's 24 bits** (27 November 2026, both machines): read instruction by instruction
  (`spec_multicorps.md` §25), the update (`sub_5C3730`) and its frame (`sub_5C3C80`) are float arithmetic at Direct3D's
  24 bits, with a double Omega and the x87's cosines, in an order of their own (the drying ((N K1 + T K2) + K1) dt with
  the floats of 1 / 86 400 and 0.1 / 86 400, the duration (1 - countdown) x the scale, the hour a float of the frame,
  the 30 updates before the start at the hour start + t). The port's double forms replaced by the game's: the harness
  identical to its printed digits on both machines, one or two floats' last bits in all the digits, the smoke's lines
  identical but the hour shown. Manual, "Multibody in double precision on the PC", ninth part.
- **The player's brakes, aerodynamics and controls read in double on the PC** (27 November 2026): the game reads them
  in its HDV's doubles with `%lf` and its player's preparation keeps them so (`spec_multicorps.md` §24: `sub_5A9470`,
  `sub_5AB930`, `sub_57F6F0`, `sub_571F60`). On the PC the player's brakes (`BrakeTorque`, the command, the fade curve,
  heating, cooling, wear, failure), aerodynamics (the tables, yaw factors, heights, diffuser, fenders, intake, body
  points, the wings' and the body's coefficients), controls (the steering lock as the range reader and `sub_571F60`
  work it out, Traction control's and ABS' levels), the CG and tank of the car without the multibody (the tank's mass
  with the game's double 0.74) and the session's time its step counts are doubles, the floats the AI reads unchanged
  (pairs): the harness in float identical, 11 of the PC's modes by rounding (`wall` -222.36), the smoke's AI lines
  identical to the byte. Manual, "Multibody in double precision on the PC", eighth part.
- **A texture's name, a MAS member's name and a loose file's name with a byte above 126** (27 November 2026, manual,
  "Names with a byte above 126: a stage's texture, a MAS member, a loose file (the game's rule)"; `spec_shared.md` §2.3, §2.4, §3, `spec_materiaux_textures.md` §1.1): the game keeps a stage's
  texture name and a MAS member's name whole (the bytes up to the NUL) and compares them in the C library's "C" locale
  (`_strupr`, `strcmp`, `_stricmp`: the ASCII letters without case, a byte above 127 as it is); a loose file is the
  system's (the ANSI code page, the file system's case). The port now reads both names whole (`gmt.c`, `mas.c`, the
  archive readers of `audio.c` and `spotter.c`) and compares a folder's listed names as Windows' file systems do, page
  1252's letters without case (`name_fs_cmp`). Survey of the installation: 16 MAS members and 18 stages hold such a
  byte, no loose file. RallyWorld's Fabia R5 and Fabia S2000 get their cockpit (`fabiacockpìt.gmt`, not found
  before: no cockpit but the wheel and the LEDs); F1 2000's safety car's `LüFTUNGSGITTER.DDS` is found under its
  whole name, the same texels as before (the two cut names `L` and `l` met by chance), and no installed GEN loads the
  `slk_chassis*.gmt` that name it (checked on a test vehicle outside the installation: the SLK's grille). Left: above,
  "Names in another ANSI code page or a dictionary's locale" (the GMT's mesh name: done the same day, above).

- **The comparisons with Montreal's recording 024 in its session's history; the braking walk on another line** (27
  November 2026): the results file of 024's session shows the player out twice (laps 1-2 under mixed control, back to
  the pits: recording 023; laps 3-14 under the AI: 024), and the game moves the AI's lines at each of the player's
  drives (`spec_ai_physics.md` §15.3), so 024's lines had one adjustment more than the port's one-drive runs. Driving
  to the monitor and back first (`tomonitor=1 redrive=2`), every onset but 3-4's comes within 0.3 m of the game's, 3-4's
  from 1.3 to 0.6 m, the late laps of 8-9 from 2.8 to 0.7 km/h under the game's, the slide out of 3-4 from 3.9 to 6.6
  degrees (the game's 7.7). The vertical curvature's lead read again and closed (§39.3). Two rules of the walk read on
  the way and ported, without effect with one driving line: its next points on the dry line's crest and banking, and the
  line a change leaves walked while it fades (§39.1, §39.2; at Jacksonville500 the race differs from step 10,260).
  Manual, "Player's car under the AI compared with the real game: recording 024's second drive, the vertical
  curvature's inputs, the pit exit's release at Brianza_JR" and "AI: the braking walk on a line other than the dry one,
  and during a line change (the game's rule)".
- **A car waiting in its garage at a short session's end: none goes out** (27 November 2026, the user's check of
  `spec_stands.md` §12.3 point 1): a car that has not left its garage when the session ends cancels its outing and does
  not move. The reading of the value 0 of `~Session End Like A Race` let it go out once; the port now holds it at both
  values (`ai.c` `end_holds_garage`): in a 10 minutes' practice with 12 AIs, five cars went out after the end at 0,
  none now, the journal the value 1's. The guard itself is still to find (above, "Sessions"). Manual, "AI: the end of a
  session outside a race like a race's end, the port's choice"; `spec_stands.md` §12.8.
- **The limiter and the Autopit aid against the real game** (27 November 2026, the user's check): without Autopit the
  limiter never switches off by itself; with it, the game drives the car in the pit lane only and gives it back at the
  lane's exit with the limiter off. Already the port's (`limiter_autopit`, Autopit's driving on the one lane flag):
  checked out of the garage at Brianza_JR, the limiter on down the lane, off at XPITOUT, the car the player's again.
  Manual, "Commands: the pit speed limiter, available or not (the game's rule)", point 7; `spec_commandes.md` §23.9.
- **The player's car handed to the AI around its stop, in a race, against the real game** (27 November 2026, the user's
  check): handed over before the stop it makes the stop, during it the stop goes on and the car leaves once it is over,
  just after it the car goes on with its way out and its race. The port does the same (checked in a race at Brianza_JR:
  20 m short of its stall, during the service, at its release), the reading's departure (the car set back on its stall,
  never ported) is not the game's. Left in the manual: a hand-over within `GarageDepth` of the garage's spot, short of
  the stall, takes the garage's branch by the reading (not seen). Manual, "The player's car handed to the AI during its
  stop: the service goes on (the game's rule)"; `spec_controle_ia.md` §19.7.
- **The monitor's pause and its "Suspended" against the real game** (27 November 2026, the user's check and picture of a
  practice): the monitor can be paused before and after the green, its time reading "Suspendu". Read again: Pause's
  condition (`sub_48F620`) bars only a race at the monitor from its green to its end, and the monitor's time
  (`sub_4C9790`) says "Paused" only outside a race: the check agrees with the reading, the port's condition is kept. The
  port's monitor now says "Paused" outside a race only (it said it in a race too) and "-:--:--" before a session's start
  (it showed the session's whole length). Manual, "Commands: where each acts in the car, in the pause, at the monitor
  and in an instant replay, checked key by key", point 9; `spec_commandes.md` §22.5.
- **The pause and the box of Escape against the real game** (27 November 2026, the user's check and picture): in the
  pause (P, or the box of Escape, which pauses the session as P does) the aids change, the headlights switch, the horn is
  silent, and the box holds "Exit To Monitor, Instant Replay, Cancel" on a grid before the green. Read again (the
  session's loop runs the box, the vehicles' frame and the world loop at every frame, `sub_463F90`; the box's lines,
  `sub_4BBF70`): the port now runs the car's commands and Headlights in both pauses, and offers Restart Race only in the
  game's phases 3 and 5 to 8 (it was offered under the start's lights). Manual, "Commands: where each acts in the car,
  in the pause, at the monitor and in an instant replay, checked key by key", point 8; `spec_commandes.md` §22.9.
- **Controllers plugged in while the game runs, on by default** (27 November 2026, the user's wish): `rfpc.ini`'s
  `ControllerHotPlug` is on unless the file says `ControllerHotPlug=0` (`rfpc` and the launcher's switch on its
  Controls page alike; the launcher writes the key only when it differs from that). With `~Controllers Keep Their
  Slots`, a device plugged in takes its remembered slot at once. PC manual, "Commands and force feedback (step D1)".
- **The frame rate cap on the launcher's Display page** (27 November 2026, the user's request: without a cap the port
  took an RTX 4090 to 100 %): the game's own `Max Framerate`, which no menu of the game shows, is a row beside the
  vertical sync (no cap, 30 to 240, the screen's rate, another number), in the 26 languages; read from and written to
  the player file of the profile the game opens (the first by name; rfpc's copy of the profiles, before its first
  start the copy's `UserData`), that one line, every other byte kept, the player's own installation never written.
  Written 120 by the launcher, `rfpc` held 124 to 126 frames a second without a window (2,219 without a cap), 61 with
  60. PC manual, "Installer and launcher" (§40.5, §40.8).

- **The rest of the simulation at 53 bits on the PC** (27 November 2026): the two entries below (the transcendental
  functions, the free objects and race control as the game's x87) and the AI's launch in rad/s on both machines
  (`spec_ai_physics.md` §38: the launch speed drawn in rad/s across `LaunchRPMLogic` as the reader keeps it, held to the
  idle or the stored limit, the ceiling the stored limit x `UpshiftAlgorithm`, the run-down with the object's inverse
  inertia; the port drew it in rpm and divided it by its float 30 / pi, 29 % of the draws a float apart). The smoke at 0
  and 2 workers identical, every car home, the field's start the same to the centimetre. Manual, "AI: the launch holds
  the engine's speed (the game's rule)", its follow-up; what remains: "The frame's double arithmetic at 24 bits".

- **The free objects and race control evaluated as the game's x87 on the PC** (27 November 2026, read in the exe,
  `spec_multicorps.md` §23): the game runs at 53 bits only under the 15 functions that set it (the world pass among
  them), at Direct3D's 24 bits elsewhere. The free objects' step and contacts, the steward's 40 Hz tick, the pit
  object's service, the pit workers, the player's car's removal, the car's commands and the aids' context are in the
  world pass: `objects.c` and those groups of `race.c` are now evaluated at 53 bits on the PC (`simeval.h`,
  `simeval_end.h`); the weather's update (`sub_5C3730`, from the frame), the session's phases, the start's lights and the
  incidents run at 24 bits: float, as before. The smoke at 0 and 2 workers identical, its AI lines unchanged. Manual,
  "Multibody in double precision on the PC", seventh part. Not ported: the 24 bits of the frame's double arithmetic
  ("The frame's double arithmetic at 24 bits" above).

- **The simulation's transcendental functions at the x87's precision on the PC** (27 November 2026, read in the exe,
  `spec_multicorps.md` §23): the game's simulation computes sine, cosine, tangent and arctangent with the x87's own
  instructions on the register's value (a 64-bit result whatever the precision control, kept in the register),
  arcsine, arccosine and power with the run-time library's SSE2 functions (a double), and no exponential or logarithm of
  its own. The PC's 53-bit files (`physics.c`, `ai.c`) called the float functions; `simeval.h` now maps them to their
  double forms on the value as evaluated, rounded where stored. Float harness identical; with the PC's definitions 9 of
  32 outputs differ by rounding (`wall`'s line the same); the smoke at 0 and 2 workers identical, every car home.
  Manual, "Multibody in double precision on the PC", sixth part.

- **The setup's constants the player's car shares with the AI's object, in double on the PC** (27 November 2026): the
  game reads its vehicle's files with `%lf` and keeps the player's car in double (`spec_multicorps` §20); the port's
  `Car`, `Wheel`, `Tyre`, PM items and slip curves held them as floats for both kinds of car. The player's now has its
  own, read again in double from the text (pairs, `PR_PL`; the float the AI reads unchanged, to the bit): masses, CG,
  inertias (the multibody's placement, the PM, the wheels' spin inertia), springs and dampers (legs, third elements,
  bars, stops, the tyre's rate and damper), every TBC value the player's tyre reads and its slip curves, the engine's
  values and its torque table, the pit limiter's ratio (the drivetrain's), the starter's timer and the rpm shown. The
  float harness identical to `refs_base`; with the PC's definitions 12 of 32 outputs differ, the player's modes only
  (`wall` −221.30, wall −251.4); the smoke at 0 and 2 workers identical, its player's line from step 1,920, the AI lines
  identical to the byte up to step 7,380 (a traffic ceiling of the last car, which sees the player's car elsewhere).
  Manual, "Multibody in double precision on the PC", fifth part; what remains: "The player's brakes, aerodynamics and
  controls read in double on the PC" above.

- **Controllers kept in their slots whatever the order they are plugged in (PC)** (27 November 2026, PC manual,
  "Controllers kept in their slots (port choice `~Controllers Keep Their Slots`)"; `spec_pc_entrees.md` §19): the
  profile remembers, beside its controller file and in the port's own `UserData` only, the device of each slot (its
  DirectInput instance, its product and its name); at each enumeration a remembered device takes its slot back (the
  same instance, else the same product and name, identical models in their remembered order), the new ones the free
  slots in DirectInput's order, and a slot whose device is away stays empty. A pad plugged in before the wheel no
  longer takes the wheel's controls; the force feedback follows its device; the file keeps the game's codes. Hidden in
  the launcher; 0 gives the game's order.
- **Each car's own headlight picture and colour** (27 November 2026, the user's wish after the projector's registry was
  ported): the game keeps one projector picture per name for the whole scene, the first car loaded giving it to every
  other (a Veloster N3 loaded first gave its blue to the whole field). `~Projector Per Car` (1 on both machines, hidden
  in the launcher): a picture is the file each car's own window finds (its archive and member), so cars whose pictures
  differ keep their own, and their lamps' colour; cars that find the same file share it. Manual, "Headlight beams as
  light (port choice)".
- **The rain under the cars beyond 48 m** (27 November 2026, "The rain under the cars: what remains (PC)"): the cars'
  cover map has two rings about it, each four times the reach and the texel of the one before (48, 192 and 768 m, the
  same 3,072 texels a side), each holding the cars not wholly in the map before it: a car's inside is dry through its
  windows at any distance within 768 m, where it was darker and glossy beyond 48 m. Manual: "Puddles, reflections,
  lamps in the rain and splashes (the port's own)"; PC manual §41; pictures outside the repository, `captures/lamps/`.
- **The gloss of a dry surface under the beams** (27 November 2026, "Headlight beams as light: what remains"): with
  `~Beam Light` each receiver takes the specular its material gives the sun (the game's Blinn term of its program: its
  power, its specular colour, its specular map), given each lamp's light on the surface, through the beam's response:
  the cars' paint, the guardrails, the lines and a glossy asphalt shine toward the lamps that face the eye; a car's
  inside takes none (the beams have no shadows). Manual: "Headlight beams as light (port choice)"; pictures outside the
  repository, `captures/lamps/`.
- **The beams in the air with three views** (27 November 2026, "Headlight beams as light: what remains"): with
  `SubViews` 2 the air used the centre view's camera across the whole screen; each of the three pictures now draws it
  with its own camera, its own cars and its own rectangle of the depth's copy. Manual: "Headlight beams as light (port
  choice)"; pictures outside the repository, `captures/lamps/`.
- **The headlights' projected picture as the game makes it** (27 November 2026, "Headlight beams as light: what
  remains"): `spec_phares` §14 read to its end. The projector's stage is keyed (0x80) and of one level: the detail never
  reduces it, `Compressed Textures` makes a picture that is not DXT already DXT5 or DXT1 at its whole size, a DDS keeps
  its format; its file is looked for as any stage's (`<name>.DDS` first) through the registry by base name (the first
  car of the scene sets every car's picture of that name). The ten GENs that name `headlight1.tga` find
  `HEADLIGHT1.DDS` (the port showed their own TGA, RallyWorld's Civic Mk4 a warm yellow one): no installed car shows a
  TGA, and `~Beam Colour From The Mod` tints 20 GENs. Manual: "Headlights (the game's rule)", "Headlight beams as light
  (port choice)"; pictures outside the repository, `captures/lamps/`.
- **A car's shadow whose shadow object is `Render=False`** (27 November 2026, manual, "Shadows (the game's rule)";
  `spec_ombres.md` §1.1): a mesh not drawn still casts its line's `ShadowCaster` or `ShadowObject` in the game. The port
  now keeps it for its map alone: RallyWorld's Touareg RAID and the other cars whose spinner GEN writes their shadow so
  (617 GENs) have it in the showroom (the user's picture of the real game), and the 30 RallyWorld race GENs with a
  `Render=False ShadowCaster` on the track.
- **"Pit Speed Limit:" 80 entering the lane** (27 November 2026, manual, "Commands: the pit speed limiter, available or
  not (the game's rule)"; `spec_commandes.md` §23.5): the conversion is an x87 `FISTP`, rounding to the nearest, not a
  truncation; the port said 79 at the lane's entry at 80 km/h, now 80 as the real game.
- **The garage's BASIC page: "Custom" and the first drag** (27 November 2026, manual, "The sliders, the text boxes, the
  widgets' own Offset keys and the select boxes' lines (the game's rule)"; `spec_pages_osc.md` §1.5): while the setup is
  custom, each row shows the translated "Custom" ("Perso"), no thumb, and the widget's value 0.5, which the first press
  gives the garage; then the four thumbs show, as in the user's pictures of the real game. The estimates' model stays
  open (Menus).

- **The rF3's mirrors, as in the real game** (27 November 2026, manual, "Mirrors: the texture MIRROR.BMP, not a
  material's name; Toggle Mirror's key (the game's rule)", its paragraph on the rF3's mirrors; `spec_materiaux_textures.md` §1.1): the
  game reads a material's name as its 64 bytes up to the NUL; the port cut it at its first byte above 126, so the rF3's
  cockpit materials `MATéRIAU #2`, `#5` and `#6` (3ds Max's French names) became one `MAT`, the windscreen's, and no
  stage made `MIRROR.BMP`. Now its cockpit's two mirrors show the rear and TV cockpit has its virtual mirrors, as in the
  user's pictures of the real game; the other rows of the manual's table are unchanged.
- **The standing start's launch against the real game** (27 November 2026, the real game's race 043): two rules of the
  game's lights' phase. At the placings of a race's formation and lights every car's starter is started at once
  (`sub_595480` and `sub_56BDD0` with 1: an engine under its idle at its idle; the player's car handed to the AI on the
  grid walk with its engine stopped ran at its idle only 1.2 s after the green). And a car waiting in the lights'
  phase (`sub_430FC0`) waits from the phase's start, in neutral at once, blips the throttle while the time since the
  first light is at most 2.5 + (2/7) (its index in the list of vehicles mod 8) s, each rest from the table's top, then
  holds its revs at the middle of its launch speed and its stored limit, in rad/s (043: 14,614.4 rpm at 0.2702, to the
  tenth); the port held the middle of the idle and `RevLimitLogic` in rpm, the engines at their idle, and the field
  left as out of a garage. Now (24 races a build, PC and float alike) the median car covers 2.4, 16.9, 43.7 and 83.0 m
  in the 1 to 4 s after the green (043: 2.7, 17.9, 46.7, 88.2; before 1.1, 8.0, 24.6, 53.7), the leader is at the line
  2.00 s after it (1.99; before 2.62) and at the first corner 7.62 s (7.59; 8.42); the player's car waits at 14,541
  rpm (14,614), moves 0.40 s after the green (0.40; before 1.33) at 33.7 km/h 1 s after it (30.6; before 0). Manual,
  "AI: the grid's wait and the launch at a standing start against the real game's race 043 (the game's rule)";
  `spec_drapeaux.md` §3.6, `spec_controle_ia.md` §13.4.
- **The cars' spray: the camera, the replays and the colour** (27 November 2026, the user's three remarks of 26
  November): the spray looks the same at the same size on the screen whatever the camera (each car's share of the
  parcels by its size on the screen and its place in the view, the drops' detail by sizes on the screen only, the eye's
  turn in the drops' streaks: a zoomed TV camera saw a thin veil); in a replay it follows the replay's time (its speed,
  its pause: the picture frozen, the same to the bit; a seek forgets it), with the rain's streaks, the drops on the
  screen, the splashes and the wet look's rings (`sky_scene_time`; sped up, it no longer "explodes"); the throw no
  longer loses a frame's water nor flies a parcel the wrong part of its frame; its colour: the quads' red and blue were
  swapped (the Vulkan program read `gfx.h`'s blue-green-red colour as it came: every car's mist warm, lamps or not, a
  tail lamp's red drawn blue) and the drops' phase function had its sign the other way; the tail lamps' red kept as it
  is where they reach, a car without a lit lamp gives its mist no red, by day and at night (the red behind the user's
  F1 was the swap about its rain light's own glow: the rain light does not light the mist, before as now); the mist
  stretched along the car's path by the wake's shear, blurred along its way over the exposure, its edge torn. Manual,
  "The cars' spray: drops thrown by the wheels (port choice)", its follow-up; what remains is listed there (the user's
  look, a lit rain light as a lamp of the mist, the sky's clouds in a paused replay, a replay played backward).
- **RallyWorld's Civic HC: grey mirrors, as in the real game** (27 November 2026, the user's check in the real game):
  its mirrors are grey there too, a fault of the mod's cockpit (its `MIRROR` material without the render target's flag),
  as the port reads the game (manual, "Mirrors: the texture MIRROR.BMP, not a material's name; Toggle Mirror's key (the
  game's rule)"; `spec_retros_cockpit.md` §1.8, uncertainty 4).
- **Open-rFactor.exe: a check of the texts' fit** (27 November 2026, "Open-rFactor.exe: a check of the texts' fit"):
  `Open-rFactor.exe --check-fit <log>` walks Slint's items on every screen of `--shot`, every "Learn more" open, in the
  27 languages at 100 % and 150 %, and reports a text wider than its place, cut short, out of the box around it or, on
  several lines, taller than its place: Slint's own measure of each text, by the renderer and the fonts that draw it,
  against its place once laid out (`ui/src/lib.rs` `shots::fit`). Found on its first run: the pit board's "%" plate
  (its character wider than a figure's plate, in every language) and a slider's value in Arabic ("20000 شمعة", cut
  short); fixed without changing the design (a plate as wide as its character, a slider's value as wide as its text).
  Then, the long descriptions translated, 0 of 58,104 texts out of their box on 1,350 screens; a run with long words
  put into German on purpose finds them. PC manual, "The window and the languages".
- **Open-rFactor.exe: the long descriptions in every language** (27 November 2026, "Open-rFactor.exe: the long
  descriptions in every language"): the 44 long descriptions of the choices the launcher shows ("Learn more",
  `game/port.h`'s comments) translated in the 26 languages (`platforms/pc/launcher/lang/<code>.txt`, 1,144 lines), with
  the words each language already uses for the choices and for racing; the names they quote kept (the choices' keys,
  the code's files and functions, the game's keys, the manual's titles), the numbers with the language's decimal
  separator. `gen_ui_data --check` counts the long descriptions too: "0 to translate or to update". Translated by an
  AI: a native speaker's review of them, and of the rest, is still welcome (`platforms/pc/launcher/lang/README.md`).
  PC manual, "The window and the languages".
- **The studio's player car from the file's entry** (26 November 2026): no page of the studio loads the profile's car;
  the port's `apps_frame` synced the menu's vehicle into the player's model at every menu frame, the studio's pages
  included. It leaves the model alone while a file plays: a `.Vcr` made with a run-only `veh=` is played with its own
  car. Manual, "Replay Studio and the game's files (the game's rule)", the player's car of a file.
- **Cockpit info upgrades (`CPIT=` lines)** (26 November 2026): the cockpit info is read as the game merges it
  (`sub_5662B0`): the file, then each upgrade type's `CPIT=` lines of the vehicle's level (the HDV's levels), the last
  value of a key winning (`phys_cockpit_text`, for the race models and the cameras). Checked with the Hammer, the one
  installed car that has such lines. Manual, "The cockpit info's upgrade lines, `CPIT=` (the game's rule)";
  `spec_physique_inventaire.md` §3.3.
- **An AI car turned into the garages after a contact at its garage's exit** (26 November 2026): the game's 5 s
  checks run for the lane's cars too (`sub_4318C0`): a car that `Vehicle Removal` puts out of use in the lane retires and,
  outside a race, goes to its garage; the port checked the track's cars only, and the car of the 21 November test day
  stood 30 min out of use against a parked car. The test word `exitpush=D` makes the contact; it also showed the port's
  choice `~AI Careful In Pit Lane` holding a car turned round and the one behind it for each other (the whole field
  stood in the lane): it now holds only for a car ahead along the lane. Manual, "AI: a car pushed off its garage's exit
  (the game's rule)"; `spec_garage.md` §11.
- **The lane's limit Vp as the game's float everywhere** (26 November 2026): every reader of the lane's limit takes
  the game's float (`flt_9D4B6C`: the rules' km/h × 0.2777777777777778 in double, 22.222221 m/s at 80 km/h): the
  steward's speeding judge, the incidents' lane threshold, the caution and the formation's files, the AI's line speed
  in the lane (`race_pit_vp`, `game_kph_ms`); the formation's speed Vf, made the same way (`flt_9D4B70`), too. Manual, "Commands: the pit speed limiter, available or not (the game's
  rule)", its last part; `spec_commandes.md` §23.4.
- **The cars' spray: drops thrown by the wheels, along the car's path** (26 November 2026, the user's report of 26
  November: a straight trail, the whole plume stopping at once over a dry patch): `~Spray Drops` (PC 12000, Vita 0; 0
  the first plume) throws parcels of drops at each wheel where it is, by the water under it then (`~Dry Line`'s cell,
  else the game's wetness at the wheel, and the standing water): a dry patch stops the new drops only, those in the air
  fly on, and the trail lies along the car's path. Their sizes from a rolling tyre's measured spray (Radovich and
  Browand 2010, SAE 2025-01-8763, the drops' breakup in the air), the four mechanisms of Weir et al. (the tread's and the
  standing water's), carried by the car's wake (its deficit and width as a bluff body's, its turbulence; SAE
  2022-01-0893): the large drops fall back, the small ones float as a mist; drawn as drops' streaks near the eye and as
  a mist farther, lit by the sky, the sun through the drops' forward scattering and the lamps. Launcher: "Spray
  drops", page "Weather and sky". Manual, "The cars' spray: drops thrown by the wheels (port choice)".
- **A pond's water drawn as a plane over the ground about it** (26 November 2026, found while filming the trailer at
  Brianza's last corner, the 33 mm pond): the puddle was drawn by the map's cells alone, on every surface over them;
  the kerb drawn higher than the ground the map read took the pond's flat mirror, a plane hiding the lower ground beyond
  it from a low camera, until a car threw the water out. The atlas now gives each pond's level, and the water is drawn
  only over a surface no higher than it. Manual, "Standing water, puddles and aquaplaning (port choices)", its drawing.
- **`~Rain Visibility`'s law checked against its source** (26 November 2026, found while filming the trailer): the
  port's extinction 0.25 R^0.63 per km is Atlas's (1953): his observed visibility in rain, V = 11.6 R^-0.63 km, read at
  the contrast of 0.055; the port took Koschmieder's 0.02 (3.912 / extinction), a third farther than an observer sees.
  The far plane is now Atlas's V (the drawn fog is linear: an object keeps 5.5 % of its contrast just before it), the
  beams' mist keeping the rain's extinction. Manual, "Weather outside the physics", the rain's visibility.
- **The menus damaged after a race on the console; Vita3K stopping at the return to the menus** (26 November 2026,
  "Corrupted textures and slow menu after a race"): each block of a race model's pulled suspension (`spin.c`
  `susp_vbo`, since 16 November) was the storage of a vitaGL buffer, and vitaGL's `glDeleteBuffers` frees a buffer's
  data pointer itself: the block was freed twice when its model went (the opponents at the session's end, the player's
  when the showroom took its car back), and vitaGL's heap gave the same memory to two owners. The Vita's backend now
  takes the block out of the buffer before deleting it and gives a freed block back four frames later (`gfx_vitagl.c`;
  the PC untouched). In Vita3K the menus come back whole after three sessions in a row, the GPU heaps' room the same after
  each. Manual, "Return to the menu after a session on the console"; pictures and journals kept outside the repository,
  `captures/vita_batch/t1_*`. What the console must confirm: above, "Corrupted textures and slow menu after a race".
- **A light dynamic sky for the console** (26 November 2026, "A light dynamic sky on the Vita"): the port's choice
  `~Light Sky` (0 on both machines until the console has measured it): where the dynamic sky is off, the `SKY` dome drawn
  as the clear air of the hour, the dynamic sky's own atmosphere, exposure and tone in a table of 64 x 32 texels the
  processor makes again as the sun moves, the sun's and the moon's discs, the scene's fog at the horizon; in Vita3K
  its CG program compiles, 0.004 to 0.10 ms a frame of the emulator's processor, no difference of draw or GPU time
  readable there. Manual, "A light dynamic sky on the console (port choice)"; pictures kept outside the repository,
  `captures/vita_batch/t4_*`. What remains: above, "A light dynamic sky on the Vita".
- **Build check for the PC version** (26 November 2026): `.github/workflows/build-pc.yml` builds the PC version on
  Windows (`windows-2025`), by hand only while the repository is private (a Windows runner's minutes count double
  there), and once it is public for the pull requests and the pushes to `main` that touch what its build reads (the
  triggers kept as comments in the workflow):
  `tools/ci_pc.py` takes the Vulkan SDK's headers and `glslang.dll` out of LunarG's installer of the SDK the PC is built
  with (1.4.363.1, its size and SHA-256 checked, the installer not run), configures as `build_pc.ps1` does with the
  window's Rust toolchain fixed (1.100.0, `x86_64-pc-windows-gnullvm`), runs `build_pc.ps1` (zig cc 0.16.0, Ninja
  1.13.2, CMake 4.4.3; SDL3, zlib and FFmpeg checked by their SHA-256; the crates of `Cargo.lock`, `--locked`) and fails
  on any warning; `rfpc.exe` and `Open-rFactor.exe` are kept with the run for 14 days. Its caches: the SDK's files,
  cargo's crates and target folder, FFmpeg's configuration. Windows rather than Linux: the build runs Windows programs
  it makes (the launcher's tables, cargo's linker relays, `Open-rFactor.exe --pack`). The actions pinned by their
  commit, `contents: read`, no secret, no file of the game. Checked here with the same commands, from a clean worktree
  and Rust in a folder of its own: the SDK's files identical to an installed SDK 1.4.363.1 (and `licenses/` identical to
  the `main` build's), 0 warnings, the three programs made, in 7 min 06 s (configuration 2 min 50 s, mostly SDL3's
  checks and FFmpeg's configure; build 4 min 15 s, of which cargo 2 min 30 s) and in 4 min 49 s with the caches; a
  warning added on purpose fails it; `actionlint` 1.7.12 finds nothing. To see at the first push: the run's time on
  GitHub's runner, the caches' sizes (estimated here, compressed: about 400 MB for cargo's target folder, 55 MB for the
  crates, 5 MB for the SDK's files), that LunarG's download and the toolchain's install hold there, and the minutes it
  takes (a Windows runner's minutes count double on a private repository). `docs/CONTRIBUTING.md`, "The checks GitHub runs".
- **A dry line drawn by the cars, and the sun drying the track where it shines** (26 November 2026, the user's wish
  after a session in which the rain stopped): `~Dry Line` (PC 1, Vita 0) keeps the track's wetness per cell of
  `~Standing Water`'s map, the game's two wetnesses laid on the cells at a restart, the rain and the drying off the
  path the game's; each car takes from the cells under its wheels the game's drying of a car over its band for a lap,
  its wheels sharing it by the heat each gives the water (width, load, slip, heat); the wheels, the AI (its grip at each
  wheel, its line's wetness for its tables and its rain tyres, its wet line per waypoint) and the wet look read it.
  `~Sun Drying` (PC 1, Vita 0): a temperature per cell and the sun's light evaporating the water where it shines (a
  clear sky's beam at the game's sun's height, the game's share through the clouds, a map of the scenery's horizon
  made at the load). Checked in drying races at Brianza_JR and Sardian Heights at 0 and 2 workers. Manual, "A dry line
  drawn by the cars, and the sun drying the track (port choices)"; what remains: "The dry line and the sun's drying:
  what remains" above.
- **Installer: the PS Vita's folder** (26 November 2026): the launcher's page "PS Vita" prepares, beside the copy, a
  folder holding `rfvita.vpk` (`build_pc.ps1` puts it with the PC's files when the VPK is built) and `rfvita`, to copy
  to `ux0:data/`, made from the copy's own files (its rain tyres with them): `Config.ini`, `GameData` and the folders
  `Config.ini` names, the profiles when ticked; the series (rFm) and the tracks are listed with their sizes and only the
  ticked ones are copied, with what they need (a series' cars found by its Vehicle Filter, the samples their `.sfx`
  files name, the folders its ConfigOverrides move; a track's folder), the common files always. A folder the page made
  is completed (kept when the same, removed when no longer ticked, by its list); Stop, the room checked; 26 languages.
  Checked from a copy (8 series, 14 tracks, 179 MB of common files): OWChallenge06 and Brianza, 1,344 files,
  446 MiB; `rfpc --root` on that folder: the smoke's `sim` lines identical to the reference; Vita3K on that folder (its
  data folder pointed at it for the test): the menus, then a race at Brianza_JR with 9 AI cars at 60 frames a second,
  no file missing. PC manual, "The PS Vita's folder"; `installer/README.md`, "The PS Vita".
- **Installer: an entry in Windows' installed programs** (26 November 2026): each copy gets its own per-user uninstall
  key (`HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\Open-rFactor-<16 hex digits>`, named in its mark,
  `UninstallKey`): "Open-rFactor (<the copy's folder>)", the program's icon, the version, the size, the publisher, the
  date; its Uninstall opens the copy's launcher on "Your copies" with the uninstall question asked
  (`--uninstall-ask`), its Modify that page; an update writes it again, "Find it…" moves it with the copy, "Forget it"
  of a copy whose folder is gone removes it, the uninstallation removes it. Checked on two small test copies: the
  values; Windows' command run, its question answered through UI Automation: the folder, the key and the temporary
  program gone; a copy moved and found again, then deleted by hand and forgotten: its key followed it, then went;
  nothing left in the registry. PC manual, "The installation: the program's first start"; `installer/README.md`.
- **The profile's rfvita_options.ini keeps its port choices through a save** (26 November 2026): `settings.c`
  `settings_save` dropped every numeric `~` key of the profile's `rfvita_options.ini` (to leave out the menus' own
  `~lock`, `~max`, `~min`) and removed the file when nothing else was left, so a choice written by hand
  (`~Occlusion Culling="0"`, as the manual advises on the Vita) was gone at the first change of an option. A save now
  writes back the port's choices read from the file (the keys `port_key` names) as they were read, and never a test
  word's value (`settings_test_value` changes the value in use only; `Value.kept` is what a save writes). Seen before the
  fix and checked after it on the PC with `ctltest noime texmax=256 occl=7` on a profile whose file held three choices:
  before, the file removed; after, the three lines as written, the words' values not saved; in Vita3K, the same file
  written again by the menus' saves with its two choices. Manual, "Player".
- **The cameras that lagged a car at speed** (26 November 2026, found while filming the trailer, "Found while filming
  the trailer" above): the game's own cameras never lagged (the TV cockpit, the nosecam and the onboard cameras of the
  F1 2000 mod's Arrows at up to 309 km/h hold their eye to 0.1 mm of the drawn car, before and after); the trailer's
  moving cameras did: the test word `campath` let a world key of the shot before shape a segment of car keys, which
  carried the camera up to 41 m ahead of the car it was keyed to as the car went away from the grid. A segment no
  longer takes a neighbour of the other space, and the path is read at the frame's drawn clock (the cameras' rule).
  Manual, "The trailer's tools (test words)"; pictures kept outside the repository, `captures/cameras_costs/`.

- **The cars' draws into the sun's cascades** (26 November 2026, "Dynamic sun shadows: what remains"): through the
  depth program alone, an alpha-tested part's base map with it, instead of its material's whole draw: the same depth
  to the bit, the materials bound for the cars 1,681 a frame before, 106 after, the cascades' draws 1.15 to 1.19 ms of
  the processor a frame before, 1.00 to 1.09 ms after at the grid. Manual, "Dynamic sun shadows, cloud shadows and
  raindrops (the port's own)"; journals kept outside the repository, `captures/cameras_costs/`.

- **The cars' cover map: the cars out of sight, the beams' light on a car** (26 November 2026, "The rain under the
  cars: what remains"): a car of which neither itself nor anything under it is in sight of the main view's pictures is
  left out of the map (0 pixels differ); the beams' light (`~Beam Light`) on a car's surface takes the car's rule of
  the wet look (wet only where the map leaves it open, never the ground's water). From the pole car's TV cockpit at the grid
  (6 of the 10 cars left out), the map's draws 0.35 to 0.36 ms of the processor a frame before, 0.15 to 0.16 ms after. Manual, "Puddles,
  reflections, lamps in the rain and splashes (the port's own)"; pictures kept outside the repository,
  `captures/cameras_costs/`.

- **The rain lit by the lamps in the mod's colour** (26 November 2026, "Headlight beams as light: what remains"): the
  rain's streaks, the splashes and their veil that a car's head lamps light (`~Headlights In Rain`) take its lamps'
  colour (`~Beam Colour From The Mod`), as their light on the ground does: the Panoz GT2's pale yellow; a car whose
  picture is white keeps the warm white to the bit (OWChallenge06 at night in a monsoon: 0 pixels differ). Manual,
  "Headlight beams as light (port choice)"; pictures kept outside the repository, `captures/cameras_costs/`.

- **Parts darker in the showroom only** (26 November 2026, the user's report, the Panoz Esperante GT's bumpers, and his
  captures of the real game's showroom: the Esperante's bumpers and the RallyWorld Touareg's bonnet the body's own
  colour): the port projected the showroom car's own shadow (strength 0.76) on every part its spinner GEN writes
  `ShadowReceiver=True`. The game lists only the scene's top instances as receivers, each with its own receiving meshes
  and its children's; a child's receiving mesh is reached only when its parent is a top instance with a receiving mesh
  of its own (read again in `sub_5D66C0`, `sub_5D6610`, `sub_5E7A60` / `sub_5E7BD0`; `spec_ombres` §1.3, §2.4, §6.2
  corrected, the Hammer's roll cage included). `spin.c` `receivers_by_top` keeps the receivers so, in the showroom and
  the race: 129 of the 133 spinner GENs that mark parts so now draw them unshadowed, the floor keeps the car's shadow.
  Manual, "Shadows (the game's rule)"; pictures kept outside the repository, `captures/cockpit_rain_showroom/fix/`.

- **The rain's rings drawn inside a closed car's cockpit** (26 November 2026, the user's report, the Panoz Esperante GT2
  in the rain): the wet look and its rings took every lit surface facing up near the eye, their shelter only the track's
  roofs. `~Rain Car Shelter` (new, PC 48, Vita 0): a map of the highest car surface seen from straight above about the
  eye, drawn once a frame from every part each car of the main view draws (its glass too, a car seen from its cockpit
  with its outside body), read by the cars' surfaces: under cover, neither wet nor ringed (a closed cabin, what a wing
  or the bonnet covers), an open cockpit keeping the rain that falls into it; the rings, the streaks and the veil stop
  under a car; a car no longer takes the ground's puddles. Checked on the Panoz GT2, a RallyWorld Mazda 2, the F1 2000
  and the NSCRS, cockpit and TV cockpit, before and after. Manual, "Puddles, reflections, lamps in the rain and splashes
  (the port's own)"; pictures kept outside the repository, `captures/cockpit_rain_showroom/`. What remains: "The rain
  under the cars: what remains" above.
- **PNG images in a crew set's models** (26 November 2026): a set's images are read as PNG too (glTF exporters' default),
  not only as DDS (`MSFT_texture_dds`) or JPEG: `png.c`, a decoder written for the port on the zlib both builds already
  have (every colour type and depth, interlaced or not, tRNS), used for the sets' maps only (the game reads no PNG).
  Checked with the pack's three sets made into PNG outside the repository: the men drawn as with the DDS sets. Manual,
  "PNG images in a crew set's models"; pictures kept outside the repository, `captures/crew_png_chief/`.
- **The stock-car set's chief at a garage front close to the stall** (26 November 2026): a lollipop man whose post
  would be inside the garage's front (measured along the stall from the track's walls, a door bridged between its
  pillars) is turned about the stall's mark towards the car's front until he stands in front of it, his board still
  over the mark, never into the car's way out; nothing by track. Brianza_JR's chief turned 65 degrees, out of the
  garage's door; at Joesville_Speedway (the front 8.6 m away) and with the open-wheel and closed-wheel sets, nothing
  moves. Manual, "A lollipop man in front of the garage"; pictures kept outside the repository,
  `captures/crew_png_chief/`.
- **Headlight beams: each lamp at its own place, smooth edges, the mod's colour** (26 November 2026, the user's report
  with `~Beam Light` and `~Beam In Air`: the beam left the middle of the Panoz Esperante GT2's nose, steps along the
  beams' edges on some cars; and his wish, the projectors' colour): each car has two lamps, one a side, at the centre of
  the faces that light up with the headlights (`HLGLO_DS` / `HLGLO_PS`, split by the body's centre plane: a mesh may
  carry both, a side several), each with its own direction, distance, vertical profile, N.l, edge behind it and the
  mod's picture cast from its place, for the light on the ground, in the air (two cones), the wet glints and the tail
  lamps (`BLGLO_DS` / `BLGLO_PS`); the stencil is a smooth copy of the picture made at the load (its brightness
  low-passed over a DXT block, then held, with mips), which removes the DXT steps the steepening brought out; with
  `~Beam Colour From The Mod` (new, 1) a picture the mod tinted (the stock `HEADLIGHT3.DDS` of the Panoz GT2, pale
  yellow; `HEADLIGHT2.DDS`, a xenon's blue) tints the lamps' warm white, a white one keeps it. Manual, "Headlight beams
  as light (port choice)"; `spec_phares` §14; pictures and the survey of the installed cars kept outside the repository,
  `captures/beams_lamps/`. What remains: "Headlight beams as light: what remains" above.

- **The wheels left on the ground by a stop that ends early, and the car handed to the AI during its stop** (26 November
  2026, the user's two requests): every wheel a man had taken off or carried out goes back to the garage in a man's
  hands, fetched with the clips' own pick-ups (`Back` for an old wheel, `Cancel` for a new one, the GT carrier's `Pickup`
  or `Move`), one wheel a trip; the player's car handed to the AI at its stall during the service is held there and the
  service, its crew and its information go on to the release, then the AI leaves (in a race) or the car goes to its
  garage (outside a race), the game's rule (`spec_controle_ia` §19: `sub_42D560` measures the car's point R, not its
  origin); handed over in the lane before its stall, the AI stops there and is served. Manual, "The wheels brought home
  after a stop that ends early" and "The player's car handed to the AI during its stop: the service goes on (the game's
  rule)"; journals and pictures kept outside the repository, `captures/pitcrew_follow/`. Left: the real-game test of
  that section (the departure's reading, not ported).
- **The installer and the launcher** (26 November 2026, the user's request): `dist\Open-rFactor.exe`, one program: its
  first start copies the player's rFactor 1 folder to a new one it marks (`OpenRFactor.install`: the copy belongs to
  Open-rFactor, the original is never written), puts the port and the program there, the stock cars' rain tyres made
  again from the player's own files by the rules, a shortcut; its next starts are the launcher, which shows nothing
  that changes the simulation or the race (the user's rule): the display and the graphics as `rF Config.exe` set
  them, the port's choices of the picture, the controls, the sound and the speed in a player's words (the others keep
  the PC's value, `rfpc.ini` by hand), Play, the rain tyres and the tyres manager (a rain compound for any car of the
  copy), the copies (repair or update, find, create, uninstall). Its window is drawn like
  the project's site with Slint, in 27 languages (right to left included), with the keyboard and a screen reader. PC
  manual, "Installer and launcher"; `installer/README.md`.
- **The crew when the player's car goes to its garage during the service** (26 November 2026, the user's report, rF3
  at Brianza_ItalianGP: Escape during the service left the men at their posts around the empty stall until the stop's
  state 0, then they vanished): a stop that ends before its men have walked back (the car taken off its stall before
  its release or before its service, the service handed to the AI, the request given up or the lane left, a new
  session or Restart Race) sends every man still out back to the garage on foot from where he stands, the player's
  crew and the AI cars' alike; journal `pitcrew: crew N: <why> at t=...: the men go back: ...`. Manual, "A stop that
  ends early"; journals and pictures kept outside the repository, `captures/pitcrew_garage/`.
- **Every third-party notice shipped with the binaries** (26 November 2026): `licenses/` beside `rfpc.exe` and
  `app0:licenses/` in the VPK carry the program's GPL-3.0, `THIRD_PARTY_NOTICES.md`, and the notice and licence of each
  component linked or shipped, taken from its own files at build time (`cmake/notices.cmake`, `cmake/notices.py`):
  FFmpeg, cgltf, dr_mp3, DirectXTex, musl; on the PC SDL3, zlib, mingw-w64, zig's compiler_rt, libunwind and glslang's
  notices; on the Vita vitaGL (with the build's change to it), vitaShaRK, SceShaccCgExt, math-neon, zlib, the LGPL-3.0
  and the VitaSDK's runtime. What is left: "The licence texts the build cannot take from a source at hand" above;
  `THIRD_PARTY_NOTICES.md`, "Shipped with the program".
- **The proprietary plugin headers of tools/telemetry replaced** (26 November 2026): the plugin is built against
  `tools/telemetry/rf1_plugin.hpp`, the game's plugin interface written for the project (the exports, the plugin
  objects' virtual functions in the game's order, the records' layout with only the members the recorder reads named,
  every offset held by a check); the SDK's headers are gone. The plugin built with MSVC (x86, deterministic link)
  against the new header is byte for byte the one built against the SDK's headers.
- **A broken wing at the monitor and in the replays** (25 November 2026, the user's report): back at the monitor the car
  is drawn as the game reloads it (every piece back on, the dents kept, its pieces on the track left there: read again
  in the exe, `spec_deformation` §5; the dents: corrected on 28 November 2026, the body is whole, above); the soft pieces in the instant replay, the monitor's replay and a `.Vcr` in the
  studio are drawn from the live drawing's records (the port's event class 7, `REPLAY_EV_SOFT`), going back and
  jumping included; a half torn off by the air stays on the track after a repair. Manual, "Soft pieces in the replays
  and at the monitor (port choice)".
- **Slicks in the wet** (25 November 2026, the user's wish; the port's choice `~Slicks In The Wet`, 1 on the PC and the
  Vita): a slick on a paved ground in the wet keeps the share of its dry grip a smooth tyre keeps of a treaded one's on
  wet asphalt at its speed (Gallaway et al. 1974, TTI report 138-6), never more than its `WetLatLong`; the player's
  tyre, the AI's tyre, tables and weather stops; nothing changes on the dry (byte for byte). The stock cars' rain tyres
  of the coming installer win in the rain and the AI keeps them; the mods get none (their authors' guide:
  `docs/MODDING_RAIN_TYRES.md`). Manual, "Slicks in the wet (port choice)".

- **Standing water, puddles, aquaplaning and the roofs** (24 November 2026, the user's wish; the port's choices
  `~Standing Water` 0.5 m, `~Aquaplaning`, `~Rain Shelter` and `~Puddles` on the PC, 0 on the Vita): a map of the
  water each track's relief holds, made at its load from the game's ground over the AIW's corridor and cached, filled
  by the rain, dried with the track, emptied by the wheels, recorded in the replay; the tyre's critical speed and the
  water's lift and drag from published laws (PAVDRN, Gallaway, Horne and Dreher, AMJ 25X1591), the AI's too; the
  puddles drawn from the same map; no rain under the roofs found in the scene's drawn meshes (garages, bridges,
  tunnels). Manual, "Standing water, puddles and aquaplaning (port choices)"; `spec_meteo.md` §16.4; pictures kept outside the repository,
  `captures/puddles/`.

- **The headlight beams as light** (24 November 2026, the user's wish; the port's choices `~Beam Light`, 20000 cd on
  the PC, and `~Beam In Air`, 0 on the Vita): each beam a light added to what it reaches (the receiver's own colour,
  a dipped beam's profile and 1 / d^2 from the car's lamps, the eye's exposure of the hour from the GDB's day and night
  against the natural light), the projector's picture as its stencil, the fog, the wet ground's glints, the beams in
  the weather's mist. Manual, "Headlight beams as light (port choice)"; pictures kept outside the repository, `captures/beams/`. What
  remains: "Headlight beams as light: what remains" above.

- **The instruments lit with the headlights** (24 November 2026, the user's wish; the game does not do it: the port's
  choice `~Lit Instruments`, 0.6 on both machines): while a car's headlights are on in the dark (or under a storm's sky
  with `~Sky Scene Light`), the faces of its gauges with their needles, its readouts and LCD, the screens, dials and
  clusters its model names so, and its switches (softer) have a light of their own; by day nothing changes, the rest of
  the cabin stays dark, a face its material already lights (ISI's) keeps its own light. Manual, "Lit instruments with the
  headlights (port choice)"; pictures kept outside the repository, `captures/cocklight/`. The console's look: "The lit instruments on the
  console" above.

- **A lost device no longer ends in a crash** (25 November 2026): the depth's copy (wet reflections, the splashes'
  veil, the beams in the air) and the sun cascades' view in the textures' table were kept through a device made again,
  then used and destroyed with the new device: a second loss two frames later and the driver's crash. Both are let go of
  with the device now, and the skin's palette address got the arena's epoch; what the port draws into a target only on a
  change (the cockpit's faces: the rF3's LCD stayed black) is drawn again after a loss (`gfx_targets_epoch`); the
  diagnostic option `Checkpoints` names the draws in flight at a loss (object, car, program, maps, session's clock). PC manual, "The crashes of 25 November: the depth's copy and the cascades' view kept
  through a loss".
- **The weather's look, finished** (24 November 2026): a sky per session (regimes drawn for each band of the weather,
  middle and high layers, storms dark and contrasted with their anvils, curtains and flashes), the wet track's
  reflections and puddles, the lamps in the rain, the splashes and the spray, the sun's shadows on the mods' own shaders,
  the HUD over the drops on the screen. Manual, "A sky per session: regimes and layers (the port's own)" and "Puddles,
  reflections, lamps in the rain and splashes (the port's own)"; pictures kept outside the repository, `captures/sky3/`.

- **The pit speed limiter, available or not** (23 November 2026): only the engine's `SpeedLimiter` makes it available
  (1 by default; no rule of the series or the track); the port's availability already was the game's on all 2,589
  installed cars (none for AE86, NSC and 271 RallyWorld cars). Corrected: the command blocked by Autopit, Autopit's
  switch off out of the lane, no switch-off at the lane's exit, "Pit Speed Limit:" for a car without a limiter (at the
  entry and getting in, translated, truncated), the game's float limit. Manual, "Commands: the pit speed limiter,
  available or not (the game's rule)"; `spec_commandes.md` §23.
- **Nothing hangs on nothing: the panels on their material** (25 November 2026): a panel's groups of triangles, the
  joins between them, the hinges on their material (a wing of two elements folded about the air between them, its
  upper element's middle pieces held by nothing once the endplates had swung), what each group rests on; a group no
  join ties any more to what holds the piece comes off alone and falls (`~Soft Seam Tear`), each body on the ground under
  it, the instances on a half the air tore off go with it. Manual, "Nothing hangs on nothing: pieces and panels without
  a support (port choice)"; pictures kept outside the repository, `captures/floatfix/`.
- **Panels, hinges and pieces torn off by the air** (24 November 2026): the soft pieces are rigid panels joined by
  hinges that bend, keep a set and break (a long triangle cut along the panels' sides; no face stretched: within a
  panel 0.0005 mm at most, across a hinge the weld's 3 mm), instead of the lattice of beams (a hanging half stretched by
  38 to 126 %); `~Part Torn Off By The Air` (a hanging half takes the air's pressure, tears off past its crease's
  strength as its own object, replayed; the whole piece when its other mounts are the weaker), `~Part Loss Changes The
  Car` (a wing's half hanging or gone loses its lift and drag, the weight of what came off leaves the car). Manual,
  "Panels, hinges and pieces torn off by the air (port choice)"; pictures kept outside the repository, `captures/softbody2/`.
- **Pieces half torn off and soft bodies (step 3)** (24 November 2026): the game's pieces are on or rigid free
  objects (`spec_deformation` §11); the port's choices `~Part Half Torn Off` (a piece hanging from its half left,
  dragging with sparks, torn off by its dragging or a second hit; the simulation, replayed) and `~Soft Pieces` (a
  lattice of nodes and beams per damaged, hanging or free piece, the mesh following it; the drawing). Manual, "Pieces
  half torn off and soft bodies (port choice)".
- **The deformation's suspension and hub (step 2)** (24 November 2026): the game moves no hub on a hit (it bends the
  player's wheels only, `spec_deformation` §10); the port's choice `~Hub Damage` shifts and turns a hub, rubs and locks
  its wheel, for the player's car and the AI's (which pits), drawn and replayed, mended by any repair. Manual, "The
  deformation's suspension and hub (port choice)".
- **The cars' deformation like the game** (23 November 2026): every car dented (the AI's with `~Deform AI Cars`, PC 1),
  the game's dent within |v| + 0.12 m, its limits, force fields, normals and list of 20 operations, the repairs, the
  replay's messages, and the collision hull dented for the other cars' contact. Manual, "Deformation of the cars: the
  game's rule, every car"; `spec_deformation.md`.
- **Detached parts: thin pieces jumping, and the wheels' objects** (23 November 2026): a suspension torn off an F1 2000
  jumped in every direction (up to 83 m/s, 27 m high, then under the track) because the port built the piece's object
  about its GMT's pivot, the car's centre: its contact points 2 m away made the objects' explicit midpoint unstable
  (c h / m_eff ≈ 3.9). The game's centring ("Detached parts: what can come off", below) makes it 0.2 to 0.5; the tyres are centred too (their box, the
  cockpit info's `WheelOffsets`, `sub_58B2B0`): a torn-off wheel was drawn 1.3 to 2 m beside its object. Manual,
  "Detached parts: thin pieces jumping, and the wheels' objects (the game's rule)"; `spec_circuits.md` §12.4,
  `spec_contact.md` §18.3.
- **Bent wheels: the turn of the bend** (23 November 2026): the only thing that bends the steering after a hit is the
  damage's bent wheel (player's physics only), whose angles the game turns as one rotation vector (0, toe, camber) in the
  carrier's axes, the same on both sides (`sub_5728A0`, `sub_569640`, `sub_6349D0`): a bent front wheel always toes in. The
  port mirrored the right wheels: a bent right front wheel pulled the car to the right instead of the left. Manual, "Bent
  wheels: the turn of the bend (the game's rule)"; `spec_annexes_physique.md` §7.5.
- **Detached parts: what can come off** (23 November 2026): what can come off is the same for every car (`FWING`,
  `RWING`, `DEBRIS0` to `DEBRIS11`, the tyres; the damage file only sets each piece), but the game centres each wing's
  and `DEBRIS`'s instance at the car's load (0.3 × its first mesh's mean + 0.7 × its best meshes' box centre,
  `sub_587D00`, `sub_442B20`): the damage measures the piece from there, and its object is built about it. The port took
  the GMT's pivot, the model's origin in most mods: the F1 2000's wings could never come off from a hit at the nose or the
  tail. Census of the nine series (`parttest`): 2,069 of the 2,176 wings and `DEBRIS` that can go alone were measured
  from the car's centre. Manual, "Detached parts: what can come off, and the pieces' centring (the game's rule)";
  `spec_contact.md` §18.

- **The mirrors of F1 2000 and 38 RallyWorld cars** (23 November 2026): the game makes no mirror from a material's
  name; the rear view is the scene's texture `MIRROR.BMP` (made by its first drawn stage, a render target with that
  stage's flag 0x2, and the SCN's `REARVIEW`), shown by every part of any car that draws it (`sub_43A380`, `sub_5D8930`,
  `sub_5D1B20`, `sub_5D86F0`). F1 2000's `MIRRORCAR` and RallyWorld's other names now show the rear view,
  in the cockpit, on the bodies' outside mirrors and in the virtual mirrors, and the key 3 (`Toggle Mirror`, DirectInput
  0x04) steps them. Manual, "Mirrors: the texture MIRROR.BMP, not a material's name; Toggle Mirror's key (the game's
  rule)"; `spec_retros_cockpit.md` §1.8, §2.3.

- **A realistic way down to the grid slot at the formation's end** (23 November 2026, the user's request: "slow the
  cars down progressively and park them gently"): with `~AI Parks On Its Grid Slot` at 1 on a slot without its branch,
  each car follows one speed profile of its distance to its slot (`~AI Grid Park Deceleration`, 2 m/s², from Vf to
  2 m/s, 6 m at walking pace, a stop at 1 m/s²), set on its slot under 0.1 m/s. At Brianza_JR the slowdown starts
  199 m short of each slot instead of 49 to 61 m, at 1.8 to 1.9 m/s² instead of 8 to 9 m/s², the cars stop on their
  slots at 0.1 m/s instead of 5 to 7.5 m/s, the files' gaps open to the grid's, no contact; the lights at 115 s
  instead of 105 s. Manual, "Formation before a standing start on an AIW without the slots' branches: the real game and
  the port's choice".

- **Every command checked key by key: the pause, the monitor, the instant replay, one action a press** (23 November
  2026): the 133 commands are read on their keys; the game's rules of where they act are ported: the car's commands in
  the pause, Instant Replay and the camera manager at the monitor (port choice `~Monitor Pad Menus`: Vita 1, PC 0), the
  camera commands in an instant replay, no Pause at the monitor past a race's green, no Time Acceleration in an instant
  replay; and a press read on a frame without a step acted twice beyond 60 frames per second (an aid, View Next, Toggle
  Free Move). With `Record Replays` and `Record Hotlaps` at 0 the game shows no instant replay either. Manual,
  "Commands: where each acts in the car, in the pause, at the monitor and in an instant replay, checked key by key";
  `spec_commandes.md` §22. To be confirmed by the user in the real game (§22.7).

- **Two cars of a team at one stall** (23 November 2026): the game's queue of a pit holds a car's decision only while
  another car of its pit, the player's included, has asked for its stop and is not yet in the lane (`sub_4314E0`), and
  nothing waits in the lane (`sub_429D50`, `sub_430A90`): the second car drives into the first. Ported exactly (the
  port looked at the field alone: the user's team-mate drove into his car during his stop), and the port's choice
  `~Shared Stall Waits A Lap` (1 on both machines): the second car decides again a lap later when its fuel allows,
  otherwise holds in the lane short of the stall, its crew called once the stall is free. Brianza_JR, `OWChallenge06`,
  21 AIs: the player's car at its stall no longer hit; every AI car asked in at once, 33 → 1 contacts between
  stall-mates; 60 laps with two stops a car, 42 stops before and after. Manual, "AI: two cars of one stall";
  `spec_stands.md` §17.

- **The human player in the pit lane, and the AI careful behind a car there** (23 November 2026, the user's request:
  "I am often hit when I slow down to turn into my stall"): the game's pack sees the human player in the lane as any car
  (the port gave him to the AI out of the pits only): an AI car behind him follows him in the lane's file at 7 m, with
  the game's floor of 5 m/s; the lane's register holds him while his waypoint is on the pit branch. Ported, and the
  port's choice `~AI Careful In Pit Lane` (1 on both machines): on the pit branch going in and in the lane, a car keeps
  behind any car in its path the speed from which it could stop 7 m behind it on half its braking (Gipps' law), without
  the floor. Test word `lanefollow` (the user's driving): at Brianza_JR, Montreal_GP and Toban_Long the AI car behind
  hit the braking player at 7 to 12 m/s and pushed him 99 to 212 m past his stall; with the game's rule it brakes with
  him and touches him at 2 m/s (the floor), at Montreal_GP still at 7 m/s at the lane's entry; with the choice no
  contact, 3.2 to 3.6 m left. Whole races: every stop made, no car blocked, the lane's contacts between cars 9 → 6 and
  48 → 22. Manual, "AI: the human player in the pit lane"; `spec_peloton2.md` §9. To be checked by the user in the real
  game (the AI behind the human player braking hard in the lane).

- **The partner under a pending caution** (23 November 2026): while a caution is pending with the order frozen
  (`FreezeOrder`), each car keeps the gap with a 2 m margin to its partner, the first car it met ahead or alongside with
  its nose ahead, whatever their places (on B ahead, on A alongside or behind), until no caution is pending; a car that
  got past its partner gives the place back (`sub_42D9D0`, `sub_42D260`, `sub_4304B0`). Jacksonville500, `NSCRS06`, one
  forced caution, 24 races: over the pending phase the order changes 9.1 → 3.4, the pairs out of the frozen order 4.0
  → 0.7 and the contacts 7.1 → 1.3 a race (PC; float alike); no change without `FreezeOrder`. Manual, "AI: the pack
  against the real game's race 043, and the partner under a pending caution"; `spec_peloton2.md` §8.1.

- **The held bounds of the side by side** (23 November 2026): the game's writes of 0x5704 and 0x5708 in the side by
  side's branches come after the pack read them and are overwritten by the next tick's bounds (`sub_427F30`) before any
  other read: they have no effect, and the port's held bounds (the step's final bounds ± 0.1) are the game's.
  `spec_peloton2.md` §8.3.

- **The race's walk factor on a pit branch** (23 November 2026): the approach keeps the stall's distance it works out
  (0x597C, 0 at the stop and after a placement); in a race every walk segment on a branch takes 1 when it is 35 m or
  more, else 0.75 (0.5 outside a race), and the main loop's segments 0.6 while the approach runs under 30 m
  (`sub_429D50`). Races at Brianza_JR and Montreal_GP, `~AI Turns Into Its Stall` 0 and 1: every stop made as
  before, the pit entry 0.1 to 0.3 s slower at Montreal; practice unchanged. Manual, "The race's walk factor on a pit
  branch (the game's rule)"; `spec_garage.md` §10.7.

- **The pit lane's trigger lines met by the car's front** (23 November 2026): the five triggers of the SCN
  (`Response=VEHICLE,PITSTOP` or `TIMING`) are objects of type 7 of the collision grid; each collision pass of a car
  tests its 13 segments (S to each feeler's end) against them and a cut sends the response (`sub_441A70`, `sub_594660`,
  `sub_5DD5D0`, `sub_482790`, `sub_482890`): a car meets every line with its nose, about 2 m before the port's origin did.
  Applied to XPITIN, XPITOUT, XFINISH and the sectors, for the AI and the player: the BMW's highest speed before XPITIN
  36.52 m/s at x 517.5 (the game 36.00 at 517.9, before 37.26 at 515.8), the Hammer's 25.43 at 517.5 (25.40 at 517.4);
  the player's car's splits under the AI the game's within 0.03 s; timed laps unchanged. Manual, "The trigger lines
  met by the car's nose: the pit lane's lines and the timing (the game's rule)"; `spec_collisions_joueur.md` §26.

- **The AI's engine at idle: no idle throttle, held at the idle in neutral** (23 November 2026): the AI's torque of a
  pass is the table's at the pass's pedal (`sub_597450`, `sub_597890`), with no idle logic; the pass's pedal is held
  under the limiter's band in rad/s (`sub_5A1290`, +0x3180, +0x3184); the end of a pass holds a running engine at its
  idle (+0x3188) and its top in neutral as in gear (`sub_598880`). The player's car under the AI waits at 1,100 rpm
  (the Hammer) and 4,038 (the BMW) as the game's (1,146 and 4,083 before), the BMW's launch at 7.02 m/s² on its clutch
  (the game 7.00, before 7.18), the Hammer's at 2.87 (2.90, before 2.81); the field's BMWs wait at 4,037 rpm, the
  grid's rTrainers at their idle between blips. Manual, "The AI's engine at idle (the game's rule)";
  `spec_ai_physics.md` §37.2.

- **The player's car under the AI asleep in its garage on the PC** (23 November 2026): not the PC's evaluation but the
  object's pose at the switch. The game poses the player's object by its CG at the full model's whole-car CG (the body's
  CG + R o, `sub_593310`, `sub_59F670`, `sub_59C540`; the model drawn where the full model was, `sub_5A1630` at
  0x5A1E07); the port gave it the full model's frame, its own CG 2.3 cm lower (the BMW F1 2007), so the car sank 2.4 cm
  into its springs and bounced (0.37 m/s, the game 0.03). The creep that decides the sleep is the anchors' force at a
  CG frozen by the float's step (x = 328 m), and the bounce's sideways speed let the PC's CG relax to 0.0002 m/s
  (asleep, the starter never ran). Now 0.0018 m/s on the PC and 0.0012 in float (the game 0.0010), the engine running
  1.68 s after the switch (the game 1.72), out at the green in 0.24 s on both builds (the game 0.24; the PC 1.27 before).
  Manual, "Player's car under the AI at Brianza_JR: the object's pose at the switch (the game's rule)";
  `spec_ai_physics.md` §37.1.

- **A session's end outside a race like a race's end** (23 November 2026, the user's choice): `~Session End Like A
  Race` (1 by default, 0 the game's rule): after the end of a practice, a qualifying or a warm-up, no AI car of the field
  leaves its garage any more and one in the lane on its way out comes in at the end of its out lap; the cars on the
  track finish their lap and park. Manual, "AI: the end of a session outside a race like a race's end, the port's
  choice"; `spec_stands.md` §12.7.

- **A formation before a standing start on an AIW without the grid slots' branches** (23 November 2026): the real
  game's recording 042 (Brianza_JR, `Formation Lap` 1): the field drives lap after lap at Vf and never stops on its
  slots; the formation ends only with Space (read again: no maximum delay, `sub_48B200`, `sub_484270`, `sub_488900`).
  The user's choice, `~AI Parks On Its Grid Slot` (1 by default, 0 the game's rule): a slot without its branch is
  aimed at as if the AIW had it (its point the slot itself, hung from the main loop's point before it), every AI car
  parks on its slot and the lights come once the field is lined up. Manual, "Formation before a standing start on an
  AIW without the slots' branches: the real game and the port's choice"; `spec_formation.md` §9.7.

- **The Hammer at Brianza_JR: its corner speeds and its launch out of its garage** (23 November 2026): compared with the
  real game's recordings 037 (the Hammer) and 039 (the BMW). The physics, not the AI's decision: (1) the AI's anti-roll
  bars are the setup's bar values by the player's law, with no division by the track (`sub_5A1630`, `sub_5AA2F0`,
  `sub_5AA350`): the port's bars by diameter were 2.2 times too soft; (2) the AI tyre's curve takes its initial slope
  from the wheel's three slip curves, at most 3 (`sub_5A0870`, `sub_592B30`): 3 for the BMW F1 2007's tyres, 1.99 to
  2.01 for the "Default" curves of the Hammer, the stock cars and the rTrainer, whose AI tyres are up to 1.5 times
  softer at small slips than the port had them. The launch from neutral: the player's car's object has its launch speed
  and clutch rate (drawn for the player's vehicle at the session's load), the free engine turns on its torque x the
  clutch fraction (0 during the change into first: the engine stays at its idle for the 0.4 s of UpshiftDelay +
  UpshiftClutchTime / 2), the driven wheels carry the engine's inertia in the launch, and a waiting car's pedals go
  through the output smoothing (the brake 0.5 then 0.17 at the green). The Hammer's lap 71.34 s against 71.35 (70.54
  before), its corners T2 86.9, T3 76.4, T4 100.9 km/h against 86.9, 76.4, 101.0, its speed 1 and 2 s after it moves
  3.37 and 7.41 m/s against 3.31 and 7.36; the BMW unchanged on the track. Manual, "Player's car under the AI compared
  with the real game at Brianza_JR: the AI's anti-roll bars, the AI tyre's curve and the launch from neutral (the game's
  rule)"; `spec_ai_physics.md` §36.

- **Restart Race, the spotter's phrase and the Escape menu's sounds** (23 November 2026): three faults of the user's race
  at Brianza_JR, read in the exe (copy `p2_crew`). A restarted race places each car in its garage and leaves the game's
  crew as it was (`sub_463DD0`, `sub_461680`, `sub_480D90`, `sub_55E180`): the port's animated crews now end their stop
  at each session's start and are called again at each change to the stop's state 1 or 2 (no more "A MAN MOVED WITH THE
  CAR", no wheel left off after a stop); the stream's stop empties the spotter's files and leaving the track its queue
  (`sub_5485C0`, `sub_54FE10`): no phrase finished at the next race; the Escape menu pauses the session and every sound,
  Cancel resumes them, the other choices stop them (`sub_4BD440`, `sub_548890`, `sub_548900`, `sub_548820`). Manual,
  "Restart Race, the spotter's phrase and the Escape menu's sounds (the game's rule)"; `spec_stands.md` §16,
  `spec_son.md` §10.5 and §18.

- **The AI's stall without a stub: the port's choice** (23 November 2026): the game drives past such a stall and sets
  the car on PitPos (c2303ac), in a race as in a practice (read again: no session test in the approach); at the user's
  request the port's earlier approach (the car turns into its box and stops on it) is kept as `~AI Turns Into Its
  Stall`, 1 by default, 0 the game's rule. Manual, "Player's car under the AI compared with the real game at
  Brianza_JR…", its "A race and the port's choice"; `spec_garage.md` §10.3, §10.6.

- **Team colours from each car's livery** (23 November 2026, a port feature): each car's crew wears the two or three
  most present colours of its livery's body map on one fixed motif (the body and legs, the sleeves, the waist and cuffs;
  the helmet's shell and a stripe), the shading of the neutral maps kept, the visor, the skin, the gloves and the shoes
  untouched (`~Pit Crew Team Colours`, `crew.ini` `TeamSuit=`, `TeamHelmet=`). Manual, "Team colours from the car's
  livery: one motif".

- **The pit crew and the lane worker at the monitor and in a replay** (23 November 2026): read in the exe (copy
  `p2_crew`). They are instances of the scene that the pit object alone shows or hides; the monitor's picture draws the
  scene's `MAINVIEW` with them (`sub_4C8510`); nothing runs the pit object of a replayed car and the replay applies the
  crew's event to a remote car only (`sub_5A7520`, `sub_491C60`). The port now draws them whenever they are shown, at
  the monitor too, and in an instant replay as they stood when it began; never in a file played back. The animated crew
  follows the same rule (frozen in an instant replay: `crew_hold`), the AI cars' crews too. A real-game look is asked
  in the manual as a confirmation. Manual, "The pit crew and the lane worker at the monitor and in a replay, and the
  car's livery on them (the game's rule)"; `spec_stands.md` §15.

- **The team colours on the animated crew** (23 November 2026): the game's own rule first: its crew and lane worker
  are loaded inside the player's car's load, so a generic material of theirs (`wcpitbody`, `wcpithelmet`,
  `wclollipop`, `wcrefueler`...) wears that car's livery map of its slot (`sub_47FF90`, `sub_589120`, `sub_58B0A0`);
  the port gave them their own maps (no installed crew has such a material: no visible change). Ported
  (`Batch.livery`, `crew_liveries`, `spin_player_slot_tex`). A crew set's `crew.ini` can now name which of its
  materials wears which slot (`[Set] Livery=<slot>,<materials>`, a port feature; the pack's sets name none, so nothing
  changes by default). Manual, "The pit crew and the lane worker at the monitor and in a replay, and the car's livery
  on them (the game's rule)" and "The crew in every view, and the team colours"; `spec_modeles_voiture.md` §6.7.

- **Brianza_JR: the stall without a stub, the service's start, the wp_wpse point, the lane's hold** (23 November
  2026): compared with the real game's recordings 035, 037 and 039 (the player's car handed to the AI at Brianza_JR,
  the BMW and the Hammer). A stall waypoint without a link (no stall stub: all of Brianza_JR's pits) gives no dive and
  no planned stop: the car drives past its stall on the lane's line, brakes once its waypoint is 10 m past (0.5 above
  20 m/s, then 1) and is set on PitPos in neutral at rest (the BMW 15 m past, the Hammer 44 m, as the game's to 0.4 m;
  before, in the box); the walk's curvature 0.8 at the stall stub's link; the tyres and the repair at the service's
  start for every AI car (the player's car no longer stays on its worn tyres in its garage; closes "The AI's tyres and
  repair at the start of its service"); the `wp_wpse` point a limit for the walk's later points only (the brake let go
  as the nose passes it: 23.2 against the game's 23.1 m/s, before 22.6); the expected speed held to the lane-limited B
  (the lane held at 22.04 and 22.06 m/s, the game's 22.04 and 22.07; before 22.18 and 22.12). The fuel per lap is the
  game's rule (the same constant to four figures; a lap's figure moves by up to 8 % with the one-second sampling's
  phase). Manual, "Player's car under the AI compared with the real game at Brianza_JR: the stall without a stub, the
  service's start, the wp_wpse point and the lane's hold (the game's rule)"; `spec_garage.md` §10, `spec_speed.md`
  §3.3 g, `spec_stands.md` §11.3.

- **Montreal: the AI's table reads on the game's segment, the lateral tables' side** (23 November 2026): every read of
  the AI's tables by the load and of the speed table by the curvature takes the segment that holds the value (the
  game's conversion `sub_433340` rounds to the nearest; the port truncated s - 0.5, `spec_hdvkeys.md` corrected), and
  the corner speed reads table C for a right-hand corner (the left wheels loaded) and B for a left-hand one, as the game
  (the port had them the other way round: no difference on the BMW, whose two tables are equal). Turns 8-9 over all
  laps 145.5 / 145.7 km/h against the game's 146.6 (147.9 / 146.1 before), the slide out of 8-9 the game's within 0.2
  degree; 3-4, the late laps of 8-9 and the 2nd-gear pedal stay open above. Manual, "Player's car under the AI
  compared with the real game: the tables' read segment and the lateral tables' side (the game's rule)";
  `spec_ai_physics.md` §35.

- **Pack: the opportunity's cancellation and the candidate test by the downforce** (23 November 2026): both ported
  with what they read, the game's five neighbour slots (`sub_422720`: the running order's ring, the walk one car behind
  and one ahead, the cars at their garage taking a slot, each slot keeping its last measure), and the rest of the
  decision read again in full and made the game's: the candidate's F is the maximum power over mass (+14332), not the
  C_L' (`spec_peloton2.md` §6.3 corrected); the player's car is the player's under the AI too (`spec_controle_ia.md`
  §4.6 corrected); the other's own box, y across my heading, the share of the free half road (`sub_422D90`) and the
  overtaking's abandon under 0.6, the side by side's band and road tests, the restraint by the walk's braking in
  sight, the walk's corner indicator for the × 0.4 and the mistakes' shove (the port's stand-in had the opposite sign);
  then each piece measured alone and the others without it: the restraint's trigger raises Montreal's first-lap
  contacts and the abandon lowers them, both read again in full (no rule of the start disables them), the advantage
  memory's fade made the game's (every session, every AI car but the player's), the placements' reset of the opponent
  records, ρ a step behind. A first-lap rise of 2.0 ± 1.0 contacts a race remains (72 races; the braking zones, half
  of it the player's car's): the game's rule. Manual, "AI: the neighbour slots, the overtaking candidate and the
  opportunity's cancellation"; `spec_peloton2.md` §7, `spec_peloton.md` 4.1 and 4.9.

- **Montreal: the AI's tables and its body's CG as the game's; turns 8-9 and the 2nd-gear braking** (22 November 2026):
  the tables' CG height (the object's +0x3CC0: 40 % of the tank, the PM file's unsprung bodies, 0.75 of the ride
  heights), the dry weight shares, the roll transfer over the mean track, the two lateral tables B and C, the curvature
  table's last try (`sub_598D90`, `sub_5A1630`, `sub_593A30`), and the AI object's CG (the setup's CGRight and CGRear,
  the height of 40 % of the tank) are ported; the reverse to get unstuck ends at its 4 s deadline (`sub_429800`). Turns
  8-9's early laps within 0.5 km/h of the game's (were 1.5 to 2 km/h fast), the 2nd-gear braking 56 % -> 53 / 54 %
  (game 49 %), the exits' slides closer. Manual, "Player's car under the AI compared with the real game: the tables'
  CG height, the object's CG, the two lateral tables, the reverse's deadline (the game's rule)"; `spec_hdvkeys.md`
  (AITableParams), `spec_ia_suspension.md` §2, `spec_erreurs.md` §3.5.
- **The remaining widget families' captions** (22 November 2026): the sliders (caption right-justified at pair 5,
  else left at pair 2; value centred between pairs 3 and 4; the thumb on a whole unit of the track, the value put on
  its pixel at the page's first frame, each class's range and text), the text boxes (`Caption2` exactly "c" or "r"),
  the widgets' own `Offset` keys over their set's pairs (the garage's basic sliders), and the select boxes' lines (the
  chosen one in Font2, the one under the pointer in Font3, no colour for an owned or locked car: the real game's
  orange #12). Manual, "The sliders, the text boxes, the widgets' own Offset keys and the select boxes' lines (the
  game's rule)"; `spec_pages_osc.md` §1.4, §1.5. The garage's BASIC page against the real game stays open (Menus).
- **Montreal: the rollovers at the last chicane; the AI's aerodynamic damage** (22 November 2026): the real game's car
  rolls over there too (recording 024, laps 1 and 3: the left front on the first kerb at s 3,939 to 3,941, a slow roll
  onto the side at 135 km/h, back on its wheels about 70 m on), and the port's rolls have the same form; their rate (11
  to 15 % of the laps against 2 of 26) is not a difference two recordings can establish. What differed was what follows:
  the game's car laps on at the same speed, the port's lost 2.5 to 5 km/h for good, because the port gave the AI's
  physics the player's model's damage. The game's rule (`sub_59B4F0`, `sub_59B670`, `sub_59B3C0`, `sub_593820`,
  `sub_5A1630`) is ported: the object's drag (tables and backward drag only) and downforce (past + 0.15, or a wing lost:
  the body's and the diffuser's). Manual, "Player's car under the AI compared with the real game: the AI's aerodynamic
  damage, the rollovers at the last chicane"; `spec_degats_ia.md` §1.

- **AI outings of one lap: the mechanical state 1 seconds after the garage exit** (22 November 2026): the cars lost their
  front wing against the pit wall at the turn out of their garage (57 in a practice of 60 min with 12 AIs), because the
  port's launch raised the engine to its launch speed out of the garage; the game's launch never raises the engine
  (`sub_598880`); the 20 November side force on the floor's axes (57e7e0f, the game's rule) had made the too fast exit hit
  the wall. Manual, "AI: the launch holds the engine's speed (the game's rule)"; `spec_garage.md` §3.7.
- **What keeps the AI in the garage after a session ends** (22 November 2026): the game holds no car by the session's
  end; a car stays in its garage when its session is over (finished at a crossing, relays used); the port's hold by the
  pit exit's light is gone (manual, "AI: the end of a session outside a race holds no car in its garage (the game's
  rule)"; `spec_stands.md` §12.5). The real-game check of the cars waiting at a short session's end stays open above.
- **The player's car under the AI after its fuel stop: does it leave its garage again?** (22 November 2026): the user's
  real-game check: in practice the car goes into its garage after the stop and stays there, in a race it rejoins, as
  the port does (manual, "The player's car handed to the AI at the end of its stop: its garage, or back to the player
  (the game's rule)").
- **The gear chart of the garage's GENERAL page** (22 November 2026): a gear's point is its speed at the automatic
  upshift (`UpshiftAlgorithm`, the TBC radius of the compounds set), the axes are the attribute's first two
  `Offset_Pair`s (origin, 100 units at the upshift's revs), the scale halves past 300 units, the lines are the game's
  one-pixel 2D lines in 0xFF0000. Manual, "The gear chart of the GENERAL page against the real game";
  `spec_garage_moniteur.md` §5.7.
- **The player page (Customize, Player) against the real game** (21 November 2026): no car outline over the
  statistics (`APP_PICTURE_TEAMTHEMEMAINBACKGROUND` draws only its MainBK picture, never its attribute's); the widgets'
  captions placed by their class (buttons centred, texts by `Caption2`'s first letter over the class's, spinners right
  at pair 3: also the vehicle page's tabs and the garage's labels); the VEHICLE line shows the record's description;
  the profile's name and the statistics' track names in their own case (`SettingsFolder`); the statistics sorted by
  track then class, 14 units apart, "Circuit:" in the first column. Manual, "The player page against the real game";
  `spec_pages_osc.md` §1.4; `spec_menus_avant_piste.md` §3.4. Left open there: the navbar tabs' rule (below), the
  sliders' and text boxes' captions (done on 22 November 2026, above).
- **The vehicle page (Customize, Vehicle, Team/Car) against the real game** (21 November 2026): the menus' fonts are
  read as the game's ISI bitmap sheets (each glyph's width from its marker pixel: the port's own widths spread the texts
  of every page), the navbar's tabs in their `AttributeSet`'s font and `TabFontColor*`; the car list shows the VEH's
  Description and the price, with the game's line height (9 lines); the background video at its own size over the top
  of the page; the toggles' `Caption2` / `Caption3` through the dictionary ("Achetées", "(toutes les équipes)"), centred.
  Manual, "Fonts of the menus (ISI bitmap), the vehicle page against the real game"; `spec_pc_video.md` §9.1, §9.8.3,
  §9.15; `spec_menus_avant_piste.md` §4.3. Left open there: the colour of an owned car's line (done on 22 November
  2026, above), the tabs' tinted backgrounds, the tabs' text placement read in the exe (centred) against the capture
  (left).
- **Several devices at once: a separate shifter; no force feedback on a wheel** (21 November 2026): the shifter is the
  fourth game controller, which the game ignores (it takes the first three); the port choice `~All Game Controllers`
  (PC 1, Vita 0) gives JOY4 onwards their slots, bound with the port's pair (2, 1000·n + c), which the game reads as
  unbound. The force feedback had two causes in the port: the settings stopped reading a controller file at the zero
  bytes of its first line (a preset of the game's first series), so `FFB Effects Level` read 0 at every start; and the
  platform took the wheel's actuator from the device's own offsets (X listed at slider 1's), so Steer Left had no
  actuator. Manual, "Commands: a fourth controller (a separate shifter), the wheel's actuators and the force feedback
  that was never read"; `spec_pc_entrees.md` §17; `PORTING_PC.md` §33. To be confirmed by the user in the PC test
  build (gears on the shifter, the forces felt).
- **The player's car under the AI at its stop: the crew, the stop's information and the fuel; the fuel during a pit
  stop** (22 November 2026): the pit object is the car's whoever drives it (`sub_563750`, `sub_482890`, `sub_562F90`,
  `sub_563220`): the crew from the AI's request, on the car at the service, "Pit Timer" with the description, the fuel's
  flow at `FuelTime[0]` L/s for every car and in every session (the player's practice stop included); the lane worker of
  the getting in hidden at the first exit from the lane and at a race's placement on the grid. In a race the car
  rejoins the track after the stop. Manual, "The player's car under the AI at its stop: the crew, the stop's
  information and the fuel's flow (the game's rule)"; `spec_stands.md` §14, `spec_controle_ia.md` §18. To be
  confirmed by the user in the PC test build.
- **Skid marks and smoke on a tiny step of the track's model** (21 November 2026): an AI wheel whose load goes
  below 0 for one pass (the damper over a drop of the road of about a centimetre: Brianza_JR, 11.5 m after the start
  line) is off the ground for the effects in the game, because its tyre clears Fmax, g and the sliding speed
  (`sub_592B30`) and the effects need Fmax > 0 (`sub_59B9E0`). The port kept the last loaded pass's Fmax and read g = 0
  in contact, which gave a full skid and a puff of smoke. Brianza_JR, 9 AI cars and the player's under the AI: 880
  hard-skid episodes before, 19 after, all of them the standing start's wheelspin. Manual, "Special effects: backfires, skid
  marks, smoke, dust, sparks, wall marks, rubber" (paragraph "An AI wheel unloaded for one pass"); `spec_effets.md`
  §3.2, `spec_ia_pneus.md` §3.5. To be confirmed by the user in the PC test build.
- **The player's car handed to the AI drives into its garage after its fuel stop** (21 November 2026): the real game
  does the same outside a race (recording 032: served, then in its garage at once); the end of a stop is decided by the
  session type, the car's scoring status and the relays left (`sub_427AC0`, `sub_4292C0` event 6, `sub_42C020`), and
  the player's car has no relay plan. Fixed on the way: after a race's flag the player's car under the AI was served
  and went back on the track lap after lap; it now goes to its garage and is the player's again, as in the game.
  Manual, "The player's car handed to the AI at the end of its stop: its garage, or back to the player (the game's
  rule)"; `spec_controle_ia.md` §17, `spec_stands.md` §13.
- **The AI's steering wheel oscillating on straights** (21 November 2026): the heading of the steering law is the
  game's (-sin yaw, sin pitch, -cos yaw); Jacksonville500 straights 0.00338 -> 0.00036 per tick (the real game 0.00054),
  4.25 -> 0.75 Hz (the game 0.75 Hz). Manual, "AI: the steering's heading on straights and the throttle behind the
  safety car against the real game"; checked by the user.
- **The throttle behind the safety car** (21 November 2026): the game's hold near the hold throttle within 5 m/s of
  ceiling A while the safety car is out (same section).
- **The human player's car at the game's point; a car handed to the AI along the pit lane wall; Brianza_JR's AI cars
  out of their garage against the real game** (21 November 2026): manual, "The human player's car at its place, every
  car's lap distance at its place; a car handed to the AI along a wall; the rF3's way out of the garage against the
  real game"; `spec_controle_ia.md` §16; the user saw the real game's AI cars touch the wall out of their garage too.
- **The pit line when the track has several driving lines, the safety car in the pit lane, the state 6 past XPITOUT**
  (21 November 2026): manual, "AI: the pit lane's driving lines, the safety car in the lane and the state 6 past
  XPITOUT (the game's rule)"; `spec_garage.md` §9; checked against the real game's recording 032 (line 7 at
  Jacksonville500).
- **Texture transparency of every image format, and the opaque black of a keyed picture** (22 November 2026): manual,
  "Texture transparency of every image format (the game's rule)"; `spec_materiaux_textures.md` §9; the BMW 2007's
  paddles and rF3's turning wheels and LEDs checked by the user. Left: the dials' source maps (render-target stages,
  flag 0x2) stay without keys until their target's format (`sub_6036E0`) is read.
- **PS Vita: the braking walk-ahead reused again, the engine sound, the showroom shadow** (20 November 2026): manual,
  "Console run of 18 November 2026: the regressions"; the user's console run of 20 November 2026 (sound and shadow
  right, faster).
- **Montreal: the PC's AI passes, and the AI tyre's vertical rate** (21 November 2026): the PC took N + 1 passes a
  tick since the AI went to 53 bits (the tick's count rounded to a float first, `sub_5A1290`); the AI tyre's rate at the
  hot pressure (`sub_583D50`). The real game's recording 024: the full-throttle acceleration (0.518 against 0.519 in
  7th), the revs per speed and the top speed (300.0 km/h) are now the game's, the last chicane's time within 0.06 s.
  Manual, "Player's car under the AI compared with the real game: N passes a tick on the PC, the AI tyre's vertical
  rate at the hot pressure"; `spec_ai_physics.md` §34. The Montreal items above are what is left.
- **The translation to English** (20 to 22 November 2026): the manual (`docs/PORTING.md`), the PC manual
  (`docs/PORTING_PC.md`), the 77 specifications, the French log lines and messages; the errors of substance found on the
  way were corrected on 22 November 2026 (`docs/translation/content_errors.md`, closed). Tools: `tools/doc_refs.py`,
  `tools/translation_check.py`, `docs/translation/`.
