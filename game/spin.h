/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "deform.h"
#include "wiperfile.h"

typedef struct SpinUpgradePick {
    const char *type;
    int level;
} SpinUpgradePick;

/* Installed upgrade levels pick which GEN tokens are fitted, as in the garage. */
int spin_sync(const char *veh_path, const SpinUpgradePick *picks, int pick_count);
/* Port tool, test word "matsurvey" (apps_material_survey): spin_survey_begin before a car's load, spin_survey_end after
   it writes what the load made of its materials through log (one line a material: how its shader came to the program
   drawn, shader_survey; its drawn level's stages, the maps not found, those found and not read with their kind, the
   stages no texture or no sampler reaches) and
   fills the car's counts. */
typedef struct SpinSurvey {
    int materials;       /* the car's materials (by name) */
    int below;           /* drawn below the level their shaders ask for */
    int basic;           /* drawn without a program */
    int mask;            /* the SV_* reasons met (shaders.h) */
    int reason_mats[8];  /* materials met by each SV_* bit */
    int maps_missing;    /* texture files not found */
    int maps_unread;     /* texture files found, of a kind not read or cut short (spec_materiaux_textures 12) */
    int stages_empty;    /* stages of a drawn level whose map is not found or not named */
    int stages_unbound;  /* stages of a mod program's level no sampler of the port reaches */
    int registry;        /* materials drawn with the definition of an earlier GMT of the same name */
    int cubes_flat;      /* cube stages whose file is a picture, not a cube map (drawn without it) */
    int cubes_dds;       /* cube stages whose file is a DDS that is not a cube map (the game's filled cube) */
    int cubes_2d;        /* cube stages whose name's texture a 2D stage made first (sampled as Direct3D samples it) */
    int flats_cube;      /* 2D stages whose name's texture a cube stage made first (not followed: drawn with its own) */
    int pose_moved;      /* meshes moved to their instance's pose (a pivot not their instance's), the largest move in mm */
    int pose_most_mm;
    int room_word;       /* the showroom car's shadow: 0 none, 1 written DYNAMIC, 2 written TRUE / STATIC */
    int room_self;       /* its own receiving parts that the scene's moving list holds (they take its map when DYNAMIC) */
} SpinSurvey;
void spin_survey_begin(void);
/* matsurvey: the meshes the last load laid out in their instance's pose (spin.c gen_poses), a line, and their count;
   *most_mm the largest move. */
int spin_pose_report(void (*log)(const char *line), const char *car, int *most_mm);
/* matsurvey ("matrace"): the model's steering wheel, the instance named WHEEL (sub_590CB0 finds it by its name,
   sub_5D3370), and whether the cockpit's view draws it (the mode's switches, dv_compute: it and every instance above it
   walked, sub_58D060): 0 no such instance, 1 drawn there, 2 not drawn there (a line naming the instances above it). */
int spin_wheel_report(void (*log)(const char *line), const char *car);
void spin_survey_end(void (*log)(const char *line), const char *car, SpinSurvey *out);
/* matsurvey ("matrain", PORTING "Rain on the cars (the port's own, after a clean-room spec)"): the rain on the cars of
   each race model loaded while it is on (spin_rain_survey before the load), a line of counts and a line of materials by
   cause (spin_rain_report): how each material's draws take the rain (their own program, the rain drawn over them by the
   backend, none: gfx.h gfx_prog_reads_rain), the parts its exposure leaves dry (outside, and of them those facing up
   over the body's middle; the cockpit's view's own), the cockpit open or closed, the cabin's glass and the windscreen's
   water. */
typedef struct SpinRainSurvey {
    int made;                                       /* the exposure made (0: the choice off, a renderer without it) */
    int mats, parts;                                /* the race model's materials and parts of its nearest level */
    float area;                                     /* their area (m2) */
    int own_mats, over_mod_mats, over_unlit_mats;   /* their programs: their own, drawn over (a mod's shader, the port's unlit) */
    int none_mats;                                  /* none */
    int light_mats;                                 /* lights: a lamp's glow, a part blended by adding its light (no water) */
    float over_area, none_area;
    int dry_out_parts, dry_up_parts, dry_in_parts;  /* dry by their exposure: outside, of them facing up over the middle, inside */
    float dry_out_area, dry_up_area;
    int open;                                       /* the cockpit open (rain_glass_prepare's rule) */
    float cock_mean;                                /* the cockpit's view's opaque parts' mean exposure */
    int glass_model;                                /* the glass's unwrap made */
    int glass_parts, glass_water, glass_mod;        /* the cabin's glass parts, with the windscreen's water, drawn by a mod's shader */
} SpinRainSurvey;
void spin_rain_survey(int on);
int spin_rain_report(void (*log)(const char *line), const char *car, SpinRainSurvey *out);
/* Port tool, test word "partsurvey" (apps_part_survey): what became of a car's meshes in the showroom, spin_parts_begin
   before its load (spin_sync), spin_parts_end after it: a line of counts and a line for each cause met, with its
   meshes. The causes of a mesh: */
typedef struct SpinPartSurvey {
    int meshes;     /* the GEN's MeshFile lines the showroom draws (not those it reads without drawing: Render=False...) */
    int parts;      /* their parts */
    int drawn;      /* the parts the showroom draws, its distance 5 m */
    int taken;      /* meshes a file of the showroom's lines gave, though the car's own window holds another (other bytes) */
    int missing;    /* meshes found nowhere in the window */
    int refused;    /* meshes found, not read as a GMT */
    int full;       /* the GEN's SearchPath / MASFile lines the window had no room for (MAS_SEARCH_PATHS, _MAS) */
    /* parts not drawn: */
    int empty;      /* no triangle */
    int off;        /* their instance switched off (a piece knocked off, the damage file's switch) */
    int vis;        /* their instance's visibility mask not in the run's */
    int cockpit;    /* drawn in the cockpit's view only */
    int bare;       /* blended without a texture */
    int lod_none;   /* outside their LOD range at 5 m and no other level of their instance drawn there */
    int lod_other;  /* outside it, another level of their instance drawn there (the game's LOD, not a loss) */
    /* the textures: */
    int tex_kept;   /* read from the window's own file though the pack's MAS of another folder, last in the window, holds
                       their <name>.DDS (spin.c texture_files: until 5 December 2026 that .DDS, the game's order) */
    int tex_cube;   /* of those, the cube of a cube stage (that 2D .DDS was the game's filled cube: magenta in a DXT3 or DXT5) */
} SpinPartSurvey;
void spin_parts_begin(void);
void spin_parts_end(void (*log)(const char *line), const char *car, SpinPartSurvey *out);
/* The player's race model of this VEH (its Graphics GEN), loaded in place of the showroom's before the physics reads
   the wheels from it: the car's LFTIRE..RRTIRE instances (spec_modeles_voiture 3.6), which a spinner GEN may not have
   (RALLYWORLD4.0 ROC2 GTONE_Spinner.gen and AUDIR18_spinner.gen are one body mesh). Its GEN tokens are those of the
   upgrade levels given (picks: the session's, the vehicle's list its HDV is merged with, phys_veh_levels); picks 0
   keeps the showroom's. Nothing when it is loaded with those levels. */
