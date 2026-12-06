/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "common.h"
#include "weather.h"

/* World space is the game's own (left-handed, +y up); the view matrix mirrors it for GL. */
typedef void (*TrackProgress)(void *ctx, float fraction, const char *what);
typedef void (*TrackExtra)(void *ctx);

int track_load(const char *gdb_path, TrackProgress progress, void *ctx);
void track_unload(void);
int track_loaded(void);
const char *track_status(void);
/* AIW [GRID] slot: position and yaw (radians, game convention). */
int track_grid_count(void);
int track_grid(int index, float pos[3], float *yaw);
/* The start location of the session (StandingStartLoc, FormationStandingStartloc or RollingStartLoc by the start's
   type, 0 outside a race): not 0, the slots [GRID] gives are taken from [ALTGRID] (track_grid). */
void track_set_start_loc(int loc);
int track_start_loc(void);
/* AIW [PITS] per team (TeamIndex): the pit stall and garage spots 0..2; 0 when the location is not set. */
int track_pit(int team, float pos[3], float *yaw);
int track_pit_valid(int team);
/* rF's pit dressing: the given pit (-1 for none) opens its PDOOR and shows its PTENT and PITBOX, the others the reverse. */
void track_occupy_pit(int team);
/* Same dressing for every listed team at once. A team listed here is occupied. */
void track_occupy_pits(const int *teams, int count);
/* Opens one pit (door off, tent and box on) and leaves every other pit as it is. */
void track_open_pit(int team);
/* Pit boxes that take a car's map (spec_modeles_voiture 6.4.4): pit p has instance PITBOX(p+1) and the track draws a
   material named exactly PITBOX(p+1). A shared PITBOX material (Brianza_JR) is not one. */
int track_pitbox_any(void);
/* The game's pit crew and lane worker (pitcrew.cpp, spec_stands 8.2 to 8.4): TRACK_ACTOR_CREW (STARTBOX.GMT, from Pitcrew
   Detail 2), TRACK_ACTOR_LEFT and TRACK_ACTOR_RIGHT (TRACKWORKERLEFT / RIGHT.GMT, from 1), loaded with the scene from
   PitsDir's PITS.MAS; track_actor: loaded; track_actor_pose: shown or hidden at a pose (turn as rows, then the place). */
enum { TRACK_ACTOR_CREW, TRACK_ACTOR_LEFT, TRACK_ACTOR_RIGHT };
int track_actor(int which);
/* "prof pitcrew:" (port tool): the actors loaded, the instances, draws and triangles drawn, their time, per frame. */
void track_actor_prof_line(char *out, size_t cap, int frames);
void track_actor_pose(int which, int shown, const float pos[3], const float rot[9]);
/* The port's animated pit crews (crew.h): a point within the game's crew's LOD distance (STARTBOX.GMT's LODOut, as its
   instance would be drawn, Track LOD bias in) of an eye, margin metres more: an AI car's crew is posed only then. 1
   without the game's crew or its LOD. */
int track_crew_near(const float c[3], const float eye[3], float margin);
/* The grid hostesses (spec_mods_seuls 8): their four models were read with the track (GRIDGIRLA, B, C, GGIRLSIGN: model
   0 to 3); each model's lowest vertex height; the poses of one model (turn rows then place, 12 floats; n 0: none); the
   sign's WCNUMBER (0) or WCFLAG (1) map, the first of the names found (0: none, the game's message logged). */
int track_grid_girls_ready(void);
float track_grid_girl_low(int model);
void track_grid_girls_pose(int model, const float (*poses)[12], int n);
int track_grid_sign_map(int which, const char *const *names, int n);
/* The pit exit's objects of Autopit's hold under red (spec_stands 8.6): the XPITOUT instance and the exit's light
   (PitLightOut), each at its instance's place; their count. */
int track_pit_exit_objects(float out[2][3]);
int track_pitbox_ready(int pit);
/* Puts the map in place of the base texture of every batch of material PITBOX(pit+1); it stays until the next one (or
   the track is unloaded). 0, or no such material: nothing changes. Returns the batches touched. */
int track_set_pitbox(int pit, unsigned tex);
/* The crew's and the lane worker's generic materials (spec_modeles_voiture 6.7): the slots of the game's table they use
   (bit s: slot s, spin_generic_slot), and the map put in place of the base texture of each of their batches of slot s
   (the player's car's, spin_player_slot_tex); it stays until the track is unloaded. 0: nothing changes. Returns the
   batches touched. */
unsigned track_actor_liveries(void);
/* Port tool (test word "actorlivery=NAME,SLOT"): the actors' material NAME taken as the generic material of SLOT (its
   VEH suffix or the game's name: pitbody, wcpitbody...), read at the next track's load; "" none. */
void track_test_actor_livery(const char *material, const char *slot);
int track_set_actor_livery(int slot, unsigned tex);
/* Racing line from the AIW. branch 0 is the lap; any other branch is a pit lane, a stall or a grid stub.
   x,y,z is the dry line E: wp_pos + wp_perp * the dry latitude. Every latitude (dry, in_lat, out_lat) counts from
   wp_pos. in_lat and out_lat are the inside and outside lines as the game puts them from E: wp_multipathlat (counted
   from E in the file) when wp_lockedLats locks them, else rebuilt from the road edges and LaneSpacing.
   along is the point's wp_score distance into the lap (0 near the timing line up to track_lap_length()).
   link is the WP_PTRS third value. pit_to, on a main point, is that link when it leads to another branch (the
   waypoint the game takes when the car has chosen that branch), else -1. */
