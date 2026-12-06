/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef RFV_RAINFX_H
#define RFV_RAINFX_H

#include "gfx.h"

#include <stdint.h>

typedef struct RainGlassModel RainGlassModel;

/* The port's rain on the cars (port choices ~Rain Car Wetness, ~Rain Car Drops: docs/PORTING.md "Rain on the cars (the
   port's own, after a clean-room spec)"). Not the game's: rFactor 1.255 has no water on its cars (spec_meteo 4.2).
   Drawing only: it reads the weather, the water's map and the cars' places, writes nothing the simulation reads, never
   draws from the game's random sequences, sends nothing over the network.

   The three quantities everything else follows, taken from the port's weather once a frame (rainfx_frame):
   - I, the rain's intensity on the effect's scale (0.1 rain, 0.2 heavy rain, 0.5 a storm, 1 a hurricane): 0.05 times
     the square root of the rain's rate in mm/h (water.h water_rain_mmh of the game's rain h: 50 h^2.381), so that
     4 mm/h is 0.1, 16 mm/h 0.2 and 100 mm/h 0.5; the game's heaviest rain (h = 1, 50 mm/h) gives 0.35.
   - W, the wetness of the track and of what stands on it (the same scale): I while it rains, else what is left of the
     game's own wetness off the dry line (w_off) taken as the old scale's 0.2 for a soaked track (W = max(I, 0.2 w_off)).
   - E, the standing water (0..1): with ~Standing Water's map the ponds' water over what they hold (water_fill), else
     I^0.1 followed with the slow lag (a factor 0.9999 a sixtieth of a second: minutes to rise and to fall).
   And from them: the dryness D = 1 - sat(max(3 I, 100 W)) (1 dry, 0 once W reaches 1 % or I 33 %), the soft start
   q = sat(80 I) I^0.15, the drops' fall 10 + 15 I m/s, the rings' strength sat(200 (I - 0.005)).
   The wipers' switch (~Rain Wipers, the spec's 10.5, for every car): on once I or W passes 0.003, off once both are
   under 0.002; their cycle the regulation's speeds (the United States' FMVSS 104: the fast at least 45 cycles a minute,
   the slow at least 20 and 15 under it): 50 a minute (1.2 s) from the effect's rain (I 0.1), 30 a minute (2 s) under
   it. */

typedef struct RainFxNow {
    float I, W, E;   /* intensity, wetness, standing water */
    float D, q;      /* dryness, soft start */
    float fall;      /* the drops' fall (m/s) */
    float rings;     /* the rings' strength in the water */
    int wipe;        /* the wipers on (~Rain Wipers) */
    float wipe_period; /* their cycle (s) */
    float dt;        /* the frame's step on the sky's clock (s, 0..0.25) */
    double clock;    /* the sky's clock of the frame (sky.h sky_scene_clock) */
} RainFxNow;

/* Once a frame, before the views (race.c): the weather of the frame read, the quantities moved on. clock: the sky's
   clock (a replay's own time while one plays). */
void rainfx_frame(double clock);
/* The frame's quantities (all 0 before the first frame). */
const RainFxNow *rainfx_now(void);
/* The wiper tool's studio (wipertool.c: no track, no weather): rain h (the weather's scale, 0..1; < 0 the weather's
   again) in place of the weather's, the track dry, no ponds. */
void rainfx_studio(float h);

/* ---- each vertex's exposure to the rain and its heat (rainfx_expo.c), made once per car model and kept on disk ----
   For 256 directions of the upper half of the sky (equal solid angles: its cosine to the up axis uniform; the upper
   half only, the port's choice of the spec's open point: the maps hold the car alone, without the ground, so that from
   below every vertex would see the open), the car's occluding parts (its nearest level of detail, not its blended
   glass) are laid in a 2048 x 2048 depth map seen along the direction, framed on the car's sphere; each vertex, 2 cm out
   along its normal, counts the directions it sees. Exposure = sat(count / (256 x 0.28)) on 0..127; a part none of whose
   vertices passes 10/127 gets none (the inside of a cockpit stays dry). The heat: the ellipsoids given (the wheels:
   0.3 x 0.5 x 0.5 m, intensity 0.5; the exhausts), each sat(k 0.2 (1 - d)^2), combined as a screen, on 0..255. On
   the processor, the directions over the cores (jobs.h), at the model's load; the result in the cache folder
   (rainexp/<key>.bin, the key a hash of the geometry and the settings). */