void spin_race_model(const char *veh_path, const SpinUpgradePick *picks, int pick_count);
/* The .rfm VehiclesDir override, root-relative like "GameData\Vehicles\rF3\"; empty or null restores Config.ini's.
   It picks the showroom scene (<VehiclesDir>vview.scn) and <VEHDIR>; takes effect on the next vehicle load. */
void spin_set_vehicles_dir(const char *rel);
int spin_draw(float x, float y, float w, float h);
/* The menu themes' car (port choice ~Menu Theme, docs/MODDING_THEMES.md): the showroom's car as spin_draw draws it (its
   model, livery, installed upgrades, lights, materials and reflections), without the showroom scene's own objects (its
   floor, the purchased / locked / not_purchased panels, its sphere) nor the floor's reflection, over what the page drew
   (the view clears its depth only). The camera is the theme's: yaw in degrees (auto_turn: the showroom's own turn, and
   the pointer's through spin_showroom_turn), its distance (0 the showroom's), its elevation in radians (has_elev, else the
   showroom's) and the height of the point it looks at above the car's origin (the showroom's 0.5 m). The showroom's own
   drawing is unchanged. */
typedef struct SpinCarView {
    float yaw;
    int auto_turn;
    float dist;
    int has_elev;
    float elev;
    float height;
} SpinCarView;
int spin_car_view(float x, float y, float w, float h, const SpinCarView *cv);
/* The showroom's turntable angle now (degrees). */
float spin_car_yaw(void);
/* The showroom turned by the game's mouse (~Touch Gestures off; spec_pc_video 9.8.10; sub_4E21F0, sub_4CD250, sub_4D5F70
   as landmarks), once a frame before spin_draw while it is shown: held, the left button drags it (pressed on the
   showroom, kept until its release); x, y the pointer in the menus' space, dt the frame's time. The car turns on its
   own at 0.5 rad/s plus the speed a drag gave it (half the pointer's x speed x 0.0003 rad a frame, fading by the frame's
   time, 0.05 at most, each frame), and a drag tilts the camera by 0.0055 rad per unit of y, between straight above and
   atan2(0.25, distance) under the car's height. right: the right button held on the showroom (since a press on it, until
   a release); misc: the player file's Miscellaneous (both buttons move the car, the right one the camera's distance, the
   left one tilts all the way round; sub_4D5F70). Without these calls (the Vita's finger) the showroom turns as before,
   0.35 degree a frame; the camera is the game's either way (5 m, 0.5 m above the car's origin, asin(-1/5) to start). */
void spin_showroom_turn(int held, int right, int misc, int x, int y, float dt);
/* Test word "spinyaw=DEG" (main.c, the showroom's pictures): the turntable held at that angle (degrees); < 0 turns. */
void spin_test_yaw(float deg);
typedef struct SpinWheels {
    float steer[4];
    float roll[4];
    float offset[4][3];
    /* The full physics' car (sub_588E20 with sub_56BBE0, full 1): each wheel's axle and its carrier's up axis, car
       space (phys_wheel_axes): the wheel drawn in its body's orientation (camber, toe, steering), its spindle in the
       carrier's, the pulled suspension turned by the carrier's camber. full 0: the AI's model (sub_588D50), the
       steering's turn about the vertical alone. */
    float axle[4][3], up[4][3];
    int full;
    /* The blurred images of the tyre instances (spec_objets_etat 2, sub_588A70): each wheel's spin, rad/s; spin_set 0
       when none is given (each image stays as it was). spin_gate 1 for an AI car (the game moves its images only
       within 400 m of the camera on the ground), 0 for the player's car and a replay. tread: the image of each wheel's
       TREAD materials, the car's compound (spec_objets_etat 3, sub_588B50: 0 dry, 1 intermediate, 2 wet, 3 monsoon) on
       the four, or each wheel's own with ~Tread Per Wheel (port.h). */
    float spin[4];
    int spin_set, spin_gate, tread[4];
    /* The port's animated pit crew (crew.h crew_wheel_carry): a wheel off its hub (carry_hide: its own place not drawn) and
       up to two places it is drawn at instead, each a placement (column-major) of the wheel's car-space vertices in the
       world, at rest (no steering, roll or travel): they do not follow the car once it leaves. Zero: the wheels as the
       car draws them. Only the tyre instances (corners 1..4) move, never the spindles. */
    int carry_n[4], carry_hide[4];
    float carry[4][2][16];
    /* carry_only: only those places are drawn, not the car (an AI car the frame does not draw, its crew holding its
       wheels at its stall: ~AI Pit Crews) */
    int carry_only;
    /* ~Hub Damage (port.h, the port's): each wheel's hub as big hits moved it, at the time drawn, in the car's axes: its
       shift along the car (m), its toe (about y, + the wheel's front to the right) and camber (about z, + its top to the
       right), rad. The pulled suspension follows them (its pull along the car and the hub's turn, where the game's follows
       the wheel across and up only). hub_fold: the caller folded the shift into offset and the toe into steer (a car
       without the full physics: the AI's model, a replay), so the wheel and its spindle take the camber too; without it
       the full physics' axle already holds both. All 0: the game's. */
    float hub_z[4], hub_toe[4], hub_cam[4];
    int hub_fold;
} SpinWheels;