typedef struct TrackPoint {
    float x, y, z;
    float along;
    int next, prev, link, pit_to, branch;
    float px, py, pz;
    float dry, in_lat, out_lat;
    float wet;          /* wp_path[1], the wet line's latitude from wp_pos (0 in every installed AIW) */
    float width_l, width_r;
    float far_l, far_r; /* wp_width third and fourth values (far left, far right), 0 when absent */
    float cut_l, cut_r; /* the cut track limits: the road's width plus wp_dwidth's cut margin (third, fourth value) */
    float coll_l, coll_r; /* wp_dwidth first and second values (collision left, right), from wp_pos; 0 when absent */
    float nx, ny, nz;   /* wp_normal, (0, 1, 0) when absent */
    /* The groove (spec_effets 11): wp_path[0] as the file gives it (from wp_pos), wp_groove_lat (from that line) and
       wp_galpha (the groove's alpha there, 0 without). */
    float path0, groove_lat, galpha;
    int locked;         /* wp_lockedLats: bit 1 the inside, bit 2 the outside */
    /* wp_wpse first value 1 or 7 (sub_41CFE0): the waypoint's speed event is the pit lane's limit, for good (one or two
       points of the pit branch in the installed AIWs, before the XPITIN line); no mark is ever posted on it. */
    int wpse;
} TrackPoint;
/* Header values the driver reads. Missing keys keep the AI database defaults. */
typedef struct TrackAi {
    float worst, mid, best;
    float range;
    float slow;
    float lane;
    float stiff[3]; /* AIBrakingStiffness, three components */
    float fuel_use; /* FuelUse: engine work of one lap, 0 when the AIW has none */
    int lines;      /* drivinglines: 1 (most AIW) = one line, passing by lateral bounds */
    int pit_path;   /* pitlanepaths, its first value (7 without the key): the driving line asked for in the pit lane
                       (sub_41CFE0 reads both values; the AI reads only the first, the second is never read) */
} TrackAi;
void track_ai(TrackAi *out);
/* The game's search grid of the scene (spec_collisions_joueur 25): a coordinate's cell is (int)((v - x0) sx), held in
   0..7 (likewise z). sx = sz = 0 without a valid extent. */
void track_search_grid(double *x0, double *sx, double *z0, double *sz);
int track_line_count(void);
/* The AIW header's pitlanes (0 when absent): the grid slots' one-point branches start after them (grid number +
   pitlanes, sub_41B270). */
int track_pitlanes(void);
/* The game's nearest waypoint to p (sub_41AEE0, spec_aides 7.8): from hint (last time's, -1 none) on by its next ones
   and back by its previous ones while the horizontal distance to wp_pos falls, kept when the point lies in its box
   (sub_4322E0: past its widths, road or collision, along the segments past 0.51 of their length, 3 m off its plane);
   else over every waypoint of the lap and the pit lanes (branch 2 only with pitlanes > 1) by a distance in which the
   height counts four times, the nearest when its box holds the point, else the one whose box is overshot least. road:
   the road widths instead of the collision widths (every call the game makes passes 0). -1 without waypoints. */
int track_nearest_wp(const float p[3], int hint, int road);
/* Port: a waypoint's x, z and branch as track_line (use_lat 0) or track_line_at (line point at lat) give them. */
int track_line_xz(int index, int use_lat, float lat, float *x, float *z, int *branch);
int track_line(int index, TrackPoint *out);
/* The point with its line point E at latitude lat from wp_pos instead of the dry line (the AI's wet blend, spec_meteo
   6.2): x,y,z and dry at lat, the unlocked inside and outside lines rebuilt from it, the locked ones where the file put
   them. */
int track_line_at(int index, float lat, TrackPoint *out);
/* The line adjustment's move (ai.c line_smooth, sub_41E7A0 as a landmark): line 0 puts the dry line's point of the
   waypoint at lat (from wp_pos), a locked inside or outside staying put; line 1 puts a locked inside at lat. Kept while
   the AIW is loaded. 0 when nothing moved. */
int track_line_move(int index, int line, float lat);
/* A new number at each AIW read: the lines are again as the file gives them. */
unsigned track_lines_serial(void);
/* The pit side byte (+0x68) of an AIW waypoint (sub_41ACB0): 1 when the pit lane it belongs to (branch 1..pitlanes)
   joins the lap on the negative side of the joined point's wp_perp, else 0 (and for any other point). */
int track_pit_side(int index);
/* The AIW's lap_length, the game's track length (results, automap, HUD flags, lap distance wrap). An AIW without
   the key (none installed) gets the dry line summed from point 0. */
float track_lap_length(void);
int track_garage(int team, int spot, float pos[3], float *yaw);
int track_pit_count(void);
/* GDB ReversePitOrder. */
int track_reverse_pits(void);
/* A numeric GDB key (RacePitKPH, FormationAndStart, Practice1Duration...), or fallback. */
float track_gdb_value(const char *key, float fallback);
/* GDB TrackType names an oval or a speedway: the series' oval rules (SafetyCarOvalMult...) apply. */
int track_is_oval(void);
/* AIW [TELEPORT] slot, for the "teleport to track" start of non-race sessions. */
int track_teleport(int index, float pos[3], float *yaw);
/* AIW [AUX] location: 0 the safety car's start on the track, 1 its place in the pits. */
int track_aux(int index, float pos[3], float *yaw);
/* Highest surface of the game's ground (hat.h, PORTING "Curved ground (the game's rule)") under (x, z) at or below
   y_hint: each triangle of the ground carries a surface of the second degree, lowered by its material's Sink; the
   height is that surface's, the normal the surface's there. */