typedef struct RainExpoPart {
    const float *verts;   /* x y z nx ny nz u v per vertex, car space; 0: a part without vertices (none of its own) */
    int vcount;
    const uint16_t *idx;  /* its triangles */
    int icount;
    int occluder;         /* it hides the sky from the others (opaque, nearest level of detail) */
    int glass;            /* blended (glass), nearest level of detail: it hides the sky from the inside's parts only */
    int inside;           /* drawn in the cockpit's view (its model, the steering wheel): the glass shelters it too */
    int wheel;            /* a wheel's (its tyre, its rim): no drips born on it (rainfx_drips_model) */
} RainExpoPart;
typedef struct RainExpoIn {
    const char *name;     /* for the log */
    const RainExpoPart *parts;
    int nparts;
    float heat[12][7];    /* the heat's ellipsoids: centre, radii (m), intensity */
    int nheat;
    uint8_t **keep;       /* not 0: receives the per-vertex bytes (R G of the texture, 2 a vertex; the caller frees them) */
} RainExpoIn;
/* The model's texture of 1024 vertices a row (R the exposure on 0..127, G the heat on 0..255), first[p] each part's
   first vertex in it; { 0 } when it cannot be made. */
GlTex rainfx_expo_model(const RainExpoIn *in, int *first);

/* ---- each car's wetness (rainfx_car.c) and its block for the lit programs (gfx.h GfxRainCar) ----
   Each car its map of 32 x 32 cells of its body seen from above (its box widened by 0.6 m), each cell's wetness: under
   the open sky (~Rain Shelter's map at the cell's top) it wets toward 0.8 of sat(10 I) at 0.1/s; it dries at 0.0025/s
   below half, 0.02/s above (running off); its own wheels' water thrown on it at speed; never above 1 - D. Updated when
   the car is drawn, at a pace by its distance (every frame within 8 m, then every 2, 3, 4 and 10 frames: 24, 56, 120 m
   and beyond), on the sky's clock (a paused replay holds it). Its mean (the central 12 x 12 of the map halved,
   each cell full from half) every 13 updates: what the far draws read (beyond 40 m), and the heat's share of a car
   standing still (a wet car does not steam). */
typedef struct RainCarIn {
    const float *pos, *rot;  /* its place, its axes in the world (a row each: spin.c rot_apply) */
    float lo[3], hi[3];      /* its body's box, car space */
    float wheel[4][3];       /* its wheels' centres, car space (all 0: none) */
    float dist;              /* the camera's distance to it (m) */
    int inside;              /* seen from inside it (its cockpit) */
    int glass_water;         /* its glass holds the windscreen's water (~Rain Windscreen): no tiled drops on it */
    RainGlassModel *glass;   /* its model's glass (~Rain Wipers: the wiped arcs on its glass seen from outside), 0 none */
    const float *own;        /* its model's own wipers' angles (rainfx_wipers_now), 0 none */
} RainCarIn;
/* The block of the car of draw id `id` (the player 0, the AI i 1 + i, the safety car -2), its map moved on at its
   pace; 0 when the rain leaves the cars alone (the choice off). */
int rainfx_car_block(int id, const RainCarIn *in, GfxRainCar *out);
/* Its forward speed at its last update (m/s; the drops' turn). */
float rainfx_car_speed(int id);
/* Its map's mean (0..1; 0 a car not seen yet) and the wetness of the cell under a point of it (car space x, z). */
float rainfx_car_wet_mean(int id);
float rainfx_car_wet_at(int id, float x, float z);
/* A new session: every car dry until it is seen. */
void rainfx_cars_reset(void);