/* The port's soft pieces (port.h ~Soft Pieces; PORTING "Pieces half torn off and soft bodies (port choice)"): the time
   drawn (the session's or the replay's), then each frame for each car drawn with the selected model (spin_use_body) its
   pose at that time (rows: its axes in the world), its pieces half torn off (PhysHub.semi), those knocked off
   (PHYS_GONE_* bits) and the halves the air tore off (PhysHub.cut, ~Part Torn Off By The Air): its soft pieces step and
   their buffers follow. The drawing only. */
void spin_soft_clock(float t);
void spin_car_soft(int car, float t, const float pos[3], const float rot[9], unsigned semi, unsigned gone, unsigned cut);
/* Port tool (log): the soft pieces' work since the last call, the selected model's pieces and their edges' lengths. */
void spin_soft_report(char *out, size_t cap);
/* Port tool (test word "piecelog"): the edges of each soft buffer written measured against its rest (spin_soft_report). */
void spin_soft_measure(int on);
/* The soft pieces in the replays (PORTING "Soft pieces in the replays and at the monitor (port choice)"): what the live
   drawing showed, recorded. spin_car_soft_capture, each frame after spin_car_soft (not in a replay): each group's state
   of each kind of car that changed past a few millimetres since its last record (at most 30 a second), or whose panels
   changed, made or given back, given to put as a record (SPIN_SOFT_REC_MAX bytes at most: its version, the group (byte
   1), the kind (byte 2, bit 2 the state on), its bodies, its time (float at byte 4), its panels' poses). spin_soft_play:
   a replay draws the records (nothing steps, the dents kick nothing); spin_car_soft_play, each frame for each car instead
   of spin_car_soft: each state made from get's records at the time drawn (the last at or before t, the next one and the
   share of the way to it; 0 none: the state at rest). spin_soft_save and spin_soft_restore keep the live states while an
   instant replay draws. spin_car_soft_reload: the car reloaded at the monitor, its pieces back at rest on it (the objects
   of its pieces and halves knocked off stay where they lie). spin_soft_rec_report: the records made since the last call
   and the time the records took, made or drawn (us; port tool, the log). */
#define SPIN_SOFT_REC_MAX 400
/* A record's key: its group times the kinds (3) plus its kind. */
#define SPIN_SOFT_KEY(rec) ((rec)[1] * 3 + ((rec)[2] & 3))
typedef void (*SpinSoftPut)(void *ctx, int car, const unsigned char *rec, int size);
typedef int (*SpinSoftGet)(void *ctx, int car, int key, float t, const unsigned char **a, int *asize, const unsigned char **b, int *bsize,
                           float *f);
void spin_car_soft_capture(int car, float t, SpinSoftPut put, void *ctx);
void spin_soft_play(int on);
void spin_car_soft_play(int car, float t, const float pos[3], const float rot[9], unsigned semi, unsigned gone, unsigned cut, SpinSoftGet get,
                        void *ctx);
void spin_soft_save(void);
void spin_soft_restore(void);
void spin_car_soft_reload(int car);
void spin_soft_rec_report(unsigned *recs, unsigned *bytes, unsigned *us);
/* Port tool (test word "wingshots"): each state of the car's soft pieces as drawn now (its bodies, the masks, the panels'
   mean offset and turn from their rest, the panels come off), to compare a replay with the live drawing. */
void spin_soft_digest(int car, char *out, size_t cap);

/* Tyre mesh centre and radius in car space, corner 0..3 = LF RF LR RR. */
int spin_wheel_geom(int corner, float center[3], float *radius);
/* The player's model's kind for the port's animated pit crew (~Pit Crew Car Kind): 1 an open-wheeler (no body part above
   either front tyre), 0 a closed car, -1 not measured; and the body's half width above the front tyres' tops at z (model
   frame, the slice of 0.1 m) from the height y up, -1 none; profile (optional): the slice's half width layer by layer. */
int spin_car_kind(void);
float spin_body_half_width(float z, float y, char *profile, size_t cap);
/* The same model's body (the pit crew's filler point): its highest point in the slice at z with |x| from x0 to x1
   (bins of 0.05 m), -1e30 none; its widest half width in that slice above the front tyres' tops, -1 none. */
float spin_body_top(float z, float x0, float x1);
float spin_body_side(float z);
/* The same model's box (every part of LODIn 0 but the scene's, wheels included), model frame: 0 not measured. */
int spin_car_box(float lo[3], float hi[3]);
/* The player's tyre corner 0..3 (LF RF LR RR) for the pit crew: its half width (half its x extent) and its nut (the
   outermost point of its meshes near the axle, from its centre outwards, the wheel gun's), model frame. */
int spin_wheel_shape(int corner, float *half_width, float *nut);
/* Same for an opponent body loaded by spin_load_body (0 = the player's model). */
int spin_body_wheel_geom(int body, int corner, float center[3], float *radius);
/* The same measures of a body's race model for the AI cars' pit crews (~AI Pit Crews): 0 the player's (the functions
   above); an opponent model of the player's GEN, or an empty slot, the player's too (as its wheels). */
int spin_body_car_kind(int body);
int spin_body_car_box(int body, float lo[3], float hi[3]);
float spin_body_top_of(int body, float z, float x0, float x1);
float spin_body_side_of(int body, float z);
float spin_body_half_width_of(int body, float z, float y, char *profile, size_t cap);
int spin_body_wheel_shape(int body, int corner, float *half_width, float *nut);

/* What the game's feeler generation reads from a race model (spec_contact 3.1 and 13; sub_5A1630 with sub_589620 and
   sub_5893A0), in the model's frame:
   - the box of the meshes of the root instance SLOT<ID>;
   - support points: the vertex lying furthest along a direction, of the root, of each LFTIRE, RFTIRE, LRTIRE, RRTIRE and
     of FWING and RWING (instances found by their exact name under the root).
   The directions, k_feel_dir in spin.c: 0..3 the corners LF RF LR RR (+1 or -1, 0, -1 or +1; +x is left, -z the front);
   4, 5 the top front feelers (-0.1 1 0) (0.1 1 0) and 6, 7 the same with FeelerFlags 8 (-0.5 1 -0.1) (0.5 1 -0.1);
   8, 9 the top rear ones (-0.1 1 0.8) (0.1 1 0.8) and 10, 11 with FeelerFlags 8 (-0.5 1 0.8) (0.5 1 0.8).
   Only the meshes of an instance with its best mark count: a mesh of LODIn 0 marks 4, or 2 as a shadow object (its
   shadow made), less 1 when it is a CollTarget; any other mesh marks 0, so an instance without a mesh of LODIn 0 counts
   them all. Meshes the port does not draw (Render=False, ShadowObject) are read for this too. A support point starts
   at the instance's origin (the model's for the root and the wings, a tyre's centre for a tyre) and takes a vertex only
   strictly further along the direction, the first of equals in file order. */