int track_height(float x, float z, float y_hint, float *y, float normal[3]);
/* The same answer for the drawing's thread (spin's debris), without the steps' counters (simthread.h). */
int track_height_draw(float x, float z, float y_hint, float *y, float normal[3]);

/* TDF Sound= names, in this order. Then two hit classes that are not Sound= names (spec_circuits 3.5): a block with
   InsideColl/OutsideColl and no Sound= (its own collision files, the vehicle sound 51; rolling and skids stay dry),
   and a free object (cone, post, sign: VS_HIT_CONE, 50), which only the collision records carry; then another car
   (VS_HIT_CAR, 45 to 49, spec_contact 16.10), the collision records' too. */
enum {
    TERRAIN_SOUND_DRY, TERRAIN_SOUND_WET, TERRAIN_SOUND_GRASS, TERRAIN_SOUND_DIRT, TERRAIN_SOUND_GRAVEL, TERRAIN_SOUND_RUMBLE,
    TERRAIN_SOUND_GUARDRAIL, TERRAIN_SOUND_SOLIDWALL, TERRAIN_SOUND_TIREWALL, TERRAIN_SOUND_OWN_COLL, TERRAIN_SOUND_OBJECT,
    TERRAIN_SOUND_CAR
};

/* Effects a [FEEDBACK] block or the [LOOSE] section names with Reaction= (spec_circuits 3.6), bit 1 << type; their
   lines go to particles.c (rain, spray and the wet band drawn, spec_meteo 4). */
enum {
    TERRAIN_FX_DUST, TERRAIN_FX_DIRT, TERRAIN_FX_WHITESMOKE, TERRAIN_FX_TIRESMOKE, TERRAIN_FX_BLACKSMOKE, TERRAIN_FX_FLAMES,
    TERRAIN_FX_SPRAY, TERRAIN_FX_SKID, TERRAIN_FX_SOFTSKID, TERRAIN_FX_WETSKID, TERRAIN_FX_GROOVE, TERRAIN_FX_WETGROOVE,
    TERRAIN_FX_PARTICLE, TERRAIN_FX_SPARK, TERRAIN_FX_RAIN, TERRAIN_FX_WALLSKID
};

/* Terrain feedback from the track's TDF, matched on the surface's material name. A [FEEDBACK] block starts from the
   game's defaults (spec_circuits 3.2): Dry 0, no wet grip without Wet, Legal only with TRUE, CollFrict 0. A material
   with no block keeps the port's road (Dry 1, Wet 0.8: what the game does then is not known, spec 8.7). */
typedef struct TrackTerrain {
    float dry, wet;         /* grip multipliers */
    float resistance;       /* rolling resistance, per metre of tyre deflection */
    float bump_amp, bump_len;
    float sink;             /* Sink: the free objects' ground is the triangle + Sink + 2 cm (spec 4.4) */
    int legal;
    float coll_frict;       /* sliding friction against the car body */
    int sound;              /* TERRAIN_SOUND_* */
    int sparks, scraping;
    float wear;             /* Wear: tyre wear multiplier of the material (1 by default) */
    int snd_roll, snd_skid, snd_hit; /* the vehicle SFX's sound numbers of the block (17..23, 34..38, 40, 45, 51) */
    int hit_sound;          /* TERRAIN_SOUND_* of its hits: TERRAIN_SOUND_OWN_COLL (51) with InsideColl/OutsideColl,
                               else the Sound= name's (40 or 45, spec_circuits 3.5) */
    int wall_skids, filter_id;
    float top_speed;        /* 1 / max(TopSpeed, 1): where the dust is thickest */
    float spring, damper;   /* read, no reader in the game */
    unsigned reactions;     /* TERRAIN_FX_* bits */
    int fx_block;           /* the block's index for its reactions (particles_block), -1 without */
    char coll_file[2][40];  /* InsideColl, OutsideColl ("" none) */
    char road_file[2][40];  /* InsideRoad, OutsideRoad */
} TrackTerrain;
/* track_height() that also reports the terrain (the default road when the material has no feedback). */
int track_surface(float x, float z, float y_hint, float *y, float normal[3], const TrackTerrain **terrain);
/* track_surface for the steps' workers (stage E, physics.h phys_ai_ahead): the same answer (both ways of the query give
   it to the bit), reading only the track's grids and writing nothing of this module (no counter, no choice of way):
   several threads may ask at once, beside the steps' thread. terrain may be 0 (track_height's question). */
int track_surface_mt(float x, float z, float y_hint, float *y, float normal[3], const TrackTerrain **terrain);
/* The game's ground probe from a point (an AI wheel's hub, a placement point, a corner of the mesh of a player's
   tyre; spec_ia_pneus 3.8, spec_sol_hat 4): the ground triangle under (x, z) whose surface is nearest y, above or
   below, none higher than y + up, no limit downwards. *tri (1 + the triangle, 0 none) is the triangle this probe
   found last time, tried first and kept while (x, z) is in it and it is not higher than y + up, unless it lies over
   or under another triangle (the game's flag); it goes out as the triangle found (0: none, then 0 is returned, *y and
   normal are not written and *terrain is 0). y_out: the surface's height (Sink in it), without the material's relief.
   Counted with track_surface in "prof track:". track_ground_mt: the same answer, for the steps' workers (no counter,
   nothing written). */