/* ---- the drops and the runs (rainfx_maps.c; ~Rain Car Drops) ----
   Once a frame before the views: the 60 Hz steps owed on the sky's clock (at most 4); for each, the drops landing on
   the repeated map: one with the probability q (60 q a second; the port's reading of the open count of the spec),
   at a random place, of size s (0.5 + 0.5 s^2 its value), with int(20 s^2) satellites within 5 % of the map's width
   (the smallest size); a drop above the threshold lerp(0.99, 0.93, m) (m = lerp(sat(0.018 v), 1, 0.3 W), v the
   player's car's speed in m/s) starts a run at once, a large one waits at rest (10 s) for another landing on it; a
   run goes mostly down with a side bias (normalize(2 sign(n) n^2, 1), n a noise of its place), 0.01 to 0.4 of the map
   a second, for 1 s; at most 4000 of them, the ones past 3800 aging ten times faster. The random draws are the port's
   own (a xorshift seeded once), never the game's. The fixed drops' texture made once (1024 x 1024, its levels). */
void rainfx_maps_frame(void);

/* ---- the windscreen's unwrap (rainfx_glass.c; ~Rain Windscreen) ----
   The model's glass (its blended parts of the nearest level of detail, above half its body's height: the cabin's
   windows, not the lamps' covers) unwrapped into one square atlas the windscreen's water lives in (the spec's 9.1):
   each part's islands (its triangles joined by shared vertices: a vertex keeps one place in the atlas, so an island
   never splits) flattened by a least squares conformal map (Levy et al. 2002: the conformality's two equations a
   triangle, two vertices pinned at the island's ends along its main axis, solved by conjugate gradients from the plane
   fit), the plane fit kept where it folds less, an island folding either way left out; every island at one scale
   (metres), turned along its main axis, packed in shelves with a gutter of 8 texels of 2048. The scale s =
   1.5083317 sqrt(uv area / real area) (9.2). The vertices' places in the atlas in a texture of 1024 vertices a row
   (RGBA8: u and v on 16 bits); kept on disk (rainglass/<key>.bin, the key a hash of the glass's geometry: the unwrap
   is a model's, its liveries share it). */
typedef struct RainGlassPart {
    const float *verts;   /* x y z nx ny nz u v per vertex, car space */
    int vcount;
    const uint16_t *idx;
    int icount;
    int inside;           /* drawn in the cockpit's view */
    int expo_first;       /* its first vertex in the exposure's bytes (RainGlassIn.expo) */
} RainGlassPart;
typedef struct RainGlassIn {
    const char *name;     /* for the log */
    const RainGlassPart *parts;
    int nparts;
    const uint8_t *expo;  /* the vertices' exposure (rainfx_expo_model's bytes, 2 a vertex), 0: none */
    float lo[3], hi[3];   /* the body's box, car space */
    int open;             /* an open cockpit (the inside of the cockpit under the open sky) */
} RainGlassIn;
/* The model's unwrap; first[p] each part's first vertex in its texture (-1: not in the atlas); 0 when no glass is. */
RainGlassModel *rainfx_glass_model(const RainGlassIn *in, int *first);
/* Its texture of the vertices' places (0: none). */
unsigned rainfx_glass_uv_tex(const RainGlassModel *g);
void rainfx_glass_free(RainGlassModel *g);
/* The fixed preparation (9.3), made when the model's car becomes the active one: five maps of 512 x 512 (RGBA8,
   rasterised on the processor from the atlas's triangles, each value at the texel's centre), dilated by 2 texels past
   the islands' edges (the seams of the bilinear readings): 0 the place in the glass's box on 16 bits (high bytes, A 1
   on the glass), 1 (low bytes, A the vertex's exposure), 2 the outward normal (A the edge: 1 at the island's border to 0
   six texels in), 3 the tangent along u (unit; A its length over twice the atlas's mean, the conformal map's local
   scale), 4 the zones (R open, G the lifted zone 0.5 + 0.5 x its signed amount, B none: the wipers' sweep is the
   backend's, tested at each place against the wipers as they are each frame, A sheltered). The
   default lifted zone (none is declared by a rFactor car): at the top middle of the glass on its front edge, its radius
   0.4 x the glass's width, its ramp sat(3 d - 2), its amount 0.3. tex[5] the maps; 0 when they cannot be made. */