#define SPIN_FEEL_DIRS 12
typedef struct SpinFeelShape {
    int ok;                              /* the race model's root instance has meshes */
    float lo[3], hi[3];                  /* box of the root instance */
    float body[SPIN_FEEL_DIRS][3];       /* the root along every direction */
    int tyre_on[4];
    float tyre[4][3];                    /* each tyre along its own corner's direction */
    int fwing_on, rwing_on;
    float fwing[2][3];                   /* FWING along directions 0 and 1 */
    float rwing[4][3];                   /* RWING along directions 8 to 11 */
    double body_reach[SPIN_FEEL_DIRS];   /* how far the root's point lies along its direction (dot product) */
    double rwing_reach[4];               /* the same for RWING's along 8 to 11: the top rear feelers take the further */
} SpinFeelShape;
/* The shape of a body's race model (0 = the player's; an opponent model of the player's GEN reads the player's, as the
   wheels do). 0 when the model is not a race model or has no root instance with meshes. */
int spin_body_feeler_shape(int body, SpinFeelShape *out);
/* The collision hull of a body's race model (spec_contact 16.2): the triangles of the root instance's CollTarget meshes,
   drawn or not, whatever their LOD, in the order the game tests them (the meshes in file order, each one's own triangle
   list); idx three vertex numbers per triangle into verts (3 floats each, model frame); mesh_end[k] the end of mesh k's
   run. Read as the feeler shape is. Returns the triangle count (0: no CollTarget mesh, the car cannot be struck). The
   arrays stay the model's. */
typedef struct SpinHull {
    const float *verts;
    int vert_count;
    const int *idx;
    int tri_count;
    const int *mesh_end;
    int mesh_count;
} SpinHull;
int spin_body_hull(int body, SpinHull *out);
/* The cockpit info's BodySparks of a body's model (0 without the key or the file): sparks between two cars need both
   (spec_contact 17.4). Read as the hull is. */
int spin_body_sparks(int body);
/* The reflecting plane a car's GEN put in the scene (the last loaded one; ReflectPlane, spec_scene_reflets 5.1), 0 none. */
const float *spin_scene_plane(void);
/* The set of instruments (cockpit.h) of a body's model: 0 the player's car's. */
int spin_body_cockpit(int body);
/* The cockpit info's FlowCenter of a body's model (car space; (0, 0, 0) without it): spec_effets_restants 5. */
void spin_body_flow_center(int body, float out[3]);
/* Scale on the LOD distances of the next car drawn (Garage Detail); reset by the draw. */
void spin_set_lod_scale(float scale);
/* Car in world space; rot is column-major car axes. The caller's modelview holds the world view.
   ghost draws the body selected with spin_use_body (outside meshes only). */
void spin_draw_car(const float pos[3], const float rot[9], const SpinWheels *wheels, int ghost);
/* The pieces knocked off the next cars drawn (physics.h PHYS_GONE_* bits: the tyres with their spindles, the wings,
   DEBRISn): their instances, and those under them, are not drawn on the car; the damage file's ActivateInstance and
   DeactivateInstance switch when any is. Set before each car (0: none), its shadow too. */
void spin_set_parts_gone(unsigned gone);
/* A piece knocked off (its object, objects.c): the instance of the piece (PHYS_GONE_* bit) of the model selected as for
   spin_draw_car (ghost: an opponent's, spin_use_body), with those under it, where the object is (origin, column-major
   axes; its GMTs' own vertices about its pivot turned by them), seen as any object of the track. */
void spin_draw_piece(int bit, const float pos[3], const float rot[9], int ghost);
/* ~Part Torn Off By The Air (port.h): the half (1 low, 2 high along the piece's length) of a piece the air tore off, where
   its own object is (its origin the half's middle). */
void spin_draw_chunk(int bit, int half, const float pos[3], const float rot[9], int ghost);
/* Shadows (spec_ombres; shadows.c). A body's shadow (0 = the player's): the values of its caster's line with the
   blot's texture, the sphere of its mesh in the car's space; 0 when the model casts none (no caster in its top
   instance, or the PLR's Shadows leaves the moving shadows out). spin_shadow_draw_car draws the car's casters into the
   shadow map shadows.c has opened (the body selected and the camera set as for spin_draw_car);
   spin_shadow_receive draws the cars' receiving parts of the view with a shadow's program. */
struct ShadowSpec;
struct ShadowProj;
int spin_body_shadow(int body, struct ShadowSpec *spec, float centre[3], float *radius);
void spin_shadow_draw_car(const float pos[3], const float rot[9], const SpinWheels *wheels, int ghost);
void spin_shadow_receive(const struct ShadowProj *p);
/* A knocked-off piece with a shadow of its own (spec_ombres 1.4: Shadows 3 or more when it comes off): its caster's
   line, the centre of its box (about its object's origin, in its axes), half its diagonal; 0 when it casts none.
   spin_shadow_draw_piece draws its casters into the bound map (shadows_light_view() the view) at its object's pose. */
int spin_piece_shadow(int body, int bit, struct ShadowSpec *spec, float centre[3], float *radius);
void spin_shadow_draw_piece(int body, int bit, const float pos[3], const float rot[9]);
/* The pieces of a body's race model (0 the player's; physics.h PhysPartModel, at the vehicle's load): 0 when none is
   loaded. */
struct PhysPartModel;
int spin_part_model(int body, struct PhysPartModel *out);
/* A piece of a body's race model as its object takes it (objects.h ObjPartMesh): the instance's name, its first mesh's
   vertices and the 8 of its largest mesh the contact points take, about its pivot in its own axes, their box and the
   farthest vertex, its pivot (car space), whether it has a caster. The arrays are the model's (kept while it is
   loaded). 0 when the model has no such instance. */
