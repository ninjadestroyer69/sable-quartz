/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

#include "gfx.h"

/*
 * The port's dynamic sky (a function of the port, not of the game: the game has no sun, moon, stars or clouds of its
 * own but the pictures of the track's sky, spec_ciel 2.6; PORTING "Dynamic sky, clouds, weathers and storms (the
 * port's own)"). Everything here is drawing: it reads the weather and the hour, never writes them, and draws from its
 * own sequences (never gamerand.h).
 *
 *   - ~Dynamic Sky: the mesh of the scene's SKY instance (each track's own dome) is drawn by the sky's program in place
 *     of its textures: the atmosphere of the hour (single scattering of air, haze and ozone, the sun's disc, the moon
 *     and its phase, the stars turning about the world's axis), the clouds marched through a noise volume (coverage,
 *     kind and darkness from the weather, lit by the sun or the moon, carried by a wind), the lightning, the scene's fog
 *     at the horizon. ~Sky Cloud Steps sets the march's samples; ~Sky Cloud Volume reads the clouds' light at their
 *     surface (lit sides, grey bases: volume).
 *   - ~Sky Scene Light: the scene's sun, ambient and fog colours follow the same atmosphere and clouds: the sun's
 *     colour through the air of its height, dimmed when a cloud crosses it (the clouds of the program, read on the
 *     processor along the sun's ray), the ambient of the sky's light, overcast and rain darker, the lightning's flash.
 *     The direction of the light, the brightness the AI and the HUD read (track_brightness) and the game's shadows'
 *     rule stay the game's: the shadows soften by that rule as the sun's colour falls toward the ambient.
 *
 * The program's text is written once here (sky_program_text, CG syntax like shaders.c's) and wrapped by each backend
 * (gfx.h GfxProgFeat.sky); the Vita's backend makes none (the console keeps the game's sky: ~Dynamic Sky 0) but the
 * light sky's (~Light Sky, kind 8: sky_lite_params).
 */

/* The hour's astronomy, from the game's own sun (track.c tod_compute, spec_meteo 2.2): the sun's direction (towards
   it, world, y up: the game's P with its true height), the world's axis U (to the celestial pole) and the frame's east
   E, the hour angle w H (rad), the year's fraction f, the hour (s after midnight); ok 0 without Latitude (no sun). */
typedef struct SkySun {
    float sun[3], pole[3], east[3];
    float hour_angle, year_f, day_s;
    int ok;
} SkySun;

/* A set of the scene's colours, 0..1 (ambient, the sun's, the fog's). */
typedef struct SkyLight {
    float ambient[3], sun[3], fog[3];
    float fog_scale; /* the fog's distances times this (sky_scene_light's: shorter under the rain; 1 the game's) */
} SkyLight;

/* The port's choices read at a load (~Dynamic Sky, ~Sky Scene Light); 1 when either is on. */
int sky_enabled(void);
int sky_dome_on(void);
int sky_light_on(void);
/* The share of the sun's light the clouds let through at the camera that the scene's sun colour does not hold: with
   ~Sky Scene Light and ~Cloud Shadows each pixel's sun is dimmed by the clouds' map and the colour is the clear sky's;
   1 otherwise (no port's light, or the colour dimmed already). A reader of the light at the camera (~Lit Instruments)
   multiplies the colour by it. */
float sky_sun_at_camera(void);
/* ~Sky Scene Light: the scene's light on level ground as drawn (the ambient and the sun at its height, the clouds' and
   the rain's dimming, at the camera) against the same hour's under a clear sky, 0..1 (1 without the port's light, or
   clear): how much the weather darkens the scene. sky_day_scale: the factor that brings the scene's sun colour (which
   holds the clouds' dimming when no map of them dims each pixel) to the clear sky's times the sky's own light (the
   scene's ambient against the clear sky's, at most 1): the light of the day the mods' shaders read in their c1
   (vk_hlsl.c day_uses). Both of the last frame's scene light. */
