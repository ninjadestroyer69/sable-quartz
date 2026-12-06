# A car's steering wheel rotation and power steering in Open-rFactor: a guide for modders

rFactor 1 turns the steering wheel drawn in the cockpit by the same rotation for every car: the controller file's
`Steering Wheel Range` (270° by default), which the player sets to his wheel's rotation. Open-rFactor can give each car
its own rotation, lock to lock, as the real car's steering wheel turns, and a power steering (port choice
`~Steering Per Car`, on by default on the PC). The cars of rFactor 1 itself get the values of the real cars they stand
for from the port's steering pack (`packs/steering/`, its README for each car and its sources). With a car's own
rotation smaller than the player's wheel, the port:

- scales the steering's axis so that the car's full lock (its HDV's `SteerLockSetting`) is reached at the car's
  rotation, and stops the player's wheel there with its force feedback (a soft stop);
- turns the steering wheel drawn in the cockpit by exactly the angle of the player's wheel;
- gives the car's steering torque through that rotation (a car driven through a shorter rotation is heavier at the rim,
  as a quicker rack is).

The simulation reads the same steering command as ever: only the player's hands turn the wheel differently.

**The port never modifies a mod.** It reads your files as the game reads them. A rotation should come from you: you know
the real car. This guide says what the port reads; the manual's section "The steering wheel's rotation and the power
steering of each car" (`docs/PORTING.md`) gives the whole rule.

## Where the port looks, in order

For each value (the rotation, the power steering) the first one found wins:

1. **The player's own setting**, from the launcher's "Steering per car" page, in a file of the port's own folder
   (`Steering\<the HDV's path under GameData\Vehicles, its separators as underscores>.ini`, beside `rfpc.exe`; in a copy
   made by Open-rFactor's installer, `<copy>\rfpc\Steering`). A player's choice always comes first.
2. **Your file, beside the car**: `<HDV name>.steering.ini` in the HDV's folder (for that HDV), else `steering.ini` in
   the HDV's folder or in the nearest parent folder up to `GameData\Vehicles` (one file for a whole mod). Inside a mod
   archive of the `Mods` folder too: the port reads it where it reads the HDV.
3. **The port's steering pack**, only for a car of rFactor 1 itself: its HDV a file of the game's own folder
   (`GameData\Vehicles`), never a mod archive's at the same path. Your mod's cars never get it, unless your mod uses one
   of the game's HDVs as it is.
4. **The HDV's own words**: a comment on the `[CONTROLS]` section's `SteerLockSetting` or `SteerLockRange` line naming a
   steering wheel's rotation and the lock it gives, as some mods already write them, for example
   `SteerLockSetting=50 // recommend a 900+ degree wheel, 33 deg lock.` or
   `SteerLockRange=(8.0, 0.5, 62) // allowed up to 38.5 degrees, if your wheel has ~1048 degrees of rotation.` The port
   takes the ratio they give (900° for 33° of lock) at the HDV's own lock. A file of yours is clearer.
5. **The game's rule**: the player's `Steering Wheel Range`.

There is no power steering unless the player, your file or the steering pack (the game's cars) gives one: no rFactor 1
file describes one.

## The file

An INI file, one section, its keys in any order; `;` or `//` start a comment. Every key may be left out.

```ini
[Steering]
Rotation=540            ; the steering wheel's rotation, degrees lock to lock (90 to 3600)
PowerSteering=1         ; 1 a power steering, 0 none
PowerSteeringAssist=0.6 ; the share of the effort the assistance takes at the car's highest steering force (0 to 0.9)
PowerSteeringSpeed=0    ; km/h at which that share halves (0: the same at every speed)
```

- **Rotation** is the real car's, lock to lock, at the HDV's default lock (`SteerLockSetting`). A Formula car turns about
  a full turn (360°) or less, a GT about one and a half (540°), a road car two and a half to three turns (900 to
  1080°). If the player changes the steering lock in the garage, the rotation stays: in rFactor 1 the lock setting is
  the steering's ratio.
- **PowerSteering**: the assistance follows the effort the driver gives, as a torsion bar valve or an electric
  assistance does: none around the centre, more as the effort grows (the driver holds T where T + k T³ equals the car's
  torque, k such that at the car's reference torque he holds (1 − assist) of it). So the steering is light when
  parking and in long fast corners, and the force the tyres give back when the front lets go, or when the rear steps
  out and the wheel pulls into the counter-steer, still reaches the hands: those changes go through the centre of the
  curve, where there is no assistance.
- **The engine drives the assistance**, as a hydraulic pump does: none while the engine is stopped (before it starts,
  stalled or switched off), the whole of it from the idle up, fading with the engine's speed below its idle.
- **PowerSteeringSpeed**: a speed-sensitive assistance (most road cars since the 1990s) gives less as the car goes
  faster; 0 for one that does not.
- **Choosing the share**: the reference is the torque the port computes for your car at the rotation you give (the log's
  `ffb: the port's model: reference` line, with the test word `ffblog`); with an effort E your car's driver holds at the
  limit, `PowerSteeringAssist` is 1 - E / reference (0 when the car is already that light), as the steering pack
  computes it.

The launcher writes the player's files with three more keys (`HDV=`, the car it is for; `Vehicle=` and `Name=`, for the
reader) and where each value came from (`RotationSource=`, `PowerSteeringSource=`); the port ignores them in your file.

## What the player sees

The launcher's "Steering per car" page lists every car with the rotation it is driven with and where it comes from
("From the car's steering file: ...", "Based on the real car: ..." for the game's cars), and lets the player change it or
put it back to yours. The log of a session
(`log.txt`) says it for the player's car: `steering: <HDV>: the car's rotation ... (the modder's file)`.