typedef struct SpinPieceShape {
    const char *name;
    const float *first;
    int nfirst;
    const float *pts;
    int npts;
    float lo[3], hi[3], grid_r, pivot[3];
    int has_cast;
} SpinPieceShape;
int spin_piece_shape(int body, int bit, SpinPieceShape *out);
/* ~Part Torn Off By The Air (port.h): the half (1 low, 2 high along the piece's length) of a piece as its own object:
   its first mesh's vertices and contact samples on that side, about the half's middle (its pivot on the car). */
int spin_chunk_shape(int body, int bit, int half, SpinPieceShape *out);
/* Port tool ("parttest"): a piece of a body's race model (PHYS_GONE_* bit) and the centring of its instance at the load
   (spec_contact 18): its GMT's pivot and its centred origin (car space), whether its GMT has a turn, and the distance of
   each to the sides of the root's box (its upright faces, where the hits come from). 0 when the model has no such piece. */
typedef struct SpinPieceInfo {
    const char *name;
    float pivot0[3], origin[3];
    int turned;
    float edge0, edge;
    float body_lo[3], body_hi[3]; /* the root's box */
    float reach0, reach;          /* its farthest vertex from its GMT's pivot, from its centred origin */
} SpinPieceInfo;
int spin_piece_info(int body, int bit, SpinPieceInfo *out);
/* Inside a track scene the cars' blended parts wait for their draw bucket (spec_shaders 6.4): the track draws its
   buckets 4, 5 and 7, each followed by the cars' parts of that bucket; -1 draws what is left and empties the queue. */
void spin_draw_blended(int bucket);
/* Load this .veh Graphics GEN into a free opponent slot. 0 means draw the player's mesh
   (same Graphics file, or no free slot). Does not free the player, the cockpit or the debris. A GEN already loaded
   (an earlier car of the field, or the same car at an earlier session of the weekend) is taken as it is. */
int spin_load_body(const char *veh_path);
/* A field is planted (each session start, the race's grid): spin_bodies_begin marks every opponent model unused,
   spin_load_body and spin_body_keep mark the ones the field takes, spin_bodies_end frees the others. The game loads a
   car once for the weekend: a model the field keeps is not loaded again. */
void spin_bodies_begin(void);
void spin_body_keep(int id);
void spin_bodies_end(void);
/* The opponents drawn in a session (the field and the safety car): the livery sets keep room for each (ai_start, after
   spin_bodies_begin: the drawing is out of the models then). */
void spin_field_room(int cars);
/* Drop every opponent slot. The player's mesh stays. Called when the track is left. */
void spin_drop_bodies(void);
/* Port tool ("carsurvey", apps.c apps_car_survey): while a note is given, each lookup of a car's load is told to it, kind
   SPIN_SURVEY_*: a file of the GEN's window (where: its folder's path, or "<MAS path> : <member>"; 0 when the window has
   none), a texture (the first of its file names the window has; no texel is read while the survey is on: the texture
   stays unloaded), a livery's file, a SearchPath or MASFile line of the GEN (where: the folder or MAS taken; 0 when
   none; "FULL" when the window had no room left for it). 0: off. */
enum { SPIN_SURVEY_FILE, SPIN_SURVEY_TEX, SPIN_SURVEY_SKIN, SPIN_SURVEY_PATH, SPIN_SURVEY_MAS };
typedef void (*SpinSurveyNote)(void *ctx, int kind, const char *name, const char *where);
void spin_survey(SpinSurveyNote fn, void *ctx);
/* Port tool ("carsurvey"): a body's lamps as the game switches them (spec_phares): each instance of a lamp role, the
   glow mesh found for a head or brake lamp (mesh_light), its parts and their frames, whether the pair is complete; its
   rear-view mirrors (the parts drawing the scene's MIRROR); the port's projector lamps. The length written. */
size_t spin_survey_lamps(int body, char *out, size_t cap);
/* Select the body spin_draw_car will draw. 0 is the player. An empty slot falls back to the player. */
void spin_use_body(int id);
/* Height of the car origin above its lowest point (tyre contact). */
float spin_ground_lift(void);
/* Front of a body (lowest z of its outside box, model frame); 0 = the player's. */
float spin_front_z(int body);

/* Per-frame inputs of the light and glow meshes and the steering wheel, set before spin_draw_car. */
typedef struct SpinCarState {
    int headlights;
    float brake;         /* brake input 0..1; brake lights above 0.025 */
    float brake_temp[4]; /* Celsius, LF RF LR RR; disc glow over the HDV BrakeGlow range */
    int reverse;         /* gear == -1 */
    int rain_light;      /* RAINLIGHT lit now (image 1): the caller blinks it */
    int warning;         /* pace car warning lights / light bar */
    float steer;         /* -1 full left .. 1 full right */
    float wheel_range;   /* controller "Steering Wheel Range", degrees lock to lock; <= 0 uses 270 */
    int backfire;        /* the image of the BACKFIRE instance's animation (spec_effets 7.2), 0 at rest */
    int ai_driven;       /* the player's car driven by the AI (Toggle AI Control): the PLR's Steering Wheel does not apply */
    int glow_set;        /* a replay: the discs' glow it recorded (glow, 0..1), not brake_temp's */
    float glow[4];
} SpinCarState;
void spin_set_car_state(const SpinCarState *s);

/* SPIN_VIEW_COCKPIT draws what the game shows from the driver's eye: the COCKPIT instance, the steering wheel,
   arms, and (FrontWheelsInCockpit) the front suspension and wheels. SLOT, helmet, driver, windows, wings and
   debris stay out. Opaque meshes are back-face culled. Outside views show everything but COCKPIT. Detached
   debris shows in both. */
enum { SPIN_VIEW_OUTSIDE, SPIN_VIEW_COCKPIT };
void spin_set_view(int view);
/* World eye of the view being drawn. Opponent meshes use the track frustum, then the GEN LODIn/LODOut. */
void spin_set_camera(const float eye[3], const float target[3]);
/* The next ghost draw paints the generic materials from this .veh folder's livery files: the VEH there that names
   this DefaultLivery gives its TrackLivery for the current event, PitCrewLivery and ExtraN. Empty clears it. */