float sky_light_ratio(void);
float sky_day_scale(void);
/* The journal's "light:" line (track.c): the ambient ~Sky Scene Light gave back for the clouds over the camera's sun
   (with ~True Cloud Shadows over the ground about the camera), the sun seen there through them (0..1), the share of the
   sun on the ground about the camera (~True Cloud Shadows; else -1), the clouds' cover, the wind (m/s). */
void sky_light_parts(float amb_back[3], float *sun_seen, float *area_sun, float *cover, float *wind);
/* ~Directional Light (gfx.h GfxSceneLight): for the scene's ambient and sun as drawn (the game's values, 0..1) and the
   sun toward L (world, unit), its weight on (0 the game's light: the choice off, the sun under the horizon; 1 at 4.6
   degrees up), the sun's factor in linear light, the sky's cube (rgb; w 1). sky_dir_light_info: the last one's
   ambient factor, sun factor, the cube up, its walls' mean, down (luminance), the overcast's share, the sky's share of
   level ground's light (the journal's "light:" line). */
void sky_dir_light(const float L[3], const float amb[3], const float sun[3], float *on, float sunk[3], float cube[6][4]);
void sky_dir_light_info(float out[8]);
/* At each update of the hour (render side). */
void sky_set_sun(const SkySun *s);
/* A session's start: the wind of the session (the port's own draw), the flashes cleared. */
void sky_session(void);
/* Once a drawn frame: the frame's duration (s) and the session's time (s): the clouds' wind and their smoothing toward
   the weather, the flashes' envelopes. */
void sky_tick(float dt, double session_t);
/* A lightning of the storms (weather.c, spec_meteo 5.2) as it happens: its intensity 0..1, the delay of its storm's
   thunder in s (< 0 none): the bolt is put 343 m a second of that delay away (far beyond hearing without a thunder). */
void sky_lightning(float intensity, float thunder_delay);
/* The distance (m) of the last bolt whose thunder is due after `delay` s (the thunder's choice of sound). */
float sky_thunder_distance(float delay);
/* ~Sky Scene Light: the scene's colours of the hour (the game's, `game`) and the GDB's full day and night sets, made the
   sky's at the camera `eye`. */
void sky_scene_light(const float eye[3], const SkyLight *game, const SkyLight *day, const SkyLight *night, SkyLight *out);
/* The sky's block for a view: the camera, the ground's height (the clouds' reference), the scene's fog (in, out,
   density, mode) and its colour, the distance of the dome's vertices from the eye (the game fogs the dome there). */
void sky_params(const float eye[3], float ground_y, const float fog[4], const float fog_color[3], float dome_distance, GfxSkyParams *out);
/* The noise atlas (made at its first call, the port's own data: a tiling 64^3 noise volume in 8 x 8 slices of 66 x 66
   texels with a border of one, RGBA8). 0 when it cannot be made. */
unsigned sky_noise_tex(void);
/* ~Sky Cloud Map (docs/PORTING.md "The clouds' weather map (port choice)"): on (read once a run), and the map's
   texture (RGBA: the coverage's spread, the cells' strength, the warp's x and z; repeating, 256 x 256 over 82 km), 0
   none. */
int sky_cloud_map_on(void);
unsigned sky_cloud_map_tex(void);
/* ~Sky Cloud Layers (docs/PORTING.md "The middle and high layers remade (port choice)"): on, read once a run. */
int sky_cloud_layers_on(void);
/* The program's shared text: part 0 its functions (before the backend's main), part 1 its body (inside main): it reads
   vE (float3, the eye-space position), fW0..fW2 (eye -> world rows), SKY_ROW(i) (the block's rows, GfxSkyParams.v),
   SKY_TEX(uv) (the atlas at level 0), SKY_FOG (float4: in, out, density, mode) and fFog (the fog's colour); it writes
   float4 o; the rain (part 4) also reads SKY_SHELTER(p) (float: 1 under the open sky at the world point p, 0 under a
   roof, ~Rain Shelter, or under a car's surface 5 cm or more above it, ~Rain Car Shelter: the backend's, from the roofs
   and the cars' cover map of track.c's GfxSunShadow; 1 where it has none). Part 2: the body
   of the clouds' shadow map (GfxProgFeat.sky 2), part 3 the drops' (sky 3): they read vE.xy,
   the quad's corner -1..1, and SKY_ROW / SKY_TEX (the drops: the screen's copy). Returns the length. */