int track_ground(float x, float y, float z, float up, int *tri, float *y_out, float normal[3], const TrackTerrain **terrain);
/* Test word "watermap=H[,X,Z,R]" (port tool, ~Standing Water): the map's picture at the next track's load (track.c). */
void track_test_watermap(float rain, float x, float z, float r);
/* Port tool (test word "drymap=T1,T2,...[@X,Z,R]", ~Dry Line): the crop of the surface's pictures (R 0: the whole map);
   track_surface_picture writes one now, its file named with tag (race.c, at the word's times). */
void track_test_drymap(float x, float z, float r);
void track_surface_picture(const char *tag);
int track_ground_mt(float x, float y, float z, float up, int *tri, float *y_out, float normal[3], const TrackTerrain **terrain);
/* The same probe as the player's tyres ask it for the points of their lattice and under their contact (sub_5541F0;
   spec_sol_hat 4.3): the triangle of last time is kept even when it lies over or under another (track_ground does not
   keep such a triangle: the game's flag). The steps' thread only; track_ground_any_mt: the same answer for a worker
   (the player's tyres on two threads: no counter, nothing written). */
int track_ground_any(float x, float y, float z, float up, int *tri, float *y_out, const TrackTerrain **terrain);
int track_ground_any_mt(float x, float y, float z, float up, int *tri, float *y_out, const TrackTerrain **terrain);
/* 1 when a triangle track_ground or track_ground_any gave (1 + its number) lies over or under another one (the game's
   flag: track_ground does not keep it as the triangle of last time). */
int track_ground_flagged(int tri);
/* The re-simulation's numbers of the grounds' materials (multiplayer, netreplay.c; physics.c phys_rp_take): 0 none, 1 the
   port's road (a material without a block), 2 + n the scene's n-th; -1 a material that is not the scene's. And back:
   the material of a number (*ok 0 when the scene has none of that number). */
int track_terrain_number(const TrackTerrain *t);
const TrackTerrain *track_terrain_by_number(int n, int *ok);
/* First collision surface met going from a to b: fraction along the segment and the surface normal facing a. */
int track_collide(const float a[3], const float b[3], float *t, float normal[3], const TrackTerrain **terrain);

/* Timing and pit triggers from the SCN (Response=VEHICLE,TIMING / PITSTOP instances). */
enum { TRIGGER_FINISH = 1, TRIGGER_SECTOR1 = 2, TRIGGER_SECTOR2 = 4, TRIGGER_PITIN = 8, TRIGGER_PITOUT = 16, TRIGGER_N = 5 };
int track_triggers(const float a[3], const float b[3]);
/* The first cut of each line of want (TRIGGER_* bits) that the segments s -> ends[i] meet, in the game's order (a trigger
   instance's triangles in their order, each against the segments in theirs: sub_5DD440, sub_5DC880, whose first cut
   sends the response the scoring takes, sub_5E1410): out[k] for the bit 1 << k, the segment's index and its triangle's
   plane (unit normal, the cut point). Returns the bits found. */
typedef struct TrackTriggerCut {
    int seg;
    float n[3], p[3];
} TrackTriggerCut;
int track_trigger_cuts(const float s[3], const float (*ends)[3], int n, int want, TrackTriggerCut out[TRIGGER_N]);
/* Port tool: the "prof track:" line, the physics' queries of the track per frame since the last call. */
void track_prof_line(char *out, size_t cap, int frames);
int track_has_triggers(void);

/* Vertical FOV (degrees) and near plane for the next track_draw only; 0 keeps the SCN view's. */
void track_set_lens(float fov_y, float near_plane);
/* Camera far clip plane and LODMultiplier for the next track_draw (0 keeps the SCN view's far plane): LOD
   distances of the track and the cars are multiplied by lod_mult. */
void track_set_view_range(float far_plane, float lod_mult);
/* The far plane of the loaded SCN's view MAINVIEW (its ClipPlanes), 0 without one: the game gives it to every vehicle
   camera, whose .cam keeps only its near plane (spec_reglages 4.1). */
float track_main_view_far(void);
/* Rear-view mirror lens for the next track_draw: both FOVs, clip planes (0 keeps the SCN rearview's), LOD scale 0.5. */
void track_set_mirror_lens(float fov_x, float fov_y, float near_plane, float far_plane);
/* Car up axis for the next track_draw, so the view rolls with that vehicle.
   Null, or never calling it, keeps the horizon. Consumed by that draw. */
void track_set_camera_up(const float *up);
/* The main camera of the frame (spec_ciel 2.2): the sky is put over it once a frame, for the rear view too. */
void track_sky_camera(const float eye[3]);
/* The scene's group method of the frame (Group=, spec_scene_reflets 6), set by the camera as the game's cameras set it
   at each frame: 0x2000 (Dynamic) for the trackside cameras (sub_43B2B0), 0x1000 (LinkSingle) for the car's cameras
   (sub_43A4C0). Until a camera sets it, the SCN's GroupMethod. */