/* The vehicle slot of the car whose livery comes next (0 the player, 1 + its entry an AI: ai_slot; -1 none): the
   <material>_nnn.dds of its short candidate lists (spec_materiaux_textures 3). */
void spin_set_ghost_slot(int vslot);
void spin_set_ghost_livery(const char *veh_dir, const char *livery);
/* The menu's current skin (the image path of a skin entry relative to the .veh folder, "Skins\Foo.tga"; empty: none):
   the local player's imposed livery name on the next load of its car. Opponents never have one offline. */
void spin_set_skin(const char *skin);
/* Puts the current skin on the showroom car already loaded, without loading it again (its 22 generic slots, not the
   pit box). Nothing for the race car: it keeps the skin it was loaded with. */
void spin_skin_refresh(void);
/* The showroom's career overlay (Vview.scn instances purchased, locked, not_purchased, sub_4D6980): only the one of
   the car's state is drawn. */
enum { SHOWROOM_PURCHASED = 1, SHOWROOM_LOCKED, SHOWROOM_NOT_PURCHASED };
void spin_set_showroom_state(int state);
/* VisGroups run mask of the next car draws: an instance is drawn only when all its VisGroups bits are in it. The
   rear view with Rearview Cull takes bit 32 out (spec_perf 1.7). ~0 by default. */
void spin_set_run_mask(unsigned mask);
/* The map of the track material PITBOXnn (nn = pit + 1) for an opponent (its .veh folder and DefaultLivery) or for the
   local player's car: "<body file>pitbox" and the rest of its livery chain, then pitboxnn.dds (spec_modeles_voiture
   6.4.4); 0 when no file loads. The maps stay until spin_pitbox_release (call it once the track is unloaded). */
unsigned spin_pitbox_tex(const char *veh_dir, const char *livery, int nn);
unsigned spin_player_pitbox_tex(int nn);
/* A generic material's slot in the game's table (0 wccarbody .. 21 wcextra9; spec_modeles_voiture 6.1), without case, or
   -1; and a slot's material name. */
int spin_generic_slot(const char *material);
const char *spin_generic_name(int slot);
/* A car's livery map of a generic slot lent to another model of the scene (spec_modeles_voiture 6.7): the game's crew
   and lane worker wear the local player's car's maps on their generic materials, and the port's animated crews the maps
   their set's crew.ini Livery= names. The car's own candidates for the slot, the first file that loads (file: its name,
   for the journal); 0 when none loads (the material keeps its own map). Kept with the pit boxes' maps until
   spin_pitbox_release. The player's car once loaded (spin_race_model); an opponent by its .veh folder, DefaultLivery
   and vehicle slot (its <material>_nnn.dds). */
unsigned spin_player_slot_tex(int slot, char *file, size_t cap);
unsigned spin_slot_tex(const char *veh_dir, const char *livery, int vslot, int slot);
/* The bytes of the same file (the first candidate that reads), for the processor (the port's pit crew team colours,
   crew.h crew_team_livery); the caller frees *data. 0 when none reads. */
int spin_player_slot_bytes(int slot, uint8_t **data, size_t *size, char *file, size_t cap);
int spin_slot_bytes(const char *veh_dir, const char *livery, int vslot, int slot, uint8_t **data, size_t *size, char *file, size_t cap);
unsigned spin_pitbox_bytes(void);
void spin_pitbox_release(void);
/* Brake pedal of the ghost currently being drawn. The player's pedal stays in spin_set_car_state. */
void spin_set_ghost_brake(float brake);
/* The next ghost draw's discs: each wheel's temperature (deg C), their glow over the model's BrakeGlow range
   (spec_objets_etat 7); 0: none. */
void spin_set_ghost_discs(const float temp[4]);
/* The next ghost draw's discs' glow as a replay recorded it (0..1 each wheel; 0: from the temperatures). */
void spin_set_ghost_glow(const float glow[4]);
/* A disc's glow (0..1) at this temperature over the model's BrakeGlow range (spec_objets_etat 7). */
float spin_body_disc_glow(int body, int corner, float temp);
/* Headlights (their glow meshes, the brake lamps' frame 1) and rain light (image 1 lit) of the ghost being drawn. */
void spin_set_ghost_lights(int headlights, int rain_light);
/* Its reverse light (REVERSELIGHT image 1 in reverse gear, spec_phares 5.2). */
void spin_set_ghost_reverse(int reverse);
/* Its warning byte (WARNINGLIGHT, spec_circuits 11.3): the safety car's while it leads, 0 for every other car. */
void spin_set_ghost_warning(int on);
/* The frame's context of the pulled suspension (spec_circuits 11.4): a replay plays (every car near the camera is
   pulled), the view is a cockpit camera (a car whose front wheels are not drawn there is not). Port tool: the parts'
   pulls made since the last call. */
void spin_set_susp_frame(int replay, int cockpit_cam);
unsigned spin_susp_pulls(void);
/* The other car drawn has its driver (1, at rest): 0 draws it empty, without HELMET, BODY / DRIVER and ARMS. */
void spin_set_ghost_driver(int present);
/* The headlights' beams (lights.h, spec_phares 6): the receiver id of the car drawn next (0 the player, 1 + i the AI i,
   -2 the safety car); the parts a view draws kept as receivers from begin (on: a beam may light cars) to end; the
   receivers inside a beam drawn with its projection (the draws and triangles sent); a body's HEADLIGHT projector
   (body 0 or less: the player's model), 0 when it has none. */
struct LightsBeam;
struct LightsProjector;
void spin_set_draw_id(int id);
void spin_set_draw_mirror(int on);
void spin_receivers_begin(int on);
/* The port's sun cascades being drawn (track.c track_sun_shadows, ~Dynamic Shadows): a car's opaque parts only (no
   blended part queued, no reflected copy, no receiver kept). */
