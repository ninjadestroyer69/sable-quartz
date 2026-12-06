/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef RFV_SPLASH_H
#define RFV_SPLASH_H

#include <stddef.h>

/* The rain's splashes on the ground and the cars' spray (~Rain Splashes, ~Rain Splash Veil; a function of the port, not
   of the game: PORTING "Puddles, reflections, lamps in the rain and splashes (the port's own)"). Drawing only: it reads
   the weather, the track's ground, the water's map and the cars' places, writes nothing to the simulation and draws
   from its own named sequence (splash_rng), never from the game's.

   Near the eye each impact of a drop large enough to be seen is a quad of its own (the sky's program kind 5): its drop
   drawn from the rain's size distribution, its crown, its droplets and, in a puddle, its jet as the published impact
   laws give them for the ground it falls on. The impacts too small or too far to be told apart are drawn together as a
   veil over the wet ground and its glints (kind 7, a pass over the main view's depth), so that their light does not
   end where the quads do. */

/* What sky_rain_draw knows of the view and the sky (sky.c), for splash_draw. */
typedef struct SplashIn {
    const float *eye;       /* the eye in the world */
    const float *view;      /* world -> eye (GL column-major) */
    const float *ambient;   /* the scene's ambient light */
    const float *sun;       /* the scene's sun colour */
    const float *sun_dir;   /* toward the sun (world, unit) */
    const float *fog;       /* the scene's fog: start, end, density, mode */
    const float *fog_color; /* its colour */
    const float *wind;      /* the session's wind (m/s, world x and z) */
    double clock;           /* the sky's clock (s) */
    float flash;            /* the lightning's flash */
    int main_view, cabin;   /* the main view; a closed car's cockpit (sky_cabin) */
} SplashIn;

/* Drawn by sky_rain_draw after a view's blended buckets (its depth tested), before the rain's streaks: the veil, then
   the splashes and the spray. Also on a wet track without rain (the spray). */
void splash_draw(const SplashIn *in);
/* A car of the frame (sky_spray_car): id 0 the player, 1 + i the AI i; its place and turn (car space -> world,
   column-major: world = pos + x rot[0..2] + y rot[3..5] + z rot[6..8], its forward -z); with ~Spray Drops its model's
   tyres (spin.h spin_body_wheel_geom, spin_body_wheel_shape: LF RF LR RR, centre and radius, width; wheels 0 unknown)
   and its box (spin_body_car_box, car space; lo = hi none). */
typedef struct SplashCar {
    int id;
    float pos[3], rot[9];
    int wheels;
    float wheel[4][4];
    float width[4];
    float lo[3], hi[3];
} SplashCar;
/* The cars of the frame, on the sky's clock (their velocity from their places). */
void splash_car(const SplashCar *car, double clock);
/* The program's text of the sky's kinds 5 (the splashes and the spray) and 7 (the splashes' veil), CG syntax (sky.c
   sky_program_text): the bytes written. */
size_t splash_program_text(int kind, char *out, size_t cap);
/* The splashes' part of the "prof sky rain" line since the last one (its counters cleared). */
void splash_prof_part(char *out, size_t cap);
/* ~Rain Windscreen (rainfx_glass.c): the spray's parcels (~Spray Drops) about a car's glass: its place, axes (a row
   each) and velocity (world), the glass's box lo..hi (car space) widened by 1 m above and 2 m below; 8 floats each into
   out: x, z, y, the radius (m, car space); the velocity against the car (m/s, car space), the amount (0..1); at most
   cap; their count. */
int splash_spray_near(const float pos[3], const float rot[9], const float vel[3], const float lo[3], const float hi[3], float *out, int cap);

#endif