void track_group_method(int method);
/* eye/target in world space; extra draws dynamic objects with the world view matrix current. */
void track_draw(float x, float y, float w, float h, const float eye[3], const float target[3], TrackExtra extra, void *ctx);
/* The wiper tool's studio (wipertool.c, port tool; PORTING "The wiper tool (the port's own)"): a view without a track,
   whatever is loaded, over what the page drew there (its background): a neutral light (a soft sun from above, ahead
   and to the left, a strong ambient), no fog, no sky; a floor at floor_y with a grid of 0.5 m lines (to `grid` m from
   the centre) and the car's shadow on it (a soft ellipse about shadow[0], shadow[1] of half sizes shadow[2],
   shadow[3]); then `car` draws the cars (opaque, with the world view current), then their blended parts. The eye's up
   (have_up 0: level with the horizon), the vertical field (degrees). */
typedef struct TrackStudio {
    float eye[3], target[3], up[3];
    int have_up;
    float fov_y;
    float floor_y, grid;
    float shadow[4];
} TrackStudio;
void track_studio_draw(float x, float y, float w, float h, const TrackStudio *s, TrackExtra car, void *ctx);
/* The scene's reflection mappers (ReflectionMapper=, spec_scene_reflets 5.4): their maps drawn again where their rule
   asks, before the frame's views (outside any view), from the main camera (eye, target, up, its vertical field in
   degrees and planes); track_mapper_follow gives WORLDREF its car's place (sub_58D060: the car whose display mode last
   became 0 or 2; 0: none); track_mappers the scene's count. */
void track_mappers_frame(const float eye[3], const float target[3], const float up[3], float fov_y, float near_plane, float far_plane);
void track_mapper_follow(const float pos[3]);
int track_mappers(void);
/* Port tool (test word "rmapshow"): the HUD shows the maps' pictures; track_rmap_faces gives mapper k's (6 faces of a
   cube, else 1), 0 when not shown. */
void track_rmap_show(int on);
/* Port tool (test word "rmaptest"): a scene without a mapper gets a WORLDREF CUBIC one over its grandstands and pit walls. */
void track_rmap_test(int on);
/* 1 when the scene has a PLANAR reflection mapper (its plane's copies go into its map, not into the main view). */
int track_planar_mapper(void);
int track_rmap_faces(int k, unsigned out[6]);
/* 1 when the sphere meets the frustum of the track_draw in progress. 1 outside a scene, so the showroom is never dropped. */
int track_sphere_visible(const float center[3], float radius);
/* The headlights' pass (lights.c, spec_phares 6.4): 1 when every point lies outside one side of the view being drawn;
   the beam's receivers of the track drawn with the projection (the fixed lots the view draws and, for a beam that
   lights moveable objects, the free and turning objects), with the draws and triangles sent. */
struct LightsBeam;
int track_points_out_of_view(const float (*pts)[3], int n);
void track_project(const struct LightsBeam *lb, unsigned *draws, unsigned *tris);
/* Shadows (spec_ombres; shadows.c). The frame's sun as the shadows read it: the light's direction (towards the scene),
   the ambient and sun colours (0..1), whether the track has a time of day, day or night, the least sun angle's sine. */
typedef struct TrackShadowEnv {
    float light_dir[3], ambient[3], light_color[3];
    int tod_ok, day;
    float min_sine;
} TrackShadowEnv;
int track_shadow_env(TrackShadowEnv *e);
/* The scene's fog (in, out, density, mode) and its colour. */
void track_shadow_fog(float fog[4], float color[3]);
/* A caster of the track (its number given to shadows_add_track): the centre of its sphere now (0: not in the scene
   now), and its triangles drawn into the bound map with the basic program (black, alpha 1 or its base map's alpha). */
int track_shadow_caster_pose(int tc, float centre[3]);
void track_shadow_caster_draw(int tc, const float light_view[16]);
/* A shadow's receivers of the track drawn with its program (the pass of the view being drawn). */
struct ShadowProj;
void track_shadow_receive(const struct ShadowProj *p);
/* The frame's shadow maps (shadows_update) for the main view about to be drawn with this eye and target, its lens,
   range and up set as for track_draw; no pass may be open. draw_car: see shadows.h. Returns the maps made. */
int track_shadow_maps(float w, float h, const float eye[3], const float target[3], void (*draw_car)(int index, void *ctx), void *ctx);
/* The port's dynamic sun shadows (~Dynamic Shadows; PORTING "Dynamic sun shadows, cloud shadows and raindrops (the port's
   own)"): track_sun_shadows_on 1 while the choice is on and the machine has the cascades (or has not said yet);
   track_sun_shadows draws the frame's cascades about the main view's eye (its lens, range and LOD set as for its
   track_draw; no pass may be open), cars drawing the main view's cars into the cascade bound (race.c); the main view's
   track_draw then gives them to its programs. track_sun_prof_line: the "prof sun shadows" line since the last one. */
int track_sun_shadows_on(void);
void track_sun_shadows(const float eye[3], TrackExtra cars, void *ctx);
/* ~Rain Car Shelter (port.h; PORTING "Puddles, reflections, lamps in the rain and splashes (the port's own)"):
   track_car_cover_on 1 while the choice is on, the machine has the map (or has not said yet) and the main view's programs
   read the rain (the track wet or the rain falling); track_car_cover draws the frame's cars' cover map about the main
   view's eye (its lens, range and LOD set as for its track_draw; no pass may be open), cars drawing the main view's cars
   into it (race.c, spin.c's cover pass); the main view's track_draw then gives it to its programs. */