void spin_caster_pass(int on);
void spin_receivers_end(void);
void spin_project(const struct LightsBeam *lb, unsigned *draws, unsigned *tris);
int spin_body_projector(int body, struct LightsProjector *out);
/* The BACKFIRE image of the ghost being drawn (spec_effets 7.2), 0 at rest. */
void spin_set_ghost_backfire(int image);
/* The images of a body's BACKFIRE animated material (0: none, no animation); 0 is the player's model. */
int spin_body_backfire_frames(int body);
/* Half the width of a tyre's skid (spec_effets 8.2): 0.3675 x the x extent of the tyre instance's meshes of LODIn 0;
   0 when the model has no such tyre. */
float spin_body_tyre_half(int body, int corner);
/* The next ghost draw keeps the cockpit meshes (the monitor focused on that car) instead of the outside body. */
void spin_focus_cockpit(int on);
/* Steering command (-1 left .. 1 right) of the next ghost: its steering wheel turns s * "Steering Wheel Range" / 2. */
void spin_set_ghost_steer(float s);
/* The next draw is the watched car: ARMS are shown (hidden on every other car, as the game does), and an opponent
   uses its paint at the file's size instead of the 256 px mip (port addition). */
void spin_set_watched(int on);
/* Free the watched opponent's full-size paint (another car is watched, or none). */
void spin_focus_release(void);
/* g7 (spec_retros_cockpit 3): the next car drawn is the watched car, in the game's display mode of its camera (0
   outside, 1 cockpit, 2 TV cockpit, 3 nosecam: nothing), for the main view or the rear view (rear_view 1; also the main
   view while looking back with the rear view drawn): its instances are switched as the game's mode and pre-drawing do.
   -1: not the watched car (the outside rule). Reset after that draw. */
void spin_set_display(int mode, int rear_view);
/* g7: the wipers of every car model, once a frame (spec_retros_cockpit 5); dt the frame's time. */
void spin_wipers_step(float dt);

/* The deformation of a car's body (spec_deformation; deform.h), in car space (= graphics model space: +x left, +y up,
   +z rear, the frame spin_draw_car draws in), for the car of draw id `car` (spin_set_draw_id's numbering: 0 the player,
   1 + i the AI car i, -2 the safety car) drawn with the current body (spin_use_body): an operation of its list (a dent,
   a repair), its list brought to a time (a replay's), its operations, its list emptied (car < -2: every car of every
   model). A model without the deformation's tables (an opponent's without ~Deform AI Cars) takes none. */
void spin_car_dent(int car, const DeformOp *op);
void spin_car_dent_time(int car, float t);
int spin_car_dent_ops(int car);
void spin_car_dent_clear(int car);
/* Port tool (log): the vertices of the car's drawn body away from their rest places (0 at rest). */
int spin_car_dent_off(int car);
/* Port tool: one line for log.txt (the models' tables, the cars' copies, the work done). */
void spin_dent_report(char *out, size_t cap);
/* Port tool (test word "denttest"): a line for each model loaded, its instances by what the deformation does with them. */
void spin_dent_census(int on);
void spin_car_repair(void);
/* Undamaged bounding-box centre of a driving-model instance ("FWING", "DEBRIS3"...), car space; 0 if absent. */
int spin_instance_center(const char *name, float out[3]);
const char *spin_status(void);
void spin_shutdown(void);

#include <stddef.h>
/* Port tool: the "prof car:" line (where the processor's time of the cars' draws goes), its counts reset. */
void spin_prof_line(char *out, size_t cap, int frames);
/* GPU memory budget (port, glview.h). The opponent models a field is about to load (each gets an equal part of what
   the opponents may take); the GEN name a VEH asks for ("" none), to count them before they load; what the textures
   of the showroom's car take when it is that VEH (KiB, 0 otherwise): a hint for the race model's. */
void spin_budget_models(int models);
int spin_veh_graphics(const char *veh_path, char *out, size_t cap);
unsigned spin_showroom_tex_kib(const char *veh_path);
/* Frees the showroom's car (not a race model) before a track is loaded; restore loads it again (a load that failed). */
void spin_release_showroom(void);
void spin_restore_showroom(void);
/* Port choice ~Series Refresh: the opponents' models and the player's model let go of (the showroom's car, or the race
   model a session left), the showroom's key forgotten (its next spin_sync loads it again); 1 when a model was loaded. In
   the menus only, never in a session. */
int spin_series_refresh(void);

/* ---- The wiper tool (wipertool.c, cartool +wipertool; PORTING "The wiper tool (the port's own)") ----
   The player's race model as the tool sees it and changes it: its wiper file (~Wiper Files, wiperfile.h), its faces,
   its wipers now. */
/* A mesh of the player's model its wiper file names (a blade's faces' mesh, a blade instance's meshes): its MeshFile and
   the instance whose block holds it (the blade's own name for an instance the file renamed), its LOD range, its plain
   GMT as the file holds it (gmt_plain_copy) for the export's edits. */
typedef struct SpinWiperMesh {
    char file[64];
    char inst[24];
    float lod_in, lod_out;
    uint8_t *plain;
    size_t size;
} SpinWiperMesh;
/* A face under a ray (spin_wipers_pick), where it is drawn now (a blade at its angle): its place and normal (car space,
   the normal toward the ray's origin), its part, mesh (MeshFile; its load's rank mesh_no), instance (its number
   inst_no), its WIPER_FACE numbers (prim, tri), the file's blade it is (1 + its number; 0 none), the wiper slot that turns
   it (-1 none), 1 when it is the cabin's glass. */
typedef struct SpinPick {
    int hit;
    float t, p[3], n[3], corner[3][3]; /* corner: the face's three corners (car space) */
    int part, prim, tri, blade;
    char mesh[64];
    char inst[24];
    int inst_no, mesh_no, slot, glass;
} SpinPick;
/* What the tool draws over the player's car: the selection (lit, orange) and the piece under the pointer (glow, white),
   each of a kind (1 an instance by its number, 2 a mesh by its load's rank, 3 the file's blade by its number; 0 none);
   the faces chosen (of `mesh`, sorted), the face under the pointer; each blade's wiped surface on its glass (nsector
   triangles of 9 floats, car space), the blade being set's pivot and axis. */