typedef struct RainGlassMaps {
    unsigned tex[5];
    float lo[3], hi[3];   /* the glass's box (the places' 16 bits span it) */
    float s;              /* the glass's scale */
    float kmean;          /* metres a unit of the atlas (the islands' common scale) */
    float area;           /* the glass's area (m^2) */
    float lift[4];        /* the lifted zone: its centre (car space), its radius */
    float expo;           /* the glass's mean exposure (0..1) */
    int open;
} RainGlassMaps;
int rainfx_glass_maps(RainGlassModel *g, RainGlassMaps *out);
/* The maps let go of (another car became the active one). */
void rainfx_glass_maps_free(RainGlassModel *g);

/* ---- the windscreen's water each frame (rainfx_glass.c; ~Rain Windscreen, ~Rain Glass Refraction, ~Rain Breath Fog) ----
   One active car: the one the camera follows. Its glass's maps made when it becomes active (the others' let go of),
   the backend's passes given each frame (gfx.h gfx_rain_glass) while it rains or the glass is wet (and for a minute
   after: the drops die fast in the dry, then the glass is drawn as the game draws it). From the car's places on the
   sky's clock, its velocity and its accelerations (smoothed over 0.05 and 0.15 s); the force on the water in g, in the
   car's frame: the gravity, 0.8 of the car's accelerations against it, the air 0.0005 v^2. The emission (the spec's
   12.1): c = sat(5 I) (its global factor, the spec's open value: 5, so that the heavy rain of the effect's scale, I =
   0.2, gives the full count), E = sat(2 x the glass's mean exposure x the open sky over the car), A = 2c / (c + 1) E,
   the run's ratio max(sqrt(fall^2 + v^2) / fall, A), ceil(lerp(22500, 67500, A) dt sat(ratio) / s^2) candidates times
   sat(120 dt) (the spec's 12.0: a count under 1 a chance), each landing with q E, the speed's share (ratio - 1) /
   ratio, the fresh ones sat(1.111 - 0.02 v), the budget (0.4 + 0.6 I) x 40,000. The timers' steps of 0.01 at 40, 5,
   2.5 and 0.5 Hz. The breath (~Rain Breath Fog, from the cockpit): the mouth 0.1 m ahead of the eye, a breath of
   2.67 s (the spec's open factor b: 0.5, a resting breath), 0.2 sat(sin(phase)) times sat(2 - 0.18 v). The spray of
   the car ahead: the parcels of ~Spray Drops over the glass (splash.h splash_spray_near), its strength their amount
   times their share of the glass's box seen from above. The port's own random sequence, never the game's. */
/* The car of draw id `id` drawn this frame (spin.c), its model's unwrap, its place and axes (a row each), its model's
   own wipers' angles (rainfx_wipers_now; 0 none). */
void rainfx_glass_seen(int id, RainGlassModel *g, const float pos[3], const float rot[9], const float *own);
/* Once a frame before the views (race.c): the car the camera follows (its draw id), seen from its cockpit or not, the
   eye (world). */
void rainfx_glass_frame(int id, int inside, const float eye[3]);
/* 1 when the car of draw id `id` (its unwrap g) is the active one and its glass's water is drawn this frame. */
int rainfx_glass_on(int id, const RainGlassModel *g);
/* 1 when the camera sits in the active car's closed cabin with the water drawn: the port's drops on the screen
   (~Raindrops On Screen) are left out there (the windscreen's water stands for them). */
int rainfx_glass_cabin(void);
/* The car of draw id `id`'s cabin as its glass's water saw it this frame: 1 closed, 0 open, -1 not known (its water
   not drawn: the choice off, not the followed car, no glass). */
int rainfx_glass_closed(int id);
/* 1 when a point (world) lies in the closed cabin of the active car seen from inside it (within its glass's box, under
   its top): the cars' drips are not drawn there. */
int rainfx_glass_cabin_holds(const float p[3]);