size_t sky_program_text(int part, char *out, size_t cap);
/* The light sky (~Light Sky; GfxProgFeat.sky 8, its body part 8 of sky_program_text, which reads SKY_ROW(0..6),
   SKY_TEX(uv) (its table), SKY_FOG, fFog, fW0..fW2 and vE as part 1): the block of the dome's program for the frame,
   with the scene's fog (in, out, density, mode) and the dome's distance, and its table (*tex). Once a frame it makes the
   table again when the sun has moved (a few of its rows a frame). 0 when it draws nothing: the game's sky (a scene
   without a sun, no table yet). */
int sky_lite_params(const float fog[4], float dome_distance, GfxSkyParams *out, unsigned *tex);
/* Its line of the 5 s block ("prof sky:"): the tables made, the processor's time a frame. */
void sky_lite_prof_line(char *out, size_t cap);
/* The port's clouds' shadow map (~Cloud Shadows; PORTING "Dynamic sun shadows, cloud shadows and raindrops (the port's
   own)"): sky_cloud_shadow_render draws it once a frame before the main view (no pass open), about the main view's eye:
   1024 x 1024 texels over 16 km, each the share of the sun reaching the ground's point under it through the clouds;
   sky_cloud_shadow gives this frame's (world -> its coordinates along the sun to the ground, its texture), 0 none.
   sky_cloud_shadows_on: the choice on and the machine able (or not tried yet). */
int sky_cloud_shadows_on(void);
void sky_cloud_shadow_render(const float eye[3]);
int sky_cloud_shadow(float world_to_map[16], unsigned *tex);
/* ~True Cloud Shadows (docs/PORTING.md "Cloud shadows that follow the clouds (port choice)"): on (with ~Cloud Shadows,
   read once a run); the radius of the sun's disc at the clouds' height on this frame's map (its coordinates: a share of
   its span), 0 none. */
int sky_true_cloud_shadows_on(void);
float sky_cloud_shadow_penumbra(void);
/* The drops on the screen (~Raindrops On Screen): over the main view just drawn (x, y, w, h: its viewport, y from the
   screen's bottom), speed the watched car's (m/s), cockpit 1 in a cockpit view (none elsewhere: the screen dries at
   once); the drops' time is the scene's (sky_scene_time). */
void sky_drops_draw(float x, float y, float w, float h, float speed, int cockpit);
/* A quad over the bound viewport (its position -1..1, uv 0..1) with the sky's program bound (shader_sky_kind_bind):
   the screen passes of others (the beams in the air, lights.c). */
void sky_screen_quad(void);
/* The view about to be drawn is the cockpit of a closed car (the pit crew's rule: a body part above a front tyre,
   spin_car_kind 0): the rain's streaks keep out of its cabin (the nearest cylinder, 2 m, left out) and the drops on the
   screen are drawn only where the picture shows the outside through its glass (the scene beyond 2 m: never on the
   cabin's inside); an open car's drops stay on the whole screen (the visor). Set by race.c before each main view. */
void sky_cabin(int closed);
/* The "prof sky effects" line since the last one. */
void sky_fx_prof_line(char *out, size_t cap);
/* The sky's effects over the world's picture this frame (~Sky Haze, ~Sun Shafts, ~Lens Flare, ~Auto Exposure, ~Sky
   Grading; docs/PORTING.md "The sky's effects (port choices)"): the main view's `views` pictures just drawn (rect: x,
   y, w, h each, y from the screen's bottom, in the order drawn: the centre last), given to the backend (gfx_post)
   before the world's part of the frame ends, with the colour grading's inputs (inside: the camera in the car, race.c
   race_camera_inside). Nothing without the dynamic sky and its light, or with every one off. */