typedef struct SpinWiperMarks {
    int lit_kind, lit_id, glow_kind, glow_id;
    char mesh[64];
    const uint32_t *face;
    int nfaces;
    int hover;
    float hover_tri[3][3];
    int blades, active;
    float pivot[WIPER_BLADES][3], axis[WIPER_BLADES][3];
    const float *sector[WIPER_BLADES];
    int nsector[WIPER_BLADES];
    /* the Glass step (glass 1; 2 the one under the pointer only): the rows of the last spin_wipers_glass_parts, each
       given the rain (glass_on 1) or not, the one under the pointer (glass_hot, -1 none) */
    int glass, nglass, glass_hot;
    const unsigned char *glass_on;
} SpinWiperMarks;
/* The tool's parts list (spin_wipers_outline): an instance holding parts (kind 1, by its number, its depth under the
   root), then its meshes (kind 2, by their load's rank): their name, triangles, the file's blade they are (1 + its
   number, 0 none), the cabin's glass, hidden by the tool. */
typedef struct SpinOutline {
    int kind, id, parent, depth;
    char name[64];
    int tris, blade, glass, hidden;
} SpinOutline;
/* The tool on (its loads of the player's model keep the meshes' arrays and the files its wiper file names; `live`, when
   given, is the file they load with instead of the disk's) or off. */
void spin_wipers_tool(int on, const WiperFile *live);
/* The player's race model loaded again (a blade's faces or instance changed); 1 done. Through sim_exclusive. */
int spin_wipers_reload(void);
/* The player's model's wiper file as its load read it (0 none), applied or not (the car's own wipers), from where (1
   the player's, 2 the modder's, 3 the tool's). */
const WiperFile *spin_wipers_loaded(int *on, int *src);
/* Its GEN (the path read), its key under GameData/Vehicles, the cockpit info its VEH names ("" none). */
const char *spin_wipers_gen(void);
void spin_wipers_gen_key(char *out, size_t cap);
const char *spin_wipers_cockpit(void);
/* The player's VEH (its path), the game's folder the paths are under. */
const char *spin_wipers_veh(void);
const char *spin_wipers_root(void);
/* The meshes kept for the export. */
int spin_wipers_meshes(const SpinWiperMesh **out);
/* 1 when the car's own files turn the game's wipers (its wiper file left out). */
int spin_wipers_game_own(void);
/* The port's blades deduced from the player model's windscreen (~Rain Wipers) as shader blades: their count. */
int spin_wipers_deduced(WiperBlade *out, int cap);
/* The model's instances named WIPER... (the blades it has), at most cap. */
int spin_wipers_instances(char (*names)[24], int cap);
/* The wiper file's blade k's line as the rain wipes along it (spin.c wiper_line, the one rule of the surface a turned
   piece wipes): its way from the pivot at its angle 0 (unit, across the axis) and the line's distance from the pivot
   (m, along axis x way; rainfx.h RainWiper off); 0 none (a drawn blade, a blade not applied, no vertex). */
int spin_wipers_line(int k, float rest[3], float *off);
/* The wiper file's blade k as the player's model turns it now: its pivot, axis and angle (rad); 0 none (a drawn blade,
   a blade not applied). */
int spin_wipers_now(int k, float pivot[3], float axis[3], float *cur);
/* Every wiper of the player's model at its start (its first angle, its wait: the tool's Play from the start). */
void spin_wipers_restart(void);
/* The player's model's instances and meshes (cap at most), in order: their count. */
int spin_wipers_outline(SpinOutline *out, int cap);
/* A transparent part of the player's model the rain's glass may take (wiperfile.h WiperGlass, the tool's Glass step): a
   primitive of a mesh (its faces of one material: every instance of that mesh), its triangles, drawn in the cockpit's
   view (inside), taken by the port's own finding (autod: spin.c glass_auto), its first part's number. */
typedef struct SpinGlassPart {
    char mesh[64];
    int prim, tris, inside, autod, part;
} SpinGlassPart;
/* The player's model's transparent parts (at most cap), each mesh's primitive once: their count. */
int spin_wipers_glass_parts(SpinGlassPart *out, int cap);
/* An instance (kind 1) or a mesh (kind 2) of the player's model hidden or shown in every view; kind 0 shows them all. */
void spin_wipers_hide(int kind, int id, int on);
/* The box (car space, the nearest level of detail) of an instance (kind 1, its number), a mesh (2, its load's rank), the
   file's blade's piece (3, the blade's number) as the model holds it (not moved, not turned), or the whole model (0:
   its parts of four triangles or more, without its markers and dummies); 0 none. */
int spin_wipers_box(int kind, int id, float lo[3], float hi[3]);
/* The file's blade k held at the angle a (rad, about its axis from the model's pose) until its next step. */
void spin_wipers_pose(int k, float a);
/* The nearest of the cabin's glass a ray meets (car space; its distance in *t); 1 found. */
int spin_wipers_glass_ray(const float o[3], const float d[3], float *t);
/* The glass of a kind nearest the point p (car space): kind 0 the windscreen (the cabin's glass facing ahead, its
   outward normal 0.2 or more along the car's -z and more than across), 1 the rear window (the same facing back), 2 the
   glass mesh `mesh`, 3 any of the cabin's glass. Each face's normal is taken on its outward side, away from `centre`
   (the car's middle). Its point nearest p in at, its outward normal there in n: the faces within `radius` of that point
   averaged (weighed by their area, at most the disc's, and their nearness), so that a curved glass gives a normal that
   does not jump from one face to the next. The distance from p to at; negative: no glass of that kind. */
float spin_wipers_glass_near(int kind, const char *mesh, const float p[3], const float centre[3], float radius, float at[3], float n[3]);
/* The player's model's floor: its tyres' contact (car space y). */
float spin_wipers_ground(void);
/* The file's angles, speeds, pivots, axes, reach and the port's blades applied to the player's model at once. */
void spin_wipers_live(const WiperFile *f);
/* The nearest face a ray meets (car space: origin, unit direction) among the player's model's faces drawn in the view's
   mode at their distance; 1 found. */
int spin_wipers_pick(const float o[3], const float d[3], SpinPick *out);
/* The faces of the picked face's mesh joined to it by their corners (the piece it belongs to), sorted; their count. */
int spin_wipers_piece(const SpinPick *seed, uint32_t *face, int cap);
/* The tool's marks drawn over the player's car from now on (0: none). */
void spin_wipers_marks(const SpinWiperMarks *m);