/* ---- the wipers (rainfx_glass.c; ~Rain Wipers, the spec's 10) ----
   rFactor 1.255 turns a car's WIPERLEFT and WIPERFIGHT instances (sub_58D890, every frame, every car: from their first
   angle to their second at their second rate and back, whatever the weather; WIPERREAR stays; spin.c
   spin_wipers_step); no car of the game's or of the mods tried names them, so the port draws its own, deduced from
   each model's windscreen (the spec's procedural wipers, 18.4: "described per car"): the windscreen the glass facing
   ahead (its outward normal 0.4 or more along the car's -z, not facing down), at least 0.12 m^2, 0.5 m wide and 0.25 m
   high in its middle, a closed cockpit's; its plane through its area's centre along its mean normal; one blade, as on
   most racing cars, turning about the plane's normal from a pivot 3 cm under the glass's lowest edge in its middle,
   from 8 degrees above the glass's bottom on one side to 8 degrees above it on the other (164 degrees), its arm as
   long as the glass lets it be (its middle's height less 8 cm, half its width less 6 cm), the blade on its outer 65 %,
   wiping 12 mm either side of its line; drawn along the glass (its height over the plane on a grid of 48 x 32), black.
   Its sweep (1 - cos 2 pi phase) / 2 of the 164 degrees, parked at its start; each car's start delayed by its own
   share of a cycle (the port's, so that the field's wipers do not beat together). A model's own wipers, when it has
   them, replace the port's: their sweep as the game turns them, about its y axis, the surface each wipes between its
   blade's own line at its first angle and at its second (off: spin.c wiper_line, the piece's vertices within its
   reach). A wiper file (wiperfile.h) gives up to 8, of either law, each on its own glass. */
#define RAIN_WIPERS 8
typedef struct RainWiper {
    float pivot[3];   /* the turn's centre (car space) */
    float axis[3];    /* its axis (unit: a growing angle turns about it by the right hand) */
    float ref[3];     /* the blade's way from the centre at the sweep's start (unit, across the axis) */
    float r0, r1;     /* the blade along the arm (m) */
    float off;        /* its line off the centre (m, along axis x ref): the blade's points at r from the centre lie at
                         asin(off / r) from ref, so that the wiped surface starts and ends along the blade itself,
                         however it leans on its arm (0: a blade along the radius, the port's drawn ones) */
    float sweep;      /* the sweep (rad) */
    float half;       /* the blade's half width (m) */
    float tol;        /* the glass it wipes within this of its plane (m) */
    int law;          /* 0 the port's ((1 - cos 2 pi phase) / 2 of the sweep), 1 the game's (an even speed) */
    float a0, rate;   /* the game's: its first angle (rad), its speed (rad/s) */
    float delay;      /* the port's: its wait behind the car's cycle (s; a wiper file's Delay=) */
    int flat;         /* the port's drawn blade laid on its own plane (a glass other than the windscreen) */
} RainWiper;
typedef struct RainWiperNow {
    float angle;      /* from the sweep's start (rad) */
    float phase;      /* in its cycle (0..1; 0 parked) */
    float period;     /* its cycle (s) */
    float parked;     /* how long it has stood parked (s; 0 while it runs) */
} RainWiperNow;
/* The model's own wipers in place of the port's deduced from its windscreen: the game's (law 1: spin.c, WIPERLEFT and
   WIPERFIGHT, a wiper file's turned pieces), moved by their model's angles; the port's laid where the model's wiper file
   puts them (law 0: wiperfile.h, its drawn blades), drawn and moved by the port's rule, their cycle `period` s (0: the
   rain's). */
void rainfx_glass_set_wipers(RainGlassModel *g, const RainWiper *w, int n, float period);
/* The wipers deduced from its windscreen back in place of its own or its file's (the wiper tool's changes). */
void rainfx_glass_reset_wipers(RainGlassModel *g);
/* The point of its glass nearest p (car space) in q; 0 none (the side a turned blade's glass lies on: spin.c
   wiper_line). */
int rainfx_glass_nearest(const RainGlassModel *g, const float p[3], float q[3]);
/* The wipers deduced from its windscreen, whatever takes their place now (0 none: no windscreen). */
int rainfx_glass_deduced(const RainGlassModel *g, RainWiper out[RAIN_WIPERS]);
/* The model's wipers (0 none: the choice off, or no windscreen), its own or the port's. */
int rainfx_glass_wipers(const RainGlassModel *g, RainWiper out[RAIN_WIPERS]);
/* The wipers of the car of draw id `id` now, moved on the sky's clock (once a frame, whoever asks first); own: its
   model's own wipers' angles (the game's: the angle and 1 on the way back, of each). Their number. */
