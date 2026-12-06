/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

/* The steering of one car, a port's file (docs/MODDING_STEERING.md; PORTING "The steering wheel's rotation and the
   power steering of each car"): the steering wheel's rotation lock to lock and the power steering. A car is one HDV
   (every VEH, livery and team, that drives it). The same format in four places, the first found wins for each value:
   - the player's, written by the launcher: <the port's folder>/Steering/<the HDV's path under VehiclesDir, '\' and
     '/' as '_', .ini> (HDV= names the HDV it is for: another HDV's file is not read);
   - the modder's, beside the car: <HDV name>.steering.ini in the HDV's folder, else steering.ini in that folder or
     the nearest parent up to VehiclesDir (one for a whole mod);
   - the pack of the game's cars (packs/steering), beside rfpc.exe in STEER_PACK_DIR: <the HDV's path under the game's
     GameData/Vehicles>, its extension .steering.ini (steer_pack_name): the values of the real car it stands for, only
     for a car of the game itself (its HDV a file of the game's folder, never a mod archive's);
   - the HDV's own words: its [CONTROLS]'s SteerLockSetting or SteerLockRange comment naming a steering wheel's
     rotation and the lock it gives (steer_hdv_rotation);
   else the game's: the player's Steering Wheel Range. Pure text functions: no file is opened here (the game and the
   launcher read and write). */

#define STEER_SRC_NONE 0
#define STEER_SRC_PLAYER 1 /* the player's, set in the launcher */
#define STEER_SRC_MODDER 2 /* a modder's file beside the car */
#define STEER_SRC_HDV 3    /* the HDV's comment */
#define STEER_SRC_GAME 4   /* the player's Steering Wheel Range (the game's rule) */
#define STEER_SRC_PACK 5   /* the pack of the game's cars: the real car this one stands for */

/* The pack's folder beside rfpc.exe (another name than the player's Steering folder, Windows ignoring the case). */
#define STEER_PACK_DIR "steeringpack"
/* The game's folder of its cars, under the game's root: what the pack's paths start from. */
#define STEER_PACK_VEHICLES "GameData/Vehicles"

/* How far the pack's value is documented (its RotationConfidence and PowerSteeringConfidence). */
#define STEER_CONF_NONE 0
#define STEER_CONF_CAR 1      /* "car": documented for that real car */
#define STEER_CONF_CLOSE 2    /* "close": for a very close one */
#define STEER_CONF_CATEGORY 3 /* "category": deduced from its category */

#define STEER_ROT_MIN 90.0f
#define STEER_ROT_MAX 3600.0f
/* The power steering's defaults when a file turns it on without them. */
#define STEER_PS_ASSIST_DEF 0.6f
#define STEER_PS_ASSIST_MAX 0.9f

typedef struct SteerFile {
    float rotation;      /* degrees, lock to lock; 0 not given */
    int ps;              /* the power steering: 1 yes, 0 no, -1 not given */
    float ps_assist;     /* the share of the effort it takes at the car's reference torque, 0..0.9; < 0 not given */
    float ps_speed;      /* km/h at which that share halves; 0 not asservied to the speed; < 0 not given */
    int rot_src, ps_src; /* STEER_SRC_*: what the launcher wrote (the player's file) */
    char hdv[260];       /* the HDV under VehiclesDir it is for (the player's file) */
    char vehicle[260];   /* one of its VEH (the player's file: for the reader) */
    char name[160];      /* its name (Description, or the HDV's) */
    char date[40];
    /* the pack's files */
    char equivalent[120];  /* the real car (Equivalent=; "" none identified with confidence) */
    char category[24];     /* its kind (Category=: f1, f3, formula-school, stock, road, gt, prototype, spec, coupe,
                              rally, cup) */
    int rot_conf, ps_conf; /* STEER_CONF_* */
} SteerFile;

/* The file's text (an INI: [Steering] and its keys, ';' or "//" comments) into f; what it does not give is 0/-1. */
void steer_file_parse(const char *text, SteerFile *f);
/* The text of f (CRLF lines, with a comment on each key): the bytes written (0 when cap is too small). */
size_t steer_file_text(const SteerFile *f, char *out, size_t cap);
/* The player's file name for an HDV given under VehiclesDir ("Panoz\Esperante.hdv" -> "Panoz_Esperante.ini"). */
void steer_file_name(const char *hdv_rel, char *out, size_t cap);
/* The pack's file for an HDV given under the game's GameData/Vehicles ("Panoz\Esperante.hdv" ->
   "Panoz/Esperante.steering.ini"); "" when the path has a ".." or a drive. */
void steer_pack_name(const char *hdv_rel, char *out, size_t cap);
/* The HDV's own words about the steering wheel: the comment of [CONTROLS]'s SteerLockSetting or SteerLockRange naming
   a wheel's rotation (a number of degrees followed by "wheel" or "rotation", 180 to 3600) and the lock it gives (a
   number of degrees before "lock", or after "up to"), as several mods write them ("recommend a 900+ degree wheel, 33
   deg lock", "allowed up to 38.5 degrees, if your wheel has ~1048 degrees of rotation"): the ratio they give, at the
   HDV's own lock (SteerLockSetting on SteerLockRange). 1 found: *rotation (degrees, rounded), *lock (the HDV's lock,
   degrees), what (the comment's words, quoted); 0 none. */
int steer_hdv_rotation(const char *hdv_text, float *rotation, float *lock, char *what, size_t cap);
/* The HDV's default steering lock (degrees): SteerLockRange's min + SteerLockSetting x its step (the setting held to
   the range's count); 0 when missing. */
float steer_hdv_lock(const char *hdv_text);
/* What the power steering leaves of a torque F (N m at the steering wheel): the effort T the driver holds, with
   T + k T^3 = F (a torsion bar valve's or an electric assistance's boost: none around the centre, more as the effort
   grows), k such that at the car's reference torque ref the driver holds (1 - a) ref, a the assistance's share at
   speed v (km/h): assist, halved at speed_half (0: the same at every speed). Monotonic, slope 1 at 0: what the wheels
   give that changes (the front letting go, the rear stepping out and the counter-steer) reaches the wheel. */
float steer_assist(float F, float ref, float assist, float speed_half, float v);