int track_car_cover_on(void);
void track_car_cover(const float eye[3], TrackExtra cars, void *ctx);
/* The main view's pictures for the cover map, before track_car_cover (race.c): eye 0 forgets them, then each picture's
   eye, target, up (0: level) and size, as its track_draw will take them (the lens and range set for it). While the map
   is drawn, track_car_cover_seen says whether a car (its bounding sphere) may give anything the main view shows: 0 when
   neither it nor anything under it is in sight of any of those pictures (then it is left out of the map, which only
   the main view reads); 1 otherwise, or with no picture given. */
void track_car_cover_view(const float eye[3], const float target[3], const float *up, float w, float h);
int track_car_cover_seen(const float c[3], float radius);
void track_sun_prof_line(char *out, size_t cap);
/* ~Wet Reflections (PORTING "Puddles, reflections, lamps in the rain and splashes (the port's own)"): after the main
   view (race.c, before the drops on the screen and the 2D), the screen's picture and depth copied when the ground is wet
   (or when want_copy: the drops' copy), the view's camera kept: the next frame's main view mirrors them. Returns the
   picture's copy (0 none); track_scene_copy_now gives it again in the same frame (0 when none was taken). */
unsigned track_scene_copy(float x, float y, float w, float h, int want_copy);
unsigned track_scene_copy_now(void);
/* ~Wet Mirror View (port.h PORT_WET_MIRROR_VIEW; PORTING "Puddles, reflections, lamps in the rain and splashes (the
   port's own)"): before the main view (race.c), while its ground is wet, the wet ground's own view: the main camera
   (eye, target, up: 0 level; its lens and range as track_set_lens and track_set_view_range take them) mirrored in the
   plane of the ground it looks at (where its axis of sight meets the ground, or the ground under the eye, the lower;
   fallback where neither answers), drawn into a target of its own w x h of the main view's size halved with a margin
   past its field (the scenery's details at half their distances, the cars by cars(ctx); no sky, no effects, no shadow;
   the animated maps step as without it), its depth copied: the main view's wet ground marches the reflected ray in it
   where the last picture holds nothing. 1 when drawn. track_wet_view_take: the views drawn since the last call, those
   that could not be (no target, no copy), their time on the processor (ms), the last plane's height. */
int track_wet_view(const float eye[3], const float target[3], const float *up, float fov_y, float near_plane, float far_plane, float lod,
                   float fallback, float w, float h, TrackExtra cars, void *ctx);
void track_wet_view_take(unsigned *views, unsigned *fails, double *ms, float *plane);
/* ~Wet Track Look's lines (race.c "wet:"; PORTING "Puddles, reflections, lamps in the rain and splashes (the port's
   own)"): the track's roads (the materials its TDF's paved and legal blocks name) and what draws them, once a load
   ("" without a scene); the materials drawn about a point (the fixed scene's batches whose box holds it within 0.5 m of
   their heights: the roads first, three at most; their count). */
void track_wet_survey(char *out, size_t cap);
int track_wet_ground(float x, float y, float z, char *out, size_t cap);
/* The depth buffer's value (0 near .. 1 far) of a point d metres before the eye in the last main view drawn. */
float track_view_depth(float d);
/* 1 while a track_draw is in progress (its extra callback draws the cars). */
int track_in_scene(void);
/* VisGroups run mask of the track_draw in progress (the rear view drops bit 32 with Rearview Cull), ~0 outside one. */
unsigned track_run_mask(void);
/* Once per frame, the frame's duration: updates Auto Detail Framerate's factor f (1 while the key is 0), which
   scales the main view's LODMultiplier and far plane and the number of visible cars (spec_perf 2.5). */
void track_detail_frame(float frame_dt);
float track_detail_factor(void);
/* Test word detail=F of autotest.txt: f held at F (0 lets the game's rule run). */
void track_test_detail(float f);
/* Test word hatdump of autotest.txt: the ground's build written to hatdump.bin of the port's folder (tools/hatcheck.py). */
void track_test_hat_dump(int on);
/* Port tool, the track survey (test word "tracksurvey"; apps.c apps_track_survey, tools/tracksurvey_diff.py):
   track_survey_begin(1) before a track_load keeps what the scene's reading made of each instance, each MeshFile line,
   the file window and the maps asked for; track_survey_write then writes them, with the AIW's places, through out (one
   line a call), and gives the counts below; track_survey_begin(0) forgets them. */
typedef void (*TrackSurveyOut)(void *ctx, const char *line);
typedef struct TrackSurveyCounts {
    int instances, mesh_lines, read, loaded, absent, unread, empty, lines_absent;
    int windows_missing, maps, maps_missing, maps_unread;
    int coll_insts;
    int nodraw[4];          /* collision instances drawn by none of their meshes, practice / qualifying / warm-up / race */
    int nodraw_why[6];      /* of those (any session): the SCN's own (Render, Visible, ShadowObject), its session's VisGroups
                               alone, a timing trigger's name, its drawn meshes not loaded, drawn only as a far LOD, other */
    int places, no_ground, under_ground, in_walls, on_objects, off_path;
    int path_points;        /* the AI's path points the port keeps */
} TrackSurveyCounts;
void track_survey_begin(int on);
void track_survey_write(TrackSurveyOut out, void *ctx, TrackSurveyCounts *counts);
/* Test word "carsolo" (port tool, the site's pictures of a car; race_test_car_solo): the main view draws the cars
   alone, without the sky, the scene, the crew, the effects, the shadows' and the beams' passes and the fog, over a
   background black and white in turn from one picture to the next. */