int rainfx_wipers_now(int id, const RainGlassModel *g, const float *own, RainWiperNow out[RAIN_WIPERS]);
/* The port's wipers' shape at those angles, car space, along the glass (its own are the game's to draw): at most cap
   vertices (x y z), icap indices (triangles); the indices' count, 0 none. */
int rainfx_wipers_mesh(const RainGlassModel *g, const RainWiperNow *now, float *xyz, int cap, uint16_t *idx, int icap);

/* ---- the drops on the camera's lens (rainfx_lens.c; ~Rain Lens Drops, the spec's 11.1 and 12.4) ----
   Once a frame over the main view just drawn, before the 2D (race.c), on the sky's clock: up to 512 drops on the view,
   simulated on the processor. Each 1/120 s a candidate at a random point of the view, 1 m ahead of the camera, born
   with the count exposure x sat(0.2 - 2 cos t) x flux x (0.1 + 0.9 (x + 0.1 slip)^2) x (0.33 + 0.67 x^2) (x the
   point's place across the view, -1..1; t the angle between the camera's axis and the rain's way against it, the fall
   and the air; flux (I / fall) sqrt(v^2 + fall^2), v the camera's speed; slip its sideways speed, m/s; exposure 4
   samples of ~Rain Shelter's map along the rain's way, none under the followed car's box for a camera outside it); the
   spray's parcels coming at the lens always give drops. Each drop clings while its reserve lasts, then slides at
   gravity x 0.05 + the air x 0.04 - 2 x the camera's acceleration (g), in the camera's axes, the head wind pushing it
   out from the centre and up; it lives 1 to 2 s (less in the head wind; 20 times faster past rank 384), then its water
   falls 2 a second. Near (the car's cameras): a bump of radius 0.07 of the view's height (twice that at its birth)
   bending and blurring the picture under it; far (the track's cameras): a small lens of radius 0.03, the picture
   turned over in it. The program: the sky's kind 9 (rainfx_lens_program_text). */
typedef struct RainLensIn {
    float x, y, w, h;           /* the view (pixels, y from the screen's bottom) */
    int mode;                   /* 0 none (a closed cabin), 1 near (the car's cameras), 2 far (the track's) */
    int outside;                /* a camera outside the followed car: its box keeps the rain off */
    const float *eye, *fwd, *right, *up; /* the camera (world, its axes unit) */
    float fov_y;                /* its vertical field (degrees) */
    int have_car;               /* the followed car's place, axes (a row each) and box (car space) below */
    float car_pos[3], car_rot[9], car_lo[3], car_hi[3];
} RainLensIn;
/* The drops drawn over the view (the scene's copy, track.h track_scene_copy_now, or the screen's); 1 when they are in
   charge of this view's drops (the choice on, a camera that takes them, the machine able: the drops on the screen,
   ~Raindrops On Screen, are then left out), 0 otherwise. */
int rainfx_lens_draw(const RainLensIn *in);
/* The "prof" line of the drops on the lens and on the mirror since the last one (its counters cleared). */
void rainfx_lens_prof_line(char *out, size_t cap);
/* The program's text of the sky's kinds 9 (the lens) and 10 (the mirror) (sky.c sky_program_text), CG syntax: the
   bytes written. */
size_t rainfx_lens_program_text(int kind, char *out, size_t cap);

/* ---- the drops on the rear view's mirror (rainfx_lens.c; ~Rain Mirror Drops, the spec's 11.2) ----
   Drawn over the rear view just drawn into its map, while it rains (I over 0.001), from the map's own copy
   (gfx_target_copy). Four layers of drops (each its cells across the mirror's height and its speed: 2.54 and 0.127, 7.42
   and 0.371, 22.78 and 1.139, 67.42 and 3.371), each cell's drop at its own place (sines and cosines of 3 and 7 turns of
   its value), in one of 8 states as the layer runs by, there with the chance I^0.4 x 0.3 + 0.7, weighing 0.35; the
   layers running along the rain's way against the mirror's camera as its picture shows it (its fall and the air the car
   meets), by 10 + 15 I metres a second of the sky's clock (a paused replay holds them). A drop's colour: the mirror's
   picture blurred under it (32 samples over 0.02 x 0.2 of the map, each weighing 1 + its luminance), x / (1 + x) in the
   world's HDR picture (~Tone Mapping), 30 % toward the scene's ambient; its alpha the drops x (0.5 + 0.5 I). The program:
   the sky's kind 10. */
