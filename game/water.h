/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* The standing water of a track (~Standing Water, port.h; PORTING "Standing water, puddles and aquaplaning (port
   choices)"; spec_meteo 16.4). Not the game's: its rain is a wetness of 0 to 1 (weather.h), without a depth of water.

   A map made once per track from the game's own ground (track.c samples the HAT over the AIW's corridor, a cell of
   ~Standing Water's value): the water the relief holds and gathers.
   - The depressions, filled to their spill (a priority flood from the outlets: the corridor's edge and every surface
     that is not paved; Barnes, Lehman and Mulla 2014): a pond per depression deeper than the road's texture, its
     cells' depths under its spill, its own catchment (the rain of the cells that drain into it and into no pond above
     it) and the pond it overflows into.
   - The runoff (the accumulated area a = A / cell of the cells upstream of each cell, spread to the lower neighbours by
     their slopes, Freeman 1991; down the flood's tree on a flat) as a
     kinematic sheet flow: the depth y = [n a I / (36.1 S^0.5)]^0.6 (mm; a in m, I the rain in mm/h, S the slope, n the
     dense asphalt's Manning n = 0.0823 N_R^-0.174, N_R = a I / nu: PAVDRN, Anderson et al. 1998, NCHRP 1-29, as FDOT
     BE570 gives it), y = K (a I)^0.4956 S^-0.3; the map keeps each cell's excess over the paved cells' median
     g = a^0.4956 S^-0.3: the water that the slope, the flats and the gathering add to the film the game's wetness
     already stands for. That excess fills the road's texture at the most (a wetter ground, never standing water): the
     game's ground has no drainage cross-fall of its own (Brianza_JR: its paved cells' median slope 0.4 %, a fifth of
     them flatter than the least grade a road is drained with), and the sheet flow's depths over the texture it would give
     would be its geometry's, not its track's. Only the depressions hold standing water; the runoff is drawn (a wetter,
     glossier ground where it gathers), the physics does not feel it (a film changes nothing beyond the game's wetness).
   Only the paved surfaces hold water: a material whose TDF block sounds as a road or a kerb (Sound=dry, wet or
   rumble); grass, gravel, dirt and sand take it in.

   In the session (race.c, serial, between the steps): the rain fills each pond from its own catchment (the weather's
   rain h as I = 50 h^2.381 mm/h, water_rain_mmh) and the overflow cascades down; the ponds dry in step with the game's
   wetness off the path w_off (their volume times its fall, empty when it is 0); the wheels throw out the water above
   the texture in their way (the tyre's width times the distance times that depth, each step). The physics reads the
   depth under a wheel (water_depth, read only: the steps' workers too); the drawing reads a texture of it. */

/* The version of what water_build makes and of the cache's layout (track.c's key); 6 since 2 December 2026 (the map of
   the ground's ponds, WaterBuildIn pond_max and ponds_off). WATER_RECORD_VERSION: the replays' water records' (a pond's
   share of its volume by its number; the map's hash guards the numbers), kept while their layout is. */
#define WATER_VERSION 6u
#define WATER_RECORD_VERSION 5u
/* A tile's side, in cells (the map is kept by tiles; the drawing's atlas takes one tile a slot). */
#define WATER_TILE 16
#define WATER_TILE_CELLS (WATER_TILE * WATER_TILE)
/* The texture's slot of a tile: its cells and a border of one texel (bilinear across tiles). */
#define WATER_SLOT (WATER_TILE + 2)
/* The road's mean texture depth, mm: a dense-graded asphalt's default, 0.018 in (FDOT BE570, 2020, table 15). Water
   under it lies in the texture; above it, over the asperities, it is standing water (WFT = y - MTD). */
#define WATER_MTD_MM 0.4572f
/* The deepest pond of a map of the ground (track.c, no AIW's corridor), mm: the deepest water the drawing's atlas tells
   (R in tenths of a millimetre, water_tile_texels). A depression deeper is the ground's mesh, not a road's sag: two
   paved layers less than WATER_ROOF_CLEAR apart, a hole between triangles (MetropolitanExpress: one cell 655 mm deep,
   another 1,141 mm); no pond there. */
#define WATER_GROUND_POND_MM 25.5f

/* What track.c gives the build: the box of tiles over the corridor (tile (tx, tz) covers x0 + tx T c .. + T c, the
   same in z, T = WATER_TILE, c the cell), the index of each used tile (-1 none), and per cell (tile-major, cell k of
   a tile at column k % T, row k / T) the ground's height at its centre and its flags; roof: 0, or per cell the height
   of the lowest roof over it (~Rain Shelter: an opaque surface of the scene 2 m or more above its ground, track.c), 1e30
   none. A cell under a roof takes no rain, holds no pond and has no runoff of its own (the water may run under it). */
enum { WATER_IN = 1, WATER_PAVED = 2 };
/* ~Dry Line and ~Sun Drying (below): the sun's horizon is kept per block of 2 x 2 cells (a tile's 8 x 8 blocks), in
   WATER_SUN_DIRS directions from the world's +x toward +z, each the scenery's steepest rise seen there as 255 t / (1 +
   t), t its tangent (track.c water_horizon_build). */
#define WATER_SUN_DIRS 16
#define WATER_BLOCKS (WATER_TILE_CELLS / 4)
#define WATER_LAT_NONE 255
typedef struct WaterBuildIn {
    float x0, z0, cell;
    int tw, th;
    const int32_t *tile_of;
    int ntiles;
    const float *y;
    const uint8_t *flag;
    const float *roof;
    /* ~Dry Line: per cell its distance to the AIW's wet line (the lateral table's d, the nearest waypoint's) in 1/16 m,
       WATER_LAT_NONE none (a pit stall's or a garage's square); 0: no surface kept. ~Sun Drying: per block the
       horizon (WATER_SUN_DIRS bytes); 0 none (the sky open everywhere). */
    const uint8_t *lat;
    const uint8_t *horizon;
    /* The map of the ground (track.c, no AIW's corridor): pond_max the deepest a depression may be to hold a pond (m; 0
       no limit: the corridor's map); ponds_off 1: no pond at all (cells wider than the choice's: track.c water_load). */
    float pond_max;
    int ponds_off;
} WaterBuildIn;
typedef struct WaterStats {
    /* ponds_deep: the depressions deeper than WaterBuildIn's pond_max, ponds_off: those left out by its ponds_off (no pond
       kept for either) */
    int cells, paved, ponds, ponds_small, ponds_deep, ponds_off, outlets, roofed;
    float vmax, deepest, area, g_med;
    /* water_test_stats: the paved cells' slopes and specific areas (m) at 10 %, 50 % and 90 %, the cells at the least
       slope */
    float s_q[3], a_q[3];
    int flat;
} WaterStats;
/* Builds the map (its arrays allocated here); 0 when memory runs short (nothing kept). */
int water_build(const WaterBuildIn *in, WaterStats *st);
void water_free(void);
int water_present(void);
/* The bytes the map keeps. */
size_t water_bytes(void);
/* The map as bytes (the port's cache, track.c), as hat.h's: 1 when all of them went, or came and are a map of this
   build. */
typedef int (*WaterIo)(void *ctx, void *buf, size_t bytes);
int water_write(WaterIo out, void *ctx);
int water_read(WaterIo in, void *ctx, WaterStats *st);

/* The rain's intensity (mm/h) of the weather's rain h (0..1): I = 50 h^2.381. The game draws 4,096 sqrt(h) drops about
   the eye (spec_meteo 4.1); a rain's drops in the air number N0 / Lambda = 1951 R^0.21 per m3 (Marshall and Palmer
   1948: N(D) = N0 e^(-Lambda D), N0 = 8000 m^-3 mm^-1, Lambda = 4.1 R^-0.21 mm^-1), so h^0.5 goes as R^0.21; h = 1, the
   strongest the game makes, as 50 mm/h, where a "violent" shower starts (the Met Office's scale). Raining (h 0.4)
   gives 5.7 mm/h, Monsoon (0.8) 29 mm/h. */
float water_rain_mmh(float rain);

/* ---- the session (race.c, the steps' thread, never while the workers run) ---- */
/* A session's restart: the ponds full when the track is wet (w_off > 0), empty when it is dry; the cars' pending
   wheels forgotten; the next record gives every pond. */
void water_restart(float rain, float w_off);
/* The weather's update (weather.h, once a second): dt the weather's time it covered (s), the rain h and w_off after it.
   The ponds take their catchments' rain and overflow downward, and dry as w_off falls; the film follows the rain. */
void water_weather(double dt, float rain, float w_off);
/* A wheel of car `car` (0 the player's, 1 + i the AI car i) on the ground at (x, z), moved ds metres in the step, its
   tyre `width` m wide: kept until water_eject_apply, so that no wheel of the step reads another's change. */
void water_eject_add(int car, float x, float z, float ds, float width);
/* The end of a step: the water the wheels threw out leaves their ponds (in the order they came); the wheels' count. */
int water_eject_apply(void);
/* The deepest water (mm) under a car's wheels at its last step (the drawing's spray), 0 none; water_car_wheels: its
   wheels of that step (x, z) and the water under each (mm), their count. */
float water_car_depth(int car);
int water_car_wheels(int car, float xz[4][2], float depth[4]);
/* A number changed whenever the water does (the drawing's texture). */
unsigned water_serial(void);
/* The journal's line of the water now: the ponds holding water, the litres they hold, the runoff's rain. */
void water_state_line(char *out, size_t cap);
/* 1 when some cell holds water now. */
int water_any(void);
/* The ponds' water now over all they can hold (0..1; 0 without the map): read by the drawing only (rainfx.c's E). */
float water_fill(void);

/* ---- the replay (race.c): the ponds' fill as the session had it, once a second ---- */
/* The ponds whose fill (a 255th of their volume) changed since the last record, as many as fit in cap bytes (a check of
   the map, then 4 bytes each); *more: some are left for another call. 0 when none. */
int water_record(unsigned char *out, int cap, int *more);
/* A file's playback: every pond empty, then the records given back in their order; the film from the replayed rain. */
void water_replay_reset(void);
void water_replay_apply(const unsigned char *data, int size);
void water_replay_rain(float rain);
/* The session's water kept while a file plays, given back after. */
void water_save(void);
void water_restore(void);

/* ---- readers (read only: any thread, the AI's passes on the workers too) ---- */
/* The standing water's depth (mm) at (x, z): the ponds', bilinear between the cells' centres; 0 off the map. What the
   physics feels (the runoff, which never stands over the texture, is drawn only: water_tile_texels). */
float water_depth(float x, float z);
/* ~Rain Shelter: the share of the open sky over the point (x, y, z): 0 under a roof of the map (a point lower than the
   roof over its cell), 1 in the open or off the map; bilinear between the cells' centres (a soft edge). The roofs'
   heights are kept to 5 cm, from the map's base (water_roof_base). */
float water_open(float x, float y, float z);
int water_roofs(void);
float water_roof_base(void);
/* The map's grid and its tiles, for the drawing. */
void water_grid(float *x0, float *z0, float *cell, int *tw, int *th, int *ntiles);
int water_tile_at(int tx, int tz);
/* A tile's slot for the drawing: (WATER_TILE + 2)^2 texels RGBA8, the border taken from the neighbour tiles: R the
   depth in tenths of a millimetre (25.5 mm at most), G 255 where the cell holds water (paved), B and A a code read
   unfiltered, B the high byte: 0 nothing; under 0x8000 the roof over the cell (~Rain Shelter), 1 + its height above
   water_roof_base() in 5 cm; from 0x8000 a pond holding water (a cell under a roof holds none), 0x8000 + its water's
   height above water_roof_base() in WATER_LEVEL_STEP, 0xFFFF out of that range (~Puddles: the water is drawn only
   over a surface no higher than its level, so that a kerb or a wall's foot drawn above the ground the map read stays
   out of it). Returns 1 when the tile holds or held water since the last call (it must be sent again), 0 when it is dry
   and was. */
#define WATER_LEVEL_STEP 0.005f
int water_tile_texels(int tile, uint8_t *rgba, int force);
/* A test word's picture (race.c "watermap"): the map seen from above, w x h RGBA, the corridor in grey by height, the
   paved cells lighter, the water in blue by depth (the ponds full and the runoff at the rain h); the AIW's line drawn
   by the caller. */
int water_picture(uint8_t *rgba, int w, int h, float x0, float z0, float metres_per_px, float rain);
/* The test word's line about the map (log), and its n largest ponds (their centres, areas and depths), a line each. */
void water_line(char *out, size_t cap);
void water_ponds_log(void (*say)(const char *line), int n);
/* Port tool (test word "watermap"): the build keeps the quantiles of WaterStats. */
void water_test_stats(int on);
/* The cost (the "prof water:" line): the callers give each part's time (us); the line gives the means a frame since the
   last one. Parts: WATER_COST_WEATHER the weather's update (filling and drying), WATER_COST_WHEELS the wheels' water at
   the end of a step, WATER_COST_TEXELS the drawing's tiles (n: the tiles sent); ~Dry Line's: WATER_COST_SURFACE the
   surface's update at the weather's, WATER_COST_DRY the tyres' drying at the end of a step (n: the wheels),
   WATER_COST_STEXELS the surface's tiles for the drawing (n: the tiles sent). */
enum { WATER_COST_WEATHER, WATER_COST_WHEELS, WATER_COST_TEXELS, WATER_COST_SURFACE, WATER_COST_DRY, WATER_COST_STEXELS, WATER_COSTS };

/* ---- ~Dry Line and ~Sun Drying (port.h; PORTING "A dry line drawn by the cars, and the sun drying the track (port
   choices)"): the wetness of the track's surface per cell of the map ----
   Not the game's: it has two wetnesses for the whole track, w_on on the path and w_off off it, and each wheel reads one
   or the other by the lateral table (weather.h). Here each cell of the map has its own wetness w (0..1, the game's
   wetness: w x WATER_MTD_MM the water in the road's texture), and with ~Sun Drying its own temperature:
   - at a session's restart w is the lateral table's at the cell's distance to the AIW's wet line (the game's own state
     laid on the cells; w_off past the table and on the stalls' and garages' squares), the temperature the track's;
   - at the weather's update (once a second, dt the weather's time): the rain wets every cell to h at once, as the game's
     w_on and w_off; else w dries, never under h, by the game's law off the path, dt (1 + 0.1 max(T, 0)) / 86,400, T the
     cell's temperature, and with ~Sun Drying by the sun's light the cell absorbs (water_surface_weather);
   - the temperature: the game's law of the track's temperature for the cell (its own wetness, the game's sun term times
     the share of the sun's disc over the cell's horizon), toward it at 0.002 dt a second;
   - at the end of each step the tyres dry the cells they rolled over (water_dry_car, water_eject_apply): each car the
     game's drying of a car over a lap, laid along its path, its wheels sharing it by the heat each gives the water.
   The physics reads each wheel's wetness here (in place of the lateral table), the AI its grip at each wheel, its line's
   wetness and its wet line; the drawing a texture of it. Serial, between the steps, as the ponds. */
#define WATER_SURF_VERSION 1u
/* The surface kept with the map (the build had the cells' distances), and its sun's horizon (~Sun Drying). */
int water_surface_present(void);
int water_surface_sun(void);
/* What the session's surface reads at the weather's update. */
typedef struct WaterSun {
    float dir[3];   /* toward the sun (world, unit); its height dir[1] (the sine of its elevation) */
    int ok;         /* the track has the game's sun (its Latitude): else no sun term */
} WaterSun;
typedef struct WaterSurfWeather {
    double dt;           /* the weather's time the update covers (s) */
    float rain, cond;    /* the rain h, the conditions c (the game's share of the sun 1 - c) */
    float air, track;    /* deg C: the air, the game's track (the cells' temperature without ~Sun Drying) */
    float sigma;         /* the game's sun term's day curve 0.5 (1 - cos(Omega (H - 8100))) */
    int cars;            /* N, the session's vehicles (the game's 0.1 N in the track's temperature) */
    float scale;         /* the weather's time scale: the tyres' drying runs on the weather's clock, as the game's N */
    WaterSun sun;
} WaterSurfWeather;
/* A session's restart: each cell the lateral table's wetness at its distance (w_on, w_off and lat as weather.h gives
   them), the temperature the track's; the next record gives the whole map. */
void water_surface_restart(float w_on, float w_off, const float *lat, int nlat, float track);
/* The weather's update (after water_weather), spread over WATER_SURF_SLICES frames: water_surface_weather takes its
   inputs and does its first slice, water_surface_weather_step the next one at each frame (the steps' thread, between
   the steps) while water_surface_pending; both return 1 when the update is done. */
#define WATER_SURF_SLICES 8
int water_surface_weather(const WaterSurfWeather *w);
int water_surface_weather_step(void);
int water_surface_pending(void);
/* A wheel of a car on the ground at (x, z) at the step's end, which rolled ds metres in it (dt s), of tyre width b (m),
   load fz (N), pressure p (kPa), speed v over the ground (m/s), sliding at vs (m/s) under the force f (N) its contact
   transmits, its tread at t_tread (deg C). */
typedef struct WaterDryWheel {
    float x, z, ds, dt, width, fz, p, v, vs, f, t_tread;
} WaterDryWheel;
/* The step's wheels of car `car` (mask: those on the ground): at the step's end (water_eject_apply, in the order the cars
   came) the car takes from the cells under its wheels, per metre they rolled, per_metre x the weather's time scale /
   86,400 (wetness x m2): the game's drying of a car (1 / 86,400 a second of the weather's time over its path's band) for
   the time its lap takes to cover a metre (per_metre: the band's width, weather.h weather_lat_band, times the reference
   lap); its wheels share it by the heat each gave the water (its sliding's and its warm tread's conduction over its
   footprint: its width, its load, its slip and its heat). */
void water_dry_car(int car, const WaterDryWheel *w, int mask, float per_metre);
/* The end of a step: the cars' drying of the step applied (water_eject_apply does it first otherwise); its wheels' count. */
int water_dry_apply(void);
/* 1 when the tyres may dry something (some cell wetter than the rain): the callers' gate. */
int water_dry_any(void);
/* The surface's wetness at (x, z) (bilinear between the cells' centres), -1 off the map; and its temperature (deg C, the
   game's track off the map or without ~Sun Drying), and the share of the sun over it (0..1, 1 without ~Sun Drying). */
float water_surface_wet(float x, float z);
float water_surface_temp(float x, float z);
float water_surface_sunlit(float x, float z);
/* 1 when some cell is wetter than 0.01 (the wet look reads the surface). */
int water_surface_any(void);
/* 1 when the surface is present and every cell of it is dry (0): what the wheels read there is 0, as a dry weather's
   lateral table gives (the re-simulation's copy answers so: netreplay.c). */
int water_surface_dry(void);
unsigned water_surface_serial(void);
/* The drawing's surface tile: WATER_SLOT^2 texels RGBA8 as water_tile_texels' (the border from the neighbour tiles): R the
   wetness x 255 on a cell with a ground (0 elsewhere: weighted by A, the drawing reads R / A), G the share of the sun
   x 255, B the temperature + 20 deg C x 4 (0..63.75 deg C), A 255 where a cell of the map with a ground (the
   corridor's), 0 elsewhere. Returns 1 when the tile changed since it was last given (force: always). */
int water_surface_texels(int tile, uint8_t *rgba, int force);
/* The journal's line of the surface now: the wettest and driest cells, the mean on the paved cells, in the sun; the
   tyres' wheels and the water they took since the last line. */
void water_surface_line(char *out, size_t cap);
/* A test word's picture ("drymap", race.c): the surface seen from above, w x h RGBA from (x0, z0), mpp m a pixel: the
   paved cells from dark blue (wet) to light grey (dry), the ground that takes the water in green, the shade darker. */
int water_surface_picture(uint8_t *rgba, int w, int h, float x0, float z0, float mpp);
/* The replay: the cells with a ground whose wetness (a 63rd) changed since the last record, as runs in cap bytes (a check
   of the map first); *more: some are left for another call; the first record of a session gives every cell. 0 when
   none. */
int water_surface_record(unsigned char *out, int cap, int *more);
/* The tiles the next records scan, [t0, t1) (the last slice's: water_surface_last_slice; the whole map: 0, its tiles);
   the first record of a session gives all of them once the scans have reached the map's end. */
void water_surface_record_range(int t0, int t1);
void water_surface_last_slice(int *t0, int *t1);
/* A file's playback: the records given back in their order (the map as the session had it at each record); a reset
   before the first (and again from the start on a seek backward); the session's surface kept while a file plays. */
void water_surface_replay_reset(void);
void water_surface_replay_apply(const unsigned char *data, int size);
void water_surface_save(void);
void water_surface_restore(void);
void water_cost_add(int part, uint64_t us, unsigned n);
void water_prof_line(char *out, size_t cap, int frames);
