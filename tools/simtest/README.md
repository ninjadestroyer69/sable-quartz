# Physics harness (`tools/simtest`)

A host program that runs the port's physics (`physics.c`, `mbody.c`, `weather.c` and what they need) without the rest
of the game: the player's car on a flat plane with an optional wall, the AI's physics, tyres, collisions, the
transmission, the aids. Each mode prints its measures; `refs.sh` writes the outputs of 32 modes, and comparing them
before and after a change shows what the change does to the simulation.

The harness reads cars from **your rFactor 1 installation** (read only): set `RFACTOR_ROOT` to the folder that holds
`GameData`, with `/` separators (for example `C:/Games/rFactor`). Nothing of the game is in this folder, and no output
or binary is kept in the repository.

## Build

Needs zig cc (`pip install ziglang==0.16.0`) and bash (Git Bash on Windows).

```
tools/simtest/build.sh game build/sim.exe
```

The command is fixed: `-O1 -Wall -ffp-contract=off -DPHYS_HARNESS` (no FMA, so the PC computes as the console's VFPv3),
`sim.c` with `physics.c`, `mbody.c`, `weather.c`, `garage.c`, `common.c`, `vehrefs.c` and `simmath.c`. Extra flags are
passed after the output name. Build outside the repository's tracked folders (`build/`, or here: the
outputs are ignored).

This builds the Vita's precision (float). The PC's build gives the common code `RFV_DEFINITIONS_PC` of
`cmake/sources.cmake`: `MB_DOUBLE` (the multibody in double, as the game: `PORT_MULTIBODY_FLOAT`) and `PHYS_DOUBLE` (the
rest of the player's car and the free objects: `PORT_PLAYER_FLOAT`, `simreal.h`); its harness is

```
tools/simtest/build.sh game build/sim_pc.exe -DMB_DOUBLE -DPHYS_DOUBLE
```

and has its own baseline: a change of the simulation is checked with both (14 of the 32 outputs differ between the two,
by rounding).

## Run one mode

```
RFACTOR_ROOT=C:/Games/rFactor build/sim.exe wall
```

`wall` drives the Hammer (stock car, `GameData/Vehicles/Hammer`) into a wall at about 150 km/h and prints, last:
`highest origin after the hit ... m, N impacts, engine dead N, final x ... (wall ...)`. On a stock rFactor 1.255
installation, `main` at the time of writing prints
`highest origin after the hit 0.187 m, 8 impacts, engine dead 0, final x -222.82 (wall -252.9)`, and with the PC's
definitions `highest origin after the hit 0.187 m, 8 impacts, engine dead 0, final x -222.87 (wall -253.0)`.

Other modes take a VEH file: `tyre <veh>`, `mbrest <veh>`, `aicap [veh]`, `collide <veh> [incidence]`, `trans <veh>`,
`aero <veh>`, `aids <veh> ...`, `inv [vehicles dir]` (every VEH of a folder). `ffb <veh> <scenario> <csv>` writes the port's force
feedback at every step of a scenario (`straight`, `corner`, `brake`, `park`, `kerb`, `wall`, `rain`) against the game's
force and a RealFeel-like one; `tools/ffb_plot.py <csv> <png>` draws it (manual, "Force feedback: the port's model").
`ffbloop <veh> <km/h> <csv>` closes the loop with a wheel on the desk (its inertia, frictions, dead zone, peak torque,
rotation, filter and delays: `orf_ffbcal.h`'s profiles, a gear wheel to a 25 N m direct drive; the game's input thread,
frames and force feedback thread) and lets it go turned at that speed: the wheel's largest swing over the last second
and its frequency, its buzz (manual, "Force feedback: the wheel let go, the loop closed at the device"); `CAL=1`
calibrates it first. `ffbcal [profile]` runs the launcher's calibration on each wheel on the desk and prints what it
found against the model (PC manual, "The wheel's calibration"). With `STEER=1` (`CROT` the car's rotation) the car
is driven at its rotation inside the wheel's, the axis scaled and the soft stop there; `SCEN=push` or `slam` drives the
wheel into that stop and says how far past it went and how it came back; `PS=1` adds the power steering (manual, "The
steering wheel's rotation and the power steering of each car"). The `ffb` mode's `drift` scenario breaks the rear loose
and counter-steers; its last column is the torque with a power steering (`PSA`, `PSV`), drawn by `tools/ffb_plot.py`. The comment above each mode in `sim.c` says what it measures and which environment variables
it reads.

The physics reads the port's choices of `game/port.h` that change the simulation (`~Hub Damage`): the harness links
`port.c` and runs the PC's column; `HUB=0` sets `~Hub Damage` to the game's rule, `SLICK=0`
`~Slicks In The Wet` (the `aqua` mode's shallow water shows it), `HUBLOG=1` prints each wheel's bend
and hub after `collide`.

## Your reference baseline

Outputs depend on your installation (its cars, their versions) and name files under `RFACTOR_ROOT`: compare only
outputs made on the same machine with the same `RFACTOR_ROOT`. Make your baseline from `main`, then compare your branch:

```
git switch main
tools/simtest/build.sh game build/sim_main.exe
RFACTOR_ROOT=C:/Games/rFactor tools/simtest/refs.sh build/sim_main.exe build/refs_main

git switch my-branch
tools/simtest/build.sh game build/sim.exe
RFACTOR_ROOT=C:/Games/rFactor tools/simtest/cmprefs.sh build/sim.exe build/refs_new build/refs_main
```

`cmprefs.sh` prints `DIFFERENT: <mode>.txt` for each output that changed and `N identical, M different`; it exits with
1 when one differs. A pull request reports this line, and explains every difference (which modes, why the change moves
them).

`refs.sh` uses five cars. Two are stock (Hammer, rTrainer); three come from mods (`NationalStockCar` 2006,
`AE86_N2`, `FBMW07`). A mode whose car is missing writes `skipped: <file> not found`, so the 32 files are always
written; give other cars with `HAM`, `NSC`, `AE`, `FB` and `RT` (paths to VEH files) if you wish, and keep the same
choice for the baseline and the branch.

The timing lines (`mbtime_*`, `weather`) are taken out of the outputs by `refs.sh`, so that two runs of the same build
give the same files.