typedef struct RainMirrorIn {
    int w, h;                    /* the map's size (pixels) */
    const float *eye, *fwd, *right, *up; /* the mirror's camera (world, its axes unit) */
    float hfov, vfov;            /* its fields (degrees) */
    int flip;                    /* its picture turned about the vertical (glview_target_bind's mirror_x) */
} RainMirrorIn;
/* With the rear view's map bound and drawn; nothing when the choice is off or it does not rain. */
void rainfx_mirror_draw(const RainMirrorIn *in);

/* ---- the drops leaving the cars (rainfx_drips.c; ~Rain Car Drips, the spec's 12.2) ----
   Up to 2,000 drops (the effect's limit; the choice's value), simulated on the processor on the sky's clock (a paused
   replay holds them). The sources, from each car within 20 m of the eye, each 1/120 s (the spec's 12.0 step):
   - its wet body: points on its opaque surfaces facing up under 0.8 m over its ground (made once per model, by their
     areas), kept by its wetness map's cell there (rainfx_car_wet_at); two candidates a step at speed (30 m/s and over),
     half a candidate at rest (the port's count: the spec leaves it open), leaving the surface along its normal;
   - its edges (the edges of its surfaces facing up where nothing else faces up: a wing's, the roof's) once it is soaked
     (its mean past half): a candidate a step, kept by twice its cell's wetness past half, falling, living 2 s;
   - its wheel arches: each wheel's carried water (the spec's accumulator: down by e^(-6 dt), up by the depth under it x
     its turn x 3 dt x the speed) drips from over the tyre while it is under 0.15 (that many x 15 a step); over it the
     tread throws it, ~Spray Drops' part, not drawn again;
   - the open glass of the active car (~Rain Windscreen): its drops reaching an open edge, read back from the graphics
     card (gfx_rain_glass_escaped), go on as 3D drops down its slope, living 2 s.
   Each drop: 1 to 2 mm, its life 2 a second (0.5 the slow ones, 20 past rank 0.75 x the limit); its velocity toward the
   ground's wind at 0.5 a second times its age; the four nearest cars' air (a bubble of 4 sqrt(s) m, s = sat(speed / 90
   - 0.05), speed in m/s) pushing it out then carrying it; gone in a wheel of the eight nearest cars, in the active car's
   closed cabin seen from inside; within 5 mm of the road's plane under the car it left it lands, a ring on the wet road
   (0.5 s, 4 cm wide at most, growing as it fades). Drawn the farthest first, a quad facing the eye of 4 x the drop's
   radius, stretched along its velocity against the car it left over 0.01 s (the sky's kind 11). */
typedef struct RainDripModel RainDripModel;
/* A model's sources (its parts as rainfx_expo_model takes them, its wheels' centres and radii, its lowest point); 0
   none (the choice off, no surface). */
RainDripModel *rainfx_drips_model(const RainExpoIn *in, const float wheel[4][4], float lo_y);
void rainfx_drips_model_free(RainDripModel *m);
/* The car of draw id `id` drawn this frame (spin.c): its model's sources, place, axes (a row each), the eye's distance. */
void rainfx_drips_car(int id, const RainDripModel *m, const float pos[3], const float rot[9], float dist);
/* The active car's drops off its open glass (n of them, 8 floats each: place, velocity, car space), its place, axes and
   velocity (world). */
void rainfx_drips_glass(int id, const float pos[3], const float rot[9], const float vel[3], const float *esc, int n);
typedef struct RainDripsView {
    const float *eye;          /* the eye (world) */
    const float *view;         /* world -> eye (column-major) */
    const float *fog;          /* the scene's fog: start, end, density, mode */
    const float *fog_color;
} RainDripsView;
/* In the main view's last blended bucket (track.c): the frame's step once, then the drops and rings drawn. */
void rainfx_drips_draw(const RainDripsView *in);
void rainfx_drips_reset(void);
void rainfx_drips_prof_line(char *out, size_t cap);
size_t rainfx_drips_program_text(char *out, size_t cap);

#endif