void sky_post_frame(int views, const float *rect, int inside);
/* The port's rain in the air (~Rain Streaks): sky_rain_streaks_on, the choice on and the machine able (or not tried
   yet: the game's drops are then not drawn, particles.c); sky_rain_draw, after a view's blended buckets (its depth
   tested): streaks on four cylinders about the eye along the drops' way, lit by the scene's ambient and sun, in its fog
   (view: world -> eye; main_view 1 for the main view, whose eye gives the camera's velocity and turn);
   sky_camera_velocity, that velocity (m/s, smoothed); sky_camera_turn, its turn (rad/s about the world's axes,
   smoothed); the "prof sky rain" line. */
int sky_rain_streaks_on(void);
void sky_rain_draw(const float eye[3], const float view[16], const float ambient[3], const float sun[3], const float fog[4], const float fog_color[3],
                   int main_view);
void sky_camera_velocity(float v[3]);
void sky_camera_turn(float w[3]);
/* The wind at the ground (m/s, x and z): a third of the clouds' wind, as the rain's streaks and the spray take it. */
void sky_ground_wind(float w[2]);
/* The time of the scene drawn for the effects that move with it (the rain's streaks, the drops on the screen, the
   splashes and the spray): replay 0, the sky's clock (the game's time of the frames); 1, while a replay plays, t the
   replayed moment's time (race.c, as it publishes the frame's state): they follow the replay's speed, stand still at
   its pause and start again from a seek (PORTING "The cars' spray: drops thrown by the wheels (port choice)"). */
void sky_scene_time(int replay, double t);
/* That clock now (s): the effects' own time (the wet look's rings, track.c). */
double sky_scene_clock(void);
/* ~Rain Splashes: the cars of the frame (race.c, as it prepares the views: id 0 the player, 1 + i the AI i), their place
   and turn and, with ~Spray Drops, their tyres and box (splash.h SplashCar): their velocity is taken from their places
   on the scene's clock (sky_scene_time), for the spray behind them, drawn with the rain (sky_rain_draw). */
struct SplashCar;
void sky_spray_car(const struct SplashCar *car);
void sky_rain_prof_line(char *out, size_t cap);
/* ~Puddles (PORTING "Standing water, puddles and aquaplaning (port choices)"): the puddles of ~Standing Water's map,
   prm (sky_puddle_params: x 1 when drawn, 0 none (no map, or the choice off); y the road's texture depth, mm; z the edges'
   noise, mm; w its size, m); sky_puddle_at, the puddle at a world point (0..1): where the map's water (water_depth) rises
   above the texture, its edge moved by a fixed value noise (integer hashes), the same as the programs', for any reader
   (it never writes). */
void sky_puddle_params(float prm[4]);
float sky_puddle_at(float x, float z, const float prm[4]);
/* For the log: the session's sky (one line). */
void sky_status(char *out, size_t cap);
/* Test word "skytest=C,K,S,A" (autotest.txt): coverage and kind forced (< 0 the weather's), a lightning every S s (S < 0:
   a bolt held on, -S seconds of thunder away toward the azimuth A, degrees from the world's x toward its z). */
void sky_test(float coverage, float kind, float lightning_every, float azimuth);
/* Test word "skylayers=M" (the dynamic sky's pictures, layer by layer): bit 1 SKYBOXI's own meshes left out (track.c
   track_test_sky_layers), 2 the middle layer, 4 the high layer, 8 the low layer (the volume) and its shadows. */
void sky_test_layers(int mask);
/* Test word "skylayer=MC,MK,HC,HS": the middle layer's coverage and kind, the high layer's coverage and streaks forced
   (< 0: the session's regime's). */
void sky_test_layer_values(const float v[4]);