void track_test_car_solo(int on);
/* Test word "sunread=0" (port tool, the measures of perf/sun-shadows: PC manual "The performance lines of the
   journal"): the sun's cascades drawn as always but not read by the main view's programs (its shadows gone), so that
   the card's time of the view with and without their reading tells what the reading costs. */
void track_test_sun_read(int on);
/* Test word "skylayers=M" (sky.h sky_test_layers): bit 1 leaves SKYBOXI's own meshes out (all but the SKY dome). */
void track_test_sky_layers(int mask);
/* Multiply a distance squared by this before comparing it to LODIn^2 / LODOut^2: 1 / m^2, m = the camera's
   LODMultiplier x f in the main view, 0.5 in the rear view. */
float track_lod_bias(void);
/* The vertical field (degrees) a view of the scene gets with the lens `fov_y` (track_set_lens: its own above 1 degree,
   else the scene's). */
float track_lens_fov(float fov_y);
/* The view of the scene being drawn (column-major): the cars drawn inside it start from it (spin.c). */
const float *track_view_mv(void);
/* Starting gantry (0 off, 1 reds lit of count, 2 green) and whether the pit exit is closed. */
void track_set_signals(int start_mode, int start_lit, int pit_closed);
/* The steward's lamps (spec_circuits 11.2; sub_487D30, sub_489470 as landmarks): the ovals' CautionLight<NN> /
   CautionGlow<NN> (0 off, 1 the caution, 2 the session stopped) and the pit entry's PITLIGHTIN / PITGLOWIN (1 from the
   session's start). Put on at the next frame's track_publish. */
void track_caution_lights(int state);
void track_pitin_lights(int state);
/* The number pylon's picture (pylon.h): the scene's batches whose base map is ScoreboardBackground show it. */
void track_set_scoreboard(unsigned tex);
/* One line for log.txt (spec_circuits 11): animated batches, clocks, draws and steps since the last call, lamps. */
void track_anim_note(char *out, size_t cap);
/* A number that changes at each view track_draw begins (the cars' animated maps step once per view). */
unsigned track_view_serial(void);
/* GDB RaceLaps / RaceTime (minutes), 0 when the track leaves them to the series. */
int track_race_laps(void);
float track_race_minutes(void);

/* The GDB is a tree (spec_circuits 2.1): track keys are those of its head block only (the block named after the track);
   Weather, Qualifying, RaceEvents... are read by their own readers. track_gdb_value reads a number of the head block,
   track_gdb_text its text, track_gdb_tuple the numbers of "(a, b, c)" (count read, 0 without parentheses). */
int track_gdb_text(const char *key, char *out, size_t cap);
int track_gdb_tuple(const char *key, float *out, int n);
/* The session's sub-block of the GDB's Weather block (spec_circuits 2.3, spec_annexes_physique 6.7), for the weather
   modes 4 and 5 only: that session's (0 test day, 1-4 practice, 5 qualifying, 6 warm-up, 7 race), else its fallbacks
   (practice 1 and race: qualifying; practice 2: practice 1 then qualifying; practice 3 and 4: qualifying then
   practice 1; qualifying: practice 1; warm-up: race then qualifying). Conditions (0 without), the wetnesses
   (TrackWetness, OnPathWetness, OffPathWetness; 0 without, w_off raised to w_on), AmbientTemp (20 without), TrackTemp
   (AmbientTemp + 1.5 without) and its Minute / Lap steps (Conditions, AmbientTemp; a Lap counts 92 s). Returns 1 when
   a block was found. */
int track_weather_block(int session, float time_scale, float lap_s, WeatherBlock *out);
/* The TDF's own collision sounds (InsideColl / OutsideColl of the first block that has them), "" without. */
const char *track_coll_sound(int outside);
/* The TDF's own rolling sound (InsideRoad / OutsideRoad, the vehicle sound 23), "" none. */
const char *track_road_sound(int outside);
/* The scene's sounding objects (spec_son 7), 0 past the last: the SCN's Special2 type of an instance (1 crowd, 2 air
   horns, 5 echo, 6 public address, 7 pit horn), or 100 for the start lights; the centre of its first mesh. */
int track_sound_object(int index, int *type, float pos[3]);

/* VisGroups while running (spec_circuits 1.6): an instance is drawn when all its bits are in the run mask. Session start
   (0 test day .. 7 race): 64 on in qualifying, warm-up and race; 128 off in qualifying; 256 off in warm-up and race;
   4096 off in warm-up; outside 0..7, 64, 128 and 256 off. Day sets 512 and clears 1024, night the reverse. The rear
   view also clears 32 with Rearview Cull. */
void track_set_session(int session);
void track_set_daylight(int day);
/* Time of day (spec_shaders 5.6, 5.9; spec_meteo 2): hours since midnight and day of the year (1..365). In a session
   the hours are the weather's (weather_day_hours, spec_annexes_physique 6.4: one clock for the sky, the light, the day
   and night VisGroups and the weather) and the day track_day_of_year's, worked out at every frame by track_animate.
   The game's sun (spec_meteo 2.2: RaceDate's fraction of the year, Latitude, NorthDirection) gives the light's
   direction (P_x, -|s|, P_z) and its height s, which picks the state among night, sunrise or sunset (morning or
   afternoon) and day with SkyBlendSunAngles / SkyBlendRange, and blends the GDB's <State>AmbientRGB,
   <State>DirectionalRGB and <State>FogRGB (the game's defaults without them) into the scene's ambient, sun and fog
   colours, in place of the SCN's; the sun above the horizon sets the day's VisGroups (track_set_daylight), under it
   the night's. The animated sky stages show the game's sequence case and the blend of their second stage (spec_meteo
   2.4). Without Latitude the SCN's colours and sun stay and it is day. The GDB's values are read once per track. In a
   session the fog follows the weather (spec_meteo 3.4) at every frame too. */
void track_set_time(float hours, int yday);
/* The GDB's RaceDate as a day of the year (March 21 without the key, the game's default): the one date of the sun. */
int track_day_of_year(void);
/* The game's sun's frame (spec_meteo 2.2) for the simulation's reading of the sun (race.c, ~Sun Drying): the Latitude and
   the NorthDirection (radians) and the year's fraction of the RaceDate; 0 before a track is loaded. */
int track_sun_frame(float *lat, float *north, float *year_f);
/* The sun's brightness after the last track_set_time: |directional colour| (0..1 a channel; sqrt 3 in full white,
   spec_meteo 2.3), read by the AI headlights. The GDB's HeadlightsRequired. */
float track_brightness(void);
int track_headlights_required(void);
/* The sine of the sun's true height (the game's sun, spec_meteo 2.2) after the last track_set_time; 1 without a time
   of day. The GDB's ambient and directional colours of a state of the hour (0 night, 1 sunrise, 2 day, 3 sunset; the
   game's defaults without the keys). */
float track_sun_sine(void);
void track_tod_colours(int state, float amb[3], float sun[3]);
/* The weather's mist (~Beam In Air): the extinction (1/m) the scene's fog has now above the track's own dry fog (its
   SCN's planes: the track's haze, its picture's depth), from the planes and the mode as drawn (the AIW's intermediate
   and downpour planes, the port's sky's rain); *now (when given) the fog's whole extinction now. */
float track_fog_mist(float *now);
/* The clouds' maps of the scene (spec_ciel 4.2: the names drawn for WCCLOUDS and WCCLOUDR, "" none), as the replay
   records them (class 1, sub-type 5); a replay's other names swap the WCCLOUD materials' maps at once (sub_5C19F0). */
void track_cloud_maps(char *s, char *r, size_t cap);
void track_cloud_maps_set(const char *s, const char *r);
/* The scene's light of the frame: ambient and sun colours (0..1) and the light's direction (where it goes). */
void track_light(float amb[3], float sun[3], float dir[3]);
/* The weather's fog of the frame (spec_meteo 3.4): start, end, density. */
float track_fog_end(void);
void track_fog_planes(float out[3]);
/* A map through the scene's files (the SCN's MAS window), during track_load only (the effects' textures). */
unsigned track_texture(const char *name, int keep);
/* The scene's one registry of textures (spec_materiaux_textures 2): a car's texture of the same name (key "base#kind",
   lower case, without the extension: #N a base map of frame N, #s another stage's map, #cube a cube map) that the
   track made first is the track's. track_borrow_tex gives it (0 none) and counts the car's hold; track_return_tex lets
   it go (1 when it was the track's), freeing it once the track has gone. */
unsigned track_borrow_tex(const char *key);
int track_return_tex(unsigned tex);
/* 1 when the scene's registry holds a texture of that key (no hold taken): the kind a car's stage of that name gets
   (spin.c tex_kind_of). */
int track_tex_known(const char *key);
/* For the log: the fog's states, the AIW keys read without effect in 1.255, the effects. */
int track_weather_summary(char *out, size_t cap);
/* The TDF block of a terrain (its index for particles_block), -1 for the port's default road. */
int track_terrain_block(const TrackTerrain *t);
/* Seconds of the ROTATE animations (spec_circuits 1.8): the session's clock moves them. */
void track_animate(float dt);
/* Before a drawing, while the steps do not run: the animation clock, and the light, fog and sky the steps left
   pending when they ran beside the drawing (simthread.h). */
void track_publish(void);

/* GPU memory budget (port, glview.h): once the cars of a race load are in. The track's maps the budget had reduced
   are loaded again at a better level when room is left; the scene's files are then closed. */
void track_textures_finish(TrackProgress progress, void *ctx);

/* Port, load peak of the newlib heap: the block the scene's lots were built in stays reserved while the track is
   loaded, and takes the big files read later (the GMT of a car: up to 22 MiB with RallyWorld's safety car), so that
   they no longer need a hole of their own size in the heap. alloc gives 0 for a small block or without room (the
   caller then uses malloc); free takes a block from either. */
/* Port measuring tool: the "~GPU Test" value of the frame being drawn (track.c). */
int track_gpu_test(void);
void *track_scratch_alloc(size_t bytes);
void track_scratch_free(void *p);
/* 1 when the block is one of the track's block for big files (track_scratch_alloc), 0 for a heap block. */
int track_scratch_holds(const void *p);
void track_scratch_note(char *out, size_t cap);
