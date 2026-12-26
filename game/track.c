/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "track.h"
#include "cockpit.h"
#include "crew.h"
#include "matreg.h"
#include "image.h"
#include "physics.h"
#include "prof.h"

#include "fsutil.h"
#include "gamerand.h"
#include "glview.h"
#include "gmt.h"
#include "hat.h"
#include "lights.h"
#include "loadbar.h"
#include "mas.h"
#include "modfs.h"
#include "objects.h"
#include "omni.h"
#include "occl.h"
#include "particles.h"
#include "plat.h"
#include "movie.h"
#include "nethash.h"
#include "port.h"
#include "rainfx.h"
#include "rfm.h"
#include "settings.h"
#include "shaders.h"
#include "shadows.h"
#include "simthread.h"
#include "sky.h"
#include "spin.h"
#include "pylon.h"
#include "texanim.h"
#include "water.h"


#include <ctype.h>
#include <malloc.h>
#include <math.h>
#include <stdlib.h>
#include <strings.h>

#define CELL_SIZE 96.0f
#define HAT_CELL 8.0f
#define GRID_SLOTS 128

#define MIRROR_FLIP_RIGHT 1
#define MIRROR_LOD_MATCH 1

enum { MESH_SKY = 1, MESH_HAT = 2, MESH_COLL = 4, MESH_HIDDEN = 8 };

/* Ground faces steeper than this (normal y) are walls. */
#define GROUND_MIN_NY 0.5f

typedef struct MeshReq {
    char file[64];
    int flags;
    int trigger;
    int pit;        /* pit object id, 0 for none */
    int light;      /* 1 starting gantry, 2 pit-exit light */
    float lod_in, lod_out;
    unsigned vis;   /* VisGroups of its instance and of the instances above it */
    int moveable;   /* Moveable=True instance: never in the fixed collision (spec_circuits 1.4, 4.1) */
    int obj_type, obj_number; /* a free object (objects.c), -1 */
    int dyn;        /* ROTATE, Billboard or Stamp draw group, -1 */
    char name[32];  /* its instance */
    int special2;   /* Special2 of its instance, on the instance's first mesh (a sounding object, spec_son 7); 0 */
    /* Shadows (spec_ombres 1.1 to 1.3): 1 a ShadowCaster, 2 a ShadowObject, whose shadow the scene makes (the instance's
       category); a receiver the scene takes; the line's values and the fixed blot's texture. */
    uint8_t cast, recv;
    ShadowSpec shadow;
    char blot[64];
    /* The sky (spec_ciel; sky_resolve): its instance's record among the sky's blocks (-1), how it follows the camera
       (SKY_XZ, SKY_Y, SKY_DAYROT), the sky entry it is a mesh of and the nearest cloud entry it is shown or hidden with
       (-1), and whether it is that entry's first mesh. */
    int sky_rec;
    uint8_t sky_follow, sky_first, sky_dome;
    int8_t sky_own, sky_under;
    int game_loads; /* the meshes the game has loaded once this one is (its MeshFile lines of kept instances, this one
                       included): the loading screen's count (loadbar.h) */
    /* spec_scene_reflets 1.2, 2, 5.1 (g3). */
    int inst;       /* its instance in the scene's table (ScnInst), -1 */
    uint8_t own;    /* its instance's pose is given by Pos / Orient: it replaces the GMT's own (pivot and turn) */
    uint8_t posed;  /* pose[] moves the vertices (own, or a given pose above it) */
    int8_t reflect; /* Reflect= on its line: 1 TRUE, 0 any other value, -1 none (the GMT's own bit 0x8000000 then) */
    float pose[12]; /* rows 0..2 the turn, row 3 the place (row vectors, as the game): its instance's world */
    /* The scene's lights (spec_eclairage 2.2, 5): the meshes its instance has (inst, above), the glow instance
       NIGHTLIGHT<suffix>GLOW it is in (itself or a parent; "" none). */
    int inst_meshes;
    char glow[24];
    /* The game's order of the fixed collision (spec_collisions_joueur 25): the line's place among its instance's
       MeshFile lines (0 the first), its own CollTarget=True. */
    int mesh_index;
    uint8_t mesh_coll;
    /* The steward's lamps (spec_circuits 11.2): 1 + its lamp in g_lamp (a CautionLight / CautionGlow instance, the pit
       entry's PITLIGHTIN / PITGLOWIN), 0 none; whether it is the lamp's glow. */
    int16_t lamp;
    uint8_t lamp_glow;
    /* A mesh of a group's instance that the port would not read (hidden, without collision): read for the group's bounds
       alone (spec_scene_reflets 6: every vertex of the instance's meshes), never drawn. */
    uint8_t bounds_only;
} MeshReq;
static MeshReq *g_reqs;
static int g_req_cap;
static void sg_mesh(const GmtMesh *mesh, const MeshReq *req);
static int sg_ci_of(int inst);

/* Port tool, the track survey (test word "tracksurvey", track_survey_begin / track_survey_write; apps.c
   apps_track_survey, tools/tracksurvey_diff.py): what the scene's reading made of each instance and each MeshFile line,
   the file window, the maps asked for. Kept only while g_sv.on. */
enum {
    SVM_COLL = 1, SVM_HAT = 2, SVM_VISFALSE = 4, SVM_RENDFALSE = 8, SVM_SHADOWOBJ = 16, SVM_SHADOWMADE = 32,
    SVM_DEFORM = 64, SVM_SKY = 128
};
enum { SVW_READ, SVW_DETAIL, SVW_UNREAD, SVW_NOMEM, SVW_NOFILE };
enum { SVS_NONE, SVS_LOADED, SVS_ABSENT, SVS_UNREAD, SVS_EMPTY };
typedef struct SvInst {
    char name[64];
    int parent, depth;
    unsigned vis;
    uint8_t moveable, unrendered, skip, face;
    int8_t obj_type;
    int sinst, mesh0, meshes;
} SvInst;
#define SV_SPOTS 8
typedef struct SvMesh {
    int inst;
    char file[64];
    uint16_t bits;
    uint8_t why, status;
    float lod_in, lod_out;
    int req;
    float sph[4];
    /* A timing trigger's mesh: where its triangles lie (their centres gathered within 50 m), the first SV_SPOTS. */
    float spot[SV_SPOTS][3];
    int spot_n[SV_SPOTS], spots;
} SvMesh;
typedef struct SvWin {
    uint8_t mas, ok;
    char value[120];
    char path[PATH_CAP];
} SvWin;
static struct {
    int on;
    SvInst *inst;
    int inst_n, inst_cap;
    SvMesh *mesh;
    int mesh_n, mesh_cap;
    SvWin *win;
    int win_n, win_cap;
    char (*tex)[72]; /* the maps asked for: "<kind><name>", kind 'b' a base map, 'a' an animated one's frame ("aNN:name"),
                        's' another stage's, 'c' a cube map */
    int tex_n, tex_cap;
    int *req_mesh;   /* per mesh request: its SvMesh */
    int req_cap;
} g_sv;
static int sv_inst_open(const char *name, int parent, int depth);
static void sv_mesh_line(int inst, const char *file, unsigned bits, float lod_in, float lod_out, int req, int why);
static void sv_window(int mas, const char *value, int ok, const char *path);
static void sv_tex(char kind, const char *name);
static void sv_req_result(int req, int status, const GmtMesh *mesh);

/* The scene's sounding objects (spec_son 7; track_sound_object): the Special2 instances and the start lights (type
   100), each at the centre of its first mesh. */
#define SOUNDERS 64
static struct {
    int type;
    float pos[3];
} g_sounder[SOUNDERS];
static int g_sounder_count;

/* Instances drawn with a matrix (spec_circuits 1.8, 4.8; spec_scene_reflets 3, 4): a free object at its dynamic pose,
   a ROTATE instance turning by its law, a Billboard or Stamp instance turned to each view. Their batches are kept out
   of the merged ones. The table grows with the scene (the game has no bound). */
enum { DYN_OBJECT, DYN_ROTATE, DYN_BILLBOARD, DYN_STAMP };
typedef struct Dyn {
    int obj;              /* free object id (objects.c), -1 for a rotation */
    int kind;             /* DYN_* (a free object that is also a ROTATE stays DYN_OBJECT with rot set) */
    int rot;              /* it has a ROTATE law (axis, speed, dur, pause) */
    int axis;             /* 0 x, 1 y, 2 z */
    float speed;          /* rad/s, signed */
    float dur, pause;     /* the sweep's time (s; 1e12: endless) and the pause after it (s) */
    float pivot[3];       /* the instance's place: rotation centre */
    int pivot_set;
    float base[9];        /* the turn its vertices were laid with (rows), undone before the drawn one */
    float ang[3];         /* its Euler angles (pitch x, yaw y, roll z, radians) as the game keeps them */
    float acc;            /* a free object's ROTATE angle added since its pose last changed */
    float obj_last[12];   /* that pose, to see it change */
    uint64_t t0;          /* the sweep's real-time clock start (us) */
    float radius;         /* bounding sphere about the pose (object) or the pivot (rotation) */
    int lod;              /* LODIn / LODOut of its meshes */
    float lod_c[3], lod_in2, lod_out2;
    unsigned vis;
    int first, count;     /* its batches in g_dyn_batch */
    int omni;             /* a mesh of it takes the scene's omni lights (GMT flag 0x4000000, spec_eclairage 2.4) */
    /* A pit crew's or lane worker's instance (track_actor_pose, spec_stands 8.2 to 8.4): shown or not, at its pose (turn
       as rows, the game's row vectors, then the place). */
    int actor, shown;
    float arot[9], apos[3];
    /* A grid hostess's or sign's model (spec_mods_seuls 8): drawn once at each of its poses (turn rows, then the
       place), none while pose_n is 0. */
    float (*poses)[12];
    int pose_n, pose_cap;
} Dyn;
/* The actors' Dyn (+ 1, 0 none): TRACK_ACTOR_CREW, _LEFT, _RIGHT. g_actor_livery marks their generic materials' batches
   while they are adopted (Batch.livery). */
static int g_actor[3], g_actor_livery;
/* Port tool "actorlivery=NAME,SLOT" (track_test_actor_livery): an actor's material taken as a generic one. */
static char g_test_lv_mat[48];
static int g_test_lv_slot = -1;
/* The grid hostesses (spec_mods_seuls 8): GRIDGIRLA, B, C and GGIRLSIGN's Dyn (+ 1, 0 none), each model's lowest
   vertex height, the sign's per-race maps (WCNUMBER, WCFLAG), the archives they are looked for in (the track's two,
   CDB.MAS, CMAPS.MAS) and the track's folder; g_sign_loading marks the sign's batches while it is adopted. */
static int g_girl[4], g_sign_loading;
static float g_girl_low[4];
static unsigned g_sign_tex[2];
static char g_girl_mas[4][PATH_CAP], g_girl_dir[PATH_CAP];
static int g_girl_mas_n;
/* The pit crew's and lane worker's draws (port tool, "prof pitcrew:"): instances drawn, batches, triangles, time. */
static unsigned g_actor_shown, g_actor_draws, g_actor_tris;
static uint64_t g_actor_us;
/* The pit exit's objects (bit 0 XPITOUT, bit 1 the exit's light) and their places. */
static int g_exit_have;
static float g_exit_obj[2][3];
static Dyn *g_dyn;
static int g_dyn_count, g_dyn_cap;
static int *g_dyn_batch;
static double g_anim_t;
/* The animation clock the drawing reads: g_anim_t as track_publish found it (the steps may run while the main thread
   draws, simthread.h). */
static double g_anim_draw;

typedef struct TriGrid {
    float *tri;     /* 9 floats per triangle */
    uint8_t *tag;   /* terrain index, or trigger bit */
    uint8_t *pit;   /* pit object id per triangle, 0 for none */
    uint8_t *coll;  /* 1 when the triangle's mesh is CollTarget (the player's collision pass tests it) */
    int count, cap;
    float x0, z0;
    int w, h;
    int *start, *items;
    /* Per triangle: x0, x1, y0, y1, z0, z1, widened by 1e-3 of the extent + 1 mm. A point or segment outside it
       cannot pass the triangle tests below (the ground test accepts at most 3e-4 of the extent outside), so the
       box only skips work: the results are the same. */
    float *box;
    /* Port: per item of the cells (in the order of items), the triangle's box (x0, x1, y0, y1, z0, z1) as ordered
       integers (fkey): the queries reject on it with integer compares, from memory read in sequence, instead of
       reaching the triangle's box through its index. The same comparisons, so the same triangles go on. */
    int32_t *kbox;
    /* The game's order of the fixed collision (spec_collisions_joueur 25), per triangle: its instance among the fixed
       collision instances (g_ci; -1 none) and, packed, its mesh's place in the instance (top 8 bits) and its place in
       the mesh's own list of triangles (low 24 bits). */
    int32_t *ci;
    uint32_t *mt;
} TriGrid;

/* The game's search grid of the scene (searchgrid.cpp; spec_collisions_joueur 25): 8 x 8 cells over the XZ extent of
   the fixed instances with a CollTarget mesh line; a fixed collision instance lies in the cells its sphere's square
   covers (the first mesh's, found by the game's descent), with six slabs when that mesh has more than 75 points. The
   track query meets the instances cell by cell, x then z, each cell's in the scene's order; the last cut met keeps a
   feeler. */
typedef struct CollInst {
    float c[3], r;
    float slab[12];      /* min, max along each of the six directions */
    uint8_t has_slab;
    int rank;            /* the instance's place in the scene (ScnInst index) */
    int ix0, ix1, iz0, iz1;
} CollInst;
static CollInst *g_ci;
static int g_ci_n, g_ci_cap;
static double g_sg_x0, g_sg_sx, g_sg_z0, g_sg_sz;
static unsigned g_sg_cut, g_sg_far; /* prof track: feelers cut, and those whose kept cut is not the nearest one */

typedef struct Batch {
    uint8_t *data;         /* interleaved vertices in its material's layout (rvert_write) */
    uint16_t *idx;
    int vcount, vcap;
    int icount, icap;
    unsigned vbo, ibo;
    int mat;               /* its material in g_mats */
    unsigned tex;          /* base map in place of the material's (signal lamps), 0 */
    int cell;
    float lo[3], hi[3];
    float c[3], e[3];      /* box centre and half extents, for culling */
    float lod_c[3];        /* instance centre; LOD distances are measured from it */
    float lod_in2, lod_out2;
    int lod;
    int pit;
    int dyn;               /* 1 + its Dyn, drawn with that matrix; 0 for the fixed scene */
    unsigned vis;          /* VisGroups (instance and parents): drawn only when all are in the run mask */
    /* Starting lights and the pit-exit lamp: sequence[state] picks texture frame 0 (off) or 1 (on). */
    unsigned sig_tex[2];
    uint8_t sig[8];
    uint8_t sig_n;
    uint8_t sig_kind;
    uint8_t cloud;         /* a mesh of the sky's entries (spec_ciel: clouds, J, domes, CLOUDY): drawn alone; 0 none */
    uint8_t pitbox;        /* nn of its material PITBOXnn (1..52), 0: another material */
    uint8_t gsign;         /* a grid sign's WCNUMBER (1) or WCFLAG (2) material: its map set per race (spec_mods_seuls 8) */
    uint8_t livery;        /* the crew's or lane worker's generic material (wcpitbody...): 1 + its slot of the game's table,
                              the player's car's map of that slot set once the car is loaded (spec_modeles_voiture 6.7); 0 */
    uint8_t sky_follow;    /* spec_ciel 2.2: SKY_XZ, SKY_Y, SKY_DAYROT (drawn from the sky's list, not g_order); 0 */
    uint8_t sky_dome;      /* a mesh of the SKY instance under SKYBOXI: the dynamic sky's dome (sky.h, ~Dynamic Sky) */
    int8_t sky_own, sky_under; /* its mesh's sky entry, the cloud entry it is shown or hidden with; -1 */
    /* The fixed scene's batches of a material share buffers (a chunk of up to 65535 vertices), their indices in draw
       order: the visible ones of a material are drawn together (port choice, same triangles in the same order). */
    int chunk;             /* -1: its own vbo / ibo (the Dyn batches) */
    int first;             /* its first index in the chunk's index buffer */
    int cpu;               /* the same indices in g_lot_idx */
    int vlo;               /* its first vertex in the chunk (port tool: the vertex span a draw reaches) */
    int piece, piece_n;    /* its pieces in g_piece (0: none), see Piece */
    int brecv, brecv_n;    /* its stretches of g_recv_range for the beams (by lot, then in the lot's order), see RecvMesh */
    uint8_t given_up;      /* its vertices went back to the heap for the collision (lots_give_up): not drawn */
    uint8_t recv;          /* its meshes are ShadowReceiver=True: the shadows' pass draws it again (spec_ombres 1.3);
                              1 a fixed instance's, 2 a Moveable one's (the moveable receivers) */
    int oset;              /* 1 + its meshes' set of omni lights (OSet), 0 none (spec_eclairage 2) */
    int glow;              /* 1 + the night lamp whose glow it is (spec_eclairage 5): drawn while the lamp is on; 0 */
    int anim;              /* 1 + its animated map in g_banim (spec_circuits 11), 0 none */
    uint8_t score;         /* its material's base map is the number pylon's (spec_circuits 11.1) */
    int scg;               /* 1 + the scene's group that draws it (Group=, spec_scene_reflets 6); 0 the ordinary list */
    /* A reflection mapper's lot (scg < 0, one mesh each): that mesh's sphere (the file's, else its box's centre and
       farthest vertex), in the lot's vertex coordinates (a Dyn's: before its matrix); radius 0 none. */
    float rs[4];
} Batch;

/* The scene's animated maps (spec_circuits 11; texanim.h): a batch of a material whose base stage plays by itself, or
   of one of the steward's lamps, keeps its animation (one per batch: one per instance and material, as the game keeps
   one per primitive) and the textures of its files. */
typedef struct BAnim {
    TexAnim a;
    unsigned tex[16];      /* by file number */
    int lamp;              /* 1 + its lamp in g_lamp, 0 none */
} BAnim;
static BAnim *g_banim;
static int g_banim_n, g_banim_cap;
/* The steward's lamps (Steward::Init, sub_48BD00 and sub_487BF0 as landmarks): each CautionLight<suffix> instance with
   the CautionGlow<suffix> of the same suffix, and the pit entry's PITLIGHTIN with PITGLOWIN. A lamp is stopped at the
   load (its files 00 shown), then set to a state: 0 held at image 0, n > 0 playing from image n. */
enum { LAMP_CAUTION, LAMP_PITIN };
typedef struct Lamp {
    char name[32], glow[48];
    int kind;
    int want, applied;
} Lamp;
static Lamp *g_lamp;
static int g_lamp_n, g_lamp_cap;
static int g_lamp_want[2];
static unsigned g_banim_steps, g_banim_drawn;

/* The scene's groups (Group=, spec_scene_reflets 6; see scg_resolve): the ways a mesh is drawn, at most this many. */
#define SCG_PATHS 16
static int scg_paths(int inst, int out[SCG_PATHS]);
/* The reflection mappers (spec_scene_reflets 5.4, see rmap_resolve): how many, and the lot keys of an instance's Reflect
   meshes. */
static int g_rmap_n, g_rmap_test;
static int rmap_paths(int inst, int *out, int room);
static void scg_points(const GmtMesh *mesh, int inst);

/* The scene's shadow casters (spec_ombres 3; shadows.c holds their maps): each mesh written ShadowCaster or
   ShadowObject whose shadow the scene makes keeps its triangles apart, positions and base uv (20 bytes a vertex), one
   draw per primitive. A fixed instance's are in world space; a free object's or a turning instance's follow its Dyn. */
typedef struct CastDraw {
    unsigned vbo, ibo;
    int icount;
    int mat;               /* its material (the base map of a TEXTURE caster), -1 */
} CastDraw;
typedef struct TrackCaster {
    int first, count;      /* its draws in g_cdraw */
    int dyn;               /* its Dyn, -1: where it was loaded */
    int moving;            /* a Moveable instance's: a moving shadow */
    int texture;           /* kind TEXTURE */
    unsigned vis;
    float c[3];            /* its sphere's centre as loaded (a Dyn's: in the Dyn's frame) */
} TrackCaster;
static TrackCaster *g_tcast;
static CastDraw *g_cdraw;
static int g_tcast_n, g_tcast_cap, g_cdraw_n, g_cdraw_cap;
static unsigned g_blot_tex[64];
static char g_blot_name[64][64];
static int g_blot_n;
static float g_max_shadow_range;

/* The scene's omni lights on the fixed scene (spec_eclairage 2, 3). The game makes each instance's list of lights at
   every view from the sphere of its meshes (GMT flag 0x4000000) and the lights on; the meshes of the fixed scene do not
   move, so each keeps the lights whose sphere touches its own whatever their state (its candidates, in the scene's
   order), and its list is those candidates that are on (the nearest six of more than six), made again when a light
   goes on or off. The meshes with the same candidates (six or fewer) share a set, and so their lots; a mesh with more
   keeps a set of its own (the nearest depend on its centre). The meshes of an instance with several meshes keep sets of
   their own in a group: all of them take, in each view, the list of the last one the view shows (the game's list is
   the instance's, made again for each of its meshes in view). */
typedef struct OSet {
    int cand, n;            /* its candidates: g_oset_cand[cand .. cand + n) */
    float c[3], r;          /* its mesh's sphere (world) */
    int group, next;        /* its instance's group (-1 none) and the next mesh of the group (-1) */
    float lod_c[3], lod_in2, lod_out2; /* its mesh's LOD, as its lots test it (the group's view test) */
    unsigned vis;
    unsigned epoch;         /* omni_epoch() its list was made at, 0 never */
    OmniList list;
} OSet;
static OSet *g_oset;
static int g_oset_n, g_oset_cap;
static short *g_oset_cand;
static int g_oset_cand_n, g_oset_cand_cap;
/* By instance (a number per Instance block): its group's first set (-1), the view it was last resolved in and the set
   whose list it took then. */
static int *g_group_first, *g_group_pick;
static unsigned *g_group_view;
static int g_group_n;
static unsigned g_omni_view = 1;
/* The lists of the Dyn instances in the view being drawn (by Dyn), made at draw_dyn. */
static OmniList *g_dyn_list;
/* Counters of the frame (prof): draws lit by omni lights, their lights; lists made. */
static unsigned g_omni_draws, g_omni_lights, g_omni_made;
/* The NIGHT_ materials' state (spec_eclairage 6): 1 day, 0 night, -1 not set since the session started. */
static int g_night_mat = -1;
/* The night lamps' brightness: the sun's at the update before (spec 5: the game compares the frame's before). */
static float g_bright_lamp = 1.7320508f;

/* The fixed scene's meshes as the headlights' beams take them (spec_phares 6.4): the game lists, for each projector,
   the instances whose sphere reaches its volume, and of each the meshes whose own sphere does, with all their material
   groups; the list is made again every 0.1033 s at most. The port's lots mix the meshes of a material by place, so each
   mesh keeps its sphere (RecvMesh) and each of its primitives the stretch of indices it gave to a lot (RecvRange). A
   mesh's sphere is the one about its box's centre (the game's own is not read). */
typedef struct RecvMesh {
    float c[3], r;
} RecvMesh;
typedef struct RecvRange {
    int lot, first, count, mesh;
} RecvRange;
static RecvMesh *g_recv_mesh;
static RecvRange *g_recv_range;
static int g_recv_mesh_n, g_recv_mesh_cap, g_recv_range_n, g_recv_range_cap;

/* Port (the picture does not change): a large batch of the fixed scene is cut into pieces, stretches of PIECE_IDX of its
   indices in their order, each with the box of its triangles. The game tests a mesh as a whole against the view
   (spec_perf 3.2) and so does the port (visible); of a batch that passes and reaches across a side of the view, only
   the pieces that are not wholly outside that side are sent, in the batch's own order. A triangle left out is
   outside the view volume (the test is the batch's own, 5 % wider than the projection): it would have drawn no pixel.
   What it saves is the GPU's vertex work, the limit on the console in a heavy scene (13 November 2026: about 33 ns a
   triangle sent). "nopieces" in vita3k.txt (tests): whole batches as before. */
#define PIECE_IDX 384
typedef struct Piece {
    float c[3], e[3];
} Piece;
static Piece *g_piece;
static int g_piece_count, g_piece_cap;

/* A stretch of indices to draw: in its chunk's index buffer and in g_lot_idx, with the batches it starts and ends in. */
typedef struct Range {
    int first, cpu, count;
    int lot, lot_last;
} Range;
static Range *g_vis;

/* Chunks (GL names by chunk), the CPU copy of their indices, and the per-frame index lists of merged draws (three,
   one per frame in flight, GPU-mapped memory read in place through one buffer object). */
static unsigned *g_chunk_vbo, *g_chunk_ibo;
static int g_chunk_count;
static uint16_t *g_lot_idx;
#define RUN_RING 3
#define RUN_CAP (160 * 1024)
static uint16_t *g_run_mem[RUN_RING];
static unsigned g_run_ibo;
static unsigned g_run_frame = ~0u;
static int g_run_slot, g_run_used;
/* (the visible stretches of a material: g_vis) */
/* Port tool (log): the chunks' figures checked at load (16-bit indices), and per frame the largest draw of the scene
   and this frame's list use. */
static struct {
    int chunks, vmax, imax, idx_max, idx_bad, batch_vmax, own;
} g_ck;
static unsigned g_run_peak, g_run_full, g_draw_imax, g_span_max;
static uint64_t g_span_sum;
/* Port tool: the last main view drawn (eye, forward, up, vertical FOV, near, far, viewport). */
static float g_dbg_view[14];

/* A material of the scene as the game draws it (spec_shaders 1.3, 6.1): its level's states and program, the texture
   of each sampler. Materials with the same states, program, colours and textures are one. */
typedef struct TMat {
    RMat r;
    unsigned tex[RS_COUNT];
    int base_uv;            /* uv pair of the base map (the fixed pipeline's) */
    /* Animated stages of T0 and T1 (the sky, mode 6, spec 5.9): their frames and playback orders. */
    unsigned frames[2][8];
    uint8_t seq[2][16];
    uint8_t frame_n[2], seq_n[2];
    /* The base stage's texture is a Bink video (a name in .BIK: the jumbo screens; movie.h movie_texture_open), 0 none:
       its picture is taken at each draw (movie_texture), which is also what moves it. */
    int video;
    /* The base stage takes the scene's texture MIRROR (spec_retros_cockpit 1.8): it shows what the rear view's map
       shows (cockpit_mirror_shown). */
    int mirror;
} TMat;
static TMat *g_mats;
static int g_mat_count, g_mat_cap;
/* ~Wet Track Look (the port's, not the game's): what the wet look and its lines know of each material of g_mats, beside
   it (not in TMat: the materials' sharing, their batches and their order are the game's, the same dry or wet): a road of
   the track (road: one of the GMT materials it draws is named by a paved and legal block of the TDF, Sound=dry, wet or
   rumble: asphalt, concrete, kerbs; the wet look takes it as asphalt whatever its colour), the first GMT material's name
   and its drawn level's shader (the "wet:" lines). */
typedef struct TMatWet {
    uint8_t road;
    char name[40];
    char shader[40];
} TMatWet;
static TMatWet *g_mat_wet;
/* Maps of the animated sky stages (T0, T1) for the time of day, by material; 0 keeps the material's. */
static unsigned *g_mat_frame[2];

/* Draw order (spec 6.4): the sky (bucket 0), its blended layers (1), the opaque bucket 3 (plain, then alpha-tested:
   discards cost the tile GPU its hidden-surface removal; the depth test makes the order of opaque surfaces moot), then
   the blended buckets 4, 5 and 7. Within a class: by program, then by material, as the game walks its shaders. */
enum { ORD_SKY, ORD_SKY_BLEND, ORD_OPAQUE, ORD_TESTED, ORD_B4, ORD_B5, ORD_B7, ORD_COUNT };

static Batch *g_batches;
static int g_batch_count, g_batch_cap;
static int *g_slots;
static int g_slot_cap; /* a power of two, at least twice the lots (spec_scene_reflets 10: no bound below the game's) */
static int *g_order;
static int g_order_start[ORD_COUNT + 1];

/* Cells merged for small opaque batches: 4x4 cells (384 m). */
#define MERGE_SHIFT 2
#define MERGE_SMALL 3072

static char (*g_tex_name)[72];
static unsigned *g_tex;
static int g_tex_count, g_tex_cap;

static TriGrid g_ground, g_walls, g_trig;
/* The game's ground (hat.h, PORTING "Curved ground (the game's rule)"): the triangles of the scene's HATTarget meshes
   as the load meets them, then the ground hat_build makes of them. */
static HatIn *g_hat_in;
static int g_hat_in_n, g_hat_in_cap;
static Hat g_hat;
static int g_hat_dump;
/* Port: a new number each time the trigger grid is freed or built (track_triggers' cache). */
static unsigned g_trig_gen;
static size_t g_vertex_bytes;
static int g_cur_trigger;
static int g_cur_pit;

/* PDOORnn, PTENTnn and PITBOX(nn+1) belong to pit nn: an occupied pit has its door open (gone) and its tent and
   box shown; a free pit the reverse. Ids are 1 + kind * PIT_OBJ_PITS + pit. */
#define PIT_OBJ_PITS 52
enum { PIT_DOOR, PIT_TENT, PIT_BOX, PIT_KINDS };
static unsigned char g_pit_on[1 + PIT_KINDS * PIT_OBJ_PITS];
/* Pit boxes (spec_modeles_voiture 6.4.4): instance PITBOXnn present, material PITBOXnn drawn, by pit nn - 1. */
static unsigned char g_box_inst[PIT_OBJ_PITS], g_box_mat[PIT_OBJ_PITS];

/* nn of a material named exactly PITBOXnn (without case), nn 01 to 52; 0 otherwise. */
static int pitbox_material(const char *name) {
    int nn;
    if (strncasecmp(name, "PITBOX", 6) != 0 || !isdigit((unsigned char)name[6]) || !isdigit((unsigned char)name[7]) || name[8]) return 0;
    nn = (name[6] - '0') * 10 + (name[7] - '0');
    return nn >= 1 && nn <= PIT_OBJ_PITS ? nn : 0;
}

#define TER_MAX 64
#define TER_MATCH_MAX 192
#define TER_NONE 255
static TrackTerrain g_ter[TER_MAX];
static int g_ter_count;
static struct { char prefix[24]; uint8_t ter; } g_ter_match[TER_MATCH_MAX];
static int g_ter_match_count;
/* A material without a [FEEDBACK] block: the port's road (the game leaves it without a block, spec_circuits 8.7). */
static const TrackTerrain k_default_terrain = {.dry = 1.0f, .wet = 0.8f, .bump_len = 10.0f, .legal = 1, .coll_frict = 0.4f,
                                               .sound = TERRAIN_SOUND_DRY, .sparks = 1, .scraping = 1, .wear = 1.0f,
                                               .snd_roll = 17, .snd_skid = 34, .snd_hit = 40, .hit_sound = TERRAIN_SOUND_DRY, .top_speed = 1.0f / 104.0f, .fx_block = -1};
/* The track's name for the TDF's IncludeTracks / ExcludeTracks: the GDB's head block. */
static char g_gdb_name[64];
/* The adopted mesh's materials (as many as its file has, gmt.h): their terrain, grown to the largest mesh (adopt;
   tri_append_one reads the terrain of a primitive's material). */
static uint8_t *g_cur_ter;
static int g_ter_cap, g_cur_mats;

static int mat_tables(int n) {
    if (n > g_ter_cap) {
        uint8_t *t = realloc(g_cur_ter, (size_t)n);
        if (!t) return 0;
        g_cur_ter = t;
        g_ter_cap = n;
    }
    return 1;
}

/* The grid (spec_nombre_adversaires 3.2, spec_placement 2.1; sub_41B4E0 as a landmark): a table of startinggrid slots,
   at least 104 (g_grid_size, GRID_SLOTS at most), each slot where the [GRID] line of its GridIndex put it (a line
   without a GridIndex takes the next slot); g_grid_on marks a slot the file gives, g_grid_count is past the last one. */
static float g_grid[GRID_SLOTS][4];
static unsigned char g_grid_on[GRID_SLOTS];
static int g_grid_count, g_grid_size, g_grid_at = -1;
/* [ALTGRID] (spec_nombre_adversaires 6.5; sub_41CFE0, sub_41B4E0, sub_41E420 as landmarks): a second table of the same
   size, read the same way, all zero where the file gives nothing. While the session's start location is not 0
   (track_set_start_loc), a slot that [GRID] gives is taken from it as it stands. */
static float g_alt[GRID_SLOTS][4];
static int g_alt_at = -1, g_alt_next;
static int g_start_loc;
static float g_teleport[GRID_SLOTS][4];
static float g_aux[GRID_SLOTS][4];
static int g_aux_count;
static int g_teleport_count;
#define PIT_SLOTS 64
#define GARAGE_SPOTS 3
static float g_pit[PIT_SLOTS][4], g_garage[PIT_SLOTS][GARAGE_SPOTS][4];
/* AIW waypoints. x,y,z is the dry line (wp_pos + wp_perp * dry latitude); every latitude here counts from wp_pos. */
typedef struct Wp {
    float x, y, z, along;
    float cx, cy, cz, px, py, pz;
    float dry, wet, inlat, outlat;
    float lock_in, lock_out; /* wp_multipathlat where the file puts it: wp_path[0] + the value, from wp_pos */
    float width_l, width_r, far_l, far_r;
    float cut_l, cut_r;      /* wp_dwidth third and fourth values: the cut track margins past the road */
    float coll_l, coll_r;    /* wp_dwidth first and second values: collision left, right */
    float nx, ny, nz;
    float score;             /* wp_score distance into the lap, -1 when the point has none */
    float path0, glat, galpha; /* wp_path[0] as read, wp_groove_lat, wp_galpha (spec_effets 11) */
    int prev, next, link, pit_to;
    unsigned char branch, locked;
    unsigned char wpse;      /* wp_wpse 1 or 7: the pit lane's limit at this point (TrackPoint.wpse) */
    unsigned char pit_side;  /* the waypoint's byte +0x68 (sub_41ACB0): its pit lane joins the lap on the side wp_perp
                                points away from (the Automap's offset upwards) */
    unsigned char nonpath;   /* wp_bitfields bit 1: a point off the path (a grid spot, a stall's point) */
} Wp;
static Wp *g_wp;
static int g_wp_count, g_wp_cap;
static float g_lap_len, g_lap_key; /* the lap the port uses; the AIW's lap_length (0 when the file has none) */
static int g_pitlanes;            /* the AIW header's pitlanes (0 when absent): branch 2 counts as a lane only above 1 */
static unsigned g_lines_serial;    /* a new number at each AIW read (track_lines_serial) */
static int g_wp_open;
static float g_wp_pos[3], g_wp_perp[3], g_wp_dry, g_wp_wet, g_wp_in, g_wp_out, g_wp_wl, g_wp_wr, g_wp_fl, g_wp_fr, g_wp_score;
static float g_wp_cut_l, g_wp_cut_r; /* wp_dwidth third and fourth values ("cut left, cut right") */
static float g_wp_coll_l, g_wp_coll_r; /* wp_dwidth first and second values ("collision left, collision right") */
static float g_wp_normal[3];
static float g_wp_glat, g_wp_galpha;
static int g_wp_prev, g_wp_next, g_wp_link, g_wp_branch, g_wp_locked, g_wp_wpse, g_wp_bits;
static float g_wp_span; /* the AIW header's waypointspan (m; 0 when absent): the editor's spacing of a path's points */
static TrackAi g_ai = {0.8f, 1.0f, 1.2f, 0.1f, 1.0f, 4.5f, {1.0f, 1.0f, 0.9f}};
/* A location counts when its x or z, or any orientation angle, is non-zero (y alone does not). */
static unsigned char g_pit_valid[PIT_SLOTS], g_garage_valid[PIT_SLOTS][GARAGE_SPOTS];
static int g_pit_count;
static int g_reverse_pits;
static int g_race_laps;
static float g_race_minutes;

static GlviewScene g_scene;
static float g_lens_fov, g_lens_near;
static float g_lens_fov_x, g_lens_far, g_lod_mul = 1.0f; /* one-draw overrides set by track_set_mirror_lens */
static float g_cam_up[3];
static int g_cam_up_on;
static int g_sig_mode, g_sig_lit, g_sig_closed;
/* Auto Detail Framerate's factor f (spec_perf 2.5): it scales the main view's LODMultiplier and far plane and the
   number of visible cars, never the rear view. 1 while the key is 0. */
static float g_detail_f = 1.0f;
static float g_frames[4];
static int g_frame_n;
/* The rear view of the next track_draw, then of the draw in progress: LOD x 0.5 fixed, no f, and the VisGroups
   bit 32 out of the run mask with Rearview Cull (spec_perf 1.2, 1.7). */
static int g_mirror_next, g_in_mirror;
static unsigned g_run_mask = ~0u;
/* The run mask's bits set by the session and by the day or the night (spec_circuits 1.6); all on at load. */
static unsigned g_session_mask = ~0u, g_day_mask = ~0u;

/* The session's bits (VidMan::Restart, sub_48EB50 as a landmark): 64 on from qualifying on, 128 off in qualifying,
   256 off in warm-up and race, 4096 off in warm-up; the test day counts as practice. */
static unsigned session_mask(int session) {
    unsigned m = ~0u;
    if (session < 0 || session > 7) return m & ~(64u | 128u | 256u);
    if (session <= 4) m &= ~64u;
    if (session == 5) m &= ~128u;
    if (session == 6 || session == 7) m &= ~256u;
    if (session == 6) m &= ~4096u;
    return m;
}

/* The session's time of day, the weather's (weather_day_hours: the session's start, the PLR's ...StartingTime or its
   GDB <Session>Start, 9:00 without, plus the session clock times the weather's time scale; spec_annexes_physique 6.4,
   spec_meteo 2.1): one clock for the sky, the light, the day and night VisGroups and the track's temperature. The game
   works the sun, the colours and the sky out at every frame (spec_meteo 0.3, 2.6): so does track_animate. */
static int g_tod_session = -1;
/* The GDB's values of the time of day, read once per track at the first use (gdb_load clears them): the four states'
   colours (the game's defaults without the keys), the blend's sun heights (SkyBlendSunAngles in degrees, else
   SkyBlendRange in sines, default -0.35 -0.05 0.05 0.35), the Latitude (radians; ok = 0 without a valid one) and the
   day of the year of RaceDate (the game's "March 21" without the key, spec_meteo 2.2): one date for the sky and the
   day / night VisGroups. */
static struct {
    int loaded, ok, yday;
    float lat;
    float amb[4][3], sun[4][3], fog[4][3], range[4];
    float year_f;          /* the game's fraction of the year of RaceDate (spec_meteo 2.2) */
    float shadow_min;      /* ShadowMinSunAngle as a sine (0.325 without the key; spec_ombres 7) */
    float north;           /* NorthDirection, radians */
    int head_req;          /* HeadlightsRequired */
} g_tod;
/* The sun's brightness: |directional colour| (0..1 a channel, sqrt 3 in full white; spec_meteo 2.3, the AI headlights). */
static float g_bright = 1.7320508f;
/* The sine of the sun's true height at the hour last applied (tod_apply); 1 without a time of day (the game's day). */
static float g_sun_sine = 1.0f;
/* The game's own ambient and sun at that hour (the GDB's, before ~Sky Scene Light; the journal's "light:" line). */
static float g_lt_amb[3], g_lt_sun[3];
static int g_lt_tod;

static float lt_lum(const float c[3]) {
    return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
}

/* The journal's "light:" line (with the sky's, at every perf line): what the scene's light gives a white face of a
   material whose ambient and diffuse are 1, in the drawing's units (0..1, the game's sat() of its sum; the colours'
   luminance): the game's ambient and sun at the hour and the scene's as drawn; level ground in the sun (S sin h + A)
   and in the shade (A), their ratio and the ambient's share; a vertical face turned to the sun (S cos h + A) and one
   turned away (A); the angle from the sun within which a face is held at 1 (every face there looks the same); the
   ambient the clouds over the camera's sun gave back (~Sky Scene Light), the sun seen there, the clouds' cover, the
   wind; the lightmaps' fade (~Dynamic Shadows Fade Lightmaps), the cloud shadows and the tone mapping on or off. */
static void light_line(char *out, size_t cap) {
    float A = lt_lum(g_scene.ambient), S = lt_lum(g_scene.light_color), h = g_sun_sine > 0.0f ? g_sun_sine : 0.0f;
    float ga = lt_lum(g_lt_amb), gs = lt_lum(g_lt_sun), ch = sqrtf(fmaxf(0.0f, 1.0f - h * h));
    float ground = fminf(1.0f, S * h + A), wall = fminf(1.0f, S * ch + A), held, back[3], seen = 1.0f, area = -1.0f, cover = 0.0f, wind = 0.0f, dl[8];
    size_t n;
    held = S > 1e-4f && (1.0f - A) / S < 1.0f ? acosf(fmaxf(-1.0f, (1.0f - A) / S)) * 57.29578f : 0.0f;
    memset(back, 0, sizeof(back));
    if (sky_enabled()) sky_light_parts(back, &seen, &area, &cover, &wind);
    snprintf(out, cap,
             "light: sun at %.1f deg; the game's ambient %.3f sun %.3f (%s), the scene's ambient %.3f %.3f %.3f (lum %.3f) sun %.3f %.3f %.3f "
             "(lum %.3f); level ground lit %.3f shade %.3f ratio %.2f, ambient share %.0f %%; wall to the sun %.3f away %.3f ratio %.2f; "
             "faces held at 1 within %.0f deg of the sun; ambient given back for the camera's clouds %.3f (sun seen %.2f, about %.2f, cover %.2f, wind %.1f m/s); "
             "lightmaps fade %.2f, cloud shadows %d, tone mapping %d",
             (double)(asinf(fminf(1.0f, fmaxf(-1.0f, g_sun_sine))) * 57.29578f), (double)ga, (double)gs, g_lt_tod ? "GDB hour" : "SCN",
             (double)g_scene.ambient[0], (double)g_scene.ambient[1], (double)g_scene.ambient[2], (double)A, (double)g_scene.light_color[0],
             (double)g_scene.light_color[1], (double)g_scene.light_color[2], (double)S, (double)ground, (double)A,
             (double)(A > 1e-4f ? ground / A : 0.0f), (double)(S * h + A > 1e-4f ? 100.0f * A / (S * h + A) : 100.0f), (double)wall, (double)A,
             (double)(A > 1e-4f ? wall / A : 0.0f), (double)held, (double)lt_lum(back), (double)seen, (double)area, (double)cover, (double)wind,
             (double)port_value(PORT_SHADOW_LIGHTMAPS), port_on(PORT_CLOUD_SHADOWS), port_on(PORT_TONE_MAPPING));
    /* ~Directional Light (sky.h sky_dir_light_info) */
    sky_dir_light_info(dl);
    n = strlen(out);
    if (port_on(PORT_DIRECTIONAL_LIGHT))
        snprintf(out + n, cap > n ? cap - n : 0,
                 "; directional light: ambient x %.2f, sun x %.2f (linear), sky up %.2f walls %.2f down %.2f (linear, level ground 1), "
                 "overcast %.2f, the sky's share of level ground's light %.0f %%",
                 (double)dl[0], (double)dl[1], (double)dl[2], (double)dl[3], (double)dl[4], (double)dl[5], (double)(100.0f * dl[6]));
}

/* Fog of the weather (spec_meteo 3.4): the SCN's planes (dry), the AIW's intermediate and deluge planes and densities,
   the intermediate level L. The AIW's IntermediateFogColor, RainyFogColor and RainyDarkness are read for the log and
   have no effect, as in 1.255 (spec_meteo 3.1). */
static struct {
    float dry[3], inter[3], rainy[3];
    float level;
    int have_level, have_inter, have_rainy, have_dens;
    float dens[2];
    float inter_color[3], rainy_color[3], darkness[2];
    int have_inter_color, have_rainy_color, have_darkness;
    float groove_wet;      /* GrooveWidthWet (the wet band), 4 m without */
    float groove_dry, groove_h; /* GrooveWidth (the groove, 4 m without: the port's reading) and GrooveHeightOffset (0) */
} g_wfog;
static void fog_weather(void);

/* ---- the sky (spec_ciel.md): declarations; the code is in its block near the time of day ----
   The SCN's blocks the sky's search can reach are recorded while it is read (SkyRec: SKYBOXI and what is under it, the
   top-level CLOUDSNY... and CLOUDRNY... instances); sky_resolve finds the game's instances among them and gives each
   mesh its role. SkyEntry: an instance the game handles (J's list, the clouds' lists, the domes, CLOUDY). */
enum { SKY_XZ = 1, SKY_Y = 2, SKY_DAYROT = 4 };
enum { SKYE_J, SKYE_SNY, SKYE_RNY, SKYE_DOME, SKYE_CLOUDY };
#define SKY_RECS 256
#define SKY_ENTRIES 48
#define SKY_LIVE 64
typedef struct SkyRec {
    char name[32];
    int parent, top, close;
    float pos[3];
} SkyRec;
typedef struct SkyEntry {
    int kind, dome, rec;
    int first_req;
    int v0_batch, v0_vert;   /* where its first mesh's vertex 0 went (J's alpha), -1 */
    float xmin, xmax;        /* the CLOUDSNY under SKYBOXI: the x span of its meshes, in their frame */
    int hidden;
} SkyEntry;
/* A batch whose vertices the sky writes again (colours, texture coordinates): its vertices kept. */
typedef struct SkyLive {
    int batch, stride, col, uv, vcount;
    uint8_t *cpu;
    float lx;                /* its instance's x: a vertex's x in its mesh is its x - lx */
    uint8_t first, scroll, dirty;
} SkyLive;
static SkyRec *g_srec;
static int g_srec_n, g_srec_closes, g_sky_named;
static SkyEntry g_skye[SKY_ENTRIES];
static int g_skye_n, g_sky_box_rec = -1, g_sky_day_rec = -1;
static SkyLive g_skyl[SKY_LIVE];
static int g_skyl_n;
static int *g_sky_list, g_sky_list_n;            /* the batches that follow the camera, by class then program */
static int g_sky_mat_named, g_sky_mat = -1;      /* a material named SKY was read, and the first one's */
static int g_dome_mat[4] = {-1, -1, -1, -1};     /* materials SUNRISE, DAY, SUNSET, NIGHT */
static float g_sky_speed[2][2];                  /* scrolling of CLOUDSNY and CLOUDRNY: (u, v) per second */
static double g_sky_t, g_sky_t_pub;              /* frame time summed since the load (steps, then as published) */
static unsigned g_sky_pub, g_sky_done;           /* publications, and the last one the drawing took */
static float g_sky_eye[3];
static int g_sky_eye_set;
static float g_sky_far_seen;                     /* the farthest sky vertex from where it is drawn about (log) */
static unsigned g_sky_uploads, g_sky_uploaded_bytes; /* prof track: the sky's vertices sent again, and that work's time */
static uint64_t g_sky_us;
static int g_sky_said;                           /* clouds' lines said in this load (log) */
static int sky_rec_open(const char *name, int parent, int top);
static void sky_resolve(MeshReq *reqs, int count);
static int sky_hidden(const Batch *b);
static void sky_adopt(const GmtMesh *mesh, const MeshReq *req, const int *mat_ids);
static void sky_adopt_batch(Batch *b, const MeshReq *req, int v0, const char *mat_name);
static int sky_keep(Batch *b, size_t stride);
static void sky_list_build(void);
struct TodOut;
static void sky_domes(const struct TodOut *o);
static void sky_reset(void);
static void sky_loaded(void);
static void sky_frame_vertices(void);
static int sky_cloud_material(const GmtMaterial *m, GmtMaterial *out);
static void sky_cloud_note(int mat);
static void sky_cloud_maps(const char *gdb_path);
static int logo_material(const GmtMaterial *m, GmtMaterial *out);
struct DrawState;
static void sky_draw_class(int cls, struct DrawState *st);
static void sky_dome_pass(struct DrawState *st, const float eye[3]);
/* The light sky (~Light Sky, sky.c sky_lite_params): its program made at the load (g_lite_sky), the dome drawn by it in
   the view being drawn (g_lite_now: the game's dome pictures are then left out). */
static int g_lite_sky, g_lite_now;
static float g_sky_cam[3];                       /* the camera the sky is put over in this view (track_draw) */

static void sky_publish(void);
static void sun_view_params(const float view[16]);
static void scene_light_params(const float sun_dir[3]);
static int sun_cascades_made(void);
static void sun_keep_forget(void);
static void tod_update(void) {
    fog_weather();
    /* The night lamps (spec_eclairage 5): the session's clock, the sun's brightness of the update before. */
    omni_night_step(g_anim_t, g_bright_lamp);
    track_set_time(weather_day_hours(), track_day_of_year());
    sky_publish();
    g_bright_lamp = g_bright;
}

/* What the light of an hour gives (track_set_time): the sun, its colours, day or night, the brightness, the sky's
   sequence case and weight. tod_ok 0: no Latitude, the SCN's colours stay. */
typedef struct TodOut {
    int tod_ok, day, sky_k;
    float light_dir[3], ambient[3], light_color[3], fog_color[3];
    float bright, sky_f;
    float sun_s, day_s;    /* the sun's height (sine) and the hour in seconds: the domes (spec_ciel 3.3) */
    SkySun sky;            /* the hour's astronomy for the port's dynamic sky (sky.h) */
} TodOut;
static void tod_compute(float hours, int yday, TodOut *o);
static void tod_apply(const TodOut *o);
static void tod_load(void);

/* Steps beside the drawing (simthread.h): the light, the fog and the sky the drawing reads are set at track_publish,
   from the weather as the last step left it (the same inputs as the last step's tod_update, whose result depends on
   nothing else); what the steps themselves read (track_brightness, track_light) follows every step as before. */
static int g_tod_due;
static TodOut g_tod_step;
static void tod_step(void);

void track_set_session(int session) {
    g_session_mask = session_mask(session);
    g_tod_session = session;
    /* A session starts (spec_eclairage 5, 6): the night lamps and the NIGHT_ materials take the sun's state at once. */
    omni_session_start(track_gdb_value("NightLightThreshold", 0.825f));
    g_night_mat = -1;
    sky_session();
    tod_update();
}

void track_set_daylight(int day) {
    g_day_mask = day ? ~1024u : ~512u;
}

void track_animate(float dt) {
    g_anim_t += dt;
    g_sky_t += dt; /* the clouds' scrolling and DAY's turn (spec_ciel 3.3, 4.3) */
    /* The light, the sky and the day / night VisGroups follow the weather's time of day at every frame (the game's Sky
       Update Frames only paces its static shadows, spec_meteo 2.3). */
    if (g_tod_session >= 0) {
        if (sim_parallel()) {
            tod_step();
        } else {
            tod_update();
            g_tod_due = 0;
        }
    }
}

/* Factor on the squared distance of a LOD test: 1 / m^2, m the view's multiplier. */
float track_lod_bias(void) {
#if MIRROR_LOD_MATCH
    /* Mirror uses the same LOD bias as the main view (gated). */
    return g_lod_mul / (g_detail_f * g_detail_f);
#else
    return g_in_mirror ? g_lod_mul : g_lod_mul / (g_detail_f * g_detail_f);
#endif
}

float track_detail_factor(void) {
    return g_detail_f;
}

static float g_detail_force;
static float render_distance_scale(void);

void track_test_detail(float f) {
    g_detail_force = f;
}

/* "sunread=0" (track.h track_test_sun_read): 1 the cascades read (the default). */
static int g_test_sun_read = 1;

void track_test_sun_read(int on) {
    g_test_sun_read = on;
}

/* Once per frame, the frame's duration: the mean M of the two middle values of the last four, the target 1 when
   F x M <= 1 (F = Auto Detail Framerate, frames per second), else max(0.5, 1 / (F x M)); f rises by
   M (|gap| + 0.01) 0.2 at most to the target, and falls by M (|gap| + 0.01) only when the gap is over 0.05. */
void track_detail_frame(float frame_dt) {
    float F = settings_value("Auto Detail Framerate", 0.0f), a[4], m, target, gap;
    int i, j, n;
    g_frames[g_frame_n & 3] = frame_dt;
    g_frame_n++;
    if (render_distance_scale() > 1.0f) { g_detail_f = 1.0f; return; }
    if (g_detail_force > 0.0f) {
        /* Test word detail=F (autotest.txt): f held, below the game's floor of 0.5 if asked (far plane checks). */
        g_detail_f = g_detail_force;
        return;
    }
    if (!(F > 0)) {
        g_detail_f = 1.0f;
        return;
    }
    n = g_frame_n < 4 ? g_frame_n : 4;
    for (i = 0; i < n; i++) a[i] = g_frames[i];
    for (i = 1; i < n; i++) {
        for (j = i; j > 0 && a[j - 1] > a[j]; j--) {
            float t = a[j];
            a[j] = a[j - 1];
            a[j - 1] = t;
        }
    }
    m = n >= 4 ? 0.5f * (a[1] + a[2]) : a[(n - 1) / 2];
    target = F * m <= 1.0f ? 1.0f : fmaxf(0.5f, 1.0f / (F * m));
    gap = target - g_detail_f;
    if (gap > 0) {
        g_detail_f += m * (gap + 0.01f) * 0.2f;
        if (g_detail_f > target) g_detail_f = target;
    } else if (-gap > 0.05f) {
        g_detail_f -= m * (-gap + 0.01f);
        if (g_detail_f < target) g_detail_f = target;
    }
}

void track_set_signals(int start_mode, int start_lit, int pit_closed) {
    g_sig_mode = start_mode;
    g_sig_lit = start_lit;
    g_sig_closed = pit_closed;
}

/* sequence[state] is the texture frame: 0 off, 1 lit. Start gantries end on green; the pit exit uses 2 for red. */
static void apply_signals(void) {
    int i;
    for (i = 0; i < g_batch_count; i++) {
        Batch *b = &g_batches[i];
        int state, frame;
        if (!b->sig_n) continue;
        if (b->sig_kind == 1) {
            if (g_sig_mode == 2) state = b->sig_n - 1;
            else if (g_sig_mode == 1) {
                state = g_sig_lit;
                if (b->sig_n >= 2 && state >= b->sig_n - 1) state = b->sig_n - 2;
            } else {
                state = 0;
            }
        } else {
            state = g_sig_closed ? 2 : 0;
        }
        if (state < 0) state = 0;
        if (state >= b->sig_n) state = b->sig_n - 1;
        frame = b->sig[state];
        if (frame < 0) frame = 0;
        if (frame > 1) frame = 1;
        if (b->sig_tex[frame]) b->tex = b->sig_tex[frame];
    }
}
static float g_rear_near = 0.05f, g_rear_far = 150.0f;   /* the SCN's rearview ClipPlanes */
/* The far plane of the SCN's view named MAINVIEW (its ClipPlanes), 0 without one: the far plane the game gives every
   vehicle camera (spec_reglages 4.1; track_main_view_far). */
static float g_main_view_far;
static float g_fog_in = 600.0f, g_fog_out = 2000.0f, g_fog_density = 0.0f;
/* ~Rain Visibility: the rain's extinction (1/m) while its visibility sets the far plane (fog_weather), else 0 */
static float g_fog_rain_ext = 0.0f;
/* The port's sky (~Sky Scene Light): the fog's distances times this under the rain (1: the game's). */
static float g_fog_scale = 1.0f;
static float g_fog_color[4] = {0.8f, 0.84f, 0.92f, 1.0f};
static int g_fog;
static int g_loaded;
static char g_status[768];

static void tod_step(void) {
    if (!g_loaded) return;
    tod_compute(weather_day_hours(), track_day_of_year(), &g_tod_step);
    g_bright = g_tod_step.bright;
    g_tod_due = 1;
}

static void dyn_laws(double dt);
static void lamps_apply(void);

void track_publish(void) {
    double dt = g_anim_t - g_anim_draw;
    g_anim_draw = g_anim_t;
    g_sky_t_pub = g_sky_t;
    dyn_laws(dt);
    /* The port's dynamic sky (sky.h): its clouds' wind and smoothing, the lightning's envelope, on the frame's game time. */
    sky_tick((float)dt, 0.0);
    /* The animations' clocks once a frame on the frame's game time, before its draws (sub_5D12F0 from the scene's
       frame), and the steward's lamps (spec_circuits 11). */
    texanim_tick((float)dt);
    lamps_apply();
    if (g_tod_due) {
        g_tod_due = 0;
        tod_update();
    }
}

/* The SCN's file window (spec_shared.md 2): the game folder, its SearchPath folders, its MASFiles. */
static MasSearch g_files;

/* Load time (port measure, the end of the circuit: line): files read and inflated, textures given to the GPU. */
static uint64_t g_ld_read_us, g_ld_tex_us;

static const char *skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    return p;
}


static int floats_after(const char *line, const char *key, float *out, int n) {
    const char *p = strstr(line, key);
    int i;
    if (!p) {
        return 0;
    }
    p = strchr(p, '(');
    if (!p) {
        return 0;
    }
    p++;
    for (i = 0; i < n; i++) {
        char *end;
        out[i] = strtof(p, &end);
        if (end == p) {
            return i;
        }
        p = end;
        while (*p == ' ' || *p == ',' || *p == '\t') {
            p++;
        }
    }
    return n;
}

static int starts_key(const char *line, const char *key) {
    return strncasecmp(skip_ws(line), key, strlen(key)) == 0;
}

static int ints_after(const char *line, const char *key, int *out, int n) {
    const char *p = strstr(line, key);
    int i;
    if (!p) return 0;
    p = strchr(p, '(');
    if (!p) return 0;
    p++;
    for (i = 0; i < n; i++) {
        char *end;
        out[i] = (int)strtol(p, &end, 10);
        if (end == p) return i;
        p = end;
        while (*p == ' ' || *p == ',' || *p == '\t') p++;
    }
    return n;
}

static const char *next_line(const char *cursor, char *line, size_t cap) {
    size_t n = 0;
    while (cursor[n] && cursor[n] != '\n' && n + 1 < cap) {
        line[n] = cursor[n];
        n++;
    }
    line[n] = 0;
    while (cursor[n] && cursor[n] != '\n') {
        n++;
    }
    if (cursor[n] == '\n') {
        n++;
    }
    {
        char *comment = strstr(line, "//");
        if (comment) {
            *comment = 0;
        }
    }
    return cursor + n;
}

/* ---- SCN lines (spec_circuits 1.1) ----
   A line holds blank-separated KEY=value pairs; keys are compared without case. A value in parentheses runs to its
   closing one (blanks inside), a quoted one to its quote; tests on a value (TRUE, FALSE, LINEAR...) ignore its case. */

static const char *scn_value_end(const char *v) {
    if (*v == '(') {
        while (*v && *v != ')') v++;
        return *v ? v + 1 : v;
    }
    if (*v == '"') {
        v++;
        while (*v && *v != '"') v++;
        return *v ? v + 1 : v;
    }
    while (*v && *v != ' ' && *v != '\t' && *v != '\r') v++;
    return v;
}

/* Start of KEY's value on the line, or 0. */
static const char *scn_find(const char *line, const char *key) {
    size_t n = strlen(key);
    const char *p = line;
    while (*p) {
        const char *k;
        p = skip_ws(p);
        if (!*p) break;
        k = p;
        while (*p && *p != '=' && *p != ' ' && *p != '\t') p++;
        if (*p != '=') continue;
        p++;
        if ((size_t)(p - 1 - k) == n && strncasecmp(k, key, n) == 0) return p;
        p = scn_value_end(p);
    }
    return 0;
}

/* KEY's value, quotes taken off (parentheses kept). 0 when the line has no such key. */
static int scn_value(const char *line, const char *key, char *out, size_t cap) {
    const char *v = scn_find(line, key), *e;
    size_t n;
    if (!v) return 0;
    e = scn_value_end(v);
    if (*v == '"') {
        v++;
        if (e > v && e[-1] == '"') e--;
    }
    n = (size_t)(e - v);
    if (n + 1 > cap) n = cap - 1;
    memcpy(out, v, n);
    out[n] = 0;
    return 1;
}

/* A SearchPath= or MASFile= value of a scene line, as the game's scene reader takes it (spec_shared.md 2.2: the track's
   SCN and a car's GEN go through the same reader, spin.c gen_dir_line): 0 when the line has no such key.
   - SearchPath= takes the rest of the line up to a quotation mark (an opening one skipped), its trailing blanks off:
     the folders of a track may hold blanks ("SearchPath=World Circuits - Endurance 24H\LagunaSeca", RallyWorld's
     "SearchPath=Era Del Cardon\LasVallas");
   - MASFile= takes the rest of the line when the line holds that key alone (one '='), else the word after the key;
     then its first value, cut at a '(' or a ',' and at a ')'. */
static int scn_window_value(const char *line, const char *key, char *out, size_t cap) {
    const char *v = scn_find(line, key), *e;
    size_t n = 0;
    if (!v || !cap) return 0;
    if (strcasecmp(key, "SearchPath") == 0) {
        if (*v == '"') v++;
        for (e = v; *e && *e != '"' && *e != '\r' && *e != '\n'; e++) {
        }
    } else {
        int eq = 0;
        for (e = line; *e; e++) eq += *e == '=';
        while (*v == '(' || *v == ',') v++;
        if (*v == '"') v++;
        if (eq == 1) {
            for (e = v; *e && *e != '"' && *e != '\r' && *e != '\n'; e++) {
            }
        } else {
            for (e = v; *e && *e != '"' && *e != ' ' && *e != '\t' && *e != '\r' && *e != '\n'; e++) {
            }
        }
        {
            const char *c;
            for (c = v; c < e; c++) {
                if (*c == '(' || *c == ',' || *c == ')') {
                    e = c;
                    break;
                }
            }
        }
    }
    while (e > v && (e[-1] == ' ' || e[-1] == '\t')) e--;
    n = (size_t)(e - v);
    if (n + 1 > cap) n = cap - 1;
    memcpy(out, v, n);
    out[n] = 0;
    return 1;
}

static int scn_is(const char *line, const char *key, const char *word) {
    char v[32];
    return scn_value(line, key, v, sizeof(v)) && strcasecmp(str_trim(v), word) == 0;
}

/* The numbers of KEY=(a, b, c) (or KEY=a): how many were read. */
static int scn_floats(const char *line, const char *key, float *out, int n) {
    char v[160], *p, *end;
    int i;
    if (!scn_value(line, key, v, sizeof(v))) return 0;
    p = v;
    for (i = 0; i < n; i++) {
        while (*p == '(' || *p == ' ' || *p == ',' || *p == '\t') p++;
        out[i] = strtof(p, &end);
        if (end == p) return i;
        p = end;
    }
    return n;
}

/* A shadow key of a MeshFile line (spec_ombres 1.1): KEY=(mode, kind, w, h[, blot]), mode TRUE, STATIC or DYNAMIC (any
   other: the key is not taken), kind SOLID or TEXTURE. */
static int scn_shadow(const char *line, const char *key, ShadowSpec *s, char *blot, size_t cap) {
    char v[160], *part[5], *p;
    int n = 0, i;
    if (!scn_value(line, key, v, sizeof(v))) return 0;
    p = v;
    while (*p == '(' || *p == ' ' || *p == '\t') p++;
    while (n < 5 && *p) {
        char *e;
        while (*p == ' ' || *p == '\t') p++;
        part[n++] = p;
        e = p;
        while (*e && *e != ',' && *e != ')') e++;
        p = *e ? e + 1 : e;
        *e = 0;
        if (n) str_trim(part[n - 1]);
    }
    for (i = 0; i < n; i++) part[i] = str_trim(part[i]);
    if (n < 1 || (strcasecmp(part[0], "TRUE") != 0 && strcasecmp(part[0], "STATIC") != 0 && strcasecmp(part[0], "DYNAMIC") != 0)) return 0;
    memset(s, 0, sizeof(*s));
    s->dynamic_mode = strcasecmp(part[0], "DYNAMIC") == 0;
    s->texture = n > 1 && strcasecmp(part[1], "TEXTURE") == 0;
    s->w = n > 2 ? atoi(part[2]) : 0;
    s->h = n > 3 ? atoi(part[3]) : 0;
    if (!s->w) s->w = 64;
    if (!s->h) s->h = 64;
    blot[0] = 0;
    if (n > 4) str_copy(blot, cap, part[4]);
    return 1;
}

/* ShadowReceiver=TRUE (a second word after it is not read by the game either). */
static int scn_receiver(const char *line) {
    char v[64], *p, *e;
    if (!scn_value(line, "ShadowReceiver", v, sizeof(v))) return 0;
    p = v;
    while (*p == '(' || *p == ' ' || *p == '\t') p++;
    e = p;
    while (*e && *e != ',' && *e != ')') e++;
    *e = 0;
    return strcasecmp(str_trim(p), "TRUE") == 0;
}

/* ---- files ---- */

static int pull(const char *name, uint8_t **out, size_t *out_size) {
    uint64_t t0 = prof_now();
    int ok = mas_search_read(&g_files, name, out, out_size);
    g_ld_read_us += prof_now() - t0;
    return ok;
}

/* The scene's files for the texture MIRROR's note (cockpit_mirror_note). */
static int mirror_read(const char *name, uint8_t **data, size_t *size, void *ctx) {
    (void)ctx;
    return pull(name, data, size);
}

/* The game folder (the nearest folder above the SCN holding Config.ini) and TracksDir, the base folder of the SCN's
   relative SearchPaths and of "." (the rFm's ConfigOverrides, else Config.ini). */
static void scene_folders(const char *scn_dir, char *root, size_t root_cap, char *base, size_t base_cap) {
    char dir[PATH_CAP];
    char probe[PATH_CAP];
    char rel[128];
    size_t n;
    int i;
    root[0] = base[0] = 0;
    str_copy(dir, sizeof(dir), scn_dir);
    for (i = 0; i < 10 && dir[0]; i++) {
        if (find_ci(dir, "Config.ini", probe, sizeof(probe))) {
            str_copy(root, root_cap, dir);
            break;
        }
        parent_of(dir, dir, sizeof(dir));
    }
    /* A copy without Config.ini (ux0:data/rfvita need not hold it): the folder holding GameData. */
    str_copy(dir, sizeof(dir), scn_dir);
    for (i = 0; i < 10 && dir[0] && !root[0]; i++) {
        if (find_ci(dir, "GameData", probe, sizeof(probe))) {
            str_copy(root, root_cap, dir);
            break;
        }
        parent_of(dir, dir, sizeof(dir));
    }
    if (root[0]) {
        rfm_config_value(root, "TracksDir", "GameData\\Locations\\", rel, sizeof(rel));
        n = strlen(rel);
        while (n > 0 && (rel[n - 1] == '\\' || rel[n - 1] == '/')) rel[--n] = 0;
        if (!rel[0] || !resolve_from(root, rel, base, base_cap)) base[0] = 0;
    }
    if (!base[0]) {
        /* No game folder: the Locations folder above the SCN, as before. */
        str_copy(dir, sizeof(dir), scn_dir);
        for (i = 0; i < 6 && dir[0]; i++) {
            const char *b = strrchr(dir, '/');
            b = b ? b + 1 : dir;
            if (strcasecmp(b, "Locations") == 0) {
                str_copy(base, base_cap, dir);
                break;
            }
            parent_of(dir, dir, sizeof(dir));
        }
        if (!base[0]) {
            parent_of(scn_dir, dir, sizeof(dir));
            parent_of(dir, base, base_cap);
        }
    }
}

/* The track's references in the registry of materials by name (matreg.h), and its GMT that took an earlier definition. */
static MatRegHold g_matreg;
static int g_matreg_taken;

/* ---- textures ---- */

/* The track's maps the cars took (spec_materiaux_textures 2: one registry of textures by name for the whole scene; the
   track, loaded first, makes them): a map stays while a car holds it, even past the track's unload. */
typedef struct Borrow {
    unsigned tex;
    int count;
    int orphan; /* the track is gone: freed at the last return */
} Borrow;
static Borrow *g_borrow;
static int g_borrow_n, g_borrow_cap;

static int borrowed(unsigned tex) {
    int i;
    for (i = 0; i < g_borrow_n; i++) {
        if (g_borrow[i].tex == tex && g_borrow[i].count > 0) {
            g_borrow[i].orphan = 1; /* asked at the unload or on a swap: from now on the car's to free */
            return 1;
        }
    }
    return 0;
}

/* Mips of a stage's map (spec_shaders 6.7, spec_modeles_voiture 5.3): with the MIP Mapping option, for a stage flagged
   0x4 / 0x8 that wants more than one level; Texture Filter "Bilinear" takes the nearest level, the others blend two. */
static int stage_mip_mode(const GmtStage *g) {
    float tf;
    if (settings_value("MIP Mapping", 1.0f) <= 0.0f || !g || !(g->flags & GMT_STAGE_MIPS) || g->mip_levels == 1) return 0;
    /* 1 the nearest level, 2 two blended, 3..6 the anisotropic X2..X16 (gfx_tex_file). */
    tf = settings_value("Texture Filter", 1.0f);
    return tf >= 1.0f ? 1 + (int)(tf < 5.0f ? tf : 5.0f) : 1;
}

static int g_tex_mips; /* mip mode of the texture_for in progress */
static int g_tex_keep; /* its stage is flagged "no reduction" (GMT_STAGE_NO_REDUCE): the detail skip leaves it alone */
static unsigned g_tex_sflags; /* its stage's flags (Compressed Textures: 0x1 and 0x8000 exempt, glview_auto_dxt) */
static uint32_t g_tex_skey; /* its stage's colour keys (image_stage_key, spec_materiaux_textures 9) */

/* Texture detail of the scene (spec_perf 3.5, spec_cameras 5.2.4): Texture Detail skips 3 - level mips of every map
   the scene creates, a map flagged "no reduction" excepted. g_tex_auto: the levels the GPU memory budget adds when
   the console cannot hold the track's maps at that level (port, glview_budget_level; 0 with room for all). */
static int g_tex_skip, g_tex_auto;
static int g_gpu_test; /* "~GPU Test" of the frame being drawn (see track_gpu_test) */

/* While the scene's meshes are read, its textures are only listed (port, GPU memory budget): the geometry goes to
   the GPU first, whole, then the maps are loaded at the level their sizes allow (flush_textures). A listed texture
   stands in the materials and lots as TEX_HOLD + its index until then. kind: 0 a base map, 1 a map of another stage,
   2 a cube map. */
#define TEX_HOLD 0x7F000000u
typedef struct TexReq {
    char name[64];
    int frame;
    unsigned sflags; /* the stage's flags (Compressed Textures) */
    uint32_t skey;   /* the stage's colour keys */
    uint8_t kind, mip_mode, keep;
    uint32_t kib[4]; /* what it takes with 0..3 levels more than the game's */
} TexReq;
static TexReq *g_tex_req;
static int g_tex_defer;
static unsigned g_tex_plan[4]; /* what the listed maps take at 0..3 levels more, KiB */

static int tex_skip(int keep) {
    return keep ? 0 : g_tex_skip + g_tex_auto;
}

/* The files a base map is looked for in, in order: <base>NN.<ext> for a frame, then <base>.<ext>, with the name's
   own extension first, then .dds, .tga, .bmp. Returns the next one, 0 at the end. */
static int base_file(const char *name, int frame, int step, char *file, size_t cap) {
    char exts[4][8] = {"", ".dds", ".tga", ".bmp"};
    char base[64];
    char *dot;
    int first = (frame >= 0 && frame < 100) ? 0 : 1, pass = first + step / 4, t = step % 4;
    if (pass >= 2) return 0;
    str_copy(base, sizeof(base), name);
    dot = strrchr(base, '.');
    if (dot) {
        str_copy(exts[0], sizeof(exts[0]), dot);
        *dot = 0;
    }
    if (pass == 0) snprintf(file, cap, "%s%02d%s", base, frame, exts[t]);
    else snprintf(file, cap, "%s%s", base, exts[t]);
    return 1;
}

/* A scene's map no file gave (spec_materiaux_textures 12): log.txt says once a file whether it was not found or found and
   not read, with its kind (glview_tex_not_loaded). */
static void track_tex_not_loaded(const char *asked, const char *found, const uint8_t *head, size_t got, size_t full) {
    char owner[96];
    snprintf(owner, sizeof(owner), "track %s", g_gdb_name);
    glview_tex_not_loaded(owner, asked, found, head, got, full, 0, 0);
}

static unsigned load_base(const char *name, int frame, int mip_mode, int keep, unsigned sflags, uint32_t skey) {
    char file[112], found[112] = "";
    uint8_t head[128];
    size_t got = 0, full = 0;
    unsigned tex = 0;
    int step;
    for (step = 0; !tex && base_file(name, frame, step, file, sizeof(file)); step++) {
        uint8_t *data = 0;
        size_t size = 0;
        if (pull(file, &data, &size)) {
            uint64_t t0 = prof_now();
            str_copy(found, sizeof(found), file);
            got = size < sizeof(head) ? size : sizeof(head);
            full = size;
            memcpy(head, data, got);
            int skip = tex_skip(keep);
            size_t dsize = 0;
            /* Compressed Textures (spec_materiaux_textures 6): a picture becomes the DXT the game's Direct3D makes of
               it, at its level, with its levels, with the stage's colour keys (spec_materiaux_textures 9); a DDS keeps
               its own format (spec_materiaux_textures 12). */
            uint32_t key = skey;
            uint8_t *dds = glview_auto_dxt(file, data, size, sflags, 1, key, 0, skip, 0, mip_mode > 0, &dsize);
            if (dds) {
                free(data);
                data = dds;
                size = dsize;
                skip = 0;
            } else {
                key = glview_file_key(file, data, size, sflags, key, skip);
            }
            /* A DDS's skipped levels are cut in its own buffer (port, newlib heap: glview_upload_encoded_skip copied
               the kept levels out, beside the file): the same DDS. */
            if (skip > 0 && image_dds_format(data, size) != DDS_NONE) {
                image_dds_cut(&data, &size, skip, 0);
                skip = 0;
            }
            tex = glview_upload_map(file, data, size, mip_mode, skip, key).tex;
            g_ld_tex_us += prof_now() - t0;
            free(data);
        }
    }
    if (!tex) track_tex_not_loaded(name, found[0] ? found : 0, head, got, full);
    return tex;
}

/* What a file about to be loaded will take in the GPU heaps at 0..3 levels more (KiB), from its first bytes; 0 when
   the scene has no such file. */
static int peek_kib(const char *file, int stage, int mips, int keep, uint32_t kib[4]) {
    uint8_t head[128];
    size_t got = 0, full = 0;
    uint64_t t0 = prof_now();
    int ok = mas_search_peek(&g_files, file, head, sizeof(head), &got, &full), k;
    g_ld_read_us += prof_now() - t0;
    if (!ok) return 0;
    for (k = 0; k < 4; k++) {
        kib[k] = (glview_tex_estimate(file, head, got, full, stage, mips, keep ? 0 : g_tex_skip + k, 0) + 1023u) / 1024u;
    }
    return 1;
}

/* Room for one more map in the scene's tables, grown when full (the game has no bound: Targa Florio has more than 1 024
   maps); 0 without memory. */
static int tex_room(void) {
    if (g_tex_count >= g_tex_cap) {
        int cap = g_tex_cap ? g_tex_cap * 2 : 1024, ok = 1;
        void *a = realloc(g_tex_name, (size_t)cap * sizeof(*g_tex_name));
        if (a) g_tex_name = a; else ok = 0;
        a = ok ? realloc(g_tex, (size_t)cap * sizeof(unsigned)) : 0;
        if (a) g_tex = a; else ok = 0;
        if (ok && g_tex_req) {
            a = realloc(g_tex_req, (size_t)cap * sizeof(TexReq));
            if (a) g_tex_req = a; else ok = 0;
        }
        if (!ok) return 0;
        g_tex_cap = cap;
    }
    return 1;
}

/* A registry key: the name without its extension, lower case, and the kind (spec_materiaux_textures 2: the game's
   registry finds a texture by its base name, STK_BODY.TGA and STK_BODY.DDS being one; the port keeps the base maps
   (#frame), the other stages' (#s) and the cube maps (#cube) apart, as its backends make them differently). */
static void tex_key(const char *name, const char *kind, char *key, size_t cap) {
    char base[64];
    char *dot;
    str_copy(base, sizeof(base), name);
    dot = strrchr(base, '.');
    if (dot) *dot = 0;
    snprintf(key, cap, "%s#%s", base, kind);
    str_tolower(key);
}

static unsigned texture_for(const char *name, int frame) {
    char key[72], kind[16];
    int i;
    if (!name || !name[0]) {
        return 0;
    }
    snprintf(kind, sizeof(kind), "%d", frame);
    tex_key(name, kind, key, sizeof(key));
    for (i = 0; i < g_tex_count; i++) {
        if (strcmp(g_tex_name[i], key) == 0) {
            return g_tex[i];
        }
    }
    if (!tex_room()) {
        return 0;
    }
    str_copy(g_tex_name[g_tex_count], sizeof(g_tex_name[0]), key);
    g_tex[g_tex_count] = 0;
    if (g_sv.on) {
        /* An animated map's frame: "<base>NN.<ext>" first (base_file), kept as "NN:name". */
        char fn[72];
        if (frame >= 0 && frame < 100) snprintf(fn, sizeof(fn), "%02d:%s", frame, name);
        else str_copy(fn, sizeof(fn), name);
        sv_tex(frame >= 0 && frame < 100 ? 'a' : 'b', fn);
    }
    if (g_tex_defer && g_tex_req) {
        TexReq *q = &g_tex_req[g_tex_count];
        char file[112];
        int step;
        memset(q, 0, sizeof(*q));
        for (step = 0; base_file(name, frame, step, file, sizeof(file)); step++) {
            if (peek_kib(file, 0, (g_tex_mips > 0 ? 1 : 0) | 2, g_tex_keep, q->kib)) {
                str_copy(q->name, sizeof(q->name), name);
                q->frame = frame;
                q->kind = 0;
                q->mip_mode = (uint8_t)g_tex_mips;
                q->keep = (uint8_t)g_tex_keep;
                q->sflags = g_tex_sflags;
                q->skey = g_tex_skey;
                g_tex[g_tex_count] = TEX_HOLD + (unsigned)g_tex_count;
                break;
            }
        }
        if (!g_tex[g_tex_count]) track_tex_not_loaded(name, 0, 0, 0, 0);
    } else {
        g_tex[g_tex_count] = load_base(name, frame, g_tex_mips, g_tex_keep, g_tex_sflags, g_tex_skey);
    }
    return g_tex[g_tex_count++];
}

static unsigned load_stage(const char *name, int mip_mode, int keep, unsigned sflags, uint32_t skey) {
    char base[64], file[80];
    char *dot;
    uint8_t *data = 0, head[128];
    size_t size = 0, full = 0;
    const char *got;
    unsigned tex = 0;
    str_copy(base, sizeof(base), name);
    dot = strrchr(base, '.');
    if (dot) *dot = 0;
    snprintf(file, sizeof(file), "%s.dds", base);
    got = pull(file, &data, &size) ? file : pull(name, &data, &size) ? name : 0;
    if (got) {
        uint64_t t0 = prof_now();
        int skip = tex_skip(keep);
        size_t dsize = 0, hn = size < sizeof(head) ? size : sizeof(head);
        memcpy(head, data, hn);
        full = size;
        /* Compressed Textures (spec_materiaux_textures 6): the other stages' maps too, with their colour keys. */
        uint32_t key = skey;
        uint8_t *dds = glview_auto_dxt(got, data, size, sflags, 1, key, 0, skip, 0, mip_mode > 0, &dsize);
        if (dds) {
            free(data);
            data = dds;
            size = dsize;
            skip = 0;
        } else {
            key = glview_file_key(got, data, size, sflags, key, skip);
        }
        if (skip > 0 && image_dds_format(data, size) != DDS_NONE) {
            image_dds_cut(&data, &size, skip, 0);
            skip = 0;
        }
        tex = glview_upload_stage(got, data, size, skip, mip_mode, key).tex;
        g_ld_tex_us += prof_now() - t0;
        free(data);
        if (!tex) track_tex_not_loaded(name, got, head, hn, full);
    } else {
        track_tex_not_loaded(name, 0, 0, 0, 0);
    }
    return tex;
}

/* A map of another stage (specular, bump, detail): compressed, as the game keeps them (glview_upload_stage). */
static unsigned stage_tex_for(const char *name, int mip_mode, int keep, unsigned sflags, uint32_t skey) {
    char key[72];
    int i;
    if (!name || !name[0] || strcasecmp(name, "MATH") == 0) return 0;
    tex_key(name, "s", key, sizeof(key));
    for (i = 0; i < g_tex_count; i++) {
        if (strcmp(g_tex_name[i], key) == 0) return g_tex[i];
    }
    if (!tex_room()) return 0;
    str_copy(g_tex_name[g_tex_count], sizeof(g_tex_name[0]), key);
    g_tex[g_tex_count] = 0;
    if (g_sv.on) sv_tex('s', name);
    if (g_tex_defer && g_tex_req) {
        TexReq *q = &g_tex_req[g_tex_count];
        char base[64], file[80];
        char *dot;
        memset(q, 0, sizeof(*q));
        str_copy(base, sizeof(base), name);
        dot = strrchr(base, '.');
        if (dot) *dot = 0;
        snprintf(file, sizeof(file), "%s.dds", base);
        if (peek_kib(file, 1, mip_mode > 0 ? 1 : 0, keep, q->kib) || peek_kib(name, 1, mip_mode > 0 ? 1 : 0, keep, q->kib)) {
            str_copy(q->name, sizeof(q->name), name);
            q->kind = 1;
            q->mip_mode = (uint8_t)mip_mode;
            q->keep = (uint8_t)keep;
            q->sflags = sflags;
            q->skey = skey;
            g_tex[g_tex_count] = TEX_HOLD + (unsigned)g_tex_count;
        } else {
            track_tex_not_loaded(name, 0, 0, 0, 0);
        }
    } else {
        g_tex[g_tex_count] = load_stage(name, mip_mode, keep, sflags, skey);
    }
    return g_tex[g_tex_count++];
}

static unsigned load_cube(const char *name) {
    char base[64], file[80];
    char *dot;
    uint8_t *data = 0;
    size_t size = 0;
    unsigned tex = 0;
    str_copy(base, sizeof(base), name);
    dot = strrchr(base, '.');
    if (dot) *dot = 0;
    /* The game's order: the .DDS first, then the name as written. */
    snprintf(file, sizeof(file), "%s.dds", base);
    if (pull(file, &data, &size) || pull(name, &data, &size)) {
        uint64_t t0 = prof_now();
        /* A DDS that is not a cube map: the game's cube filled with its constant (glview_upload_cube_stage). */
        tex = glview_upload_cube_stage(data, size, 0);
        g_ld_tex_us += prof_now() - t0;
        free(data);
    }
    return tex;
}

/* A stage's cube map (CubeMap, ReflectionMap). */
static unsigned cube_for(const char *name) {
    char key[72];
    int i;
    if (!name || !name[0] || strcasecmp(name, "MATH") == 0) return 0;
    tex_key(name, "cube", key, sizeof(key));
    for (i = 0; i < g_tex_count; i++) {
        if (strcmp(g_tex_name[i], key) == 0) return g_tex[i];
    }
    if (!tex_room()) return 0;
    str_copy(g_tex_name[g_tex_count], sizeof(g_tex_name[0]), key);
    g_tex[g_tex_count] = 0;
    if (g_sv.on) sv_tex('c', name);
    if (g_tex_defer && g_tex_req) {
        TexReq *q = &g_tex_req[g_tex_count];
        char base[64], file[80];
        char *dot;
        uint32_t kib[4];
        memset(q, 0, sizeof(*q));
        str_copy(base, sizeof(base), name);
        dot = strrchr(base, '.');
        if (dot) *dot = 0;
        snprintf(file, sizeof(file), "%s.dds", base);
        if (peek_kib(file, 1, 0, 1, kib) || peek_kib(name, 1, 0, 1, kib)) {
            /* Its longitude / latitude resample, compressed (glview_upload_cube): the same at every level. */
            int k;
            str_copy(q->name, sizeof(q->name), name);
            q->kind = 2;
            for (k = 0; k < 4; k++) q->kib[k] = 128;
            g_tex[g_tex_count] = TEX_HOLD + (unsigned)g_tex_count;
        }
    } else {
        g_tex[g_tex_count] = load_cube(name);
    }
    return g_tex[g_tex_count++];
}

static void tex_settle(unsigned *slot) {
    if ((*slot & 0xFF000000u) == TEX_HOLD) {
        unsigned i = *slot - TEX_HOLD;
        *slot = i < (unsigned)g_tex_count ? g_tex[i] : 0;
    }
}

/* Every place of the scene that holds a texture of the scene. */
static void tex_each(void (*fn)(unsigned *slot)) {
    int i, k, s;
    for (i = 0; i < g_mat_count; i++) {
        TMat *m = &g_mats[i];
        for (s = 0; s < RS_COUNT; s++) fn(&m->tex[s]);
        for (s = 0; s < 2; s++) {
            for (k = 0; k < 8; k++) fn(&m->frames[s][k]);
            if (g_mat_frame[s]) fn(&g_mat_frame[s][i]);
        }
    }
    for (i = 0; i < g_batch_count; i++) {
        fn(&g_batches[i].tex);
        fn(&g_batches[i].sig_tex[0]);
        fn(&g_batches[i].sig_tex[1]);
    }
    for (i = 0; i < g_banim_n; i++) {
        for (k = 0; k < 16; k++) fn(&g_banim[i].tex[k]);
    }
}

/* ---- Animated maps, the steward's lamps and the number pylon (spec_circuits 11) ---- */

static const char *name_holds(const char *text, const char *word) {
    size_t n = strlen(word);
    for (; *text; text++) {
        if (strncasecmp(text, word, n) == 0) return text;
    }
    return 0;
}

/* The steward's lamps of the scene, from its instances' names (sub_487BF0: every instance whose name holds
   "CautionLight", its glow "CAUTIONGLOW" followed by what comes after it; sub_48BD00: PITLIGHTIN and PITGLOWIN). */
static void lamps_prepare(MeshReq *reqs, int count) {
    int i, j, pitin = 0;
    g_lamp_n = 0;
    g_lamp_want[0] = g_lamp_want[1] = 0;
    for (i = 0; i <= count; i++) {
        Lamp l;
        const char *at;
        memset(&l, 0, sizeof(l));
        if (i < count) {
            if (!strcasecmp(reqs[i].name, "PITLIGHTIN") || !strcasecmp(reqs[i].name, "PITGLOWIN")) pitin = 1;
            at = name_holds(reqs[i].name, "CautionLight");
            if (!at) continue;
            str_copy(l.name, sizeof(l.name), reqs[i].name);
            snprintf(l.glow, sizeof(l.glow), "CAUTIONGLOW%s", at + 12);
            l.kind = LAMP_CAUTION;
        } else {
            if (!pitin) break;
            str_copy(l.name, sizeof(l.name), "PITLIGHTIN");
            str_copy(l.glow, sizeof(l.glow), "PITGLOWIN");
            l.kind = LAMP_PITIN;
        }
        for (j = 0; j < g_lamp_n && strcasecmp(g_lamp[j].name, l.name) != 0; j++) {}
        if (j < g_lamp_n) continue;
        if (g_lamp_n >= g_lamp_cap) {
            int cap = g_lamp_cap ? g_lamp_cap * 2 : 16;
            Lamp *grown = realloc(g_lamp, (size_t)cap * sizeof(Lamp));
            if (!grown) break;
            g_lamp = grown;
            g_lamp_cap = cap;
        }
        g_lamp[g_lamp_n++] = l;
    }
    for (i = 0; i < count; i++) {
        reqs[i].lamp = 0;
        reqs[i].lamp_glow = 0;
        for (j = 0; j < g_lamp_n; j++) {
            if (!strcasecmp(reqs[i].name, g_lamp[j].name) || !strcasecmp(reqs[i].name, g_lamp[j].glow)) {
                reqs[i].lamp = (int16_t)(j + 1);
                reqs[i].lamp_glow = (uint8_t)(strcasecmp(reqs[i].name, g_lamp[j].name) != 0);
                break;
            }
        }
    }
}

/* A material whose base stage plays by itself (modes 1 to 4), or any animated material of a steward's lamp. */
static int anim_material(const GmtMaterial *m, const MeshReq *req) {
    const GmtStage *st = m->base >= 0 && m->base < m->stage_count ? &m->stages[m->base] : 0;
    if (m->frames < 2 || m->seq_count < 1) return 0;
    return req->lamp || (st && texanim_moves(st->anim_type));
}

/* The animation of a batch, as a primitive starts in the game: playing from entry 0; a lamp's stopped at image 0
   (sub_482CF0). The textures of its files are those of the scene. */
static void banim_make(Batch *b, const GmtMaterial *m, const MeshReq *req) {
    const GmtStage *st = m->base >= 0 && m->base < m->stage_count ? &m->stages[m->base] : 0;
    BAnim *ba;
    int f, n;
    if (g_banim_n >= g_banim_cap) {
        int cap = g_banim_cap ? g_banim_cap * 2 : 64;
        BAnim *grown = realloc(g_banim, (size_t)cap * sizeof(BAnim));
        if (!grown) return;
        g_banim = grown;
        g_banim_cap = cap;
    }
    ba = &g_banim[g_banim_n];
    memset(ba, 0, sizeof(*ba));
    texanim_init(&ba->a, texanim_clock(m->name, st ? st->anim_rate : 0.0f), st ? st->anim_type : 0, m->seq, m->seq_count);
    n = m->frames < 16 ? m->frames : 16;
    for (f = 0; f < n; f++) ba->tex[f] = texture_for(m->texture, f);
    ba->lamp = req->lamp;
    if (ba->lamp) {
        texanim_stop(&ba->a);
        texanim_image(&ba->a, 0);
    }
    b->anim = ++g_banim_n;
    f = texanim_file(&ba->a);
    b->tex = f < 16 && ba->tex[f] ? ba->tex[f] : ba->tex[0];
}

/* ~Wet Mirror View (port.h PORT_WET_MIRROR_VIEW; track_wet_view): the wet ground's own view being drawn (1), and what
   the main view's programs read of it: its target, the frame it was drawn in, its camera's view and projection (its
   target's turn of the rows included), its picture's and its depth's textures; the main view's eye (its scene's
   groups); the plane's height; its count and its time on the processor for the "wet:" line. */
static int g_wet_view;
#ifdef __ANDROID__
/* gfx_gles_android.c */
void mf_refl_view(int mode, const float view[16], float plane_y);
void mf_refl_picture(unsigned tex);
#endif
static struct {
    GlTarget t;
    int on;
    unsigned frame;
    float view[16], proj[16];
    unsigned color, depth;
    float eye[3];
    float plane;
    unsigned views, fails;
    uint64_t us;
} g_wv;

/* The batch is drawn in a view: its animation steps when its clock is due (sub_5EAA40 then sub_5D1400), and the map
   follows. 0 when mode 4 has switched its instance off. The wet ground's own view (~Wet Mirror View, not the game's)
   reads the map without stepping it: the main view drawn after it steps it as without it. */
static int banim_drawn(Batch *b) {
    BAnim *ba = &g_banim[b->anim - 1];
    int f;
    g_banim_drawn++;
    if (!g_wet_view && texanim_drawn(&ba->a)) g_banim_steps++;
    if (ba->a.off) return 0;
    f = texanim_file(&ba->a);
    if (f < 16 && ba->tex[f]) b->tex = ba->tex[f];
    return 1;
}

/* The steward's states (sub_487B50) put on the lamps that changed: n > 0 plays from image n, 0 holds at image 0. */
static void lamps_apply(void) {
    int i, j;
    for (i = 0; i < g_lamp_n; i++) {
        Lamp *l = &g_lamp[i];
        int want = g_lamp_want[l->kind == LAMP_PITIN];
        if (want == l->applied) continue;
        l->applied = want;
        for (j = 0; j < g_banim_n; j++) {
            BAnim *ba = &g_banim[j];
            if (ba->lamp != i + 1) continue;
            if (want) texanim_play(&ba->a);
            else texanim_hold(&ba->a);
            texanim_image(&ba->a, want);
        }
    }
    for (j = 0; j < g_batch_count; j++) {
        Batch *b = &g_batches[j];
        if (b->anim && g_banim[b->anim - 1].lamp) {
            BAnim *ba = &g_banim[b->anim - 1];
            int f = texanim_file(&ba->a);
            if (f < 16 && ba->tex[f]) b->tex = ba->tex[f];
        }
    }
}

void track_caution_lights(int state) {
    g_lamp_want[0] = state;
}

void track_pitin_lights(int state) {
    g_lamp_want[1] = state;
}

static unsigned g_score_shown;
static unsigned g_view_serial;
/* ~Wet Mirror View: the wet ground's own view took the serial of the main view drawn next, which keeps it (track_draw) */
static int g_serial_lent;

unsigned track_view_serial(void) {
    return g_view_serial;
}

void track_set_scoreboard(unsigned tex) {
    int i;
    if (!tex || tex == g_score_shown) return;
    g_score_shown = tex;
    for (i = 0; i < g_batch_count; i++) {
        if (g_batches[i].score) g_batches[i].tex = tex;
    }
}

void track_anim_note(char *out, size_t cap) {
    int clocks = 0, due = 0, lamps_on = 0, i;
    unsigned steps = 0;
    texanim_counts(&clocks, &due, &steps);
    for (i = 0; i < g_lamp_n; i++) lamps_on += g_lamp[i].applied != 0;
    snprintf(out, cap, "track anim: %d animated batches, %d clocks (%d due), %u draws %u steps; lamps %d (%d lit; caution %d, pit entry %d)", g_banim_n,
             clocks, due, g_banim_drawn, g_banim_steps, g_lamp_n, lamps_on, g_lamp_want[0], g_lamp_want[1]);
    g_banim_drawn = g_banim_steps = 0;
}

static unsigned load_req(const TexReq *q) {
    return q->kind == 2 ? load_cube(q->name) : q->kind == 1 ? load_stage(q->name, q->mip_mode, q->keep, q->sflags, q->skey)
           : load_base(q->name, q->frame, q->mip_mode, q->keep, q->sflags, q->skey);
}

static unsigned g_tex_swap_old, g_tex_swap_new;

static void tex_swap(unsigned *slot) {
    if (*slot == g_tex_swap_old) *slot = g_tex_swap_new;
}

/* Test word "oldraise" (vita3k.txt): the step as it was before 14 November 2026 (every reduced map freed, then all
   loaded again), to set the two against each other. */
static void textures_raise_old(int k, TrackProgress progress, void *ctx) {
    int i;
    for (i = 0; i < g_tex_count; i++) {
        const TexReq *q = &g_tex_req[i];
        if (q->name[0] && g_tex[i] && q->kib[k] != q->kib[g_tex_auto]) {
            g_tex_swap_old = g_tex[i];
            g_tex_swap_new = TEX_HOLD + (unsigned)i;
            tex_each(tex_swap);
            glview_free_tex(g_tex[i]);
            g_tex[i] = TEX_HOLD + (unsigned)i;
        }
    }
    for (i = 0; i < 6 && progress; i++) progress(ctx, 1.0f, "");
    g_tex_auto = k;
    for (i = 0; i < g_tex_count; i++) {
        if (g_tex[i] == TEX_HOLD + (unsigned)i) g_tex[i] = load_req(&g_tex_req[i]);
    }
    tex_each(tex_settle);
    glview_budget_replan(GLM_TRACK_TEX, k, g_tex_plan[k]);
}

void track_textures_finish(TrackProgress progress, void *ctx) {
    /* GPU memory budget (port), at the end of a race load: the track's maps were planned before the cars' files were
       read, from hints. When the budget had to add levels to them and the cars then left room for a better one, the
       reduced maps are loaded again at that level.
       The step never ends worse than it began (14 November 2026; before, every reduced map was freed first, the
       console gave their memory back late and 30 maps of 202 found no room at all: white patches on the track). Each
       map is loaded at the better level while the reduced one is still in place and drawn; only once the new one is
       in, whole and at the level asked (glview_upload_exact: no smaller level taken), does it replace the old one,
       which is then freed. A map that finds no room is tried once more after a few frames (vitaGL gives memory back
       some swaps later); if it still finds none the step stops there, and the maps not reached keep their level. */
    if (g_tex_req && g_tex_auto > 0 && g_loaded) {
        unsigned spare, largest = 0;
        int k, i, n = 0, was_auto = g_tex_auto;
        /* A few frames first: vitaGL gives back what the cars' loads let go of only some swaps later. */
        for (i = 0; i < 5 && progress; i++) progress(ctx, 1.0f, "");
        spare = glview_budget_allow(GLM_TRACK_TEX, 0);
        for (i = 0; i < g_tex_count; i++) {
            if (g_tex_req[i].name[0] && g_tex_req[i].kib[g_tex_auto] > largest) largest = g_tex_req[i].kib[g_tex_auto];
        }
        /* Only with the room for the better level's maps, for the largest reduced one beside its new one (the old
           map goes only once the new one is in), and 2 MiB over. What vitaGL has not given back yet is waited for
           map by map (below), so a count that is right here cannot end with a map missing. */
        for (k = 0; k < g_tex_auto; k++) {
            if (g_tex_plan[k] - g_tex_plan[g_tex_auto] + largest + 2048u <= spare) break;
        }
        if (k < g_tex_auto && glview_compat_word("oldraise")) {
            int was = glview_mem_category(GLM_TRACK_TEX);
            glview_log("budget: track textures: the old raise (oldraise): every reduced map freed, then loaded again");
            textures_raise_old(k, progress, ctx);
            glview_mem_category(was);
        } else if (k < g_tex_auto) {
            char line[260];
            int was = glview_mem_category(GLM_TRACK_TEX), done = 0, stopped = 0;
            unsigned kib_new = 0, kib_old = 0;
            for (i = 0; i < g_tex_count; i++) {
                const TexReq *q = &g_tex_req[i];
                n += q->name[0] && g_tex[i] && q->kib[k] != q->kib[was_auto];
            }
            g_tex_auto = k;
            glview_upload_exact(1);
            for (i = 0; i < g_tex_count && !stopped; i++) {
                const TexReq *q = &g_tex_req[i];
                unsigned fresh;
                if (!(q->name[0] && g_tex[i] && q->kib[k] != q->kib[was_auto])) continue;
                /* A map a car took from the track (spec_materiaux_textures 2) keeps its level: the car holds it. */
                if (borrowed(g_tex[i])) continue;
                fresh = load_req(q);
                if (!fresh) {
                    /* Once more with what the last frames' uploads and frees give back. */
                    glview_breathe_now();
                    fresh = load_req(q);
                }
                if (!fresh) {
                    stopped = 1;
                    break;
                }
                g_tex_swap_old = g_tex[i];
                g_tex_swap_new = fresh;
                tex_each(tex_swap);
                glview_free_tex(g_tex[i]);
                g_tex[i] = fresh;
                kib_new += q->kib[k];
                kib_old += q->kib[was_auto];
                done++;
            }
            glview_upload_exact(0);
            /* The level of the scene's maps from here on: the better one only when every map reached it. */
            if (stopped) g_tex_auto = was_auto;
            snprintf(line, sizeof(line),
                     "budget: track textures: %u KiB left once the cars are in, %d of %d maps loaded again at level +%d (was +%d; "
                     "%u KiB instead of %u)%s",
                     spare, done, n, k, was_auto, kib_new, kib_old,
                     stopped ? "; no room for the next one: the others keep their level" : "; each old map kept until its new one was in");
            glview_log(line);
            if (!stopped) glview_budget_replan(GLM_TRACK_TEX, k, g_tex_plan[k]);
            glview_mem_category(was);
        } else {
            char line[200];
            snprintf(line, sizeof(line), "budget: track textures: %u KiB left once the cars are in, level +%d kept (+%d would take %u KiB more)",
                     spare, g_tex_auto, g_tex_auto - 1, g_tex_plan[g_tex_auto - 1] - g_tex_plan[g_tex_auto]);
            glview_log(line);
        }
    }
    free(g_tex_req);
    g_tex_req = 0;
    mas_search_free(&g_files);
    {
        /* What Compressed Textures made of the loads so far (spec_materiaux_textures 6), with its time. */
        unsigned maps;
        uint64_t texels, us;
        char line[160];
        glview_auto_dxt_totals(&maps, &texels, &us);
        snprintf(line, sizeof(line), "textures: Compressed Textures %s: %u maps made DXT so far, %.2f Mtexels, %.1f ms",
                 settings_value("Compressed Textures", 1.0f) >= 0.5f ? "on" : "off", maps, (double)texels / 1e6, (double)us / 1000.0);
        glview_log(line);
    }
}

/* The listed textures loaded, once the scene's geometry is in the GPU heaps: the budget says how many levels to add
   to the game's from what their files will take (0 with room for all), then each is loaded and takes its place in
   the materials and the lots. */
static void flush_textures(void) {
    unsigned kib[4] = {0, 0, 0, 0};
    char what[48];
    int i, k, n = 0, was;
    if (!g_tex_defer) return;
    for (i = 0; i < g_tex_count; i++) {
        if (g_tex[i] != TEX_HOLD + (unsigned)i) continue;
        n++;
        for (k = 0; k < 4; k++) kib[k] += g_tex_req[i].kib[k];
    }
    snprintf(what, sizeof(what), "%d maps, Texture Detail skips %d", n, g_tex_skip);
    for (k = 0; k < 4; k++) g_tex_plan[k] = kib[k];
    was = glview_mem_category(GLM_TRACK_TEX);
    g_tex_auto = glview_budget_level(GLM_TRACK_TEX, what, kib, 0);
    g_tex_defer = 0;
    for (i = 0; i < g_tex_count; i++) {
        if (g_tex[i] != TEX_HOLD + (unsigned)i) {
            g_tex_req[i].name[0] = 0;
            continue;
        }
        g_tex[i] = load_req(&g_tex_req[i]);
    }
    glview_budget_done(GLM_TRACK_TEX);
    glview_mem_category(was);
    tex_each(tex_settle);
    /* The requests stay, with the scene's files open, until the race load ends (track_textures_finish). */
}

/* 1 when a texture's name ends in .bik (whatever the case). */
static int video_name(const char *name) {
    size_t n = strlen(name);
    return n > 4 && strcasecmp(name + n - 4, ".bik") == 0;
}

static uint8_t terrain_for(const char *material);
static int water_paved(const TrackTerrain *t);

/* g_mat_wet's entry i for the GMT material m it draws. */
static int mat_wet_note(int i, const GmtMaterial *m, const RMat *r) {
    TMatWet *w;
    uint8_t ter;
    if (!g_mat_wet || i < 0 || i >= g_mat_cap) return i;
    w = &g_mat_wet[i];
    ter = terrain_for(m->name);
    if (ter < g_ter_count && water_paved(&g_ter[ter]) && g_ter[ter].legal) w->road = 1;
    if (!w->name[0]) {
        str_copy(w->name, sizeof(w->name), m->name);
        str_copy(w->shader, sizeof(w->shader), r->level >= 0 && r->level < 3 && m->levels[r->level].shader[0] ? m->levels[r->level].shader : "-");
    }
    return i;
}

/* The scene material of a GMT material: resolved once per distinct material (states, program, textures). */
static int mat_for(const GmtMaterial *m) {
    TMat t;
    int s, i, programs;
    GmtMaterial wc;
    if (!g_mats) return -1;
    /* WCCLOUDSA..D and WCCLOUDRA..D take the clouds' maps drawn from the track's LOGOMAP.MAS (spec_ciel 4.2). */
    if (sky_cloud_material(m, &wc)) m = &wc;
    /* PBOXnn takes its team's logo from the same archive (spec_mods_seuls 9). */
    else if (logo_material(m, &wc)) m = &wc;
    memset(&t, 0, sizeof(t));
    shader_resolve(m, &t.r);
    programs = t.r.prog >= 0;
    for (s = 0; s < RS_COUNT; s++) {
        const GmtStage *g;
        int st = t.r.stage[s];
        if (st < 0 || st >= m->stage_count) continue;
        /* The fixed pipeline draws the base map alone. */
        if (!programs && s != RS_T0) continue;
        g = &m->stages[st];
        if (s == RS_CUBE) {
            t.tex[s] = cube_for(g->texture);
        } else if (video_name(g->texture)) {
            /* A texture named *.BIK is a video (spec_pc_video 9.15): found like any texture of the scene (its search
               folders, then its archives: read whole, as the game opens it from memory), played on a texture of its
               own. Only the base stage's is drawn here (the installed screens have no other). */
            if (s == RS_T0 && !t.video) {
                uint8_t *data = 0;
                size_t size = 0;
                if (pull(g->texture, &data, &size)) t.video = movie_texture_open(g->texture, data, size);
            }
        } else if (s != RS_T0 && g->frames <= 1) {
            t.tex[s] = stage_tex_for(g->texture, stage_mip_mode(g), (g->flags & GMT_STAGE_NO_REDUCE) != 0, g->flags,
                                     image_stage_key(g->flags, g->type, g->key));
        } else {
            g_tex_mips = stage_mip_mode(g);
            g_tex_keep = (g->flags & GMT_STAGE_NO_REDUCE) != 0;
            g_tex_sflags = g->flags;
            g_tex_skey = image_stage_key(g->flags, g->type, g->key);
            t.tex[s] = texture_for(g->texture, g->frames > 1 ? g->rest_frame : -1);
            if ((s == RS_T0 || s == RS_T1) && g->frames > 1) {
                int k = s - RS_T0, f;
                t.frame_n[k] = (uint8_t)(g->frames < 8 ? g->frames : 8);
                for (f = 0; f < t.frame_n[k]; f++) t.frames[k][f] = texture_for(g->texture, f);
                t.seq_n[k] = (uint8_t)(g->seq_count < 16 ? g->seq_count : 16);
                memcpy(t.seq[k], g->seq, t.seq_n[k]);
            }
            g_tex_mips = 0;
            g_tex_keep = 0;
            g_tex_sflags = 0;
            g_tex_skey = 0;
        }
    }
    t.base_uv = t.r.stage[RS_T0] >= 0 ? m->stages[t.r.stage[RS_T0]].index : 0;
    t.mirror = t.r.stage[RS_T0] >= 0 && t.r.stage[RS_T0] < m->stage_count && cockpit_mirror_stage(&m->stages[t.r.stage[RS_T0]]);
    if (t.base_uv < 0 || t.base_uv >= t.r.uv_sets) t.base_uv = 0;
    for (i = 0; i < g_mat_count; i++) {
        if (memcmp(&g_mats[i], &t, sizeof(t)) == 0) {
            sky_cloud_note(i);
            return mat_wet_note(i, m, &t.r);
        }
    }
    if (g_mat_count >= g_mat_cap) {
        /* The tables grow with the scene (the game has no bound). */
        int cap = g_mat_cap ? g_mat_cap * 2 : 2048, k;
        TMat *m2 = realloc(g_mats, (size_t)cap * sizeof(TMat));
        if (!m2) return -1;
        g_mats = m2;
        for (k = 0; k < 2; k++) {
            unsigned *f = realloc(g_mat_frame[k], (size_t)cap * sizeof(unsigned));
            if (!f) return -1;
            memset(f + g_mat_cap, 0, (size_t)(cap - g_mat_cap) * sizeof(unsigned));
            g_mat_frame[k] = f;
        }
        if (g_mat_wet) {
            TMatWet *w = realloc(g_mat_wet, (size_t)cap * sizeof(TMatWet));
            if (w) memset(w + g_mat_cap, 0, (size_t)(cap - g_mat_cap) * sizeof(TMatWet));
            else free(g_mat_wet);
            g_mat_wet = w;
        }
        g_mat_cap = cap;
    }
    g_mats[g_mat_count] = t;
    sky_cloud_note(g_mat_count);
    mat_wet_note(g_mat_count, m, &t.r);
    return g_mat_count++;
}

/* ---- batches ---- */

static int cell_of(float x, float z) {
    int cx = (int)floorf(x / CELL_SIZE) + 512;
    int cz = (int)floorf(z / CELL_SIZE) + 512;
    return (cx & 1023) | ((cz & 1023) << 10);
}

static unsigned batch_hash(int cell, int mat) {
    unsigned h = (unsigned)cell * 2654435761u;
    h ^= (unsigned)mat * 40503u;
    h ^= h >> 13;
    return h;
}

/* A lot's key: its cell, its material, its set of omni lights (spec_eclairage 2; 0 none) and the scene's group that
   draws it (Group=, spec_scene_reflets 6; 0 the ordinary list). */
static unsigned batch_key(int cell, int mat, int oset, int scg) {
    return batch_hash(cell, mat) ^ ((unsigned)oset * 2246822519u) ^ ((unsigned)scg * 3266489917u);
}

static int batch_is(const Batch *b, int cell, int mat, int oset, int scg) {
    return b->cell == cell && b->mat == mat && b->oset == oset && b->scg == scg;
}

/* Room for one more lot: the lots' table and its hash grow with the scene (the game has no bound). */
static int batch_room(void) {
    if (g_batch_count >= g_batch_cap) {
        int cap = g_batch_cap ? g_batch_cap * 2 : 6144;
        Batch *grown = realloc(g_batches, (size_t)cap * sizeof(Batch));
        if (!grown) return 0;
        g_batches = grown;
        g_batch_cap = cap;
    }
    if ((g_batch_count + 1) * 2 > g_slot_cap) {
        int cap = g_slot_cap ? g_slot_cap * 2 : 16384, i;
        int *slots = malloc((size_t)cap * sizeof(int));
        if (!slots) return 0;
        for (i = 0; i < cap; i++) slots[i] = -1;
        /* Each key's newest lot is the one its slot keeps (an older full lot of the same key is no longer found). */
        for (i = 0; i < g_batch_count; i++) {
            const Batch *x = &g_batches[i];
            unsigned h = batch_key(x->cell, x->mat, x->oset, x->scg) & (unsigned)(cap - 1);
            while (slots[h] >= 0 && !batch_is(&g_batches[slots[h]], x->cell, x->mat, x->oset, x->scg)) h = (h + 1) & (unsigned)(cap - 1);
            slots[h] = i;
        }
        free(g_slots);
        g_slots = slots;
        g_slot_cap = cap;
    }
    return 1;
}

/* The batch of a cell, a material, a set of omni lights (0 none) and a group (0 the ordinary list). */
static Batch *batch_for(int cell, int mat, int oset, int scg, int need) {
    unsigned h = batch_key(cell, mat, oset, scg) & (unsigned)(g_slot_cap - 1);
    int probes;
    for (probes = 0; probes < g_slot_cap; probes++, h = (h + 1) & (unsigned)(g_slot_cap - 1)) {
        int index = g_slots[h];
        Batch *b;
        if (index < 0) {
            break;
        }
        b = &g_batches[index];
        if (batch_is(b, cell, mat, oset, scg)) {
            if (b->vcount + need <= 65535) {
                return b;
            }
            if (!batch_room()) {
                return 0;
            }
            /* The hash may have been made again: find the key's slot there. */
            h = batch_key(cell, mat, oset, scg) & (unsigned)(g_slot_cap - 1);
            while (g_slots[h] >= 0 && !batch_is(&g_batches[g_slots[h]], cell, mat, oset, scg)) h = (h + 1) & (unsigned)(g_slot_cap - 1);
            g_slots[h] = g_batch_count;
            goto fresh;
        }
    }
    if (!batch_room()) {
        return 0;
    }
    h = batch_key(cell, mat, oset, scg) & (unsigned)(g_slot_cap - 1);
    while (g_slots[h] >= 0) h = (h + 1) & (unsigned)(g_slot_cap - 1);
    g_slots[h] = g_batch_count;
fresh:
    {
        Batch *b = &g_batches[g_batch_count++];
        memset(b, 0, sizeof(*b));
        b->cell = cell;
        b->mat = mat;
        b->sky_own = b->sky_under = -1;
        b->oset = oset;
        b->scg = scg;
        b->lo[0] = b->lo[1] = b->lo[2] = 1e30f;
        b->hi[0] = b->hi[1] = b->hi[2] = -1e30f;
        return b;
    }
}

/* ---- the lots' storage while the scene loads (port, newlib heap) ----
   The lots grow mesh after mesh, about 43 MiB in all at Nuerburg, and are freed once they are in the GPU's buffers. Taken
   from the heap one by one they lay between everything the scene keeps (collision triangles, objects, materials): once
   freed, the heap had 70 MiB of holes in 1 700 pieces but none large enough for a big file, and its top rose with each
   one read later (a 14.5 MiB GMT of an opponent, the safety car's 22 MiB one: 120 to 129 MiB of the 128 MiB heap were
   reached in Vita3K). They are now taken from one block reserved before the first mesh is read, a small heap of its
   own (an mspace, plat_mspace_create), sized from the scene's GMT files (LOT_SHARE of their bytes: the lots held 48.0 MiB at most for
   112.6 MiB of GMT at Nuerburg, 19.6 for 38.3 at Brianza_JR; blocks of LOT_MORE are added when it runs out), and given
   back whole when the lots are sent: a hole every later file fits in.
   Since 14 November 2026 the lots have no block of their own: they are large blocks of the heap, which main.c keeps
   in a space apart from the small ones (the large-block space), whole again once they are sent. The block was kept
   for the session as a scratch block that only the cars' GMT files and the opponents' meshes asked from
   (track_scratch_alloc): 52 MiB of the 128 MiB heap stood empty while everything else (the textures' files, the
   pictures decoded on the CPU, the cockpit faces, the sounds) shared the rest, and the console ran out of heap
   decoding a 4 MiB TGA with 115 MiB "in use" (PORTING "The newlib heap, decoding and raising the textures"). The code
   of the block stays for the test word "lotarena" (vita3k.txt), which sets the two ways against each other. */
#define LOT_SHARE_NUM 9
#define LOT_SHARE_DEN 20
#define LOT_MORE (8u << 20)
#define LOT_ARENAS 12
static struct {
    uint8_t *block;
    size_t size;
    void *ms;
} g_arena[LOT_ARENAS];
static int g_arena_n;
static size_t g_lot_live, g_lot_peak, g_lot_heap;
/* Meshes left out of their lot because neither the block nor the heap had room (lot_realloc). */
static unsigned g_lot_refused;

/* ---- the game geometry comes first (port, newlib heap) ----
   What the physics and the AI stand on: the triangles of the ground (HATTarget), of the collision (CollTarget) and of
   the triggers, the free objects, the AIW. A circuit keeps its collision in meshes of its own, often never drawn
   (Nuerburg: 17 "Collision_NN" instances under Render=False, beside walls drawn with CollTarget=False). Since the heap's
   refusals are handled without an abort (14 November 2026), a refused file ("a file of an archive (not loaded)") or
   refused arrays ("the arrays of a mesh (a primitive is left out)") left such a mesh out silently: walls drawn, and
   driven through. The same when a grid's tables found no room (grid_build left the whole grid without cells).
   Now: the files and triangles of a game mesh are asked with mem_must (common.h), below the heap's floor; when the
   heap still refuses, the lots of drawn vertices go back to it one by one, the largest first (lots_give_up: those
   lots are not drawn); the drawing of a mesh may be refused, its triangles are added first and whatever the lot
   answers. Each load counts the triangles of the game meshes' files against those given to the grids and the
   objects ("collision check:" in the log), and a load whose count is short fails with a message instead of starting
   a session with walls one drives through. */
static struct {
    int meshes;             /* game meshes asked (fixed ground, collision, triggers; free objects) */
    int absent, unread;     /* their files: not in the scene's folders or archives; found but not read */
    int short_meshes;       /* meshes whose triangles are not all in for want of memory */
    int over_meshes;        /* the same because of a table of the port (GMT_MAX_PRIMS, DYN_MAX, the objects' table) */
    int limit;              /* the mesh being adopted met such a table */
    unsigned want, got;     /* triangles in the files read / given to the grids and the objects */
    int nodraw;             /* primitives kept for their triangles, not drawn */
    int tri_refused;        /* triangles a grid's arrays had no room for */
    int grids_failed, grids_slow; /* grids without their cells; without their boxes (same answers, slower) */
    int objects_lost;
    int ground_planes;      /* no memory for the game's ground: the scene's triangles as planes (~Ground Planes 2) */
    int scn_over;           /* MeshFile lines beyond MAX_MESHES */
    int aiw_unread;
    unsigned lots_given, lots_given_kib;
    char names[200];        /* the first files concerned */
} g_cc;

static void cc_name(const char *file, const char *why) {
    size_t n = strlen(g_cc.names);
    if (n + 8 < sizeof(g_cc.names)) snprintf(g_cc.names + n, sizeof(g_cc.names) - n, "%s%s (%s)", n ? ", " : "", file, why);
}

static int lot_arena_of(const void *p) {
    int i;
    for (i = 0; i < g_arena_n; i++) {
        if (p && (const uint8_t *)p >= g_arena[i].block && (const uint8_t *)p < g_arena[i].block + g_arena[i].size) return i;
    }
    return -1;
}

static int lot_arena_add(size_t size) {
    uint8_t *block;
    if (g_arena_n >= LOT_ARENAS) return 0;
    block = malloc(size);
    if (!block) return 0;
    g_arena[g_arena_n].block = block;
    g_arena[g_arena_n].size = size;
    g_arena[g_arena_n].ms = plat_mspace_create(block, (size_t)size);
    if (!g_arena[g_arena_n].ms) {
        free(block);
        return 0;
    }
    g_arena_n++;
    return 1;
}

static void lot_free_sized(void *p, size_t bytes) {
    int a = lot_arena_of(p);
    if (!p) return;
    g_lot_live -= bytes < g_lot_live ? bytes : g_lot_live;
    if (a >= 0) plat_mspace_free(g_arena[a].ms, p);
    else free(p);
}

/* realloc for a lot's vertices or indices: the old block held old_bytes, of which `used` are kept. */
static void *lot_realloc(void *old, size_t old_bytes, size_t used, size_t bytes) {
    int a = lot_arena_of(old), i;
    void *p = 0;
    if (a >= 0) p = plat_mspace_realloc(g_arena[a].ms, old, (size_t)bytes);
    if (p) {
        g_lot_live += bytes - (old_bytes < bytes ? old_bytes : bytes);
        if (g_lot_live > g_lot_peak) g_lot_peak = g_lot_live;
        return p;
    }
    for (i = 0; i < g_arena_n && !p; i++) p = plat_mspace_malloc(g_arena[i].ms, (size_t)bytes);
    if (!p && a < 0) {
        /* The heap (since 14 November 2026 the lots have no block of their own: main.c's large-block space holds
           them, and is whole again once they are sent). Grown in place when it can be; when the heap has no room
           (its floor kept, common.c), 0: the mesh that asked is left out of its lot (not drawn), instead of the
           program stopping. */
        if (!mem_room(bytes > old_bytes ? bytes - old_bytes : 0)) {
            mem_fail("a track lot (a mesh is left out)", bytes);
            return 0;
        }
        p = old ? realloc(old, bytes) : mem_large(bytes);
        if (!p) {
            mem_fail("a track lot (a mesh is left out)", bytes);
            return 0;
        }
        g_lot_live += bytes - (old_bytes < bytes ? old_bytes : bytes);
        if (g_lot_live > g_lot_peak) g_lot_peak = g_lot_live;
        return p;
    }
    if (!p) {
        p = mem_try(bytes, "a track lot (a mesh is left out)");
        if (!p) return 0;
        g_lot_heap += bytes;
    }
    g_lot_live += bytes;
    if (g_lot_live > g_lot_peak) g_lot_peak = g_lot_live;
    if (old) {
        memcpy(p, old, used < bytes ? used : bytes);
        lot_free_sized(old, old_bytes);
    }
    return p;
}

static unsigned g_scr_blocks;

static void lot_arenas_free(int keep_first) {
    int i;
    /* A car model may still hold arrays in the first block (a piece whose buffers found no room keeps its mesh): the
       block then stays until they are freed, whatever the caller asked. */
    if (g_arena_n && g_scr_blocks) keep_first = 1;
    if (g_lot_peak) {
        /* Port tool (log.txt): the blocks the lots took and the most they held. */
        char line[240];
        size_t n = 0, total = 0;
        PlatHeap mi;
        plat_heap_info(&mi);
        for (i = 0; i < g_arena_n; i++) total += g_arena[i].size;
        n = (size_t)snprintf(line, sizeof(line), "track lots: %u KiB held at most in %d blocks of", (unsigned)(g_lot_peak / 1024u), g_arena_n);
        for (i = 0; i < g_arena_n && n < sizeof(line); i++) n += (size_t)snprintf(line + n, sizeof(line) - n, " %u", (unsigned)(g_arena[i].size / 1024u));
        if (!g_arena_n)
            snprintf(line, sizeof(line), "track lots: %u KiB held at most, as large blocks of the heap (given back now the lots are sent)",
                     (unsigned)(g_lot_peak / 1024u));
        else if (n < sizeof(line))
            snprintf(line + n, sizeof(line) - n, " KiB (%u KiB in all; %u KiB taken from the heap itself); heap top %u KiB", (unsigned)(total / 1024u),
                     (unsigned)(g_lot_heap / 1024u), (unsigned)(mi.top / 1024));
        glview_log(line);
    }
    /* keep_first (no caller asks for it any more): the first block stays as a scratch block for track_scratch_alloc.
       Otherwise every block goes back to the heap, one hole the later files and decodes fit in. */
    for (i = keep_first && g_arena_n ? 1 : 0; i < g_arena_n; i++) {
        plat_mspace_destroy(g_arena[i].ms);
        free(g_arena[i].block);
    }
    g_arena_n = keep_first && g_arena_n ? 1 : 0;
    g_lot_live = g_lot_peak = g_lot_heap = 0;
}

/* Port tool (log.txt, track_scratch_note): the blocks it holds now, those it gave since the last note with the
   largest, and the requests it had no room for (count, the largest). */
static size_t g_scr_max, g_scr_miss_max;
static unsigned g_scr_given, g_scr_miss;

void *track_scratch_alloc(size_t bytes) {
    void *p;
    /* Only a big block: the small ones find room in the heap's holes. Without a block (the usual case now) 0: the
       caller takes the heap. */
    if (!g_arena_n || bytes < (256u << 10)) return 0;
    p = plat_mspace_malloc(g_arena[0].ms, (size_t)bytes);
    if (p) {
        g_scr_blocks++;
        g_scr_given++;
        if (bytes > g_scr_max) g_scr_max = bytes;
    } else {
        g_scr_miss++;
        if (bytes > g_scr_miss_max) g_scr_miss_max = bytes;
    }
    return p;
}

int track_scratch_holds(const void *p) {
    return p && lot_arena_of(p) >= 0;
}

void track_scratch_free(void *p) {
    int a = lot_arena_of(p);
    if (!p) return;
    if (a >= 0) {
        if (g_scr_blocks) g_scr_blocks--;
        plat_mspace_free(g_arena[a].ms, p);
    } else {
        free(p);
    }
}

void track_scratch_note(char *out, size_t cap) {
    /* Nothing to say without a block (the usual case since the lots' block goes back to the heap). */
    if (!g_arena_n && !g_scr_miss && !g_scr_given) {
        if (cap) out[0] = 0;
        return;
    }
    snprintf(out, cap, "scratch block %u KiB: %u blocks given since the last note (largest %u KiB), %u still held; no room for %u requests "
             "(largest %u KiB)",
             g_arena_n ? (unsigned)(g_arena[0].size / 1024u) : 0u, g_scr_given, (unsigned)(g_scr_max / 1024u), g_scr_blocks, g_scr_miss,
             (unsigned)(g_scr_miss_max / 1024u));
    g_scr_given = g_scr_miss = 0;
    g_scr_max = g_scr_miss_max = 0;
}

/* off (or 0): taken from the positions, a free object's mesh recentred on its centre of gravity. */
/* The heap has no room for game geometry (common.c's relief, set while the meshes are read): the largest lot still
   in the heap goes back to it. That lot is not drawn, and takes no more meshes. 0 when no lot is left. */
static int lots_give_up(size_t need) {
    int i, best = -1;
    size_t most = 0;
    (void)need;
    for (i = 0; i < g_batch_count; i++) {
        const Batch *b = &g_batches[i];
        size_t bytes;
        if ((!b->data && !b->idx) || lot_arena_of(b->data) >= 0 || lot_arena_of(b->idx) >= 0) continue;
        bytes = (size_t)b->vcap * (size_t)rvert_stride(&g_mats[b->mat].r) + (size_t)b->icap * sizeof(uint16_t);
        if (bytes > most) {
            most = bytes;
            best = i;
        }
    }
    if (best < 0) return 0;
    {
        Batch *b = &g_batches[best];
        lot_free_sized(b->data, (size_t)b->vcap * (size_t)rvert_stride(&g_mats[b->mat].r));
        lot_free_sized(b->idx, (size_t)b->icap * sizeof(uint16_t));
        b->data = 0;
        b->idx = 0;
        b->vcount = b->vcap = b->icount = b->icap = 0;
        b->given_up = 1;
        g_cc.lots_given++;
        g_cc.lots_given_kib += (unsigned)(most / 1024u);
    }
    return 1;
}

static void batch_append(Batch *b, const GmtPrim *prim, const float *off) {
    const RMat *r = &g_mats[b->mat].r;
    size_t stride = (size_t)rvert_stride(r);
    int i;
    int base = b->vcount;
    if (b->given_up || prim->nodraw) {
        /* A lot given up for the collision, or a primitive read for its triangles only. */
        g_lot_refused++;
        return;
    }
    if (b->vcount + prim->vcount > b->vcap) {
        /* Grown by a quarter (port load peak: doubling left up to half of every lot's block unused). */
        int cap = b->vcap ? b->vcap : 256;
        uint8_t *grown;
        while (cap < b->vcount + prim->vcount) cap += cap / 4 + 64;
        grown = lot_realloc(b->data, (size_t)b->vcap * stride, (size_t)b->vcount * stride, (size_t)cap * stride);
        if (!grown) {
            g_lot_refused++;
            return;
        }
        b->data = grown;
        b->vcap = cap;
    }
    if (b->icount + prim->icount > b->icap) {
        int cap = b->icap ? b->icap : 512;
        uint16_t *grown;
        while (cap < b->icount + prim->icount) cap += cap / 4 + 128;
        grown = lot_realloc(b->idx, (size_t)b->icap * sizeof(uint16_t), (size_t)b->icount * sizeof(uint16_t), (size_t)cap * sizeof(uint16_t));
        if (!grown) {
            g_lot_refused++;
            return;
        }
        b->idx = grown;
        b->icap = cap;
    }
    rvert_write(prim, r, off, b->data + (size_t)base * stride);
    for (i = 0; i < prim->vcount; i++) {
        const float *v = prim->verts + (size_t)i * 8;
        int k;
        for (k = 0; k < 3; k++) {
            float x = v[k] - (off ? off[k] : 0.0f);
            if (x < b->lo[k]) b->lo[k] = x;
            if (x > b->hi[k]) b->hi[k] = x;
        }
    }
    for (i = 0; i < prim->icount; i++) {
        b->idx[b->icount + i] = (uint16_t)(prim->indices[i] + base);
    }
    b->vcount += prim->vcount;
    b->icount += prim->icount;
}

/* A float as an integer of the same order (-0 and +0 the same, as the float compares see them; no NaN in the boxes or
   the queries): f < g exactly when fkey(f) < fkey(g). */
static int32_t fkey(float f) {
    uint32_t u;
    memcpy(&u, &f, sizeof(u));
    return (u & 0x80000000u) ? -(int32_t)(u & 0x7fffffffu) : (int32_t)u;
}

/* The triangle being appended: its fixed collision instance and its mesh / triangle places (spec_collisions_joueur 25). */
static int g_cur_ci = -1;
static uint32_t g_cur_mt;

static void grid_add(TriGrid *g, const float *a, const float *b, const float *c, uint8_t tag, uint8_t coll) {
    float *t;
    if (g->count >= g->cap) {
        /* Game geometry (mem_must): the lots of drawn vertices give way before a triangle is refused. A refusal is
           counted, and the load then fails (track_load's collision check) instead of the program stopping. */
        static const char what[] = "the triangles of a collision grid";
        int cap = g->cap ? g->cap * 2 : 8192;
        float *tri = mem_must_realloc(g->tri, (size_t)cap * 9 * sizeof(float), what);
        uint8_t *tag, *pit, *col;
        int32_t *ci;
        uint32_t *mt;
        if (tri) g->tri = tri;
        tag = mem_must_realloc(g->tag, (size_t)cap, what);
        if (tag) g->tag = tag;
        pit = mem_must_realloc(g->pit, (size_t)cap, what);
        if (pit) g->pit = pit;
        col = mem_must_realloc(g->coll, (size_t)cap, what);
        if (col) g->coll = col;
        ci = mem_must_realloc(g->ci, (size_t)cap * sizeof(int32_t), what);
        if (ci) g->ci = ci;
        mt = mem_must_realloc(g->mt, (size_t)cap * sizeof(uint32_t), what);
        if (mt) g->mt = mt;
        if (!tri || !tag || !pit || !col || !ci || !mt) {
            g_cc.tri_refused++;
            return;
        }
        g->cap = cap;
    }
    t = g->tri + (size_t)g->count * 9;
    memcpy(t, a, 3 * sizeof(float));
    memcpy(t + 3, b, 3 * sizeof(float));
    memcpy(t + 6, c, 3 * sizeof(float));
    g->pit[g->count] = (uint8_t)g_cur_pit;
    g->coll[g->count] = coll;
    g->ci[g->count] = coll ? g_cur_ci : -1;
    g->mt[g->count] = g_cur_mt;
    g->tag[g->count++] = tag;
}

static void hat_in_add(const float *a, const float *b, const float *c, uint8_t ter) {
    HatIn *t;
    if (g_hat_in_n >= g_hat_in_cap) {
        int cap = g_hat_in_cap ? g_hat_in_cap * 2 : 8192;
        HatIn *in = mem_must_realloc(g_hat_in, (size_t)cap * sizeof(HatIn), "the triangles of the ground");
        if (!in) {
            g_cc.tri_refused++;
            return;
        }
        g_hat_in = in;
        g_hat_in_cap = cap;
    }
    t = &g_hat_in[g_hat_in_n++];
    memcpy(t->p, a, 3 * sizeof(float));
    memcpy(t->p + 3, b, 3 * sizeof(float));
    memcpy(t->p + 6, c, 3 * sizeof(float));
    t->ter = ter;
    t->pit = (uint8_t)g_cur_pit;
}

static int pit_off(const TriGrid *g, int tri) {
    return g->pit[tri] && !g_pit_on[g->pit[tri]];
}

static void grid_free(TriGrid *g) {
    free(g->kbox);
    free(g->tri);
    free(g->tag);
    free(g->pit);
    free(g->coll);
    free(g->ci);
    free(g->mt);
    free(g->start);
    free(g->items);
    free(g->box);
    memset(g, 0, sizeof(*g));
}

/* Ground faces go to the HAT grid; steep ones and plain collision meshes are walls; triggers keep their bit. Every
   triangle of a CollTarget mesh, the ground ones included, is marked for the player's collision pass (track_feelers). */
static void tri_append_one(const GmtPrim *prim, int i0, int i1, int i2, int flags) {
    uint8_t ter = prim->material >= 0 && prim->material < g_cur_mats ? g_cur_ter[prim->material] : TER_NONE;
    const float *a = prim->verts + (size_t)i0 * 8;
    const float *b = prim->verts + (size_t)i1 * 8;
    const float *c = prim->verts + (size_t)i2 * 8;
    float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    float e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
    float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    int steep;
    if (len < 1e-9f) return;
    if (g_cur_trigger) {
        grid_add(&g_trig, a, b, c, (uint8_t)g_cur_trigger, 0);
        return;
    }
    steep = fabsf(n[1]) / len < GROUND_MIN_NY;
    if ((flags & MESH_HAT) && !steep) {
        /* The ground itself is g_hat; this grid keeps what the collision pass tests. */
        if (flags & MESH_COLL) grid_add(&g_ground, a, b, c, ter, 1);
    } else if (flags & MESH_COLL) {
        grid_add(&g_walls, a, b, c, ter, 1);
    }
}

/* A mesh's triangles in the order the game tests them (sub_5DCE50: the mesh's own list, GmtMesh.tris; the primitives'
   order when the file has none), each with its place in that list (spec_collisions_joueur 25). */
static void tri_append_mesh(const GmtMesh *mesh, int flags, int mesh_index) {
    uint32_t mi = (uint32_t)(mesh_index < 0 ? 0 : mesh_index > 255 ? 255 : mesh_index) << 24;
    int t, p, i;
    if (mesh->tris && mesh->tri_count > 0) {
        for (t = 0; t < mesh->tri_count; t++) {
            const GmtTri *tr = &mesh->tris[t];
            const GmtPrim *prim;
            if (tr->prim < 0 || tr->prim >= mesh->prim_count) continue;
            prim = &mesh->prims[tr->prim];
            if (tr->v[0] >= prim->vcount || tr->v[1] >= prim->vcount || tr->v[2] >= prim->vcount) continue;
            g_cur_mt = mi | ((uint32_t)t & 0xFFFFFFu);
            tri_append_one(prim, tr->v[0], tr->v[1], tr->v[2], flags);
        }
        return;
    }
    t = 0;
    for (p = 0; p < mesh->prim_count; p++) {
        const GmtPrim *prim = &mesh->prims[p];
        for (i = 0; i + 2 < prim->icount; i += 3, t++) {
            g_cur_mt = mi | ((uint32_t)t & 0xFFFFFFu);
            tri_append_one(prim, prim->indices[i], prim->indices[i + 1], prim->indices[i + 2], flags);
        }
    }
}

static void *hat_alloc(size_t bytes) {
    return mem_must(bytes, "the ground");
}

void track_test_hat_dump(int on) {
    g_hat_dump = on;
}

/* Test word "hatdump" (autotest.txt): what the ground was built from and what was built, in hatdump.bin of the port's
   folder, for tools/hatcheck.py to compare with the file the game writes for the same track (UserData/LOG/HAT). */
static void hat_dump(const HatCheck *chk, const float *dry, const float *sink) {
    char path[PATH_CAP];
    int fd, i;
    int32_t head[4] = {0x31544148, g_hat_in_n, g_ter_count, g_hat.count};
    snprintf(path, sizeof(path), "%s/hatdump.bin", plat_port_dir());
    fd = plat_open(path, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
    if (fd < 0) return;
    plat_write(fd, head, sizeof(head));
    plat_write(fd, g_hat_in, (size_t)g_hat_in_n * sizeof(HatIn));
    plat_write(fd, dry, (size_t)g_ter_count * sizeof(float));
    plat_write(fd, sink, (size_t)g_ter_count * sizeof(float));
    for (i = 0; i < g_hat.count; i++) {
        uint8_t tag[4] = {g_hat.tri[i].ter, g_hat.tri[i].flag, g_hat.tri[i].pit, 0};
        plat_write(fd, &chk[i], sizeof(HatCheck));
        plat_write(fd, g_hat.tri[i].c, sizeof(g_hat.tri[i].c));
        plat_write(fd, tag, sizeof(tag));
    }
    plat_close(fd);
}

static void grid_build(TriGrid *g) {
    float x0 = 1e30f, z0 = 1e30f, x1 = -1e30f, z1 = -1e30f;
    int *fill;
    int i, pass;
    if (!g->count) {
        return;
    }
    /* The tables are game geometry too (mem_must): without the cells the grid answers nothing (counted, the load
       fails); without the boxes it answers the same, slower. */
    free(g->box);
    g->box = mem_must((size_t)g->count * 6 * sizeof(float), "the boxes of a collision grid");
    if (!g->box) g_cc.grids_slow++;
    for (i = 0; g->box && i < g->count; i++) {
        const float *t = g->tri + (size_t)i * 9;
        float *b = g->box + (size_t)i * 6;
        int a;
        for (a = 0; a < 3; a++) {
            float lo = fminf(t[a], fminf(t[3 + a], t[6 + a])), hi = fmaxf(t[a], fmaxf(t[3 + a], t[6 + a]));
            float m = 1e-3f * (hi - lo) + 1e-3f;
            b[a * 2] = lo - m;
            b[a * 2 + 1] = hi + m;
        }
    }
    for (i = 0; i < g->count * 3; i++) {
        float x = g->tri[i * 3], z = g->tri[i * 3 + 2];
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (z < z0) z0 = z;
        if (z > z1) z1 = z;
    }
    g->x0 = x0;
    g->z0 = z0;
    g->w = (int)((x1 - x0) / HAT_CELL) + 1;
    g->h = (int)((z1 - z0) / HAT_CELL) + 1;
    if (g->w > 2048) g->w = 2048;
    if (g->h > 2048) g->h = 2048;
    g->start = mem_must(((size_t)g->w * g->h + 1) * sizeof(int), "the cells of a collision grid");
    fill = mem_must(((size_t)g->w * g->h + 1) * sizeof(int), "the cells of a collision grid");
    if (!g->start || !fill) {
        free(fill);
        free(g->start);
        g->start = 0;
        g_cc.grids_failed++;
        return;
    }
    memset(g->start, 0, ((size_t)g->w * g->h + 1) * sizeof(int));
    memset(fill, 0, ((size_t)g->w * g->h + 1) * sizeof(int));
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < g->count; i++) {
            const float *t = g->tri + (size_t)i * 9;
            float tx0 = fminf(t[0], fminf(t[3], t[6])), tx1 = fmaxf(t[0], fmaxf(t[3], t[6]));
            float tz0 = fminf(t[2], fminf(t[5], t[8])), tz1 = fmaxf(t[2], fmaxf(t[5], t[8]));
            int cx0 = (int)((tx0 - x0) / HAT_CELL), cx1 = (int)((tx1 - x0) / HAT_CELL);
            int cz0 = (int)((tz0 - z0) / HAT_CELL), cz1 = (int)((tz1 - z0) / HAT_CELL);
            int cx, cz;
            if (cx1 >= g->w) cx1 = g->w - 1;
            if (cz1 >= g->h) cz1 = g->h - 1;
            for (cz = cz0 < 0 ? 0 : cz0; cz <= cz1; cz++) {
                for (cx = cx0 < 0 ? 0 : cx0; cx <= cx1; cx++) {
                    int c = cz * g->w + cx;
                    if (pass == 0) {
                        g->start[c + 1]++;
                    } else {
                        g->items[g->start[c] + fill[c]++] = i;
                    }
                }
            }
        }
        if (pass == 0) {
            int c;
            for (c = 0; c < g->w * g->h; c++) {
                g->start[c + 1] += g->start[c];
            }
            g->items = mem_must((size_t)(g->start[g->w * g->h] + 1) * sizeof(int), "the cells of a collision grid");
            if (!g->items) {
                free(fill);
                free(g->start);
                g->start = 0;
                g_cc.grids_failed++;
                return;
            }
        }
    }
    free(fill);
    free(g->kbox);
    g->kbox = 0;
    if (g->box) {
        int n = g->start[g->w * g->h], k;
        g->kbox = mem_must((size_t)(n + 1) * 6 * sizeof(int32_t), "the boxes of a collision grid");
        if (!g->kbox) g_cc.grids_slow++;
        for (k = 0; g->kbox && k < n; k++) {
            const float *bx = g->box + (size_t)g->items[k] * 6;
            int32_t *q = g->kbox + (size_t)k * 6;
            int a;
            for (a = 0; a < 6; a++) q[a] = fkey(bx[a]);
        }
    }
}

/* ---------- the GDB (spec_circuits 2) ----------
   Read as a tree: the head block (named after the track) holds the track's keys; Weather, Qualifying, RaceEvents,
   PitStopStrategies... are sub-blocks for their own readers. Before 12 November (night) every "key = number" line of
   the file was taken flat, the first one winning: Orchard Lake's AmbientTemp came from its Weather block's practice 1. */

#define GDB_KEYS 224
typedef struct GdbKey {
    char name[40];
    char text[72];
} GdbKey;
static GdbKey *g_gdb_keys;
static int g_gdb_key_count;
static int g_track_oval;
/* The session blocks of the first Weather block, in the file's order (spec_annexes_physique 6.7, spec_meteo 12): the
   session (0 test day .. 7 race), the value of its line ("Race = 50": a share of the race's length; none or <= 0: 100),
   the keys found, their values and the Minute / Lap steps (a Lap step keeps its count until the lap is known); a step
   takes the Conditions and AmbientTemp that follow its line (in its own braces, or up to the next step). */
#define WX_BLOCKS 32
static struct {
    int session, value;
    int found, has_cond, has_on, has_off, has_air, has_track, has_tw;
    float tw;           /* TrackWetness: both wetnesses, before OnPathWetness and OffPathWetness (sub_5C26A0's order) */
    int step_open, step_braced;
    /* Per step in the file's order: a Lap step, its own Conditions / AmbientTemp (in its braces), and a key other than a
       step between it and the next one (the game's chain ends there). */
    unsigned char lap[WEATHER_STEPS], own_cond[WEATHER_STEPS], own_air[WEATHER_STEPS], brk[WEATHER_STEPS];
    WeatherBlock b;
} g_weather[WX_BLOCKS];
static int g_weather_n;

int track_is_oval(void) {
    return g_track_oval;
}

static const GdbKey *gdb_key(const char *key) {
    int i;
    for (i = 0; i < g_gdb_key_count; i++) {
        if (strcasecmp(g_gdb_keys[i].name, key) == 0) return &g_gdb_keys[i];
    }
    return 0;
}

static void gdb_put(const char *key, const char *text) {
    GdbKey *k;
    if (!g_gdb_keys || g_gdb_key_count >= GDB_KEYS || gdb_key(key)) return;
    k = &g_gdb_keys[g_gdb_key_count++];
    str_copy(k->name, sizeof(k->name), key);
    str_copy(k->text, sizeof(k->text), text);
}

float track_gdb_value(const char *key, float fallback) {
    const GdbKey *k = gdb_key(key);
    char *end;
    float f;
    if (!k) return fallback;
    f = strtof(k->text, &end);
    if (end == k->text) return fallback;
    /* "14:30" (session start times) reads as hours with the minutes. */
    if (*end == ':') f += strtof(end + 1, 0) / 60.0f;
    return f;
}

int track_gdb_text(const char *key, char *out, size_t cap) {
    const GdbKey *k = gdb_key(key);
    if (!k || !out || !cap) return 0;
    str_copy(out, cap, k->text);
    return 1;
}

int track_gdb_tuple(const char *key, float *out, int n) {
    const GdbKey *k = gdb_key(key);
    const char *p;
    int i;
    if (!k || !(p = strchr(k->text, '('))) return 0;
    p++;
    for (i = 0; i < n; i++) {
        char *end;
        while (*p == ' ' || *p == ',' || *p == '\t') p++;
        out[i] = strtof(p, &end);
        if (end == p) return i;
        p = end;
    }
    return n;
}

int track_weather_block(int session, float time_scale, float lap_s, WeatherBlock *out) {
    /* The names tried (sub_5C26A0): the session's, then by session Qualify / Practice1 (practice), Practice1 (qualifying),
       Race / Qualify (warm-up), Qualify (practice 1, race), and Race last; the test day only its own and Race. */
    static const int k_order[8][4] = {{0, 7, -1, -1}, {1, 5, 7, -1}, {2, 1, 5, 7}, {3, 5, 1, 7}, {4, 5, 1, 7}, {5, 1, 7, -1},
                                      {6, 7, 5, 7}, {7, 5, 7, -1}};
    int i, s = session < 0 || session > 7 ? 7 : session;
    if (!(lap_s >= 16.0f && lap_s <= 1024.0f)) lap_s = 92.0f;
    for (i = 0; i < 4; i++) {
        int name = k_order[s][i], b = -1, j, best, thr;
        if (name < 0) continue;
        for (j = 0; j < g_weather_n && b < 0; j++) {
            if (g_weather[j].session == name) b = j;
        }
        if (b < 0) continue;
        /* Among the blocks of that name, the first, or a later one whose share is at least 100 / s (s the session's time
           scale, at least 1) and smaller than the one kept. */
        best = g_weather[b].value;
        thr = (int)(100.0f / (time_scale < 1.0f ? 1.0f : time_scale) + 0.5f);
        for (j = b + 1; j < g_weather_n; j++) {
            if (g_weather[j].session == name && g_weather[j].value >= thr && g_weather[j].value < best) {
                b = j;
                best = g_weather[j].value;
            }
        }
        if (out) {
            const WeatherBlock *src = &g_weather[b].b;
            int k, first = -1, n = 0;
            float air, cond;
            /* Start values: clouds, rain, wetnesses 0, air 20, track 21.5 (spec 6.7): TrackWetness both, then
               OnPathWetness and OffPathWetness, w_off raised to w_on; the track air + 1.5 with AmbientTemp, TrackTemp
               last; no Conditions: 0.30, the starting value of the reader (sub_5C26A0). */
            memset(out, 0, sizeof(*out));
            out->cond = g_weather[b].has_cond ? src->cond : 0.30f;
            out->wet_on = g_weather[b].has_tw ? g_weather[b].tw : 0;
            out->wet_off = out->wet_on;
            if (g_weather[b].has_on) out->wet_on = src->wet_on;
            if (g_weather[b].has_off) out->wet_off = src->wet_off;
            if (out->wet_on > out->wet_off) out->wet_off = out->wet_on;
            out->air = g_weather[b].has_air ? src->air : 20.0f;
            out->track = g_weather[b].has_air ? out->air + 1.5f : 21.5f;
            if (g_weather[b].has_track) out->track = src->track;
            /* The chain of steps: from the first Minute (else the first Lap), each with the values of the one before
               and those of its braces, Minute m at 60 m s, Lap n at n reference laps (+0xD8 at the line, 16 to 1024 s,
               else 92 s); a key of the block between two steps ends it. */
            for (k = 0; k < src->nsteps && first < 0; k++) {
                if (!g_weather[b].lap[k]) first = k;
            }
            for (k = 0; k < src->nsteps && first < 0; k++) {
                if (g_weather[b].lap[k]) first = k;
            }
            air = out->air;
            cond = out->cond;
            for (k = first; k >= 0 && k < src->nsteps && n < WEATHER_STEPS; k++) {
                if (g_weather[b].own_air[k]) air = src->step[k].air;
                if (g_weather[b].own_cond[k]) cond = src->step[k].cond;
                out->step[n].t = src->step[k].t * (g_weather[b].lap[k] ? lap_s : 60.0f);
                out->step[n].air = air;
                out->step[n].cond = cond;
                n++;
                if (g_weather[b].brk[k]) break;
            }
            out->nsteps = n;
        }
        return 1;
    }
    return 0;
}

/* One key of a session's sub-block of Weather (depth: 3 the session's block, 4 a step's braces). The block's keys are
   its first ones of each name (sub_60D3A0); a step's Conditions and AmbientTemp are those of its braces; any other key
   of the block after a step ends the chain of steps there (sub_5C26A0, chained at the block's choice). */
static void weather_key(int i, const char *key, const char *val, int depth) {
    WeatherBlock *b = &g_weather[i].b;
    int in_step = depth == 4 && g_weather[i].step_braced && b->nsteps > 0, k = b->nsteps - 1;
    float v;
    g_weather[i].found = 1;
    if (depth == 3 && (strcasecmp(key, "Minute") == 0 || strcasecmp(key, "Lap") == 0)) {
        if (b->nsteps >= WEATHER_STEPS) return;
        k = b->nsteps++;
        g_weather[i].lap[k] = strcasecmp(key, "Minute") != 0;
        g_weather[i].own_cond[k] = g_weather[i].own_air[k] = g_weather[i].brk[k] = 0;
        b->step[k].t = strtof(val, 0);
        b->step[k].air = 20.0f;
        b->step[k].cond = 0;
        g_weather[i].step_open = 1;
        g_weather[i].step_braced = 0;
        return;
    }
    if (depth == 3 && b->nsteps > 0) g_weather[i].brk[b->nsteps - 1] = 1;
    if (depth == 4 && !in_step) return;
    if (strcasecmp(key, "Conditions") == 0) {
        if ((v = weather_conditions_of(val)) < 0) return;
        if (in_step) {
            b->step[k].cond = v;
            g_weather[i].own_cond[k] = 1;
        } else if (!g_weather[i].has_cond) {
            b->cond = v;
            g_weather[i].has_cond = 1;
        }
    } else if (strcasecmp(key, "AmbientTemp") == 0) {
        v = strtof(val, 0);
        if (in_step) {
            b->step[k].air = v;
            g_weather[i].own_air[k] = 1;
        } else if (!g_weather[i].has_air) {
            b->air = v;
            g_weather[i].has_air = 1;
        }
    } else if (in_step) {
        return;
    } else if (strcasecmp(key, "TrackTemp") == 0) {
        if (g_weather[i].has_track) return;
        b->track = strtof(val, 0);
        g_weather[i].has_track = 1;
    } else if (strcasecmp(key, "TrackWetness") == 0) {
        if (g_weather[i].has_tw || (v = weather_wetness_of(val)) < 0) return;
        g_weather[i].has_tw = 1;
        g_weather[i].tw = v;
    } else if (strcasecmp(key, "OnPathWetness") == 0) {
        if (g_weather[i].has_on || (v = weather_wetness_of(val)) < 0) return;
        b->wet_on = v;
        g_weather[i].has_on = 1;
    } else if (strcasecmp(key, "OffPathWetness") == 0) {
        if (g_weather[i].has_off || (v = weather_wetness_of(val)) < 0) return;
        b->wet_off = v;
        g_weather[i].has_off = 1;
    }
}

/* The GDB as a tree: head keys, the Weather block of each session with its Minute / Lap steps. */
static void gdb_load(const char *gdb_path) {
    static const char *const k_sessions[8] = {"TestDay", "Practice1", "Practice2", "Practice3", "Practice4", "Qualify", "Warmup", "Race"};
    char names[8][40], pending[64] = "", pending_val[32] = "";
    uint8_t *text = 0;
    size_t size = 0;
    const char *p;
    int depth = 0, i, wx_seen = 0, wx_cur = -1;
    g_gdb_key_count = 0;
    g_gdb_name[0] = 0;
    g_track_oval = 0;
    memset(g_weather, 0, sizeof(g_weather));
    g_weather_n = 0;
    g_tod.loaded = 0;
    if (!g_gdb_keys) g_gdb_keys = calloc(GDB_KEYS, sizeof(GdbKey));
    if (!read_file(gdb_path, &text, &size)) return;
    text = xrealloc(text, size + 1);
    text[size] = 0;
    for (p = (const char *)text; *p;) {
        char line[256], *c, *eq, *t;
        size_t n = 0;
        while (*p && *p != '\n' && *p != '\r') {
            if (n + 1 < sizeof(line)) line[n++] = *p;
            p++;
        }
        while (*p == '\n' || *p == '\r') p++;
        line[n] = 0;
        if ((c = strstr(line, "//")) != 0) *c = 0;
        t = str_trim(line);
        if (!*t) continue;
        if ((c = strchr(t, '{')) != 0) {
            /* A block opens: its name is the line before (or the text before the brace). */
            *c = 0;
            if (*str_trim(t)) {
                /* "Race = 50 {": the name and its value on the brace's line. */
                char *q = strchr(t, '=');
                pending_val[0] = 0;
                if (q) {
                    *q = 0;
                    str_copy(pending_val, sizeof(pending_val), str_trim(q + 1));
                }
                str_copy(pending, sizeof(pending), str_trim(t));
            }
            if (depth < 8) str_copy(names[depth], sizeof(names[0]), pending);
            if (depth == 0 && !g_gdb_name[0]) str_copy(g_gdb_name, sizeof(g_gdb_name), pending);
            /* The game takes the first child of a name (sub_60D3A0, spec_circuits 9): only the first Weather block and,
               in it, the first block of each session; a later one is read as no block. */
            if (depth == 1 && strcasecmp(names[1], "Weather") == 0) {
                if (wx_seen) names[1][0] = 0;
                wx_seen = 1;
            }
            if (depth == 2 && strcasecmp(names[1], "Weather") == 0) {
                /* Each session block is kept with its value (sub_5C26A0 chooses among the blocks of a name). */
                wx_cur = -1;
                for (i = 0; i < 8; i++) {
                    if (strcasecmp(names[2], k_sessions[i]) != 0 || g_weather_n >= WX_BLOCKS) continue;
                    wx_cur = g_weather_n++;
                    g_weather[wx_cur].session = i;
                    g_weather[wx_cur].value = atoi(pending_val) > 0 ? atoi(pending_val) : 100;
                    g_weather[wx_cur].found = 1;
                    break;
                }
            }
            if (depth == 3 && strcasecmp(names[1], "Weather") == 0 && wx_cur >= 0) {
                /* The braces of a step opened just before. */
                if (g_weather[wx_cur].step_open) g_weather[wx_cur].step_braced = 1;
            }
            depth++;
            pending[0] = 0;
            pending_val[0] = 0;
            continue;
        }
        if (strchr(t, '}')) {
            if (depth == 4 && strcasecmp(names[1], "Weather") == 0 && wx_cur >= 0) {
                /* A step's braces close: the keys after them are the session's again. */
                if (g_weather[wx_cur].step_braced) g_weather[wx_cur].step_open = g_weather[wx_cur].step_braced = 0;
            }
            if (depth == 3 && strcasecmp(names[1], "Weather") == 0) wx_cur = -1;
            if (depth > 0) depth--;
            pending[0] = 0;
            continue;
        }
        if (!(eq = strchr(t, '='))) {
            str_copy(pending, sizeof(pending), t);
            continue;
        }
        *eq = 0;
        if (depth <= 1) {
            gdb_put(str_trim(t), str_trim(eq + 1));
        } else if (depth == 2 && strcasecmp(names[1], "Weather") == 0) {
            /* "Race = 50" then its brace on the next line. */
            str_copy(pending, sizeof(pending), str_trim(t));
            str_copy(pending_val, sizeof(pending_val), str_trim(eq + 1));
        } else if ((depth == 3 || depth == 4) && strcasecmp(names[1], "Weather") == 0 && wx_cur >= 0) {
            weather_key(wx_cur, str_trim(t), str_trim(eq + 1), depth);
        }
    }
    free(text);
    {
        char v[72];
        if (track_gdb_text("RaceLaps", v, sizeof(v))) g_race_laps = atoi(v);
        if (track_gdb_text("RaceTime", v, sizeof(v))) g_race_minutes = (float)atof(v);
        if (track_gdb_text("TrackType", v, sizeof(v))) {
            /* The steward's road-course byte (sub_48BD00, spec_son 10.7): an oval only for these TrackType values,
               compared whole without case; anything else ("Speedway/Infield Road Course" included) is a road course. */
            static const char *const k_ovals[] = {"superspeedway", "superspeedway oval", "speedway", "speedway oval", "short track",
                                                  "short track oval"};
            size_t o;
            for (o = 0; o < sizeof(k_ovals) / sizeof(k_ovals[0]); o++) {
                if (strcasecmp(str_trim(v), k_ovals[o]) == 0) g_track_oval = 1;
            }
        }
        /* ReversePitOrder (sub_483220 as a landmark): the pits counted from the end of PitGroupOrder whenever the key
           is there with a value other than "False" (case aside), "0" included. */
        if (track_gdb_text("ReversePitOrder", v, sizeof(v))) g_reverse_pits = strcasecmp(v, "False") != 0;
    }
}

/* ---------- terrain (TDF, spec_circuits 3) ---------- */

typedef struct TerVar { char name[32]; float v; } TerVar;

static float ter_value(const char *s, const TerVar *vars, int nv, float fallback) {
    char *end;
    float f = strtof(s, &end);
    int i;
    if (end != s) return f;
    for (i = 0; i < nv; i++) {
        if (strcasecmp(vars[i].name, s) == 0) return vars[i].v;
    }
    return fallback;
}

/* The vehicle sounds of a Sound= name (spec_circuits 3.5): rolling, skid, hit, in the TERRAIN_SOUND_* order. */
static void ter_sound(TrackTerrain *t, int s) {
    static const int k_snd[9][3] = {
        {17, 34, 40}, {18, 35, 40}, {19, 36, 45}, {20, 37, 45}, {21, 38, 45}, {22, 34, 40}, {40, 40, 40}, {40, 40, 40}, {45, 45, 45},
    };
    t->sound = s;
    t->snd_roll = k_snd[s][0];
    t->snd_skid = k_snd[s][1];
    t->snd_hit = k_snd[s][2];
}

static int ci_contains(const char *hay, const char *needle) {
    size_t n = strlen(needle);
    if (!n) return 0;
    for (; *hay; hay++) {
        if (strncasecmp(hay, needle, n) == 0) return 1;
    }
    return 0;
}

/* One [FEEDBACK] block (spec_circuits 3.2; sub_49A1E0 / sub_499F90 as landmarks), its lines joined: the game's defaults,
   then each key in the order met. Dry sets the wet grip's gap to itself (no wet grip without Wet); Wet sets the gap to
   Dry - Wet. A block that IncludeTracks does not name, or that ExcludeTracks names (the GDB head block's name, a
   substring without case), does not exist. */
static void ter_commit(char *block, const TerVar *vars, int nv) {
    static const char *const k_sounds[9] = {"dry", "wet", "grass", "dirt", "gravel", "rumble", "guardrail", "solidwall", "tirewall"};
    static const char *const k_fx[16] = {"dust", "dirt", "whitesmoke", "tiresmoke", "blacksmoke", "flames", "spray", "skid",
                                         "softskid", "wetskid", "groove", "wetgroove", "particle", "spark", "rain", "wallskid"};
    TrackTerrain t;
    char *tok, *save = 0;
    char mats[256] = "", incl[160] = "", excl[160] = "";
    float gap = 0;
    int has_sound = 0, has_coll = 0, has_road = 0;
    if (g_ter_count >= TER_MAX) return;
    memset(&t, 0, sizeof(t));
    t.wear = 1.0f;
    t.fx_block = -1;
    t.bump_len = 0.1f;
    t.top_speed = 1.0f / 104.0f;
    ter_sound(&t, TERRAIN_SOUND_DRY);
    for (tok = strtok_r(block, " \t", &save); tok; tok = strtok_r(0, " \t", &save)) {
        char *eq = strchr(tok, '='), *v;
        if (!eq) continue;
        *eq = 0;
        v = eq + 1;
        if (strcasecmp(tok, "Dry") == 0) {
            t.dry = ter_value(v, vars, nv, 0);
            gap = t.dry;
        } else if (strcasecmp(tok, "Wet") == 0) gap = t.dry - ter_value(v, vars, nv, 0);
        else if (strcasecmp(tok, "Resistance") == 0) t.resistance = ter_value(v, vars, nv, 0);
        else if (strcasecmp(tok, "Wear") == 0) t.wear = ter_value(v, vars, nv, 1.0f);
        else if (strcasecmp(tok, "BumpAmp") == 0) t.bump_amp = ter_value(v, vars, nv, 0);
        else if (strcasecmp(tok, "BumpWavelen") == 0) t.bump_len = fmaxf(ter_value(v, vars, nv, 0), 0.4f);
        else if (strcasecmp(tok, "Spring") == 0) t.spring = ter_value(v, vars, nv, 0);
        else if (strcasecmp(tok, "Damper") == 0) t.damper = ter_value(v, vars, nv, 0);
        else if (strcasecmp(tok, "CollFrict") == 0) t.coll_frict = ter_value(v, vars, nv, 0);
        else if (strcasecmp(tok, "Sparks") == 0) t.sparks = atoi(v) & 255;
        else if (strcasecmp(tok, "Scraping") == 0) t.scraping = atoi(v) & 255;
        else if (strcasecmp(tok, "WallSkids") == 0) t.wall_skids = atoi(v) & 255;
        else if (strcasecmp(tok, "Sink") == 0) t.sink = ter_value(v, vars, nv, 0);
        else if (strcasecmp(tok, "TopSpeed") == 0) t.top_speed = 1.0f / fmaxf(ter_value(v, vars, nv, 104.0f), 1.0f);
        else if (strcasecmp(tok, "Legal") == 0) t.legal = strcasecmp(v, "true") == 0;
        else if (strcasecmp(tok, "FilterID") == 0) {
            int id = atoi(v);
            if (id >= 0 && id <= 254) t.filter_id = id;
        } else if (strcasecmp(tok, "Sound") == 0) {
            int s;
            for (s = 0; s < 9; s++) {
                if (strcasecmp(v, k_sounds[s]) == 0) {
                    ter_sound(&t, s);
                    has_sound = 1;
                }
            }
        } else if (strcasecmp(tok, "InsideColl") == 0 || strcasecmp(tok, "OutsideColl") == 0) {
            str_copy(t.coll_file[tolower((unsigned char)tok[0]) == 'o'], sizeof(t.coll_file[0]), v);
            has_coll = 1;
        } else if (strcasecmp(tok, "InsideRoad") == 0 || strcasecmp(tok, "OutsideRoad") == 0) {
            str_copy(t.road_file[tolower((unsigned char)tok[0]) == 'o'], sizeof(t.road_file[0]), v);
            has_road = 1;
        } else if (strcasecmp(tok, "Reaction") == 0) {
            int f;
            for (f = 0; f < 16; f++) {
                if (strcasecmp(v, k_fx[f]) == 0) t.reactions |= 1u << f;
            }
        } else if (strcasecmp(tok, "Materials") == 0) str_copy(mats, sizeof(mats), v);
        else if (strcasecmp(tok, "IncludeTracks") == 0) str_copy(incl, sizeof(incl), v);
        else if (strcasecmp(tok, "ExcludeTracks") == 0) str_copy(excl, sizeof(excl), v);
    }
    if (!mats[0]) return;
    if (incl[0] && !ci_contains(incl, g_gdb_name)) return;
    if (excl[0] && ci_contains(excl, g_gdb_name)) return;
    t.wet = t.dry - gap;
    /* The block's own files (sub_49A1E0): after its Sound= name, wherever the keys stand on the line, InsideRoad /
       OutsideRoad make its rolling sound 23 and InsideColl / OutsideColl its hit sound 51; the Sound= name keeps the skid
       (and the rolling or the hit the other keys leave). Without a Sound= name, rolling and skids stay dry. */
    if (has_road) t.snd_roll = 23;
    if (has_coll) t.snd_hit = 51;
    if (has_coll && !has_sound) t.sound = TERRAIN_SOUND_OWN_COLL;
    t.hit_sound = has_coll ? TERRAIN_SOUND_OWN_COLL : t.sound;
    g_ter[g_ter_count] = t;
    for (tok = strtok_r(mats, ",", &save); tok && g_ter_match_count < TER_MATCH_MAX; tok = strtok_r(0, ",", &save)) {
        char *m = str_trim(tok);
        if (!*m) continue;
        str_copy(g_ter_match[g_ter_match_count].prefix, sizeof(g_ter_match[0].prefix), m);
        g_ter_match[g_ter_match_count].ter = (uint8_t)g_ter_count;
        g_ter_match_count++;
    }
    g_ter_count++;
}

int track_sound_object(int index, int *type, float pos[3]) {
    if (index < 0 || index >= g_sounder_count) return 0;
    *type = g_sounder[index].type;
    memcpy(pos, g_sounder[index].pos, sizeof(g_sounder[index].pos));
    return 1;
}

const char *track_road_sound(int outside) {
    int i;
    for (i = 0; i < g_ter_count; i++) {
        if (g_ter[i].road_file[outside ? 1 : 0][0]) return g_ter[i].road_file[outside ? 1 : 0];
    }
    return "";
}

const char *track_coll_sound(int outside) {
    int i;
    for (i = 0; i < g_ter_count; i++) {
        if (g_ter[i].coll_file[outside ? 1 : 0][0]) return g_ter[i].coll_file[outside ? 1 : 0];
    }
    return "";
}

/* The [LOOSE] section's SearchPath= and MASFile= (three of each at most, spec_effets 2.5): opened in the scene's
   window while the effects' reserves are made, closed after (none in the installed TDF). */
#define TDF_WINDOW 3
static char g_tdf_dirs[TDF_WINDOW][160], g_tdf_mas[TDF_WINDOW][160];
static int g_tdf_dir_n, g_tdf_mas_n, g_tdf_saved_dirs, g_tdf_saved_mas;

static unsigned track_texture_kib(const char *name);

static void tdf_window(int on) {
    int i;
    if (on) {
        g_tdf_saved_dirs = g_files.dir_count;
        g_tdf_saved_mas = g_files.mas_count;
        for (i = 0; i < g_tdf_dir_n; i++) mas_search_path(&g_files, g_tdf_dirs[i]);
        for (i = 0; i < g_tdf_mas_n; i++) mas_search_mas(&g_files, g_tdf_mas[i]);
        return;
    }
    for (i = g_tdf_saved_dirs; i < g_files.dir_count; i++) {
        free(g_files.dirs[i].names);
        g_files.dirs[i].names = 0;
    }
    for (i = g_tdf_saved_mas; i < g_files.mas_count; i++) mas_index_free(&g_files.mas[i]);
    if (g_files.dir_count > g_tdf_saved_dirs) g_files.dir_count = g_tdf_saved_dirs;
    if (g_files.mas_count > g_tdf_saved_mas) g_files.mas_count = g_tdf_saved_mas;
}

/* The GDB (a tree) names its TDF (TerrainDataFile, relative to the GDB's folder) and may override its track variables;
   otherwise terrain.tdf. */
static void tdf_load(const char *gdb_path) {
    static TerVar vars[160];
    static char block[2048];
    char dir[PATH_CAP], path[PATH_CAP], name[160] = "";
    uint8_t *text = 0;
    size_t size = 0;
    const char *p;
    int nv = 0, n_gdb, in_vars = 0, in_block = 0, in_loose = 0, i, have_rain = 0;
    g_ter_count = g_ter_match_count = 0;
    g_tdf_dir_n = g_tdf_mas_n = 0;
    parent_of(gdb_path, dir, sizeof(dir));
    gdb_load(gdb_path);
    track_gdb_text("TerrainDataFile", name, sizeof(name));
    /* GDB values win over the TDF's track variables. */
    for (i = 0; i < g_gdb_key_count && nv < 160; i++) {
        char *end;
        float f = strtof(g_gdb_keys[i].text, &end);
        if (end == g_gdb_keys[i].text) continue;
        str_copy(vars[nv].name, sizeof(vars[nv].name), g_gdb_keys[i].name);
        vars[nv++].v = f;
    }
    n_gdb = nv;
    if (!(name[0] && walk_find(dir, name, path, sizeof(path))) && !walk_find(dir, "terrain.tdf", path, sizeof(path))) return;
    if (!read_file(path, &text, &size)) return;
    text = xrealloc(text, size + 1);
    text[size] = 0;
    block[0] = 0;
    for (p = (const char *)text;;) {
        char line[512], *c;
        size_t n = 0;
        int end = !*p;
        if (!end) {
            while (*p && *p != '\n' && *p != '\r') { if (n + 1 < sizeof(line)) line[n++] = *p; p++; }
            while (*p == '\n' || *p == '\r') p++;
        }
        line[n] = 0;
        if ((c = strstr(line, "//")) != 0) *c = 0;
        str_trim(line);
        if (end || line[0] == '[') {
            if (in_block) {
                /* The block's reactions go to particles.c (spec_effets 2) when the block exists for this track. */
                static char copy[2048];
                int before = g_ter_count;
                str_copy(copy, sizeof(copy), block);
                ter_commit(block, vars, nv);
                if (g_ter_count > before) {
                    g_ter[before].fx_block = before;
                    particles_declare(copy, before);
                }
            }
            block[0] = 0;
            in_block = !end && strncasecmp(line, "[FEEDBACK]", 10) == 0;
            in_vars = !end && strncasecmp(line, "[TRACKVARS]", 11) == 0;
            in_loose = !end && strncasecmp(line, "[LOOSE]", 7) == 0;
            if (end) break;
            continue;
        }
        if (in_loose) {
            /* The loose effects (spec_effets 2.3): sparks, engine smoke and flames, groove, wall skids, drops, the wet
               band; and up to three SearchPath= and MASFile= for their maps. */
            if (strncasecmp(line, "SearchPath=", 11) == 0) {
                if (g_tdf_dir_n < TDF_WINDOW) str_copy(g_tdf_dirs[g_tdf_dir_n++], sizeof(g_tdf_dirs[0]), str_trim(line + 11));
            } else if (strncasecmp(line, "MASFile=", 8) == 0) {
                if (g_tdf_mas_n < TDF_WINDOW) str_copy(g_tdf_mas[g_tdf_mas_n++], sizeof(g_tdf_mas[0]), str_trim(line + 8));
            } else {
                if (strncasecmp(line, "Reaction=rain", 13) == 0 && (line[13] == ' ' || line[13] == '\t' || !line[13])) have_rain = 1;
                particles_declare(line, -1);
            }
        } else if (in_vars) {
            char *eq = strchr(line, '=');
            int known = 0;
            if (!eq) continue;
            *eq = 0;
            for (i = 0; i < n_gdb; i++) {
                if (strcasecmp(vars[i].name, str_trim(line)) == 0) known = 1;
            }
            if (!known && nv < 160 && strlen(str_trim(line)) < 32) {
                str_copy(vars[nv].name, sizeof(vars[nv].name), str_trim(line));
                vars[nv++].v = strtof(str_trim(eq + 1), 0);
            }
        } else if (in_block && strlen(block) + n + 2 < sizeof(block)) {
            strcat(block, " ");
            strcat(block, line);
        }
    }
    free(text);
    if (!have_rain && port_on(PORT_RAIN_EVERY_TRACK)) {
        /* ~Rain On Every Track (the port's, not the game's): a track whose TDF declares no drops takes the one installed
           line that does, Lienz's (its commented template in every other TDF), the game's law of the drops and its
           common map raindrop.tga (commonmaps.mas); its draws are the port's own (particles_declare_own). */
        particles_declare_own("Reaction=rain Tex=raindrop.tga Max=4096 Scale=(0.5,0.5,0.3) Particle=Plane+Deformable DestBlend=InvSrcAlpha SrcBlend=SrcAlpha");
        glview_log("tdf: no Reaction=rain: Lienz's drops added (~Rain On Every Track)");
    }
}

/* First FEEDBACK whose Materials entry starts the material name, in file order. */
static uint8_t terrain_for(const char *material) {
    int i;
    for (i = 0; i < g_ter_match_count; i++) {
        size_t n = strlen(g_ter_match[i].prefix);
        if (n && strncasecmp(material, g_ter_match[i].prefix, n) == 0) return g_ter_match[i].ter;
    }
    return TER_NONE;
}

/* The triangles a HATTarget mesh gives the game's ground: as they are, in the order of the mesh's own list (hat_build
   keeps what the game keeps); without that list, primitive by primitive. */
static int req_move(const MeshReq *req, const GmtMesh *mesh, float mv[12]);
static void move_point(const float mv[12], float *p);
static void mesh_move(GmtMesh *mesh, const float mv[12]);
static int dyn_new(void);
static void rows_ypr(const float r[9], float a[3]);

static void ground_gather(const GmtMesh *mesh, const MeshReq *req) {
    /* Each material's terrain, as many as the mesh has (gmt.h), in a table of its own grown to the largest mesh. */
    static uint8_t *ter;
    static int ter_cap;
    float a[3], b[3], c[3], mv[12];
    int i, k, moved = req_move(req, mesh, mv);
    if (mesh->material_count > ter_cap) {
        uint8_t *t = realloc(ter, (size_t)mesh->material_count);
        if (!t) return;
        ter = t;
        ter_cap = mesh->material_count;
    }
    for (i = 0; i < mesh->material_count; i++) ter[i] = terrain_for(mesh->materials[i].name);
    g_cur_pit = req->pit;
    if (mesh->tris) {
        for (i = 0; i < mesh->tri_count; i++) {
            const GmtTri *t = &mesh->tris[i];
            const GmtPrim *prim = &mesh->prims[t->prim];
            for (k = 0; k < 3; k++) {
                a[k] = prim->verts[(size_t)t->v[0] * 8 + k];
                b[k] = prim->verts[(size_t)t->v[1] * 8 + k];
                c[k] = prim->verts[(size_t)t->v[2] * 8 + k];
            }
            if (moved) move_point(mv, a), move_point(mv, b), move_point(mv, c);
            hat_in_add(a, b, c, prim->material >= 0 && prim->material < mesh->material_count ? ter[prim->material] : TER_NONE);
        }
    } else {
        int j;
        for (i = 0; i < mesh->prim_count; i++) {
            const GmtPrim *prim = &mesh->prims[i];
            for (j = 0; j + 2 < prim->icount; j += 3) {
                for (k = 0; k < 3; k++) {
                    a[k] = prim->verts[(size_t)prim->indices[j] * 8 + k];
                    b[k] = prim->verts[(size_t)prim->indices[j + 1] * 8 + k];
                    c[k] = prim->verts[(size_t)prim->indices[j + 2] * 8 + k];
                }
                if (moved) move_point(mv, a), move_point(mv, b), move_point(mv, c);
                hat_in_add(a, b, c, prim->material >= 0 && prim->material < mesh->material_count ? ter[prim->material] : TER_NONE);
            }
        }
    }
    g_cur_pit = 0;
}

static uint64_t key_bytes(uint64_t h, const void *p, size_t n) {
    const uint8_t *b = p;
    size_t i;
    for (i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211ull;
    return h;
}

/* A mesh of the ground (spec_sol_hat 2.1: every HATTarget mesh of the scene's instances, sub_5569B0). A timing
   trigger's is one too (RallyWorld's LaManzana gives its five planes HATTarget=True; the HAT keeps a triangle of them
   only if its material has a terrain block with a Dry and it faces up, as any other). Until 1 December 2026 a trigger's
   mesh was left out (the port's last-mesh trigger carried no HAT flag). */
static int ground_mesh(const MeshReq *q) {
    return (q->flags & MESH_HAT) && !q->moveable;
}

/* What a track's ground is built from, as one number (the port's cache is good while it is the same): the terrain
   blocks (Dry, Sink, their materials), and each mesh of the ground: its name, its place, its pit object, its file's
   size and first bytes (the header: its counts and offsets), as the scene's lookups find it. */
static uint64_t ground_key(const MeshReq *reqs, int count, int planes) {
    uint64_t h = 14695981039346656037ull;
    uint32_t v[3] = {HAT_VERSION, (uint32_t)sizeof(HatTri), (uint32_t)planes};
    int i;
    h = key_bytes(h, v, sizeof(v));
    for (i = 0; i < g_ter_count; i++) {
        h = key_bytes(h, &g_ter[i].dry, sizeof(float));
        h = key_bytes(h, &g_ter[i].sink, sizeof(float));
    }
    for (i = 0; i < g_ter_match_count; i++) {
        h = key_bytes(h, g_ter_match[i].prefix, strlen(g_ter_match[i].prefix) + 1);
        h = key_bytes(h, &g_ter_match[i].ter, sizeof(g_ter_match[i].ter));
    }
    for (i = 0; i < count; i++) {
        uint8_t head[1024];
        size_t got = 0, full = 0;
        uint64_t sz;
        if (!ground_mesh(&reqs[i])) continue;
        h = key_bytes(h, reqs[i].file, strlen(reqs[i].file) + 1);
        h = key_bytes(h, reqs[i].pose, sizeof(reqs[i].pose));
        h = key_bytes(h, &reqs[i].own, 2);
        h = key_bytes(h, &reqs[i].pit, sizeof(reqs[i].pit));
        if (!mas_search_peek(&g_files, reqs[i].file, head, sizeof(head), &got, &full)) got = full = 0;
        sz = full;
        h = key_bytes(h, &sz, sizeof(sz));
        h = key_bytes(h, head, got);
    }
    return h;
}

static int ground_io_write(void *ctx, void *buf, size_t bytes) {
    return plat_write(*(int *)ctx, buf, bytes) == (int)bytes;
}

static int ground_io_read(void *ctx, void *buf, size_t bytes) {
    /* The console reads a large block in one call or not at all: in pieces. */
    uint8_t *p = buf;
    while (bytes) {
        size_t n = bytes > (1u << 20) ? (1u << 20) : bytes;
        if (plat_read(*(int *)ctx, p, n) != (int)n) return 0;
        p += n;
        bytes -= n;
    }
    return 1;
}

static void ground_cache_path(const char *scn, char *out, size_t cap, const char *ext) {
    const char *base = scn, *q;
    char name[80];
    size_t n = 0;
    for (q = scn; *q; q++) {
        if (*q == '/' || *q == '\\') base = q + 1;
    }
    for (q = base; *q && *q != '.' && n + 1 < sizeof(name); q++) name[n++] = *q;
    name[n] = 0;
    snprintf(out, cap, "%s/ground/%s.%s", plat_cache_dir(), name, ext);
}

/* The number the last ground was built from (ground_key): part of the water map's (water_key). */
static uint64_t g_ground_key;

/* The ground of a track built once is kept on the card (the game keeps its own in UserData/LOG/HAT, rebuilt when the
   scene or the TDF is newer): <cache>/ground/<scene>.hat, with the number its sources gave (ground_key). */
static int ground_cache_read(const char *scn, uint64_t key) {
    char path[PATH_CAP];
    uint64_t head[2] = {0, 0};
    int fd, ok;
    ground_cache_path(scn, path, sizeof(path), "hat");
    fd = plat_open(path, PLAT_O_READ);
    if (fd < 0) return 0;
    ok = plat_read(fd, head, sizeof(head)) == (int)sizeof(head) && head[0] == 0x3154414846525ull && head[1] == key &&
         hat_read(&g_hat, ground_io_read, &fd, hat_alloc);
    plat_close(fd);
    return ok;
}

static void ground_cache_write(const char *scn, uint64_t key) {
    char path[PATH_CAP], tmp[PATH_CAP], dir[PATH_CAP];
    uint64_t head[2] = {0x3154414846525ull, key};
    int fd, ok;
    snprintf(dir, sizeof(dir), "%s/ground", plat_cache_dir());
    plat_mkdir(plat_cache_dir());
    plat_mkdir(dir);
    ground_cache_path(scn, path, sizeof(path), "hat");
    ground_cache_path(scn, tmp, sizeof(tmp), "tmp");
    fd = plat_open(tmp, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
    if (fd < 0) return;
    ok = plat_write(fd, head, sizeof(head)) == (int)sizeof(head) && hat_write(&g_hat, ground_io_write, &fd);
    plat_close(fd);
    if (ok) {
        plat_remove(path);
        ok = plat_rename(tmp, path) == 0;
    }
    if (!ok) plat_remove(tmp);
}

/* The game's ground (hat.h), before the scene's meshes are loaded (the heap is at its emptiest): from the port's cache
   when the track's sources are the ones it was built from, else built from the triangles of the HATTarget meshes
   (their files are read here for their triangles alone, and again by the load) and kept.
   ~Ground Planes (port.h): 0 the game's ground; 1 the scene's triangles as planes; 2 the game's ground, and the
   planes when the memory to build it is short (the console), instead of the load failing.
   Always Rebuild HAT (PLR, sub_5572A0): the game builds its ground again at every load of a track without reading its
   file, then writes the file again; the port does the same with its cache. */
static void ground_load(const char *scn, const MeshReq *reqs, int count, GmtMesh *mesh) {
    float dry[TER_MAX + 1], sink[TER_MAX + 1];
    HatCheck *chk = 0;
    uint64_t t0 = prof_now(), key;
    char line[400];
    int choice = (int)(port_value(PORT_GROUND_PLANES) + 0.5f), planes = choice == 1, i, ok, cached = 0, fell = 0;
    int rebuild = settings_value("Always Rebuild HAT", 0.0f) != 0.0f;
    for (i = 0; i < g_ter_count; i++) {
        dry[i] = g_ter[i].dry;
        sink[i] = g_ter[i].sink;
    }
    key = ground_key(reqs, count, planes);
    g_ground_key = key;
    if (!g_hat_dump && !rebuild && ground_cache_read(scn, key)) {
        cached = ok = 1;
    } else {
        for (i = 0; i < count; i++) {
            uint8_t *data = 0;
            size_t bytes = 0;
            int got;
            if (!ground_mesh(&reqs[i])) continue;
            mem_need(1);
            gmt_need_geometry(1);
            got = pull(reqs[i].file, &data, &bytes);
            mem_need(0);
            if (got && gmt_parse(data, bytes, mesh)) {
                ground_gather(mesh, &reqs[i]);
                gmt_free(mesh);
            }
            free(data);
            gmt_need_geometry(0);
        }
        ok = hat_build(&g_hat, g_hat_in, g_hat_in_n, dry, sink, g_ter_count, planes, g_hat_dump ? &chk : 0, hat_alloc);
        if (!ok && choice == 2) {
            fell = 1;
            ok = hat_build(&g_hat, g_hat_in, g_hat_in_n, dry, sink, g_ter_count, 1, 0, hat_alloc);
        }
        if (ok && !fell && !g_hat_dump) ground_cache_write(scn, key);
    }
    if (!ok) g_cc.grids_failed++;
    snprintf(line, sizeof(line),
             "track ground: %s%d triangles of the scene, %d kept (%d cuts of sides over 150 m), pieces left in 4 / 2 / 1: %d / %d / %d, "
             "%d without area, %d triangles (%d flagged, %d planes), %u KiB at most while building, %u KiB kept, %.1f ms%s%s%s",
             cached ? "from the cache, " : "", g_hat.in_count, g_hat.used, g_hat.cut, g_hat.kept4, g_hat.kept2, g_hat.kept1,
             g_hat.removed + g_hat.failed, g_hat.count, g_hat.flagged, g_hat.planes, g_hat.peak_kib,
             (unsigned)(hat_bytes(&g_hat) / 1024u),
             (double)(prof_now() - t0) / 1000.0, ok ? "" : " (no memory: no ground)",
             fell ? " (no memory for the game's ground: the scene's triangles as planes)" : planes ? " (~Ground Planes: the scene's triangles as planes)" : "",
             rebuild ? " (Always Rebuild HAT)" : "");
    glview_log(line);
    if (fell) g_cc.ground_planes = 1;
    if (ok && chk) hat_dump(chk, dry, sink);
    hat_check_free(chk);
    free(g_hat_in);
    g_hat_in = 0;
    g_hat_in_n = g_hat_in_cap = 0;
}

/* ---- ~Standing Water (port.h; water.h; PORTING "Standing water, puddles and aquaplaning (port choices)") ----
   The map is made from the game's ground (the HAT just built) over the AIW's corridor: each waypoint's quad to its next,
   from wp_pos across the widest of its road, far and collision widths plus 2 m (40 m at most), each side. A cell's
   centre in it takes the ground under it nearest the corridor's own height there (the quads' heights across, the
   ground's query of the AI's wheels, none higher than 3 m above it: a bridge over the track is not the track), and
   whether its material holds water. Kept in <cache>/ground/<scene>.wtr with the number its sources gave. */

#define WATER_SIDE_MARGIN 2.0f
#define WATER_SIDE_MAX 40.0f
#define WATER_QUERY_UP 3.0f

/* A material holds water when the game sounds it as a road or a kerb (Sound=dry, wet or rumble; a block without the key
   sounds dry): asphalt, concrete. Grass, dirt and gravel (and sand, which sounds as one of them) take the water in. The
   TDF's Resistance agrees but for the road's dusty edge (rged: Resistance 0, Sound=grass) and a few dirt paths. */
static int water_paved(const TrackTerrain *t) {
    return t && (t->sound == TERRAIN_SOUND_DRY || t->sound == TERRAIN_SOUND_WET || t->sound == TERRAIN_SOUND_RUMBLE);
}

typedef struct WaterQuad {
    float x[4], z[4], y[4], lat[4];
    float wet[4]; /* ~Dry Line: each corner's waypoint's wet line (its latitude from wp_pos; 0 on the spots) */
} WaterQuad;

static float water_reach(float a, float b, float c) {
    float r = a > b ? a : b;
    if (c > r) r = c;
    r += WATER_SIDE_MARGIN;
    return r > WATER_SIDE_MAX ? WATER_SIDE_MAX : r;
}

/* The pit stalls and the garage spots join the corridor (their floors, the garages' roofs): a square of 12 m a side
   about each stall (PitPos), of 20 m about each garage spot (GarPos), at its height, taking a cell where no
   waypoint's quad does. Index past the waypoints: pit slot n, then garage slot n x GARAGE_SPOTS + spot. */
#define WATER_SPOTS (PIT_SLOTS + PIT_SLOTS * GARAGE_SPOTS)

static int water_spot(int i, WaterQuad *q) {
    const float *p;
    float h;
    int k;
    if (i < PIT_SLOTS) {
        if (i >= g_pit_count || !g_pit_valid[i]) return 0;
        p = g_pit[i];
        h = 6.0f;
    } else {
        int t = (i - PIT_SLOTS) / GARAGE_SPOTS, sp = (i - PIT_SLOTS) % GARAGE_SPOTS;
        if (t >= g_pit_count || !g_garage_valid[t][sp]) return 0;
        p = g_garage[t][sp];
        h = 10.0f;
    }
    for (k = 0; k < 4; k++) {
        q->x[k] = p[0] + (k == 1 || k == 2 ? h : -h);
        q->z[k] = p[2] + (k >= 2 ? h : -h);
        q->y[k] = p[1];
        q->lat[k] = 1000.0f;
        q->wet[k] = 0.0f;
    }
    return 1;
}

/* The point the corridor joins waypoint i to: its WP_PTRS next. A point of the path linked to itself has no way on:
   the file's following point then, when it lies on the path of the same branch within twice the AIW's waypointspan
   (its editor spaces a path's points by it; 10 m without the key): the points of a path follow each other in the file.
   Of the 140 AIW installed here (the 39 of the game's tracks and mods, RallyWorld's 100, Metropolitan Express) only
   Metropolitan Express's has such points: 4,255 of its 4,266, every link of its paths written one point back (point i's
   previous i - 2, its next i itself), so that its map had no corridor but its stalls' and garages' squares (30 November
   2026); every other AIW's points linked to themselves are off the path (its grid spots and stalls' points,
   wp_bitfields 1), left as they were. Also the count of such links taken (water_load's line). */
static int g_water_links;

static int water_next(int i) {
    int n = g_wp[i].next;
    if (n == i && !g_wp[i].nonpath && i + 1 < g_wp_count && !g_wp[i + 1].nonpath && g_wp[i + 1].branch == g_wp[i].branch) {
        float reach = 2.0f * (g_wp_span > 0.0f ? g_wp_span : 5.0f), dx = g_wp[i + 1].cx - g_wp[i].cx, dz = g_wp[i + 1].cz - g_wp[i].cz;
        if (dx * dx + dz * dz <= reach * reach) return i + 1;
    }
    return n;
}

/* Waypoint i's quad to its next (water_next): corners 0 its left edge, 1 its right, 2 the next one's right, 3 its left
   (wp_pos less or plus wp_perp times the reach); lat: each corner's latitude from its wp_pos. Past the waypoints, the
   spots'. */
static int water_quad(int i, WaterQuad *q) {
    const Wp *w[2];
    int k, j, nx;
    if (i >= g_wp_count) return i < g_wp_count + WATER_SPOTS ? water_spot(i - g_wp_count, q) : 0;
    if (i < 0) return 0;
    nx = water_next(i);
    if (nx < 0 || nx >= g_wp_count || nx == i) return 0;
    w[0] = &g_wp[i];
    w[1] = &g_wp[nx];
    for (j = 0; j < 2; j++) {
        const Wp *a = w[j];
        float l = water_reach(a->width_l, a->far_l, a->coll_l), r = water_reach(a->width_r, a->far_r, a->coll_r);
        float px = a->x - a->px * a->dry, py = a->y - a->py * a->dry, pz = a->z - a->pz * a->dry;
        int left = j == 0 ? 0 : 3, right = j == 0 ? 1 : 2;
        q->x[left] = px - a->px * l;
        q->y[left] = py - a->py * l;
        q->z[left] = pz - a->pz * l;
        q->lat[left] = -l;
        q->x[right] = px + a->px * r;
        q->y[right] = py + a->py * r;
        q->z[right] = pz + a->pz * r;
        q->lat[right] = r;
        q->wet[left] = q->wet[right] = a->wet;
    }
    for (k = 0; k < 4; k++) {
        if (!isfinite(q->x[k]) || !isfinite(q->z[k]) || !isfinite(q->y[k])) return 0;
    }
    /* a quad longer than 200 m (a jump of the path, a pit lane's link) is no corridor */
    {
        float dx = 0.5f * (q->x[2] + q->x[3] - q->x[0] - q->x[1]), dz = 0.5f * (q->z[2] + q->z[3] - q->z[0] - q->z[1]);
        if (dx * dx + dz * dz > 200.0f * 200.0f) return 0;
    }
    return 1;
}

/* ~Standing Water without the AIW's corridor (30 November 2026, the user's request: "the water map on the tracks
   without a lap in their AIW"): when no quad of the AIW's path lies over the game's ground (no path; or a path of
   another scene: Metropolitan Express's AIW, whose 4,259 path points lie 0.8 to 4 km from any of its ground's
   triangles but at its stalls, and whose links all point back one point), the map is made over the ground itself: the
   triangles of the game's ground (the HAT, its HATTarget meshes) whose terrain is paved, the TDF's roads and kerbs
   (water_paved: what the drivers drive on), each cell whose centre lies in one, its height the triangle's there; with
   the stalls' and garages' squares as before; where its triangles lie over each other more than WATER_ROOF_CLEAR apart
   (a road under a deck, an underpass), the cell is left out: the map holds one ground a cell, and either level kept
   there would wall in the other (a deck's cells about the road under it made basins 3 m deep, the first met 1.4 m),
   so the water leaves the map there as at its edge. Nothing read from a name of the track: its own ground and TDF. Such a
   ground can be large (a town's streets: 3.76 km2 of paved triangles at Metropolitan Express, 15 million cells of 0.5
   m): the map then takes larger cells, 1.25 times as wide at a time, until its tiles hold at most WATER_CELLS_MAX cells
   (4,194,304: 2^22 cells, about 150 MB with ~Dry Line's surface; ten times Mills_Long's corridor of 409,036 cells, the
   largest of the game's tracks' at the choice's 0.5 m). A track whose AIW gives its corridor keeps it, cell and all.
   Such a map's ponds (2 December 2026, the user's report: Metropolitan Express in the rain, big white squares where its
   AIW gives no corridor): a depression deeper than WATER_GROUND_POND_MM (25.5 mm) is its mesh's (two paved layers
   less than WATER_ROOF_CLEAR apart, a hole between triangles: one cell 655 mm deep there, another 1,141 mm), no pond;
   with cells wider than the choice's, no pond at all: the drawing cuts a puddle at its pond's level over the four
   cells about a point (vk_prog.c wt_above), a square two cells wide (3 m at Metropolitan Express's 1.53 m), and such a
   cell spreads a road's relief over 2.3 m2, wider than the sags that would hold its puddles. Its runoff (the wetter
   ground where the water gathers) and ~Dry Line's surface stay. (The white squares themselves were ~Dry Line's
   texels: water.c water_surface_texels.) */
#define WATER_CELLS_MAX 4194304
static int g_water_ground;

/* The pieces of the map: the AIW's quads and the spots, or the paved ground's triangles and the spots. */
static int water_pieces(void) {
    return (g_water_ground ? g_hat.count : g_wp_count) + WATER_SPOTS;
}

/* A paved triangle of the ground as a quad (its third corner twice: its second triangle has no area), each corner's
   height the triangle's own a centimetre inside it (hat_query keeps the triangle given while the point is in it); no
   latitude (no wet line: as the spots). */
static int water_ground_quad(int t, WaterQuad *q) {
    const HatTri *ht = &g_hat.tri[t];
    float cx = 0, cz = 0;
    int k;
    if (ht->ter >= g_ter_count || !water_paved(&g_ter[ht->ter])) return 0;
    for (k = 0; k < 3; k++) {
        cx += g_hat.vxz[2 * ht->v[k]] / 3.0f;
        cz += g_hat.vxz[2 * ht->v[k] + 1] / 3.0f;
    }
    for (k = 0; k < 4; k++) {
        int v = ht->v[k < 3 ? k : 2];
        float x = g_hat.vxz[2 * v], z = g_hat.vxz[2 * v + 1], dx = cx - x, dz = cz - z, d = sqrtf(dx * dx + dz * dz);
        double h = 0;
        unsigned tests = 0;
        if (d > 0.01f) {
            x += dx * 0.01f / d;
            z += dz * 0.01f / d;
        }
        if (!hat_query(&g_hat, x, 1.0e7, z, 1.0e7, t + 1, 1, 0, &h, &tests)) return 0;
        q->x[k] = g_hat.vxz[2 * v];
        q->z[k] = g_hat.vxz[2 * v + 1];
        q->y[k] = (float)h;
        q->lat[k] = 1000.0f;
        q->wet[k] = 0.0f;
    }
    return 1;
}

static int water_piece(int i, WaterQuad *q) {
    if (!g_water_ground) return water_quad(i, q);
    if (i < g_hat.count) return water_ground_quad(i, q);
    return i < g_hat.count + WATER_SPOTS ? water_spot(i - g_hat.count, q) : 0;
}

/* Whether a quad of the AIW's path lies over the ground: the ground found under its middle within WATER_QUERY_UP of
   its height (the first one found ends the search). */
static int water_path_on_ground(void) {
    WaterQuad q;
    int i;
    for (i = 0; i < g_wp_count; i++) {
        float x = 0, y = 0, z = 0, gy, nrm[3];
        const TrackTerrain *ter = 0;
        int tri = 0, k;
        if (!water_quad(i, &q)) continue;
        for (k = 0; k < 4; k++) {
            x += 0.25f * q.x[k];
            y += 0.25f * q.y[k];
            z += 0.25f * q.z[k];
        }
        if (track_ground_mt(x, y, z, WATER_QUERY_UP, &tri, &gy, nrm, &ter)) return 1;
    }
    return 0;
}

typedef void (*WaterCellFn)(void *ctx, int gx, int gz, float y, float lat, float wet);

/* The cells whose centres lie in the quad (its triangles 0 1 2 and 0 2 3), with the height and the latitude there. */
static void water_raster(const WaterQuad *q, float x0, float z0, float cell, WaterCellFn fn, void *ctx) {
    static const int k_tri[2][3] = {{0, 1, 2}, {0, 2, 3}};
    float minx = q->x[0], maxx = q->x[0], minz = q->z[0], maxz = q->z[0];
    int k, gx0, gx1, gz0, gz1, gx, gz, t;
    for (k = 1; k < 4; k++) {
        if (q->x[k] < minx) minx = q->x[k];
        if (q->x[k] > maxx) maxx = q->x[k];
        if (q->z[k] < minz) minz = q->z[k];
        if (q->z[k] > maxz) maxz = q->z[k];
    }
    gx0 = (int)floorf((minx - x0) / cell);
    gx1 = (int)floorf((maxx - x0) / cell);
    gz0 = (int)floorf((minz - z0) / cell);
    gz1 = (int)floorf((maxz - z0) / cell);
    for (gz = gz0; gz <= gz1; gz++)
        for (gx = gx0; gx <= gx1; gx++) {
            float px = x0 + ((float)gx + 0.5f) * cell, pz = z0 + ((float)gz + 0.5f) * cell;
            for (t = 0; t < 2; t++) {
                const int *v = k_tri[t];
                float ax = q->x[v[0]], az = q->z[v[0]], bx = q->x[v[1]], bz = q->z[v[1]], cx = q->x[v[2]], cz = q->z[v[2]];
                float den = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz), u, w, r;
                if (fabsf(den) < 1e-9f) continue;
                u = ((bz - cz) * (px - cx) + (cx - bx) * (pz - cz)) / den;
                w = ((cz - az) * (px - cx) + (ax - cx) * (pz - cz)) / den;
                r = 1.0f - u - w;
                if (u < -1e-5f || w < -1e-5f || r < -1e-5f) continue;
                fn(ctx, gx, gz, u * q->y[v[0]] + w * q->y[v[1]] + r * q->y[v[2]], u * q->lat[v[0]] + w * q->lat[v[1]] + r * q->lat[v[2]],
                   u * q->wet[v[0]] + w * q->wet[v[1]] + r * q->wet[v[2]]);
                break;
            }
        }
}

typedef struct WaterRaster {
    int tw, th;
    uint8_t *mark;
    const int32_t *tile_of;
    float *hint, *best;
    float *dist; /* ~Dry Line: the nearest waypoint's distance to its wet line, or 0 */
    float *lo;   /* the paved ground's map (g_water_ground): the lowest of the triangles over each cell (hint the highest) */
} WaterRaster;

static void water_mark(void *ctx, int gx, int gz, float y, float lat, float wet) {
    WaterRaster *r = ctx;
    (void)y;
    (void)lat;
    (void)wet;
    if (gx < 0 || gz < 0 || gx >= r->tw * WATER_TILE || gz >= r->th * WATER_TILE) return;
    r->mark[(gz / WATER_TILE) * r->tw + gx / WATER_TILE] = 1;
}

static void water_hint(void *ctx, int gx, int gz, float y, float lat, float wet) {
    WaterRaster *r = ctx;
    int t, c;
    float d = fabsf(lat - wet);
    if (gx < 0 || gz < 0 || gx >= r->tw * WATER_TILE || gz >= r->th * WATER_TILE) return;
    t = r->tile_of[(gz / WATER_TILE) * r->tw + gx / WATER_TILE];
    if (t < 0) return;
    c = t * WATER_TILE_CELLS + (gz % WATER_TILE) * WATER_TILE + gx % WATER_TILE;
    lat = fabsf(lat);
    /* the paved ground (g_water_ground): the highest and the lowest of the triangles over the cell */
    if (r->lo && lat == r->best[c]) {
        if (y > r->hint[c]) r->hint[c] = y;
        if (y < r->lo[c]) r->lo[c] = y;
        return;
    }
    if (r->lo && lat < r->best[c]) r->lo[c] = y;
    /* where quads overlap (a corner's inside, a pit lane beside the lap), the one whose waypoint is nearest */
    if (lat < r->best[c]) {
        r->best[c] = lat;
        r->hint[c] = y;
        /* ~Dry Line: the lateral table's distance (the AIW's wet line), none on the stalls' and garages' squares */
        if (r->dist) r->dist[c] = lat >= 999.0f ? 1e30f : d;
    }
}

static uint64_t water_key(float cell) {
    uint64_t h = g_ground_key;
    uint32_t v[2] = {WATER_VERSION, (uint32_t)WATER_TILE};
    int i;
    h = key_bytes(h, v, sizeof(v));
    h = key_bytes(h, &cell, sizeof(cell));
    for (i = 0; i < g_ter_count; i++) h = key_bytes(h, &g_ter[i].sound, sizeof(g_ter[i].sound));
    for (i = 0; i < g_wp_count; i++) {
        const Wp *w = &g_wp[i];
        float f[14] = {w->x, w->y, w->z, w->px, w->py, w->pz, w->dry, w->width_l, w->width_r, w->far_l, w->far_r, w->coll_l, w->coll_r, (float)water_next(i)};
        h = key_bytes(h, f, sizeof(f));
    }
    for (i = 0; i < WATER_SPOTS; i++) {
        WaterQuad q;
        if (water_spot(i, &q)) h = key_bytes(h, &q, sizeof(q));
    }
    return h;
}

/* ~Rain Shelter (port.h): the roofs over the map's cells, from the scene as it is drawn (not its collision: many roofs
   have none). Every mesh the scene draws (not the sky's, not a free object, a billboard or a hidden one), its file read
   again as the ground's are, its triangles in the world: an opaque material's (neither blended nor alpha-tested: the
   grandstands' and garages' roofs, the bridges' decks, a tunnel's ceiling; not the nets, the fences, the trees' leaves
   or the glass, which a picture's alpha cuts and the rain goes through) lying over a cell's centre 2 m or more above
   its ground and less than 60 m: the lowest such surface is the cell's roof. 2 m: higher than the barriers, walls,
   kerbs and tyre stacks a car runs beside, lower than any installed garage, bridge or tunnel. A vertical face lies over
   no cell. */
#define WATER_ROOF_CLEAR 2.0f
#define WATER_ROOF_REACH 60.0f

static int water_roof_material(const GmtMaterial *m) {
    int first, count, k;
    if (m->flags & (0x100u | 0x20u | 0x40000u)) return 0;
    if (m->level < 0 || m->level > 2) return 1;
    first = m->levels[m->level].first;
    count = m->levels[m->level].count;
    for (k = first; k >= 0 && k < first + count && k < m->stage_count; k++) {
        if (m->stages[k].flags & GMT_STAGE_KEY) return 0;
    }
    return 1;
}

/* ~Sun Drying: the scenery's top over the map's box and a margin (the shade's casters: every mesh the roofs read, and
   the alpha-tested ones, the trees' leaves, the nets and fences, taken as solid; not the blended ones), at the blocks'
   size (coarser over a large box), each texel the highest surface over it: the faces whose footprint covers its
   centre and every face's edges (a wall, a tree's crossed cards), from the ground (the track's own meshes) up. */
#define WATER_SHADE_REACH 150.0f
#define WATER_SHADE_TEXELS (4 << 20)
typedef struct WaterShade {
    float x0, z0, res, inv;
    int w, h;
    float *top;
    unsigned tris;
} WaterShade;

typedef struct WaterRoofs {
    float x0, z0, cell;
    int tw, th;
    const int32_t *tile_of;
    const float *y, *tile_lo;
    const uint8_t *flag;
    float *roof;      /* ~Rain Shelter's roofs, 0 none */
    WaterShade *shade; /* ~Sun Drying's scenery, 0 none */
    unsigned tris;
} WaterRoofs;

static void water_shade_put(WaterShade *s, float x, float z, float y) {
    int i = (int)floorf((x - s->x0) * s->inv), j = (int)floorf((z - s->z0) * s->inv);
    float *t;
    if (i < 0 || j < 0 || i >= s->w || j >= s->h) return;
    t = &s->top[(size_t)j * (size_t)s->w + (size_t)i];
    if (y > *t) *t = y;
}

static void water_shade_tri(WaterShade *s, const float *a, const float *b, const float *c) {
    const float *v[3] = {a, b, c};
    float minx = fminf(a[0], fminf(b[0], c[0])), maxx = fmaxf(a[0], fmaxf(b[0], c[0]));
    float minz = fminf(a[2], fminf(b[2], c[2])), maxz = fmaxf(a[2], fmaxf(b[2], c[2]));
    float den = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]);
    int i0, i1, j0, j1, i, j, e;
    if (maxx < s->x0 || maxz < s->z0 || minx >= s->x0 + (float)s->w * s->res || minz >= s->z0 + (float)s->h * s->res) return;
    s->tris++;
    /* its edges, sampled at half a texel: the faces seen edge-on (walls, cards) */
    for (e = 0; e < 3; e++) {
        const float *p = v[e], *q = v[(e + 1) % 3];
        float dx = q[0] - p[0], dz = q[2] - p[2], len = sqrtf(dx * dx + dz * dz);
        int n = (int)(len * 2.0f * s->inv) + 1, k;
        if (n > 100000) n = 100000;
        for (k = 0; k <= n; k++) {
            float f = (float)k / (float)n;
            water_shade_put(s, p[0] + dx * f, p[2] + dz * f, p[1] + (q[1] - p[1]) * f);
        }
    }
    if (fabsf(den) < 1e-6f) return;
    i0 = (int)floorf((minx - s->x0) * s->inv - 0.5f);
    i1 = (int)ceilf((maxx - s->x0) * s->inv - 0.5f);
    j0 = (int)floorf((minz - s->z0) * s->inv - 0.5f);
    j1 = (int)ceilf((maxz - s->z0) * s->inv - 0.5f);
    if (i0 < 0) i0 = 0;
    if (j0 < 0) j0 = 0;
    if (i1 >= s->w) i1 = s->w - 1;
    if (j1 >= s->h) j1 = s->h - 1;
    for (j = j0; j <= j1; j++)
        for (i = i0; i <= i1; i++) {
            float px = s->x0 + ((float)i + 0.5f) * s->res, pz = s->z0 + ((float)j + 0.5f) * s->res, u, w, r, y;
            float *t;
            u = ((b[2] - c[2]) * (px - c[0]) + (c[0] - b[0]) * (pz - c[2])) / den;
            w = ((c[2] - a[2]) * (px - c[0]) + (a[0] - c[0]) * (pz - c[2])) / den;
            r = 1.0f - u - w;
            if (u < 0.0f || w < 0.0f || r < 0.0f) continue;
            y = u * a[1] + w * b[1] + r * c[1];
            t = &s->top[(size_t)j * (size_t)s->w + (size_t)i];
            if (y > *t) *t = y;
        }
}

/* A shade's caster: not the sky's, not blended (an alpha-tested one is, as solid). */
static int water_shade_material(const GmtMaterial *m) {
    return !(m->flags & (0x100u | 0x20u | 0x40000u));
}

/* The horizon over each block of 2 x 2 cells (WATER_SUN_DIRS directions from +x toward +z): from a point 5 cm over the
   block's ground (its cells' mean), the steepest rise to the scenery's top out to WATER_SHADE_REACH m, every 0.7 texel
   then 6 % farther; kept as 255 t / (1 + t), t that rise's tangent (exact arithmetic: the same map on every machine; the
   session reads the angle through simmath, water.c). */
static void water_horizon_build(const WaterShade *s, float x0, float z0, float cell, int tw, int th, const int32_t *tile_of, const float *y,
                                const uint8_t *flag, uint8_t *out) {
    static const float k_dir[WATER_SUN_DIRS][2] = {
        {1.0f, 0.0f},           {0.9238795f, 0.3826834f},   {0.7071068f, 0.7071068f},   {0.3826834f, 0.9238795f},
        {0.0f, 1.0f},           {-0.3826834f, 0.9238795f},  {-0.7071068f, 0.7071068f},  {-0.9238795f, 0.3826834f},
        {-1.0f, 0.0f},          {-0.9238795f, -0.3826834f}, {-0.7071068f, -0.7071068f}, {-0.3826834f, -0.9238795f},
        {0.0f, -1.0f},          {0.3826834f, -0.9238795f},  {0.7071068f, -0.7071068f},  {0.9238795f, -0.3826834f}};
    int ti, k, d;
    for (ti = 0; ti < tw * th; ti++) {
        int t = tile_of[ti], tx = ti % tw, tz = ti / tw;
        if (t < 0) continue;
        for (k = 0; k < WATER_BLOCKS; k++) {
            int bx = (k % (WATER_TILE / 2)) * 2, bz = (k / (WATER_TILE / 2)) * 2, j, n = 0;
            float oy = 0.0f, ox = x0 + ((float)(tx * WATER_TILE + bx) + 1.0f) * cell, oz = z0 + ((float)(tz * WATER_TILE + bz) + 1.0f) * cell;
            uint8_t *o = out + ((size_t)t * WATER_BLOCKS + (size_t)k) * WATER_SUN_DIRS;
            memset(o, 0, WATER_SUN_DIRS);
            for (j = 0; j < 4; j++) {
                int c = t * WATER_TILE_CELLS + (bz + (j >> 1)) * WATER_TILE + bx + (j & 1);
                if (!(flag[c] & WATER_IN)) continue;
                oy += y[c];
                n++;
            }
            if (!n) continue;
            oy = oy / (float)n + 0.05f;
            for (d = 0; d < WATER_SUN_DIRS; d++) {
                float best = 0.0f, r = 1.5f * s->res, step;
                while (r <= WATER_SHADE_REACH) {
                    int i = (int)floorf((ox + k_dir[d][0] * r - s->x0) * s->inv), jj = (int)floorf((oz + k_dir[d][1] * r - s->z0) * s->inv);
                    if (i >= 0 && jj >= 0 && i < s->w && jj < s->h) {
                        float tp = s->top[(size_t)jj * (size_t)s->w + (size_t)i], g = (tp - oy) / r;
                        if (tp > -1e29f && g > best) best = g;
                    }
                    step = 0.06f * r;
                    if (step < 0.7f * s->res) step = 0.7f * s->res;
                    r += step;
                }
                {
                    int q = (int)(255.0f * best / (1.0f + best) + 0.5f);
                    o[d] = (uint8_t)(q > 255 ? 255 : q);
                }
            }
        }
    }
}

static void water_roof_tri(WaterRoofs *r, const float *a, const float *b, const float *c) {
    float minx = fminf(a[0], fminf(b[0], c[0])), maxx = fmaxf(a[0], fmaxf(b[0], c[0]));
    float minz = fminf(a[2], fminf(b[2], c[2])), maxz = fmaxf(a[2], fmaxf(b[2], c[2])), top = fmaxf(a[1], fmaxf(b[1], c[1]));
    float den = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]), tile_m = r->cell * (float)WATER_TILE;
    int tx0, tx1, tz0, tz1, tx, tz;
    if (fabsf(den) < 1e-6f) return;
    tx0 = (int)floorf((minx - r->x0) / tile_m);
    tx1 = (int)floorf((maxx - r->x0) / tile_m);
    tz0 = (int)floorf((minz - r->z0) / tile_m);
    tz1 = (int)floorf((maxz - r->z0) / tile_m);
    if (tx1 < 0 || tz1 < 0 || tx0 >= r->tw || tz0 >= r->th) return;
    if (tx0 < 0) tx0 = 0;
    if (tz0 < 0) tz0 = 0;
    if (tx1 >= r->tw) tx1 = r->tw - 1;
    if (tz1 >= r->th) tz1 = r->th - 1;
    r->tris++;
    for (tz = tz0; tz <= tz1; tz++)
        for (tx = tx0; tx <= tx1; tx++) {
            int t = r->tile_of[tz * r->tw + tx], gx0, gx1, gz0, gz1, gx, gz;
            if (t < 0 || top < r->tile_lo[t] + WATER_ROOF_CLEAR) continue;
            gx0 = (int)floorf((minx - r->x0) / r->cell - 0.5f);
            gx1 = (int)ceilf((maxx - r->x0) / r->cell - 0.5f);
            gz0 = (int)floorf((minz - r->z0) / r->cell - 0.5f);
            gz1 = (int)ceilf((maxz - r->z0) / r->cell - 0.5f);
            if (gx0 < tx * WATER_TILE) gx0 = tx * WATER_TILE;
            if (gz0 < tz * WATER_TILE) gz0 = tz * WATER_TILE;
            if (gx1 > tx * WATER_TILE + WATER_TILE - 1) gx1 = tx * WATER_TILE + WATER_TILE - 1;
            if (gz1 > tz * WATER_TILE + WATER_TILE - 1) gz1 = tz * WATER_TILE + WATER_TILE - 1;
            for (gz = gz0; gz <= gz1; gz++)
                for (gx = gx0; gx <= gx1; gx++) {
                    float px = r->x0 + ((float)gx + 0.5f) * r->cell, pz = r->z0 + ((float)gz + 0.5f) * r->cell, u, w, v, h;
                    int ci = t * WATER_TILE_CELLS + (gz - tz * WATER_TILE) * WATER_TILE + (gx - tx * WATER_TILE);
                    if (!(r->flag[ci] & WATER_IN)) continue;
                    u = ((b[2] - c[2]) * (px - c[0]) + (c[0] - b[0]) * (pz - c[2])) / den;
                    w = ((c[2] - a[2]) * (px - c[0]) + (a[0] - c[0]) * (pz - c[2])) / den;
                    v = 1.0f - u - w;
                    if (u < 0.0f || w < 0.0f || v < 0.0f) continue;
                    h = u * a[1] + w * b[1] + v * c[1];
                    if (h < r->y[ci] + WATER_ROOF_CLEAR || h > r->y[ci] + WATER_ROOF_REACH || h >= r->roof[ci]) continue;
                    r->roof[ci] = h;
                }
        }
}

static void water_roof_mesh(WaterRoofs *r, const GmtMesh *mesh, const MeshReq *req) {
    float a[3], b[3], c[3], mv[12];
    int i, j, k, moved = req_move(req, mesh, mv);
    for (i = 0; i < mesh->prim_count; i++) {
        const GmtPrim *prim = &mesh->prims[i];
        int roof, shade;
        if (prim->material < 0 || prim->material >= mesh->material_count) continue;
        roof = r->roof && water_roof_material(&mesh->materials[prim->material]);
        shade = r->shade && water_shade_material(&mesh->materials[prim->material]);
        if (!roof && !shade) continue;
        for (j = 0; j + 2 < prim->icount; j += 3) {
            for (k = 0; k < 3; k++) {
                a[k] = prim->verts[(size_t)prim->indices[j] * 8 + k];
                b[k] = prim->verts[(size_t)prim->indices[j + 1] * 8 + k];
                c[k] = prim->verts[(size_t)prim->indices[j + 2] * 8 + k];
            }
            if (moved) move_point(mv, a), move_point(mv, b), move_point(mv, c);
            if (roof) water_roof_tri(r, a, b, c);
            if (shade) water_shade_tri(r->shade, a, b, c);
        }
    }
}

/* The meshes the scene draws, read again for their triangles (the map's build only: then it is in the cache). */
static unsigned water_roof_gather(WaterRoofs *r, const MeshReq *reqs, int count, GmtMesh *mesh, int *meshes) {
    int i;
    *meshes = 0;
    for (i = 0; i < count; i++) {
        const MeshReq *q = &reqs[i];
        uint8_t *data = 0;
        size_t bytes = 0;
        int got;
        if ((q->flags & (MESH_SKY | MESH_HIDDEN)) || q->moveable || q->trigger || q->obj_type >= 0 || q->dyn >= 0 || q->sky_rec >= 0) continue;
        mem_need(1);
        gmt_need_geometry(1);
        got = pull(q->file, &data, &bytes);
        mem_need(0);
        if (got && gmt_parse(data, bytes, mesh)) {
            water_roof_mesh(r, mesh, q);
            gmt_free(mesh);
            (*meshes)++;
        }
        free(data);
        gmt_need_geometry(0);
    }
    return r->tris;
}

static int water_io_write(void *ctx, void *buf, size_t bytes) {
    return plat_write(*(int *)ctx, buf, bytes) == (int)bytes;
}

static void water_gpu_free(void);
static float *g_water_roof_tmp;

/* Test word "watermap=H[,X,Z,R]" (port tool): ~Standing Water's map seen from above, written at the track's load to
   <port dir>/watermap_<scene>.tga (z down the picture): the corridor (grey the paved ground, green the ground that takes
   the water in), the ponds full and the runoff of the rain h (water_picture: blue by depth over the texture), the AIW's
   racing line (white the lap, yellow the pit lanes); the whole map (4,096 pixels at most a side), or the square of half
   side R m about (X, Z) at the map's cell. */
static float g_test_wmap[4] = {-1.0f, 0, 0, 0};

void track_test_watermap(float rain, float x, float z, float r) {
    g_test_wmap[0] = rain;
    g_test_wmap[1] = x;
    g_test_wmap[2] = z;
    g_test_wmap[3] = r;
}

/* Test word "drymap=T1,T2,...[@X,Z,R]" (port tool, ~Dry Line): the surface's wetness seen from above (water.h
   water_surface_picture), written to <port dir>/drymap_<scene>_<T>.tga at those times of the session's clock (race.c),
   the whole map or the square of half side R m about (X, Z); the AIW's line over it. */
static float g_test_dmap[3];
static char g_water_scn[80];

void track_test_drymap(float x, float z, float r) {
    g_test_dmap[0] = x;
    g_test_dmap[1] = z;
    g_test_dmap[2] = r;
}

static void water_picture_out(const char *name, int dry, const float crop[3], const char *tag);

void track_surface_picture(const char *tag) {
    if (water_surface_present() && g_water_scn[0]) water_picture_out(g_water_scn, 1, g_test_dmap, tag);
}

static void water_picture_write(const char *scn) {
    const char *base = scn, *q;
    char name[80];
    size_t n = 0;
    float crop[3] = {g_test_wmap[1], g_test_wmap[2], g_test_wmap[3]};
    for (q = scn; *q; q++) {
        if (*q == '/' || *q == '\\') base = q + 1;
    }
    for (q = base; *q && *q != '.' && n + 1 < sizeof(name); q++) name[n++] = *q;
    name[n] = 0;
    water_picture_out(name, 0, crop, 0);
}

static void water_picture_out(const char *name, int dry, const float crop[3], const char *tag) {
    float x0, z0, cell, mpp, ox, oz;
    int tw, th, nt, w, h, i, fd;
    uint8_t *px, hdr[18];
    char path[PATH_CAP];
    water_grid(&x0, &z0, &cell, &tw, &th, &nt);
    if (nt <= 0) return;
    if (crop[2] > 0.0f) {
        mpp = cell * (dry ? 0.5f : 1.0f);
        w = h = (int)(2.0f * crop[2] / mpp);
        if (w > 4096) w = h = 4096, mpp = 2.0f * crop[2] / 4096.0f;
        ox = crop[0] - crop[2];
        oz = crop[1] - crop[2];
    } else {
        float ex = (float)(tw * WATER_TILE) * cell, ez = (float)(th * WATER_TILE) * cell;
        mpp = (ex > ez ? ex : ez) / 4096.0f;
        if (mpp < cell) mpp = cell;
        w = (int)(ex / mpp);
        h = (int)(ez / mpp);
        ox = x0;
        oz = z0;
    }
    if (w <= 0 || h <= 0) return;
    px = malloc((size_t)w * (size_t)h * 4);
    if (!px) return;
    if (dry) water_surface_picture(px, w, h, ox, oz, mpp);
    else water_picture(px, w, h, ox, oz, mpp, g_test_wmap[0]);
    /* the racing line over it, waypoint to waypoint */
    for (i = 0; i < g_wp_count; i++) {
        const Wp *a = &g_wp[i], *b;
        int k, steps;
        if (a->next < 0 || a->next >= g_wp_count) continue;
        b = &g_wp[a->next];
        steps = (int)(sqrtf((b->x - a->x) * (b->x - a->x) + (b->z - a->z) * (b->z - a->z)) / (0.5f * mpp)) + 1;
        if (steps > 4000) continue;
        for (k = 0; k <= steps; k++) {
            float t = (float)k / (float)steps, x = a->x + (b->x - a->x) * t, z = a->z + (b->z - a->z) * t;
            int u = (int)((x - ox) / mpp), v = (int)((z - oz) / mpp);
            uint8_t *o;
            if (u < 0 || v < 0 || u >= w || v >= h) continue;
            o = px + ((size_t)v * (size_t)w + (size_t)u) * 4;
            if (dry) {
                /* the AIW's dry line, dotted and red, over the surface (the cells under it seen between the dots) */
                if ((k / 3) % 4 != 0) continue;
                o[0] = 230;
                o[1] = a->branch ? 160 : 40;
                o[2] = 40;
                continue;
            }
            o[0] = 255;
            o[1] = 255;
            o[2] = a->branch ? 40 : 255;
        }
    }
    if (dry) snprintf(path, sizeof(path), "%s/drymap_%s_%s.tga", plat_port_dir(), name, tag ? tag : "0");
    else snprintf(path, sizeof(path), "%s/watermap_%s.tga", plat_port_dir(), name);
    memset(hdr, 0, sizeof(hdr));
    hdr[2] = 2;
    hdr[12] = (uint8_t)(w & 255);
    hdr[13] = (uint8_t)(w >> 8);
    hdr[14] = (uint8_t)(h & 255);
    hdr[15] = (uint8_t)(h >> 8);
    hdr[16] = 32;
    hdr[17] = 8 | 32;
    for (i = 0; i < w * h; i++) {
        uint8_t t = px[i * 4];
        px[i * 4] = px[i * 4 + 2];
        px[i * 4 + 2] = t;
    }
    fd = plat_open(path, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
    if (fd >= 0) {
        int ok = plat_write(fd, hdr, sizeof(hdr)) == (int)sizeof(hdr) && plat_write(fd, px, (size_t)w * (size_t)h * 4) == w * h * 4;
        char line[PATH_CAP + 128];
        plat_close(fd);
        snprintf(line, sizeof(line), "%s: %s %d x %d, %.2f m a pixel, from (%.1f, %.1f), the rain %.2f%s", dry ? "drymap" : "watermap", path, w, h,
                 (double)mpp, (double)ox, (double)oz, (double)g_test_wmap[0], ok ? "" : " (not written)");
        glview_log(line);
    }
    free(px);
}

static void water_load(const char *scn, const MeshReq *reqs, int count, GmtMesh *mesh) {
    float cell = port_value(PORT_STANDING_WATER), cell0, minx = 1e30f, maxx = -1e30f, minz = 1e30f, maxz = -1e30f, x0, z0, tile_m;
    uint64_t t0 = prof_now(), key, t_sample = 0, t_roof = 0;
    int shelter = port_on(PORT_RAIN_SHELTER), roof_meshes = 0;
    /* ~Dry Line keeps the cells' distances to the wet line, ~Sun Drying the blocks' horizons */
    int dry = port_on(PORT_DRY_LINE), sun = dry && port_on(PORT_SUN_DRYING);
    unsigned roof_tris = 0, shade_tris = 0;
    uint64_t t_shade = 0;
    char path[PATH_CAP], line[768];
    WaterStats st;
    WaterRaster r;
    WaterQuad q;
    int i, k, nt = 0, cached = 0, ok = 0, quads = 0, wp_quads = 0, rebuild = settings_value("Always Rebuild HAT", 0.0f) != 0.0f;
    water_free();
    water_gpu_free();
    {
        /* the scene's name for the test words' pictures */
        const char *base = scn, *q;
        size_t n = 0;
        for (q = scn; *q; q++) {
            if (*q == '/' || *q == '\\') base = q + 1;
        }
        for (q = base; *q && *q != '.' && n + 1 < sizeof(g_water_scn); q++) g_water_scn[n++] = *q;
        g_water_scn[n] = 0;
    }
    if (!(cell > 0.0f)) return;
    if (cell < 0.25f) cell = 0.25f;
    if (cell > 4.0f) cell = 4.0f;
    cell0 = cell;
    g_water_ground = 0;
    if (g_hat.count <= 0) {
        glview_log("water: no map (no ground)");
        return;
    }
    memset(&st, 0, sizeof(st));
    memset(&r, 0, sizeof(r));
    water_test_stats(g_test_wmap[0] >= 0.0f);
    /* the paved ground when the AIW's path gives no corridor over it */
    g_water_ground = !water_path_on_ground();
    key = water_key(cell);
    key = key_bytes(key, &g_water_ground, sizeof(g_water_ground));
    key = key_bytes(key, &shelter, sizeof(shelter));
    if (dry) {
        uint32_t v[3] = {WATER_SURF_VERSION, (uint32_t)dry, (uint32_t)sun};
        key = key_bytes(key, v, sizeof(v));
    }
    ground_cache_path(scn, path, sizeof(path), "wtr");
    if (!rebuild) {
        int fd = plat_open(path, PLAT_O_READ);
        if (fd >= 0) {
            uint64_t head[2] = {0, 0};
            cached = ok = plat_read(fd, head, sizeof(head)) == (int)sizeof(head) && head[0] == 0x3152544157ull && head[1] == key &&
                          water_read(ground_io_read, &fd, &st);
            plat_close(fd);
        }
    }
    if (!ok) {
        /* the box of every quad, in whole tiles */
        g_water_links = 0;
        for (i = 0; i < g_wp_count; i++) {
            if (water_next(i) != g_wp[i].next) g_water_links++;
            if (water_quad(i, &q)) wp_quads++;
        }
        for (i = 0; i < water_pieces(); i++) {
            if (!water_piece(i, &q)) continue;
            quads++;
            for (k = 0; k < 4; k++) {
                if (q.x[k] < minx) minx = q.x[k];
                if (q.x[k] > maxx) maxx = q.x[k];
                if (q.z[k] < minz) minz = q.z[k];
                if (q.z[k] > maxz) maxz = q.z[k];
            }
        }
        tile_m = cell * (float)WATER_TILE;
        if (quads > 0) {
            x0 = (floorf(minx / tile_m) - 1.0f) * tile_m;
            z0 = (floorf(minz / tile_m) - 1.0f) * tile_m;
            r.tw = (int)ceilf((maxx - x0) / tile_m) + 1;
            r.th = (int)ceilf((maxz - z0) / tile_m) + 1;
        } else {
            x0 = z0 = 0;
        }
        if (quads > 0 && r.tw > 0 && r.th > 0 && (int64_t)r.tw * r.th < (1 << 26)) {
            int32_t *tile_of = malloc(sizeof(int32_t) * (size_t)r.tw * (size_t)r.th);
            float *y = 0;
            uint8_t *flag = 0;
            r.mark = calloc((size_t)r.tw * (size_t)r.th, 1);
            while (tile_of && r.mark) {
                for (i = 0; i < water_pieces(); i++) {
                    if (water_piece(i, &q)) water_raster(&q, x0, z0, cell, water_mark, &r);
                }
                for (i = 0; i < r.tw * r.th; i++) tile_of[i] = r.mark[i] ? nt++ : -1;
                if (!g_water_ground || (int64_t)nt * WATER_TILE_CELLS <= WATER_CELLS_MAX || cell * 1.25f > 4.0f) break;
                /* the paved ground too large for the map at this cell: cells 1.25 times as wide */
                cell *= 1.25f;
                tile_m = cell * (float)WATER_TILE;
                x0 = (floorf(minx / tile_m) - 1.0f) * tile_m;
                z0 = (floorf(minz / tile_m) - 1.0f) * tile_m;
                r.tw = (int)ceilf((maxx - x0) / tile_m) + 1;
                r.th = (int)ceilf((maxz - z0) / tile_m) + 1;
                nt = 0;
                free(tile_of);
                free(r.mark);
                tile_of = malloc(sizeof(int32_t) * (size_t)r.tw * (size_t)r.th);
                r.mark = calloc((size_t)r.tw * (size_t)r.th, 1);
            }
            if (tile_of && r.mark) {
                r.tile_of = tile_of;
                r.hint = malloc(sizeof(float) * (size_t)nt * WATER_TILE_CELLS);
                r.best = malloc(sizeof(float) * (size_t)nt * WATER_TILE_CELLS);
                if (g_water_ground) r.lo = malloc(sizeof(float) * (size_t)nt * WATER_TILE_CELLS);
                if (dry) r.dist = malloc(sizeof(float) * (size_t)nt * WATER_TILE_CELLS);
                y = malloc(sizeof(float) * (size_t)nt * WATER_TILE_CELLS);
                flag = calloc((size_t)nt * WATER_TILE_CELLS, 1);
            }
            if (nt > 0 && r.hint && r.best && y && flag && (!dry || r.dist)) {
                WaterBuildIn in;
                uint64_t ts = prof_now();
                uint8_t *latc = 0, *hz = 0;
                WaterShade shade;
                memset(&shade, 0, sizeof(shade));
                for (i = 0; i < nt * WATER_TILE_CELLS; i++) {
                    r.best[i] = 1e30f;
                    y[i] = 0;
                    if (r.dist) r.dist[i] = 1e30f;
                }
                for (i = 0; i < water_pieces(); i++) {
                    if (water_piece(i, &q)) water_raster(&q, x0, z0, cell, water_hint, &r);
                }
                /* each cell's ground (the AI wheels' query: nearest the corridor's height, none higher than 3 m above) */
                for (i = 0; i < r.tw * r.th; i++) {
                    int t = tile_of[i], tri = 0;
                    if (t < 0) continue;
                    for (k = 0; k < WATER_TILE_CELLS; k++) {
                        int c = t * WATER_TILE_CELLS + k;
                        float px = x0 + ((float)((i % r.tw) * WATER_TILE + k % WATER_TILE) + 0.5f) * cell;
                        float pz = z0 + ((float)((i / r.tw) * WATER_TILE + k / WATER_TILE) + 0.5f) * cell, gy, nrm[3];
                        const TrackTerrain *ter = 0;
                        if (r.best[c] > 1e29f) continue;
                        /* the paved ground's layers (a road under a deck, an underpass): two surfaces the map cannot hold
                           both of, the cell left out (its water leaves the map there, as at its edge) */
                        if (r.lo && r.hint[c] - r.lo[c] > WATER_ROOF_CLEAR) continue;
                        if (!track_ground_mt(px, r.hint[c], pz, WATER_QUERY_UP, &tri, &gy, nrm, &ter)) continue;
                        y[c] = gy;
                        flag[c] = (uint8_t)(WATER_IN | (water_paved(ter) ? WATER_PAVED : 0));
                    }
                }
                t_sample = prof_now() - ts;
                in.roof = 0;
                in.lat = 0;
                in.horizon = 0;
                if (dry) {
                    /* ~Dry Line: each cell's distance to the AIW's wet line in 1/16 m (the lateral table's d) */
                    latc = malloc((size_t)nt * WATER_TILE_CELLS);
                    if (latc) {
                        for (i = 0; i < nt * WATER_TILE_CELLS; i++) {
                            float dd = r.dist[i];
                            int qd = dd < 1e29f ? (int)(dd * 16.0f + 0.5f) : WATER_LAT_NONE;
                            latc[i] = (uint8_t)(qd >= WATER_LAT_NONE ? WATER_LAT_NONE - 1 : qd);
                            if (!(dd < 1e29f)) latc[i] = WATER_LAT_NONE;
                        }
                        in.lat = latc;
                    }
                }
                if (sun && latc) {
                    /* ~Sun Drying: the scenery's top over the map's box and WATER_SHADE_REACH about it, at the blocks' size */
                    float res = 2.0f * cell, ex = (float)(r.tw * WATER_TILE) * cell + 2.0f * WATER_SHADE_REACH,
                          ez = (float)(r.th * WATER_TILE) * cell + 2.0f * WATER_SHADE_REACH;
                    while ((double)(ex / res) * (double)(ez / res) > (double)WATER_SHADE_TEXELS) res *= 1.25f;
                    shade.res = res;
                    shade.inv = 1.0f / res;
                    shade.x0 = x0 - WATER_SHADE_REACH;
                    shade.z0 = z0 - WATER_SHADE_REACH;
                    shade.w = (int)ceilf(ex / res);
                    shade.h = (int)ceilf(ez / res);
                    shade.top = malloc(sizeof(float) * (size_t)shade.w * (size_t)shade.h);
                    hz = malloc((size_t)nt * WATER_BLOCKS * WATER_SUN_DIRS);
                    if (shade.top && hz) {
                        for (i = 0; i < shade.w * shade.h; i++) shade.top[i] = -1e30f;
                    } else {
                        free(shade.top);
                        free(hz);
                        shade.top = 0;
                        hz = 0;
                    }
                }
                if (shelter || shade.top) {
                    /* ~Rain Shelter: the roofs from the scene's drawn meshes */
                    WaterRoofs wr;
                    float *roof = malloc(sizeof(float) * (size_t)nt * WATER_TILE_CELLS), *lo = malloc(sizeof(float) * (size_t)nt);
                    uint64_t tr = prof_now();
                    if (roof && lo) {
                        for (i = 0; i < nt * WATER_TILE_CELLS; i++) roof[i] = 1e30f;
                        for (i = 0; i < nt; i++) {
                            lo[i] = 1e30f;
                            for (k = 0; k < WATER_TILE_CELLS; k++) {
                                int c = i * WATER_TILE_CELLS + k;
                                if ((flag[c] & WATER_IN) && y[c] < lo[i]) lo[i] = y[c];
                            }
                        }
                        memset(&wr, 0, sizeof(wr));
                        wr.x0 = x0;
                        wr.z0 = z0;
                        wr.cell = cell;
                        wr.tw = r.tw;
                        wr.th = r.th;
                        wr.tile_of = tile_of;
                        wr.y = y;
                        wr.tile_lo = lo;
                        wr.flag = flag;
                        wr.roof = shelter ? roof : 0;
                        wr.shade = shade.top ? &shade : 0;
                        roof_tris = water_roof_gather(&wr, reqs, count, mesh, &roof_meshes);
                        in.roof = shelter ? roof : 0;
                    }
                    free(lo);
                    t_roof = prof_now() - tr;
                    if (!shelter) {
                        free(roof);
                        roof = 0;
                    }
                    /* (kept until the build is done) */
                    g_water_roof_tmp = roof;
                }
                if (shade.top && hz) {
                    uint64_t th0 = prof_now();
                    shade_tris = shade.tris;
                    water_horizon_build(&shade, x0, z0, cell, r.tw, r.th, tile_of, y, flag, hz);
                    in.horizon = hz;
                    t_shade = prof_now() - th0;
                }
                free(shade.top);
                in.x0 = x0;
                in.z0 = z0;
                in.cell = cell;
                in.tw = r.tw;
                in.th = r.th;
                in.tile_of = tile_of;
                in.ntiles = nt;
                in.y = y;
                in.flag = flag;
                /* the map of the ground's ponds (WATER_CELLS_MAX's note) */
                in.pond_max = g_water_ground ? WATER_GROUND_POND_MM * 0.001f : 0.0f;
                in.ponds_off = g_water_ground && cell > cell0 * 1.01f;
                ok = water_build(&in, &st);
                free(latc);
                free(hz);
            }
            free(tile_of);
            free(r.mark);
            free(r.hint);
            free(r.best);
            free(r.lo);
            free(r.dist);
            free(y);
            free(flag);
            free(g_water_roof_tmp);
            g_water_roof_tmp = 0;
        }
        if (ok) {
            char tmp[PATH_CAP], dir[PATH_CAP];
            uint64_t head[2] = {0x3152544157ull, key};
            int fd;
            snprintf(dir, sizeof(dir), "%s/ground", plat_cache_dir());
            plat_mkdir(plat_cache_dir());
            plat_mkdir(dir);
            ground_cache_path(scn, tmp, sizeof(tmp), "wtmp");
            fd = plat_open(tmp, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
            if (fd >= 0) {
                int w = plat_write(fd, head, sizeof(head)) == (int)sizeof(head) && water_write(water_io_write, &fd);
                plat_close(fd);
                if (w) {
                    plat_remove(path);
                    w = plat_rename(tmp, path) == 0;
                }
                if (!w) plat_remove(tmp);
            }
        }
    }
    water_line(line, sizeof(line));
    {
        size_t n = strlen(line);
        snprintf(line + n, sizeof(line) - n, "; %s%.1f ms (the ground's queries %.1f ms; the roofs %.1f ms, %d meshes read again, %u triangles over the map)%s",
                 cached ? "from the cache, " : "built, ", (double)(prof_now() - t0) / 1000.0, (double)t_sample / 1000.0, (double)t_roof / 1000.0,
                 roof_meshes, roof_tris, ok ? "" : " (no map: no memory or no corridor)");
        n = strlen(line);
        if (!cached)
            snprintf(line + n, sizeof(line) - n,
                     "; the corridor: %s, %d of the AIW's %d points' quads (%d path points linked to themselves joined to the file's next), %d pieces with the stalls and garages, %d tiles",
                     g_water_ground ? "the ground's paved triangles (no quad of the AIW's path over the ground)" : "the AIW's path", wp_quads, g_wp_count,
                     g_water_links, quads, nt);
    }
    glview_log(line);
    if (ok && dry) {
        snprintf(line, sizeof(line), "water: ~Dry Line's surface %s, ~Sun Drying's horizons %s (%u triangles of the scenery, %.1f ms)",
                 water_surface_present() ? "kept" : "none", water_surface_sun() ? "kept" : "none", shade_tris, (double)t_shade / 1000.0);
        glview_log(line);
    }
    if (ok && g_test_wmap[0] >= 0.0f) {
        water_picture_write(scn);
        water_ponds_log(glview_log, 12);
    }
}

/* The map's textures for ~Puddles (the programs of the PC's backend read them): a table of the tiles (a texel a tile:
   R and G the low bytes of its slot's column and row in the atlas, B their high nibbles, A 255 when the tile exists) and
   the atlas of the tiles' slots (water_tile_texels), sent again for the tiles whose water changed. */
static struct {
    unsigned table, atlas;
    int w, h, cols, made, failed;
    unsigned serial;
    uint8_t *rgba, *slot;
    /* ~Dry Line: the surface's atlas (water_surface_texels), the same slots */
    unsigned surf;
    unsigned surf_serial;
    uint8_t *srgba;
} g_wgpu;

static void water_gpu_free(void) {
    if (g_wgpu.table) gfx_tex_free(g_wgpu.table);
    if (g_wgpu.atlas) gfx_tex_free(g_wgpu.atlas);
    if (g_wgpu.surf) gfx_tex_free(g_wgpu.surf);
    free(g_wgpu.rgba);
    free(g_wgpu.slot);
    free(g_wgpu.srgba);
    memset(&g_wgpu, 0, sizeof(g_wgpu));
}

static void water_gpu_params(GfxSunShadow *s) {
    float x0, z0, cell;
    int tw, th, nt, t, first = 0, dirty = 0;
    if (!water_present() || g_wgpu.failed) return;
    water_grid(&x0, &z0, &cell, &tw, &th, &nt);
    if (nt <= 0) return;
    if (!g_wgpu.made) {
        uint8_t *table = calloc((size_t)tw * (size_t)th, 4);
        int i;
        g_wgpu.cols = nt < 128 ? nt : 128;
        g_wgpu.w = g_wgpu.cols * WATER_SLOT;
        g_wgpu.h = ((nt + g_wgpu.cols - 1) / g_wgpu.cols) * WATER_SLOT;
        g_wgpu.rgba = calloc((size_t)g_wgpu.w * (size_t)g_wgpu.h, 4);
        g_wgpu.slot = malloc((size_t)WATER_SLOT * WATER_SLOT * 4);
        if (!table || !g_wgpu.rgba || !g_wgpu.slot || g_wgpu.w > 16384 || g_wgpu.h > 16384 || tw > 16384 || th > 16384) {
            free(table);
            g_wgpu.failed = 1;
            glview_log("water: no textures for the puddles (memory or size)");
            return;
        }
        for (i = 0; i < tw * th; i++) {
            int u = water_tile_at(i % tw, i / tw);
            uint8_t *o = table + (size_t)i * 4;
            if (u < 0) continue;
            o[0] = (uint8_t)((u % g_wgpu.cols) & 255);
            o[1] = (uint8_t)((u / g_wgpu.cols) & 255);
            o[2] = (uint8_t)((((u % g_wgpu.cols) >> 8) & 15) | ((((u / g_wgpu.cols) >> 8) & 15) << 4));
            o[3] = 255;
        }
        g_wgpu.table = gfx_tex_face(table, tw, th).tex;
        free(table);
        g_wgpu.atlas = gfx_tex_face(g_wgpu.rgba, g_wgpu.w, g_wgpu.h).tex;
        if (!g_wgpu.table || !g_wgpu.atlas) {
            g_wgpu.failed = 1;
            glview_log("water: no textures for the puddles on this machine");
            return;
        }
        g_wgpu.made = 1;
        first = 1;
        g_wgpu.serial = water_serial() - 1u;
        {
            char line[200];
            snprintf(line, sizeof(line), "water: the puddles' textures made: the table %d x %d, the atlas %d x %d (%u KiB)", tw, th, g_wgpu.w, g_wgpu.h,
                     (unsigned)(((size_t)tw * (size_t)th + (size_t)g_wgpu.w * (size_t)g_wgpu.h) * 4u / 1024u));
            glview_log(line);
        }
    }
    if (water_serial() != g_wgpu.serial) {
        int j;
        uint64_t tt = prof_now();
        g_wgpu.serial = water_serial();
        for (t = 0; t < nt; t++) {
            int sx = (t % g_wgpu.cols) * WATER_SLOT, sy = (t / g_wgpu.cols) * WATER_SLOT;
            if (!water_tile_texels(t, g_wgpu.slot, first)) continue;
            for (j = 0; j < WATER_SLOT; j++)
                memcpy(g_wgpu.rgba + (((size_t)(sy + j) * (size_t)g_wgpu.w) + (size_t)sx) * 4, g_wgpu.slot + (size_t)j * WATER_SLOT * 4,
                       (size_t)WATER_SLOT * 4);
            /* a few tiles: their slots alone; many: the whole atlas at once below */
            if (++dirty <= 64) gfx_tex_write_rect(g_wgpu.atlas, g_wgpu.w, g_wgpu.h, g_wgpu.rgba, sx, sy, sx + WATER_SLOT, sy + WATER_SLOT);
        }
        if (dirty > 64) gfx_tex_write_rect(g_wgpu.atlas, g_wgpu.w, g_wgpu.h, g_wgpu.rgba, 0, 0, g_wgpu.w, g_wgpu.h);
        water_cost_add(WATER_COST_TEXELS, prof_now() - tt, (unsigned)dirty);
    }
    if (water_surface_present() && port_on(PORT_WET_TRACK_LOOK)) {
        /* ~Dry Line: the surface's atlas, made at its first use, then its tiles whose wetness or sun changed */
        int sfirst = 0;
        if (!g_wgpu.surf && !g_wgpu.srgba) {
            g_wgpu.srgba = calloc((size_t)g_wgpu.w * (size_t)g_wgpu.h, 4);
            if (g_wgpu.srgba) g_wgpu.surf = gfx_tex_face(g_wgpu.srgba, g_wgpu.w, g_wgpu.h).tex;
            sfirst = 1;
            g_wgpu.surf_serial = water_surface_serial() - 1u;
        }
        if (g_wgpu.surf && water_surface_serial() != g_wgpu.surf_serial) {
            int j, sd = 0;
            uint64_t tt = prof_now();
            g_wgpu.surf_serial = water_surface_serial();
            for (t = 0; t < nt; t++) {
                int sx = (t % g_wgpu.cols) * WATER_SLOT, sy = (t / g_wgpu.cols) * WATER_SLOT;
                if (!water_surface_texels(t, g_wgpu.slot, sfirst)) continue;
                for (j = 0; j < WATER_SLOT; j++)
                    memcpy(g_wgpu.srgba + (((size_t)(sy + j) * (size_t)g_wgpu.w) + (size_t)sx) * 4, g_wgpu.slot + (size_t)j * WATER_SLOT * 4,
                           (size_t)WATER_SLOT * 4);
                if (++sd <= 64) gfx_tex_write_rect(g_wgpu.surf, g_wgpu.w, g_wgpu.h, g_wgpu.srgba, sx, sy, sx + WATER_SLOT, sy + WATER_SLOT);
            }
            if (sd > 64) gfx_tex_write_rect(g_wgpu.surf, g_wgpu.w, g_wgpu.h, g_wgpu.srgba, 0, 0, g_wgpu.w, g_wgpu.h);
            water_cost_add(WATER_COST_STEXELS, prof_now() - tt, (unsigned)sd);
        }
        if (g_wgpu.surf) {
            s->dry[0] = 1.0f;
            s->dry[1] = weather_wet_off();
            s->dry_tex = g_wgpu.surf;
        }
    }
    s->wmap[0] = x0;
    s->wmap[1] = z0;
    s->wmap[2] = 1.0f / cell;
    s->wmap[3] = (float)g_wgpu.cols;
    s->wmap2[0] = (float)g_wgpu.w;
    s->wmap2[1] = (float)g_wgpu.h;
    s->wmap2[2] = (float)tw;
    s->wmap2[3] = (float)th;
    s->water_tex[0] = g_wgpu.table;
    s->water_tex[1] = g_wgpu.atlas;
}

/* The fixed blot of a shadow (the 5th value of its key): the file, clamped, read once. 0 without one. */
static unsigned blot_texture(const char *name) {
    char file[112];
    unsigned tex = 0;
    int step, i;
    if (!name || !name[0]) return 0;
    for (i = 0; i < g_blot_n; i++) {
        if (strcasecmp(g_blot_name[i], name) == 0) return g_blot_tex[i];
    }
    for (step = 0; !tex && base_file(name, -1, step, file, sizeof(file)); step++) {
        uint8_t *data = 0;
        size_t size = 0;
        if (pull(file, &data, &size)) {
            tex = glview_upload_encoded_skip(file, data, size, 0, 0, 0).tex;
            free(data);
        }
    }
    if (g_blot_n < 64) {
        str_copy(g_blot_name[g_blot_n], sizeof(g_blot_name[0]), name);
        g_blot_tex[g_blot_n++] = tex;
    }
    return tex;
}

/* A mesh's shadow (spec_ombres 3.1): its triangles kept apart (positions, base uv), its sphere (the box's centre, half
   its diagonal, as the cars' meshes), handed to shadows.c. off: a free object's centre of gravity, taken off the
   positions as for its drawing. */
static void caster_add(const GmtMesh *mesh, const MeshReq *req, const int *mat_ids, int dyn, const float *off) {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, c[3], r;
    ShadowSpec spec = req->shadow;
    TrackCaster *tc;
    int i, v, k, first = g_cdraw_n;
    if (g_tcast_n >= g_tcast_cap) {
        int cap = g_tcast_cap ? g_tcast_cap * 2 : 128;
        TrackCaster *grown = realloc(g_tcast, sizeof(TrackCaster) * (size_t)cap);
        if (!grown) return;
        g_tcast = grown;
        g_tcast_cap = cap;
    }
    for (i = 0; i < mesh->prim_count; i++) {
        const GmtPrim *prim = &mesh->prims[i];
        CastDraw *d;
        float *buf;
        if (!prim->verts || !prim->indices || prim->vcount <= 0 || prim->icount < 3) continue;
        if (g_cdraw_n >= g_cdraw_cap) {
            int cap = g_cdraw_cap ? g_cdraw_cap * 2 : 256;
            CastDraw *grown = realloc(g_cdraw, sizeof(CastDraw) * (size_t)cap);
            if (!grown) break;
            g_cdraw = grown;
            g_cdraw_cap = cap;
        }
        buf = malloc(sizeof(float) * 5u * (size_t)prim->vcount);
        if (!buf) break;
        for (v = 0; v < prim->vcount; v++) {
            const float *s = prim->verts + (size_t)v * 8;
            for (k = 0; k < 3; k++) {
                float x = s[k] - (off ? off[k] : 0.0f);
                buf[(size_t)v * 5 + (size_t)k] = x;
                if (x < lo[k]) lo[k] = x;
                if (x > hi[k]) hi[k] = x;
            }
            buf[(size_t)v * 5 + 3] = s[6];
            buf[(size_t)v * 5 + 4] = s[7];
        }
        d = &g_cdraw[g_cdraw_n];
        memset(d, 0, sizeof(*d));
        d->vbo = gfx_buf_new();
        d->ibo = gfx_buf_new();
        if (!gfx_buf_data(d->vbo, GFX_VERTICES, sizeof(float) * 5u * (size_t)prim->vcount, buf, 0, "shadow caster") ||
            !gfx_buf_data(d->ibo, GFX_INDICES, sizeof(uint16_t) * (size_t)prim->icount, prim->indices, 0, "shadow caster")) {
            gfx_buf_free(&d->vbo);
            gfx_buf_free(&d->ibo);
            free(buf);
            continue;
        }
        free(buf);
        d->icount = prim->icount;
        d->mat = prim->material >= 0 && prim->material < mesh->material_count ? mat_ids[prim->material] : -1;
        g_cdraw_n++;
    }
    if (g_cdraw_n == first) return;
    for (k = 0; k < 3; k++) c[k] = 0.5f * (lo[k] + hi[k]);
    r = 0.5f * sqrtf((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) + (hi[2] - lo[2]) * (hi[2] - lo[2]));
    tc = &g_tcast[g_tcast_n];
    memset(tc, 0, sizeof(*tc));
    tc->first = first;
    tc->count = g_cdraw_n - first;
    tc->dyn = dyn;
    tc->moving = req->moveable;
    tc->texture = spec.texture;
    tc->vis = req->vis;
    memcpy(tc->c, c, sizeof(c));
    /* The projector's LODOut is its mesh's: the line's, else the file's. */
    spec.lod_out = req->lod_out > 0.0f ? req->lod_out : mesh->lod_out;
    spec.blot = blot_texture(req->blot);
    if (shadows_add_track(g_tcast_n, tc->moving, &spec, c, r) >= 0) {
        g_tcast_n++;
    } else {
        for (i = first; i < g_cdraw_n; i++) {
            gfx_buf_free(&g_cdraw[i].vbo);
            gfx_buf_free(&g_cdraw[i].ibo);
        }
        g_cdraw_n = first;
    }
}

/* A mesh of the scene. A moveable instance's never enters the fixed collision (spec_circuits 4.1): a free object's mesh
   goes to objects.c, recentred on its centre of gravity, and is drawn at the object's pose; a ROTATE instance's is drawn
   turning about its GMT's origin; any other moveable mesh is drawn where it is, with no collision. */
/* The set of omni lights of a mesh of the fixed scene (spec_eclairage 2): 1 + its index, 0 when no light can reach it. */
static int oset_for(const GmtMesh *mesh, const MeshReq *req, int lod, const float lod_c[3]) {
    short cand[512];
    float c[3] = {mesh->sphere[0], mesh->sphere[1], mesh->sphere[2]}, r = mesh->sphere[3];
    int n = omni_candidates(c, r, cand, 512), i, group = req->inst_meshes > 1 && req->inst >= 0 && req->inst < g_group_n ? req->inst : -1;
    OSet *o;
    if (n <= 0) return 0;
    if (n > 512) n = 512;
    if (group < 0 && n <= OMNI_LIST) {
        /* Six or fewer: the same candidates, the same list whatever the centre. */
        for (i = 0; i < g_oset_n; i++) {
            const OSet *x = &g_oset[i];
            if (x->group < 0 && x->n == n && memcmp(g_oset_cand + x->cand, cand, (size_t)n * sizeof(short)) == 0) return i + 1;
        }
    }
    if (g_oset_n >= g_oset_cap) {
        int cap = g_oset_cap ? g_oset_cap * 2 : 256;
        OSet *grown = realloc(g_oset, (size_t)cap * sizeof(OSet));
        if (!grown) return 0;
        g_oset = grown;
        g_oset_cap = cap;
    }
    if (g_oset_cand_n + n > g_oset_cand_cap) {
        int cap = (g_oset_cand_cap ? g_oset_cand_cap * 2 : 4096) + n;
        short *grown = realloc(g_oset_cand, (size_t)cap * sizeof(short));
        if (!grown) return 0;
        g_oset_cand = grown;
        g_oset_cand_cap = cap;
    }
    o = &g_oset[g_oset_n];
    memset(o, 0, sizeof(*o));
    o->cand = g_oset_cand_n;
    o->n = n;
    memcpy(g_oset_cand + g_oset_cand_n, cand, (size_t)n * sizeof(short));
    g_oset_cand_n += n;
    memcpy(o->c, c, sizeof(c));
    o->r = r;
    o->group = group;
    o->next = -1;
    o->vis = req->vis;
    o->lod_in2 = 0.0f;
    o->lod_out2 = 1e30f;
    if (lod) {
        memcpy(o->lod_c, lod_c, sizeof(o->lod_c));
        o->lod_in2 = req->lod_in > 0.0f ? req->lod_in * req->lod_in : 0.0f;
        o->lod_out2 = req->lod_out > 0.0f ? req->lod_out * req->lod_out : 1e30f;
    } else {
        memcpy(o->lod_c, c, sizeof(o->lod_c));
    }
    if (group >= 0) {
        /* The group's meshes in the instance's order (the order they are read). */
        int *at = &g_group_first[group];
        while (*at >= 0) at = &g_oset[*at].next;
        *at = g_oset_n;
    }
    return ++g_oset_n;
}

/* A set's list for the lights on now, made again when one went on or off. */
static const OmniList *oset_list(int s) {
    OSet *o = &g_oset[s];
    if (o->epoch != omni_epoch()) {
        omni_list_from(g_oset_cand + o->cand, o->n, o->c, &o->list);
        o->epoch = omni_epoch();
        g_omni_made++;
    }
    return &o->list;
}

/* The list a lot of set s is drawn with in the view being drawn (spec_eclairage 2.2): its own, or for a group the list
   of the group's last mesh in view (its VisGroups, its LOD, its sphere in the view volume), its own when none is. */
static int g_live_on;
static float g_live_eye[3];
struct Frustum;
static int sphere_in(const struct Frustum *fr, const float c[3], float radius);
static const struct Frustum *live_frustum(void);
static const OmniList *oset_lights(int s) {
    const OSet *o = &g_oset[s];
    int g = o->group;
    if (g < 0) return oset_list(s);
    if (g_group_view[g] != g_omni_view) {
        int m, pick = -1;
        for (m = g_group_first[g]; m >= 0; m = g_oset[m].next) {
            const OSet *x = &g_oset[m];
            float dx = x->lod_c[0] - g_live_eye[0], dy = x->lod_c[1] - g_live_eye[1], dz = x->lod_c[2] - g_live_eye[2];
            float d2 = (dx * dx + dy * dy + dz * dz) * track_lod_bias();
            if (x->vis & ~g_run_mask) continue;
            if (d2 <= x->lod_in2 || d2 > x->lod_out2) continue;
            if (g_live_on && !sphere_in(live_frustum(), x->c, x->r)) continue;
            pick = m;
        }
        g_group_pick[g] = pick;
        g_group_view[g] = g_omni_view;
    }
    return oset_list(g_group_pick[g] >= 0 ? g_group_pick[g] : s);
}

static void oset_free(void) {
    free(g_oset);
    free(g_oset_cand);
    free(g_group_first);
    free(g_group_pick);
    free(g_group_view);
    free(g_dyn_list);
    g_oset = 0;
    g_oset_cand = 0;
    g_group_first = g_group_pick = 0;
    g_group_view = 0;
    g_dyn_list = 0;
    g_oset_n = g_oset_cap = g_oset_cand_n = g_oset_cand_cap = g_group_n = 0;
}

static void sinst_place(int inst, int req_index, const float origin[3]);
static void sinst_object(int inst, int id, const float cg[3]);

/* A mesh's sphere as the game tests it: the file's (radius at byte 8, centre at 0xCC, moved with the mesh's pose), else
   its box's centre and farthest vertex. */
static void mesh_sphere(const GmtMesh *mesh, float out[4]) {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, r2 = 0.0f;
    int i, v, k;
    if (mesh->sphere[3] > 0.0f) {
        memcpy(out, mesh->sphere, 4 * sizeof(float));
        return;
    }
    for (i = 0; i < mesh->prim_count; i++) {
        for (v = 0; v < mesh->prims[i].vcount; v++) {
            for (k = 0; k < 3; k++) {
                float x = mesh->prims[i].verts[(size_t)v * 8 + k];
                if (x < lo[k]) lo[k] = x;
                if (x > hi[k]) hi[k] = x;
            }
        }
    }
    if (lo[0] > hi[0]) {
        memset(out, 0, 4 * sizeof(float));
        return;
    }
    for (k = 0; k < 3; k++) out[k] = 0.5f * (lo[k] + hi[k]);
    for (i = 0; i < mesh->prim_count; i++) {
        for (v = 0; v < mesh->prims[i].vcount; v++) {
            float d2 = 0.0f;
            for (k = 0; k < 3; k++) {
                float x = mesh->prims[i].verts[(size_t)v * 8 + k] - out[k];
                d2 += x * x;
            }
            if (d2 > r2) r2 = d2;
        }
    }
    /* A hair more: the farthest vertex stays inside. */
    out[3] = sqrtf(r2) + 1e-3f;
}

static void adopt(GmtMesh *mesh, const MeshReq *req, int req_index) {
    int *mat_ids;
    int flags = req->flags;
    /* A mesh loaded as a shadow's alone (a ShadowObject without collision): its materials are not the scene's, but for
       the base map of a TEXTURE caster. */
    int shadow_only = req->cast == 2 && !(flags & (MESH_HAT | MESH_COLL)) && req->obj_type < 0;
    int lod = !(flags & MESH_SKY) && (req->lod_in > 0.0f || req->lod_out > 0.0f);
    int dyn = req->dyn;
    float lod_c[3] = {0, 0, 0}, cg[3], *off = 0, msph[4] = {0, 0, 0, 0};
    int i, recv_mesh = -1, oset = 0, glow = 0, path[SCG_PATHS], npath;
    /* The sky's entries (spec_ciel 3, 4): the instances J colours, the clouds, the domes, CLOUDY, and what is shown or
       hidden with a cloud: batches of their own (sky_resolve gave the roles). */
    int cloud = req->sky_own >= 0 || req->sky_under >= 0;
    {
        /* The instance's pose given by Pos / Orient replaces the GMT's own (spec_scene_reflets 2; installed: skies only). */
        float mv[12];
        if (req_move(req, mesh, mv)) mesh_move(mesh, mv);
    }
    sinst_place(req->inst, req_index, mesh->origin);
    if (((g_cur_trigger & TRIGGER_PITOUT) && !(g_exit_have & 1)) || (req->light == 2 && !(g_exit_have & 2))) {
        /* The pit exit's two objects of Autopit's hold under red (spec_stands 8.6): the XPITOUT instance and the exit's
           light, each at its instance's place (its first mesh's pivot). */
        int k2 = (g_cur_trigger & TRIGGER_PITOUT) && !(g_exit_have & 1) ? 0 : 1;
        memcpy(g_exit_obj[k2], mesh->origin, sizeof(g_exit_obj[k2]));
        g_exit_have |= 1 << k2;
    }
    /* A group's instance (spec_scene_reflets 6): its vertices make the group's bounds; a mesh read for that alone stops. */
    scg_points(mesh, req->inst);
    if (req->bounds_only) return;
    if ((req->special2 > 0 || req->light == 1) && g_sounder_count < SOUNDERS) {
        /* A sounding object (spec_son 7): its place is the centre of this mesh. The start lights' sounds come from the
           lights: the first mesh of the gantry gives the place. */
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        int v, k, type = req->special2 > 0 ? req->special2 : 100, have = 0;
        for (k = 0; k < g_sounder_count && type == 100; k++) have |= g_sounder[k].type == 100;
        for (i = 0; i < mesh->prim_count && !have; i++) {
            for (v = 0; v < mesh->prims[i].vcount; v++) {
                for (k = 0; k < 3; k++) {
                    float x = mesh->prims[i].verts[(size_t)v * 8 + k];
                    if (x < lo[k]) lo[k] = x;
                    if (x > hi[k]) hi[k] = x;
                }
            }
        }
        if (!have && lo[0] <= hi[0]) {
            g_sounder[g_sounder_count].type = type;
            for (k = 0; k < 3; k++) g_sounder[g_sounder_count].pos[k] = 0.5f * (lo[k] + hi[k]);
            g_sounder_count++;
        }
    }
    if (req->obj_type >= 0) {
        unsigned fails0 = mem_fail_count();
        int slot = g_dyn ? dyn_new() : -1;
        int id = slot >= 0 ? objects_add(req->name, req->obj_type, req->obj_number, mesh, req->mesh_coll, cg) : -1;
        if (id < 0) {
            /* For want of memory (a refusal was noted), or a table of the port is full. */
            if (slot >= 0) g_dyn_count--;
            if (mem_fail_count() != fails0 || slot < 0) g_cc.objects_lost++;
            else g_cc.limit = 1;
            return;
        }
        for (i = 0; i < mesh->prim_count; i++) g_cc.got += (unsigned)(mesh->prims[i].icount / 3);
        dyn = slot;
        g_dyn[dyn].obj = id;
        g_dyn[dyn].kind = DYN_OBJECT;
        sinst_object(req->inst, id, cg);
        g_dyn[dyn].radius = objects_radius(id);
        g_dyn[dyn].vis = req->vis;
        if (req->dyn >= 0 && g_dyn[req->dyn].rot) {
            /* A free object whose name holds ROTATE turns by its law too (spec_scene_reflets 4: SIGNROTATEX...). */
            const Dyn *r = &g_dyn[req->dyn];
            g_dyn[dyn].rot = 1;
            g_dyn[dyn].axis = r->axis;
            g_dyn[dyn].speed = r->speed;
            g_dyn[dyn].dur = r->dur;
            g_dyn[dyn].pause = r->pause;
            g_dyn[dyn].t0 = prof_now();
            memset(g_dyn[dyn].obj_last, 0, sizeof(g_dyn[dyn].obj_last));
        }
        off = cg;
        lod = 0;
    } else if (dyn >= 0) {
        Dyn *d = &g_dyn[dyn];
        int v, k;
        if (!d->pivot_set) {
            /* The instance's place and turn (its first mesh's: the GMT's own, or the given pose): the centre of a
               rotation, Billboard or Stamp, and the turn the drawing undoes before its own (spec_scene_reflets 3, 4). */
            memcpy(d->pivot, mesh->origin, sizeof(d->pivot));
            memcpy(d->base, mesh->basis, sizeof(d->base));
            rows_ypr(d->base, d->ang);
            d->t0 = prof_now();
            d->pivot_set = 1;
        }
        for (i = 0; i < mesh->prim_count; i++) {
            for (v = 0; v < mesh->prims[i].vcount; v++) {
                const float *x = mesh->prims[i].verts + (size_t)v * 8;
                float r2 = 0;
                for (k = 0; k < 3; k++) r2 += (x[k] - d->pivot[k]) * (x[k] - d->pivot[k]);
                if (r2 > d->radius * d->radius) d->radius = sqrtf(r2);
            }
        }
        if (lod && !d->lod) {
            /* Its meshes' LODIn / LODOut (Targa Florio's Billboards: 400 m), about the centre of its box. */
            float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
            for (i = 0; i < mesh->prim_count; i++) {
                for (v = 0; v < mesh->prims[i].vcount; v++) {
                    for (k = 0; k < 3; k++) {
                        float x = mesh->prims[i].verts[(size_t)v * 8 + k];
                        if (x < lo[k]) lo[k] = x;
                        if (x > hi[k]) hi[k] = x;
                    }
                }
            }
            d->lod = 1;
            for (k = 0; k < 3; k++) d->lod_c[k] = (lo[k] + hi[k]) * 0.5f;
            d->lod_in2 = req->lod_in > 0.0f ? req->lod_in * req->lod_in : 0.0f;
            d->lod_out2 = req->lod_out > 0.0f ? req->lod_out * req->lod_out : 1e30f;
        }
        lod = 0;
    }
    if (lod) {
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (i = 0; i < mesh->prim_count; i++) {
            const GmtPrim *prim = &mesh->prims[i];
            int v, k;
            for (v = 0; v < prim->vcount; v++) {
                for (k = 0; k < 3; k++) {
                    float x = prim->verts[(size_t)v * 8 + k];
                    if (x < lo[k]) lo[k] = x;
                    if (x > hi[k]) hi[k] = x;
                }
            }
        }
        for (i = 0; i < 3; i++) {
            lod_c[i] = (lo[i] + hi[i]) * 0.5f;
        }
    }
    /* The block of each material, for this call (an adoption can adopt another mesh: the sky's). */
    if (!mat_tables(mesh->material_count)) return;
    mat_ids = malloc((size_t)(mesh->material_count > 0 ? mesh->material_count : 1) * sizeof(int));
    if (!mat_ids) return;
    g_cur_mats = mesh->material_count;
    for (i = 0; i < mesh->material_count; i++) {
        mat_ids[i] = shadow_only && !req->shadow.texture && !g_cur_trigger ? -1 : mat_for(&mesh->materials[i]);
        /* Every material of the scene gets its block (spec_circuits 3.3); triangles keep their material's. */
        g_cur_ter[i] = terrain_for(mesh->materials[i].name);
    }
    if (req->cast) caster_add(mesh, req, mat_ids, dyn, off);
    sky_adopt(mesh, req, mat_ids);
    /* The scene's omni lights (spec_eclairage 2): a mesh that asks for them (GMT flag 0x4000000) and that some light can
       reach keeps its set; a Dyn takes its list at each view from its sphere; a glow (NIGHTLIGHT<suffix>GLOW and what is
       in it) is drawn while its lamp is on (spec 5). The sky's meshes, drawn about the camera, take none. */
    if (omni_count() > 0 && (mesh->flags & 0x4000000u) && !(flags & (MESH_SKY | MESH_HIDDEN)) && !cloud) {
        if (dyn >= 0) g_dyn[dyn].omni = 1;
        else oset = oset_for(mesh, req, lod, lod_c);
    }
    if (req->glow[0]) glow = omni_glow_lamp(req->glow) + 1;
    if (dyn < 0 && !(flags & (MESH_SKY | MESH_HIDDEN)) && !cloud && !port_on(PORT_BEAM_PIECES)) {
        /* A mesh of the fixed scene that is drawn: its sphere, for the beams (RecvMesh). */
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, c[3], r2 = 0.0f;
        int v, k, any = 0;
        for (i = 0; i < mesh->prim_count; i++) {
            for (v = 0; v < mesh->prims[i].vcount; v++) {
                for (k = 0; k < 3; k++) {
                    float x = mesh->prims[i].verts[(size_t)v * 8 + k];
                    if (x < lo[k]) lo[k] = x;
                    if (x > hi[k]) hi[k] = x;
                }
                any = 1;
            }
        }
        for (k = 0; k < 3; k++) c[k] = (lo[k] + hi[k]) * 0.5f;
        for (i = 0; i < mesh->prim_count; i++) {
            for (v = 0; v < mesh->prims[i].vcount; v++) {
                float d2 = 0.0f;
                for (k = 0; k < 3; k++) {
                    float x = mesh->prims[i].verts[(size_t)v * 8 + k] - c[k];
                    d2 += x * x;
                }
                if (d2 > r2) r2 = d2;
            }
        }
        if (any && g_recv_mesh_n >= g_recv_mesh_cap) {
            int cap = g_recv_mesh_cap ? g_recv_mesh_cap * 2 : 512;
            RecvMesh *grown = realloc(g_recv_mesh, (size_t)cap * sizeof(RecvMesh));
            if (grown) {
                g_recv_mesh = grown;
                g_recv_mesh_cap = cap;
            }
        }
        if (any && g_recv_mesh_n < g_recv_mesh_cap) {
            recv_mesh = g_recv_mesh_n++;
            if (mesh->sphere[3] > 0.0f) {
                /* The game tests a mesh by its own sphere, the file's (radius at byte 8, centre at 0xCC: the farthest
                   vertex from that centre), as the omni lights do (spec_phares 6.4, spec_eclairage 2.1). */
                memcpy(g_recv_mesh[recv_mesh].c, mesh->sphere, sizeof(c));
                g_recv_mesh[recv_mesh].r = mesh->sphere[3];
            } else {
                memcpy(g_recv_mesh[recv_mesh].c, c, sizeof(c));
                g_recv_mesh[recv_mesh].r = sqrtf(r2);
            }
        }
    }
    /* The game's search grid (spec_collisions_joueur 25): the box of the instance's meshes of the highest level, and a
       fixed collision instance's entry (its first mesh's sphere). */
    sg_mesh(mesh, req);
    /* The game geometry first, and whatever the lots below answer. */
    if (!req->moveable && (flags & (MESH_HAT | MESH_COLL) || g_cur_trigger)) {
        g_cur_ci = sg_ci_of(req->inst);
        tri_append_mesh(mesh, flags, req->mesh_index);
        g_cur_ci = -1;
        for (i = 0; i < mesh->prim_count; i++) g_cc.got += (unsigned)(mesh->prims[i].icount / 3);
    }
    if (flags & MESH_HIDDEN) {
        free(mat_ids);
        return;
    }
    npath = scg_paths(req->inst, path);
    /* A Reflect mesh (its MeshFile line's Reflect=True: the mask 0x8000000 of the mappers) of a mapper's Reflector
       instance: drawn into that mapper's map too (spec_scene_reflets 5.4), in lots of its own, its sphere tested alone
       (sub_5ED490 tests each mesh's). */
    if (g_rmap_n && (req->reflect > 0 || g_rmap_test)) {
        int had = npath;
        npath += rmap_paths(req->inst, path + npath, SCG_PATHS - npath);
        if (npath > had) mesh_sphere(mesh, msph);
    }
    for (i = 0; i < mesh->prim_count; i++) {
        GmtPrim *prim = &mesh->prims[i];
        int mat = -1, pi;
        float cx = 0, cz = 0;
        int v;
        int cell;
        Batch *b;
        const GmtMaterial *sig = 0, *amat = 0;
        int box = 0, score = 0, gsign = 0, livery = 0;
        if (prim->material >= 0 && prim->material < mesh->material_count) {
            const GmtMaterial *m = &mesh->materials[prim->material];
            mat = mat_ids[prim->material];
            if (g_sign_loading) gsign = strcasecmp(m->name, "WCNUMBER") == 0 ? 1 : strcasecmp(m->name, "WCFLAG") == 0 ? 2 : 0;
            if (g_actor_livery) livery = spin_generic_slot(m->name) + 1;
            if (g_actor_livery && !livery && g_test_lv_slot >= 0 && strcasecmp(m->name, g_test_lv_mat) == 0) livery = g_test_lv_slot + 1;
            if (req->light && m->seq_count > 1 && m->frames > 1) sig = m;
            else box = pitbox_material(m->name);
            /* spec_circuits 11: an animated map, a steward's lamp; the number pylon's map (its name without extension). */
            if (!sig && !(flags & MESH_SKY) && !cloud && anim_material(m, req)) amat = m;
            if (!sig && !amat && pylon_key()[0]) {
                char k[64], *dot;
                str_copy(k, sizeof(k), m->texture);
                dot = strrchr(k, '.');
                if (dot) *dot = 0;
                score = strcasecmp(k, pylon_key()) == 0;
            }
        }
        if (mat < 0) continue;
        for (v = 0; v < prim->vcount; v++) {
            cx += prim->verts[(size_t)v * 8];
            cz += prim->verts[(size_t)v * 8 + 2];
        }
        cx /= (float)prim->vcount;
        cz /= (float)prim->vcount;
        /* An instance with a LOD range gets batches of its own so it switches as one piece.
           A signal lamp stays on its own key so its on/off frame can change without touching the track. */
        cell = (flags & MESH_SKY) ? -1 : (lod || req->pit) ? -2 - req_index : cell_of(cx, cz);
        /* A receiver's triangles keep lots of their own (the shadows' pass draws them again, spec_ombres 1.3). */
        if (cell >= 0 && req->recv) cell |= (int)req->recv << 20;
        if (dyn >= 0) cell = -(1 << 22) - dyn * 2 - (req->recv ? 1 : 0);
        if (sig) {
            cell = -5000 - req_index * 16 - prim->material;
        } else if (box && dyn < 0) {
            /* A PITBOXnn material keeps batches of its own (per instance and material): a car's map may replace its
               base texture (spec_modeles_voiture 6.4.4). */
            cell = -(1 << 21) - req_index * 64 - prim->material;
        }
        /* The sky (spec_ciel): a mesh of an entry (its colours, alpha, uvs or visibility change), one that follows the
           camera otherwise than SKYBOXI's x and z, or a SKYBOXI that is not the game's keeps batches of its own; the
           rest of SKYBOXI shares cell -1. */
        if (cloud || (req->sky_follow & ~SKY_XZ) || ((flags & MESH_SKY) && !req->sky_follow) || req->sky_dome) cell = -(1 << 23) - req_index;
        /* A night lamp's glow keeps batches of its own: shown and hidden with its lamp. */
        if (glow && dyn < 0) cell = -(1 << 24) - glow;
        /* An animated map keeps batches of its own, per instance and material (its counter is the instance's); the
           pylon's too (its map is replaced). */
        if (amat) cell = -(1 << 26) - req_index * 64 - prim->material;
        else if (score) cell = -(1 << 27) - req_index * 64 - prim->material;
        /* Once for each way the mesh is drawn: the ordinary list, each group that has its instance (spec_scene_reflets 6). */
        for (pi = 0; pi < npath; pi++) {
            b = batch_for(path[pi] < 0 ? -(1 << 28) - req_index : cell, mat, dyn >= 0 ? 0 : oset, path[pi], prim->vcount);
            if (!b) continue;
            if (path[pi] < 0) {
                int k;
                for (k = 0; k < 3; k++) b->rs[k] = msph[k] - (off ? off[k] : 0.0f);
                b->rs[3] = msph[3];
            }
            {
                int before = b->icount, v0 = b->vcount;
                if (sig) b->tex = texture_for(sig->texture, 0);
                if (amat && !b->anim) banim_make(b, amat, req);
                if (score) b->score = 1;
                b->cloud = (uint8_t)cloud;
                b->sky_follow = req->sky_follow;
                b->sky_dome = req->sky_dome;
                b->sky_own = req->sky_own;
                b->sky_under = req->sky_under;
                if (cloud) sky_adopt_batch(b, req, prim == &mesh->prims[0] ? v0 : -1, mesh->materials[prim->material].name);
                batch_append(b, prim, off);
                if (recv_mesh >= 0 && b->icount > before) {
                    /* The stretch of the lot this primitive is: what a beam draws again when the mesh receives it. */
                    if (g_recv_range_n >= g_recv_range_cap) {
                        int cap = g_recv_range_cap ? g_recv_range_cap * 2 : 1024;
                        RecvRange *grown = realloc(g_recv_range, (size_t)cap * sizeof(RecvRange));
                        if (grown) {
                            g_recv_range = grown;
                            g_recv_range_cap = cap;
                        }
                    }
                    if (g_recv_range_n < g_recv_range_cap) {
                        RecvRange *rr = &g_recv_range[g_recv_range_n++];
                        rr->lot = (int)(b - g_batches);
                        rr->first = before;
                        rr->count = b->icount - before;
                        rr->mesh = recv_mesh;
                    }
                }
                if (box) {
                    b->pitbox = (uint8_t)box;
                    g_box_mat[box - 1] = 1;
                }
                if (gsign) b->gsign = (uint8_t)gsign;
                if (livery) b->livery = (uint8_t)livery;
                b->pit = req->pit;
                b->vis = req->vis;
                b->recv = req->recv;
                b->dyn = dyn >= 0 ? dyn + 1 : 0;
                b->glow = glow;
                if (sig && !b->sig_n) {
                    int n = sig->seq_count > 8 ? 8 : sig->seq_count;
                    int k;
                    b->sig_kind = (uint8_t)req->light;
                    b->sig_n = (uint8_t)n;
                    for (k = 0; k < n; k++) b->sig[k] = sig->seq[k];
                    b->sig_tex[0] = texture_for(sig->texture, 0);
                    b->sig_tex[1] = texture_for(sig->texture, 1);
                    if (!b->sig_tex[1]) b->sig_tex[1] = b->sig_tex[0];
                }
                if (lod) {
                    b->lod = 1;
                    memcpy(b->lod_c, lod_c, sizeof(lod_c));
                    b->lod_in2 = req->lod_in > 0.0f ? req->lod_in * req->lod_in : 0.0f;
                    b->lod_out2 = req->lod_out > 0.0f ? req->lod_out * req->lod_out : 1e30f;
                }
            }
        }
    }
    free(mat_ids);
}

static int opaque(const Batch *b) {
    return !g_mats[b->mat].r.blend;
}

static int merge_block(int cell) {
    return ((cell & 1023) >> MERGE_SHIFT) | (((cell >> 10) >> MERGE_SHIFT) << 10);
}

/* Small opaque batches join the first batch of the same material in their 4x4-cell block: one draw instead of many
   tiny ones. */
static void merge_small(void) {
    int i;
    /* Where each merged lot went, and at which index of the other (the beams' stretches follow, RecvRange). */
    int *recv_to = g_recv_range_n ? malloc((size_t)g_batch_count * sizeof(int)) : 0;
    int *recv_add = g_recv_range_n ? malloc((size_t)g_batch_count * sizeof(int)) : 0;
    if (!recv_to || !recv_add) {
        free(recv_to);
        free(recv_add);
        recv_to = recv_add = 0;
        g_recv_range_n = 0;
    }
    for (i = 0; recv_to && i < g_batch_count; i++) {
        recv_to[i] = i;
        recv_add[i] = 0;
    }
    for (i = 0; i < g_slot_cap; i++) {
        g_slots[i] = -1;
    }
    for (i = 0; i < g_batch_count; i++) {
        Batch *b = &g_batches[i];
        int block;
        unsigned h;
        int probes;
        /* A lot lit by its own set of omni lights stays apart (its list is its own, spec_eclairage 2). */
        if (g_mats[b->mat].r.sky || b->lod || b->pit || b->tex || b->pitbox || b->oset || b->scg || b->cell < 0 || !opaque(b) || !b->icount ||
            b->vcount >= MERGE_SMALL) {
            continue;
        }
        block = merge_block(b->cell);
        h = batch_hash(block, b->mat) & (unsigned)(g_slot_cap - 1);
        for (probes = 0; probes < g_slot_cap; probes++, h = (h + 1) & (unsigned)(g_slot_cap - 1)) {
            Batch *into;
            size_t stride;
            int k;
            if (g_slots[h] < 0) {
                g_slots[h] = i;
                break;
            }
            into = &g_batches[g_slots[h]];
            if (merge_block(into->cell) != block || into->mat != b->mat || into->oset != b->oset) {
                continue;
            }
            if (into->vcount + b->vcount > 65535) {
                g_slots[h] = i;
                break;
            }
            stride = (size_t)rvert_stride(&g_mats[b->mat].r);
            if (into->vcount + b->vcount > into->vcap) {
                int cap = into->vcount + b->vcount;
                uint8_t *grown = lot_realloc(into->data, (size_t)into->vcap * stride, (size_t)into->vcount * stride, (size_t)cap * stride);
                if (!grown) {
                    /* No room to merge: the lot stays on its own. */
                    g_slots[h] = i;
                    break;
                }
                into->data = grown;
                into->vcap = cap;
            }
            if (into->icount + b->icount > into->icap) {
                int cap = into->icount + b->icount;
                uint16_t *grown = lot_realloc(into->idx, (size_t)into->icap * sizeof(uint16_t), (size_t)into->icount * sizeof(uint16_t),
                                              (size_t)cap * sizeof(uint16_t));
                if (!grown) {
                    g_slots[h] = i;
                    break;
                }
                into->idx = grown;
                into->icap = cap;
            }
            memcpy(into->data + (size_t)into->vcount * stride, b->data, (size_t)b->vcount * stride);
            for (k = 0; k < b->icount; k++) {
                into->idx[into->icount + k] = (uint16_t)(b->idx[k] + into->vcount);
            }
            /* The beams' stretches of the lot follow it into the other (RecvRange), once all are merged. */
            if (recv_to) {
                recv_to[i] = g_slots[h];
                recv_add[i] = into->icount;
            }
            for (k = 0; k < 3; k++) {
                if (b->lo[k] < into->lo[k]) into->lo[k] = b->lo[k];
                if (b->hi[k] > into->hi[k]) into->hi[k] = b->hi[k];
            }
            into->vcount += b->vcount;
            into->icount += b->icount;
            lot_free_sized(b->data, (size_t)b->vcap * stride);
            lot_free_sized(b->idx, (size_t)b->icap * sizeof(uint16_t));
            b->data = 0;
            b->idx = 0;
            b->vcount = b->icount = 0;
            break;
        }
    }
    for (i = 0; recv_to && i < g_recv_range_n; i++) {
        RecvRange *rr = &g_recv_range[i];
        rr->first += recv_add[rr->lot];
        rr->lot = recv_to[rr->lot];
    }
    free(recv_to);
    free(recv_add);
}

static int order_class(const Batch *b) {
    const RMat *r = &g_mats[b->mat].r;
    if (r->sky) return r->blend ? ORD_SKY_BLEND : ORD_SKY;
    switch (r->bucket) {
    case 4: return ORD_B4;
    case 5:
    case 6: return ORD_B5;
    case 7: return ORD_B7;
    default: return r->test ? ORD_TESTED : ORD_OPAQUE;
    }
}

static int by_program(const void *a, const void *b) {
    const Batch *x = &g_batches[*(const int *)a], *y = &g_batches[*(const int *)b];
    int px = g_mats[x->mat].r.prog, py = g_mats[y->mat].r.prog;
    if (px != py) return px < py ? -1 : 1;
    if (x->mat != y->mat) return x->mat < y->mat ? -1 : 1;
    return *(const int *)a - *(const int *)b;
}

static void build_order(void) {
    int count[ORD_COUNT] = {0};
    int fill[ORD_COUNT];
    int i, k;
    g_order = xmalloc((size_t)(g_batch_count + 1) * sizeof(int));
    for (i = 0; i < g_batch_count; i++) {
        if (g_batches[i].icount && !g_batches[i].dyn && !g_batches[i].sky_follow) count[order_class(&g_batches[i])]++;
    }
    g_order_start[0] = 0;
    for (k = 0; k < ORD_COUNT; k++) {
        g_order_start[k + 1] = g_order_start[k] + count[k];
        fill[k] = g_order_start[k];
    }
    for (i = 0; i < g_batch_count; i++) {
        if (g_batches[i].icount && !g_batches[i].dyn && !g_batches[i].sky_follow) g_order[fill[order_class(&g_batches[i])]++] = i;
    }
    for (k = 0; k < ORD_COUNT; k++) {
        if (count[k] > 1) qsort(g_order + g_order_start[k], (size_t)count[k], sizeof(int), by_program);
    }
    /* The batches drawn with a matrix, by their Dyn. */
    g_dyn_batch = xmalloc((size_t)(g_batch_count + 1) * sizeof(int));
    for (k = 0; k < g_dyn_count; k++) g_dyn[k].count = 0;
    for (i = 0; i < g_batch_count; i++) {
        if (g_batches[i].icount && g_batches[i].dyn) g_dyn[g_batches[i].dyn - 1].count++;
    }
    for (k = 0, i = 0; k < g_dyn_count; k++) {
        g_dyn[k].first = i;
        i += g_dyn[k].count;
        g_dyn[k].count = 0;
    }
    for (i = 0; i < g_batch_count; i++) {
        Dyn *d;
        if (!g_batches[i].icount || !g_batches[i].dyn) continue;
        d = &g_dyn[g_batches[i].dyn - 1];
        g_dyn_batch[d->first + d->count++] = i;
    }
    /* SKYBOXI and its children, drawn where the camera puts them (spec_ciel 2.2, 2.3). */
    sky_list_build();
}

/* The fixed scene's batches into chunks, walking the draw order: the batches of a material follow each other there
   (by program, then material), so each chunk holds one material's batches in their drawing order. */
static unsigned g_ck_undrawn; /* chunks the heap had no room to put together: their lots are not drawn */

static size_t pack_chunks(void) {
    int total = g_order_start[ORD_COUNT], i = 0, at = 0, k;
    size_t bytes = 0, n_idx = 0;
    /* Test word "chunkv=N" (vita3k.txt): chunks of at most N vertices. */
    int vcap = glview_compat_value("chunkv", 65535);
    if (vcap < 1 || vcap > 65535) vcap = 65535;
    memset(&g_ck, 0, sizeof(g_ck));
    for (k = 0; k < total; k++) n_idx += (size_t)g_batches[g_order[k]].icount;
    /* The indices of every lot, kept for the draws. Drawing, not game geometry, but nothing is drawn without them:
       when the heap has no room, lots are given up (not drawn) until they fit, instead of the program stopping
       (xmalloc did, seen in Vita3K with heaphog=56000: "OUT OF MEMORY ... 2948 KiB"). */
    mem_set_relief(lots_give_up);
    g_lot_idx = mem_must((n_idx + 1) * sizeof(uint16_t), "the indices of the track's lots");
    mem_set_relief(0);
    if (!g_lot_idx) g_lot_idx = xmalloc(sizeof(uint16_t));
    g_chunk_vbo = xmalloc((size_t)(total + 1) * sizeof(unsigned));
    g_chunk_ibo = xmalloc((size_t)(total + 1) * sizeof(unsigned));
    g_piece_count = 1; /* 0 is "none" */
    g_chunk_count = 0;
    while (i < total) {
        int mat = g_batches[g_order[i]].mat, j = i, vsum = 0, isum = 0, v = 0, start = at, c, n;
        size_t stride = (size_t)rvert_stride(&g_mats[mat].r);
        uint8_t *vd;
        while (j < total && g_batches[g_order[j]].mat == mat && vsum + g_batches[g_order[j]].vcount <= vcap) {
            vsum += g_batches[g_order[j]].vcount;
            isum += g_batches[g_order[j]].icount;
            j++;
        }
        if (j == i) {
            vsum = g_batches[g_order[i]].vcount;
            isum = g_batches[g_order[i]].icount;
            j = i + 1;
        }
        /* From the lots' block when it has room (the lots already packed have left it), else the heap. */
        vd = lot_realloc(0, 0, 0, (size_t)vsum * stride + 1);
        /* Below the heap's floor when it must be; without room the chunk's lots are not drawn (it was an abort). */
        if (!vd) vd = malloc((size_t)vsum * stride + 1);
        if (!vd) g_ck_undrawn++;
        c = g_chunk_count++;
        if (vsum > g_ck.vmax) g_ck.vmax = vsum;
        if (isum > g_ck.imax) g_ck.imax = isum;
        for (k = i; k < j; k++) {
            Batch *x = &g_batches[g_order[k]];
            if (vd && x->vcount) memcpy(vd + (size_t)v * stride, x->data, (size_t)x->vcount * stride);
            if (x->vcount > g_ck.batch_vmax) g_ck.batch_vmax = x->vcount;
            for (n = 0; n < x->icount; n++) {
                int ix = (int)x->idx[n] + v;
                if (ix > g_ck.idx_max) g_ck.idx_max = ix;
                if ((int)x->idx[n] >= x->vcount || ix >= vsum || ix > 65535) g_ck.idx_bad++;
                g_lot_idx[at + n] = (uint16_t)ix;
            }
            x->chunk = c;
            x->first = at - start;
            x->cpu = at;
            x->vlo = v;
            x->piece = x->piece_n = 0;
            if (x->icount >= 3 * PIECE_IDX) {
                /* Its pieces, from the vertices still at hand (positions lead each vertex, rvert_write). */
                int pn = (x->icount + PIECE_IDX - 1) / PIECE_IDX, p;
                if (g_piece_count + pn > g_piece_cap) {
                    int cap = (g_piece_cap ? g_piece_cap * 2 : 4096) + pn;
                    Piece *np = realloc(g_piece, (size_t)cap * sizeof(Piece));
                    if (np) {
                        g_piece = np;
                        g_piece_cap = cap;
                    }
                }
                if (g_piece_count + pn <= g_piece_cap) {
                    x->piece = g_piece_count;
                    x->piece_n = pn;
                    g_piece_count += pn;
                    for (p = 0; p < pn; p++) {
                        int i0 = p * PIECE_IDX, i1 = i0 + PIECE_IDX < x->icount ? i0 + PIECE_IDX : x->icount, a, q;
                        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
                        Piece *pc = &g_piece[x->piece + p];
                        for (q = i0; q < i1; q++) {
                            const float *pos = (const float *)(const void *)(x->data + (size_t)x->idx[q] * stride);
                            for (a = 0; a < 3; a++) {
                                if (pos[a] < lo[a]) lo[a] = pos[a];
                                if (pos[a] > hi[a]) hi[a] = pos[a];
                            }
                        }
                        for (a = 0; a < 3; a++) {
                            pc->c[a] = 0.5f * (lo[a] + hi[a]);
                            /* A hair more than half the span: the centre's rounding never leaves a vertex outside. */
                            pc->e[a] = 0.5f * (hi[a] - lo[a]) * 1.0001f + 1e-4f;
                        }
                    }
                }
            }
            at += x->icount;
            v += x->vcount;
            lot_free_sized(x->data, (size_t)x->vcap * stride);
            lot_free_sized(x->idx, (size_t)x->icap * sizeof(uint16_t));
            x->data = 0;
            x->idx = 0;
        }
        g_chunk_vbo[c] = g_chunk_ibo[c] = 0;
        if (vd) {
            g_chunk_vbo[c] = gfx_buf_new();
            n = gfx_buf_data(g_chunk_vbo[c], GFX_VERTICES, (size_t)vsum * stride, vd, 0, "track chunk vertices");
            g_chunk_ibo[c] = gfx_buf_new();
            if (n) n = gfx_buf_data(g_chunk_ibo[c], GFX_INDICES, (size_t)isum * sizeof(uint16_t), g_lot_idx + start, 0, "track chunk indices");
            if (n) {
                glview_check_indices(g_lot_idx + start, isum, vsum);
            } else {
                /* No GPU memory left: the chunk's lots are not drawn (draw_range skips a chunk without buffers). */
                gfx_buf_free(&g_chunk_vbo[c]);
                gfx_buf_free(&g_chunk_ibo[c]);
            }
            lot_free_sized(vd, (size_t)vsum * stride + 1);
        }
        bytes += (size_t)vsum * stride + (size_t)isum * 2;
        i = j;
    }
    for (k = 0; k < RUN_RING; k++) {
        /* vitaGL's uncached GPU heaps (RAM, else CDRAM): never the newlib heap, which the CPU caches. */
        if (g_run_mem[k]) continue;
        g_run_mem[k] = gfx_block_new(RUN_CAP * sizeof(uint16_t));
        if (g_run_mem[k]) glview_mem_block(g_run_mem[k], RUN_CAP * sizeof(uint16_t));
    }
    if (!g_run_ibo) g_run_ibo = gfx_buf_new();
    g_run_frame = ~0u;
    /* A material's visible stretches: at most every batch whole or every piece of every batch. */
    g_vis = xmalloc((size_t)(total + g_piece_count + 1) * sizeof(Range));
    {
        char line[160];
        snprintf(line, sizeof(line), "track pieces: %d of %d indices each for the batches of %d indices and more (%u KiB)",
                 g_piece_count - 1, PIECE_IDX, 3 * PIECE_IDX, (unsigned)((size_t)g_piece_count * sizeof(Piece) / 1024u));
        glview_log(line);
    }
    return bytes;
}

static int recv_range_cmp(const void *a, const void *b) {
    const RecvRange *x = a, *y = b;
    if (x->lot != y->lot) return x->lot < y->lot ? -1 : 1;
    return x->first < y->first ? -1 : x->first > y->first;
}

/* The beams' stretches sorted by lot, then in the lot's order; each lot's own. */
static void recv_ranges_by_lot(void) {
    int i;
    for (i = 0; i < g_batch_count; i++) g_batches[i].brecv = g_batches[i].brecv_n = 0;
    if (g_recv_range_n > 1) qsort(g_recv_range, (size_t)g_recv_range_n, sizeof(RecvRange), recv_range_cmp);
    for (i = 0; i < g_recv_range_n; i++) {
        Batch *b = &g_batches[g_recv_range[i].lot];
        if (!b->brecv_n) b->brecv = i;
        b->brecv_n++;
    }
}

static void upload_batches(void) {
    int i, k;
    size_t bytes = 0;
    int nomerge = (glview_compat_flags() & GLVIEW_TEST_NOMERGE) != 0;
    if (!nomerge) merge_small();
    for (i = 0; i < g_batch_count; i++) {
        Batch *b = &g_batches[i];
        b->chunk = -1;
        if (!b->icount) {
            lot_free_sized(b->data, (size_t)b->vcap * (size_t)rvert_stride(&g_mats[b->mat].r));
            lot_free_sized(b->idx, (size_t)b->icap * sizeof(uint16_t));
            b->data = 0;
            b->idx = 0;
            continue;
        }
        for (k = 0; k < 3; k++) {
            b->c[k] = (b->lo[k] + b->hi[k]) * 0.5f;
            b->e[k] = (b->hi[k] - b->lo[k]) * 0.5f;
        }
    }
    build_order();
    recv_ranges_by_lot();
    /* "nomerge" (vita3k.txt, tests): every lot keeps buffers of its own and is drawn alone. */
    if (nomerge) memset(&g_ck, 0, sizeof(g_ck));
    else bytes = pack_chunks();
    for (i = 0; i < g_batch_count; i++) {
        /* The batches drawn with a Dyn's matrix keep their own buffers. */
        Batch *b = &g_batches[i];
        size_t stride = (size_t)rvert_stride(&g_mats[b->mat].r);
        if (!b->icount || b->chunk >= 0 || !b->data) continue;
        g_ck.own++;
        b->vbo = gfx_buf_new();
        /* A batch the sky writes again keeps its vertices (spec_ciel 3.1, 4). */
        k = gfx_buf_data(b->vbo, GFX_VERTICES, (size_t)b->vcount * stride, b->data, sky_keep(b, stride), "track lot vertices");
        b->ibo = gfx_buf_new();
        if (k) k = gfx_buf_data(b->ibo, GFX_INDICES, (size_t)b->icount * sizeof(uint16_t), b->idx, 0, "track lot indices");
        if (k) {
            glview_check_indices(b->idx, b->icount, b->vcount);
        } else {
            /* No GPU memory left: the lot is not drawn (draw_batch skips a lot without buffers). */
            gfx_buf_free(&b->vbo);
            gfx_buf_free(&b->ibo);
        }
        bytes += (size_t)b->vcount * stride + (size_t)b->icount * 2;
        lot_free_sized(b->data, (size_t)b->vcap * stride);
        lot_free_sized(b->idx, (size_t)b->icap * sizeof(uint16_t));
        b->data = 0;
        b->idx = 0;
    }
    if (g_lot_refused || g_ck_undrawn || g_cc.lots_given) {
        char line[240];
        snprintf(line, sizeof(line), "track lots: for want of heap, %u meshes left out of their lot, %u lots given up for the game geometry or "
                 "the lots' indices (%u KiB), %u chunks not put together: not drawn",
                 g_lot_refused, g_cc.lots_given, g_cc.lots_given_kib, g_ck_undrawn);
        glview_log(line);
        g_lot_refused = 0;
        g_ck_undrawn = 0;
    }
    /* The lots are in the GPU's buffers: their block goes back to the heap. */
    lot_arenas_free(0);
    g_vertex_bytes = bytes;
    gfx_bind_vertices(0);
    gfx_bind_indices(0);
    {
        char line[300];
        g_ck.chunks = g_chunk_count;
        snprintf(line, sizeof(line),
                 "track chunks: %d (largest %d vertices, %d indices; largest lot %d vertices), index max %d, outside their "
                 "chunk %d; lots with their own buffers %d; run lists %d x %d KiB (%s)",
                 g_ck.chunks, g_ck.vmax, g_ck.imax, g_ck.batch_vmax, g_ck.idx_max, g_ck.idx_bad, g_ck.own,
                 RUN_RING, (int)(RUN_CAP * sizeof(uint16_t) / 1024u), g_run_mem[0] && g_run_mem[1] && g_run_mem[2] ? "ok" : "missing");
        glview_log(line);
    }
}

/* ---- SCN / AIW ---- */

typedef struct Frame {
    int kind; /* 0 other, 1 instance, 2 view, 3 light, 4 rearview */
    int mainview; /* a View= block named MAINVIEW (the game finds its main view by that name, sub_5CC420) */
    int sky;
    int skip; /* VisGroups outside the Track Detail mask: the instance and its children are not loaded */
    unsigned vis; /* VisGroups of this instance and its parents (spec_perf 1.7) */
    int req;  /* last mesh request made by this instance, or -1 */
    int req_first; /* the first request made inside this block */
    int unrendered; /* Render=False on one of the instance's own lines (the game's instance flag 0x40000): its meshes are not drawn */
    int meshes, coll_first; /* MeshFile lines met; the first one was CollTarget (the fixed collision list's test) */
    int moveable;
    int obj_type, obj_number; /* a free object's type and number in its type (Instance= lines of the file), -1 */
    int dyn;  /* ROTATE, Billboard or Stamp draw group of this instance or a parent, -1 */
    char name[64];
    int special2; /* Special2=(N) of the instance line: the game's type of sounding object (spec_son 7) */
    int srec;     /* its record among the sky's blocks (spec_ciel 2.1), -1 */
    /* spec_scene_reflets (g3). */
    int inst;          /* its ScnInst, -1 */
    int face;          /* Billboard (1) or Stamp (2) */
    float pos[3], ang[3]; /* Pos and Orient as the block's lines left them (0 at its start) */
    char group[32];    /* a Group= or ReflectionMapper= block's name */
    int gi;            /* a Group= block's group (g_scg), -1 */
    char glow[24]; /* the night lamp's glow it is in: itself or a parent named NIGHTLIGHT<suffix>GLOW ("" none) */
    int sv;        /* its record in the track survey (g_sv), -1 */
    int resp;      /* a Response=VEHICLE,TIMING or ...,PITSTOP line (spec_collisions_joueur 26) */
} Frame;


/* The scene's instances (spec_scene_reflets 2): the parent, the pose given by Pos / Orient (it replaces the GMT's own). */
typedef struct ScnInst {
    int parent;
    uint8_t own;
    float local[12];   /* rows 0..2 the turn (the game's yaw-pitch-roll of Orient), row 3 Pos */
    /* The game's search grid (spec_collisions_joueur 25): the instance's CollTarget bit (the last CollTarget= value of
       its mesh lines), moveable, a timing trigger; the box of its meshes of the highest level (the grid's extents) and
       that level (-1 none yet); its entry among the fixed collision instances (g_ci, -1). Its index in this table is
       its place in the scene's order. */
    uint8_t coll_bit, moveable, trigger;
    int ext_level;
    float ext_lo[3], ext_hi[3];
    int ci;
    /* Group= (spec_scene_reflets 6): its name in the names' pool while the scene is read (-1); dropped by a VisGroups line
       after its block opened (not loaded); taken by a group (a top-level instance then leaves the ordinary list); the
       groups that took it (g_scg_pair, -1). */
    int name_off;
    uint8_t dropped, taken;
    int scg_head;
    /* Its place (spec_scene_reflets 14.3: the centre of a reflection mapper tracking it): the origin of its first mesh as
       its load posed it (the GMT's own pivot, or the given pose), that mesh's request (-1 none yet); a free object's id
       (-1) and that place from the object's centre of gravity, so that the place follows the object. */
    float place[3];
    int place_req;
    int obj;
    float obj_off[3];
} ScnInst;
static ScnInst *g_sinst;
static int g_sinst_n, g_sinst_cap;

/* The instance's place: its first mesh's origin as its load posed it (sub_5D4A10). */
static void sinst_place(int inst, int req_index, const float origin[3]) {
    ScnInst *si;
    if (inst < 0 || inst >= g_sinst_n) return;
    si = &g_sinst[inst];
    if (si->place_req >= 0 && req_index >= si->place_req) return;
    memcpy(si->place, origin, sizeof(si->place));
    si->place_req = req_index;
}

/* An instance made a free object: its place rides with the object (the mesh recentred on the centre of gravity, at
   rest unturned). */
static void sinst_object(int inst, int id, const float cg[3]) {
    ScnInst *si;
    int k;
    if (inst < 0 || inst >= g_sinst_n || g_sinst[inst].obj >= 0) return;
    si = &g_sinst[inst];
    si->obj = id;
    for (k = 0; k < 3; k++) si->obj_off[k] = si->place[k] - cg[k];
}

/* ---- The game's search grid of the scene (spec_collisions_joueur 25; searchgrid.cpp, CollObjects.cpp) ---- */

/* The six directions of a mesh's slabs (an icosahedron's), as the game builds them (single precision) and tests them
   (double). */
static const float k_slab_f[6][3] = {{0.0f, 0.0f, 1.0f},
                                     {0.89442718f, 0.0f, 0.44721359f},
                                     {0.2763932f, 0.85065079f, 0.44721359f},
                                     {-0.72360682f, 0.52573109f, 0.44721359f},
                                     {-0.72360682f, -0.52573109f, 0.44721359f},
                                     {0.2763932f, -0.85065079f, 0.44721359f}};
static const double k_slab_d[6][3] = {{0.0, 0.0, 1.0},
                                      {0.8944271909999159, 0.0, 0.4472135954999579},
                                      {0.276393202250021, 0.8506508083520399, 0.4472135954999579},
                                      {-0.7236067977499789, 0.5257311121191336, 0.4472135954999579},
                                      {-0.7236067977499789, -0.5257311121191336, 0.4472135954999579},
                                      {0.276393202250021, -0.8506508083520399, 0.4472135954999579}};

/* The farthest vertex of the mesh from (x, y, z), double (sub_442DE0 as a landmark). */
static double sg_far(const GmtMesh *m, double x, double y, double z) {
    double best = 0.0;
    int p, v;
    for (p = 0; p < m->prim_count; p++) {
        const GmtPrim *pr = &m->prims[p];
        for (v = 0; v < pr->vcount; v++) {
            const float *q = pr->verts + (size_t)v * 8;
            double dx = (double)q[0] - x, dy = (double)q[1] - y, dz = (double)q[2] - z;
            double d = dz * dz + dy * dy + dx * dx;
            if (d > best) best = d;
        }
    }
    return sqrt(best);
}

/* The game's sphere of a fixed collision instance (its first mesh): from the file's centre, a walk on a lattice of 2 %
   of the file's radius; of the 27 points around the current one (x fastest, then y, then z) the first whose farthest
   vertex is strictly nearest becomes the centre, unless it is the current one (the end); 25 moves at most. The
   radius is that point's farthest vertex. */
static void sg_sphere(const GmtMesh *m, float c[3], float *r) {
    double h = 0.02 * (double)m->sphere[3], c0[3], cache[27], old[27], best = 0.0, bp[3];
    int off[3] = {0, 0, 0}, it, n, k;
    for (k = 0; k < 3; k++) bp[k] = c0[k] = (double)m->sphere[k];
    for (n = 0; n < 27; n++) cache[n] = -1.0;
    for (it = 0; it < 25; it++) {
        int bi = 1, bj = 1, bk = 1, idx;
        best = 1.0e308;
        for (idx = 0; idx < 27; idx++) {
            int i = idx % 3, j = idx / 3 % 3, kk = idx / 9;
            double x = (double)(off[0] + i - 1) * h + c0[0], y = (double)(off[1] + j - 1) * h + c0[1], z = (double)(off[2] + kk - 1) * h + c0[2];
            double *cv = &cache[9 * i + 3 * j + kk];
            if (*cv < 0.0) *cv = sg_far(m, x, y, z);
            if (*cv < best) {
                best = *cv;
                bi = i;
                bj = j;
                bk = kk;
                bp[0] = x;
                bp[1] = y;
                bp[2] = z;
            }
        }
        if (bi == 1 && bj == 1 && bk == 1) break;
        memcpy(old, cache, sizeof(old));
        for (n = 0; n < 27; n++) {
            int i = n / 9 + bi - 1, j = n / 3 % 3 + bj - 1, kk = n % 3 + bk - 1;
            cache[n] = i >= 0 && i < 3 && j >= 0 && j < 3 && kk >= 0 && kk < 3 ? old[9 * i + 3 * j + kk] : -1.0;
        }
        off[0] += bi - 1;
        off[1] += bj - 1;
        off[2] += bk - 1;
    }
    for (k = 0; k < 3; k++) c[k] = (float)bp[k];
    *r = (float)best;
}

/* The grid's level of a mesh for the instance's box (sub_589310, sub_5893A0): 0 with a LODIn; else 4, less 2 with the
   GMT's flag 0x200 and 1 when the line is CollTarget. The box takes the meshes of the instance's highest level. */
static void sg_mesh(const GmtMesh *mesh, const MeshReq *req) {
    ScnInst *s;
    float lodin;
    int level, p, v, k, count = 0;
    if (req->inst < 0 || req->inst >= g_sinst_n) return;
    s = &g_sinst[req->inst];
    lodin = req->lod_in > 0.0f ? req->lod_in : mesh->lod_in;
    level = lodin != 0.0f ? 0 : ((mesh->flags & 0x200u) ? 2 : 4) - (req->mesh_coll ? 1 : 0);
    if (level > s->ext_level) {
        s->ext_level = level;
        for (k = 0; k < 3; k++) {
            s->ext_lo[k] = 3.4028235e38f;
            s->ext_hi[k] = -3.4028235e38f;
        }
    }
    for (p = 0; p < mesh->prim_count; p++) {
        const GmtPrim *pr = &mesh->prims[p];
        count += pr->vcount;
        if (level != s->ext_level) continue;
        for (v = 0; v < pr->vcount; v++) {
            const float *q = pr->verts + (size_t)v * 8;
            for (k = 0; k < 3; k++) {
                if (q[k] < s->ext_lo[k]) s->ext_lo[k] = q[k];
                if (q[k] > s->ext_hi[k]) s->ext_hi[k] = q[k];
            }
        }
    }
    /* A fixed collision instance (sub_444640): not moveable, its first mesh CollTarget, not a timing trigger. Its entry
       is made with its first mesh. */
    if (req->mesh_index == 0 && (req->flags & MESH_COLL) && !req->moveable && !s->trigger && s->ci < 0) {
        CollInst *ci;
        if (g_ci_n >= g_ci_cap) {
            int cap = g_ci_cap ? g_ci_cap * 2 : 1024;
            CollInst *grown = mem_must_realloc(g_ci, (size_t)cap * sizeof(CollInst), "the fixed collision instances");
            if (!grown) return;
            g_ci = grown;
            g_ci_cap = cap;
        }
        ci = &g_ci[g_ci_n];
        memset(ci, 0, sizeof(*ci));
        ci->rank = req->inst;
        sg_sphere(mesh, ci->c, &ci->r);
        if (count > 75) {
            int d;
            ci->has_slab = 1;
            for (d = 0; d < 6; d++) {
                ci->slab[2 * d] = 3.4028235e38f;
                ci->slab[2 * d + 1] = -3.4028235e38f;
            }
            for (p = 0; p < mesh->prim_count; p++) {
                const GmtPrim *pr = &mesh->prims[p];
                for (v = 0; v < pr->vcount; v++) {
                    const float *q = pr->verts + (size_t)v * 8;
                    for (d = 0; d < 6; d++) {
                        float x = (float)((double)q[0] * k_slab_f[d][0] + (double)q[1] * k_slab_f[d][1] + (double)q[2] * k_slab_f[d][2]);
                        if (x < ci->slab[2 * d]) ci->slab[2 * d] = x;
                        if (x > ci->slab[2 * d + 1]) ci->slab[2 * d + 1] = x;
                    }
                }
            }
        }
        s->ci = g_ci_n++;
    }
}

/* A coordinate's cell (the game: truncated, held in 0..7; a value held there is also in the grid's outside list, which a
   query meets last: never first, so it does not change the order). */
static int sg_cell(double v, double x0, double s) {
    int c = (int)((v - x0) * s);
    return c < 0 ? 0 : c > 7 ? 7 : c;
}

/* After the scene's meshes (sub_446060): the grid over the boxes of the fixed instances with the CollTarget bit; each
   fixed collision instance's cells. Without a valid extent (none, or flat in x, y or z) every query is the cell 0's. */
static void sg_finish(void) {
    float lo[3] = {3.4028235e38f, 3.4028235e38f, 3.4028235e38f}, hi[3] = {-3.4028235e38f, -3.4028235e38f, -3.4028235e38f};
    int i, k;
    for (i = 0; i < g_sinst_n; i++) {
        const ScnInst *s = &g_sinst[i];
        if (!s->coll_bit || s->moveable || s->ext_level < 0) continue;
        for (k = 0; k < 3; k++) {
            if (s->ext_lo[k] < lo[k]) lo[k] = s->ext_lo[k];
            if (s->ext_hi[k] > hi[k]) hi[k] = s->ext_hi[k];
        }
    }
    if (hi[0] <= lo[0] || lo[1] >= hi[1] || hi[2] <= lo[2]) {
        g_sg_x0 = g_sg_z0 = 0.0;
        g_sg_sx = g_sg_sz = 0.0;
    } else {
        g_sg_x0 = lo[0];
        g_sg_sx = (float)(8.0 / ((double)hi[0] - (double)lo[0]));
        g_sg_z0 = lo[2];
        g_sg_sz = (float)(8.0 / ((double)hi[2] - (double)lo[2]));
    }
    for (i = 0; i < g_ci_n; i++) {
        CollInst *ci = &g_ci[i];
        ci->ix0 = sg_cell((double)ci->c[0] - ci->r, g_sg_x0, g_sg_sx);
        ci->ix1 = sg_cell((double)ci->c[0] + ci->r, g_sg_x0, g_sg_sx);
        ci->iz0 = sg_cell((double)ci->c[2] - ci->r, g_sg_z0, g_sg_sz);
        ci->iz1 = sg_cell((double)ci->c[2] + ci->r, g_sg_z0, g_sg_sz);
    }
}

void track_search_grid(double *x0, double *sx, double *z0, double *sz) {
    *x0 = g_sg_x0;
    *sx = g_sg_sx;
    *z0 = g_sg_z0;
    *sz = g_sg_sz;
}

static int sg_ci_of(int inst) {
    return inst >= 0 && inst < g_sinst_n ? g_sinst[inst].ci : -1;
}

static void sg_free(void) {
    free(g_ci);
    g_ci = 0;
    g_ci_n = g_ci_cap = 0;
    g_sg_x0 = g_sg_z0 = g_sg_sx = g_sg_sz = 0.0;
}

/* Loaded instances' VisGroups, for the count of those each session hides (track_status). */
static unsigned *g_inst_vis;
static int g_inst_count, g_inst_moveable, g_inst_cap;

/* PLR Track Detail 0..3 picks which of the low five VisGroups bits load; bits from 32 up always do. */
static unsigned visgroup_mask(void) {
    static const unsigned k_detail[4] = {16, 4 | 8, 2 | 4 | 8, 1 | 2 | 4 | 8};
    int d = (int)settings_value("Track Detail", 2);
    if (d < 0) d = 0;
    if (d > 3) d = 3;
    return ~31u | k_detail[d];
}

static int trigger_for(const char *instance) {
    static const struct { const char *name; int bit; } k_triggers[] = {
        {"xfinish", TRIGGER_FINISH}, {"xsector1", TRIGGER_SECTOR1}, {"xsector2", TRIGGER_SECTOR2},
        {"xpitin", TRIGGER_PITIN}, {"xpitout", TRIGGER_PITOUT},
    };
    size_t i;
    for (i = 0; i < sizeof(k_triggers) / sizeof(k_triggers[0]); i++) {
        if (strcasecmp(instance, k_triggers[i].name) == 0) return k_triggers[i].bit;
    }
    return 0;
}

static int pit_object(const char *instance) {
    static const struct { const char *prefix; int kind, first; } k_kinds[] = {
        {"PDOOR", PIT_DOOR, 0}, {"PTENT", PIT_TENT, 0}, {"PITBOX", PIT_BOX, 1},
    };
    size_t i;
    for (i = 0; i < sizeof(k_kinds) / sizeof(k_kinds[0]); i++) {
        size_t n = strlen(k_kinds[i].prefix);
        const char *d = instance + n;
        int pit;
        if (strncasecmp(instance, k_kinds[i].prefix, n) != 0 || !isdigit((unsigned char)d[0]) || !isdigit((unsigned char)d[1]) || d[2]) {
            continue;
        }
        pit = (d[0] - '0') * 10 + (d[1] - '0') - k_kinds[i].first;
        return pit >= 0 && pit < PIT_OBJ_PITS ? 1 + k_kinds[i].kind * PIT_OBJ_PITS + pit : 0;
    }
    return 0;
}

/* STARTLIGHT/STARTGLOW and PITLIGHTOUT/PITGLOWOUT carry a per-state on/off sequence. */
static int signal_kind(const char *name) {
    if (strcasecmp(name, "STARTLIGHT") == 0 || strcasecmp(name, "STARTGLOW") == 0) return 1;
    if (strcasecmp(name, "PITLIGHTOUT") == 0 || strcasecmp(name, "PITGLOWOUT") == 0) return 2;
    return 0;
}

/* ---- spec_scene_reflets (g3): poses, ROTATE, Billboard / Stamp, reflecting planes, the scene's other keys ---- */

/* The scene's keys read beyond the instances (spec_scene_reflets 1, 5, 6, 8). */
static struct {
    int plane_on;            /* the scene has a reflecting plane (ReflectPlane, the game's flag 0x400) */
    float plane[4];          /* its normal (normalised) and d */
    int group_method;        /* 0, 0x1000 LinkSingle, 0x2000 Dynamic: with no Group= block, no effect */
    int groups, mappers;     /* Group= and ReflectionMapper= blocks read (none installed; not drawn: spec 5.4, 6) */
    int includes;            /* IncludeFile scenes read */
    int include_fail;        /* an IncludeFile the window has not: the game stops the scene's load in error */
    int rmap_fail;           /* a ReflectionMapper whose TextureSize is not a power of 2: the same */
    int billboards, stamps, own_poses, reflect_meshes, planes_small, zbias, zbuffer_off, rotates;
    int unrendered;          /* instances of Render=False on their own line (flag 0x40000), kept */
    int clear[2];            /* View Clear: main view, rear view (0 without the key) */
    float color[2][3];       /* View Color, 0..1 (72, 72, 72 without) */
} g_scn;

/* The game's yaw-pitch-roll turn (sub_5C7EC0, row vectors: v' = v Rz(z) Rx(x) Ry(y)); angles reduced modulo 2 pi. */
static void ypr_rows(const float a[3], float r[9]) {
    float x = fmodf(a[0], 6.283185482f), y = fmodf(a[1], 6.283185482f), z = fmodf(a[2], 6.283185482f);
    float sx = sinf(x), cx = cosf(x), sy = sinf(y), cy = cosf(y), sz = sinf(z), cz = cosf(z);
    r[0] = cy * cz + sy * sx * sz;
    r[1] = cx * sz;
    r[2] = cy * sx * sz - sy * cz;
    r[3] = sy * sx * cz - cy * sz;
    r[4] = cx * cz;
    r[5] = sy * sz + cy * sx * cz;
    r[6] = sy * cx;
    r[7] = -sx;
    r[8] = cy * cx;
}

/* The angles of such a turn (the inverse of ypr_rows). */
static void rows_ypr(const float r[9], float a[3]) {
    float s = -r[7];
    a[0] = asinf(s < -1.0f ? -1.0f : s > 1.0f ? 1.0f : s);
    a[1] = atan2f(r[6], r[8]);
    a[2] = atan2f(r[1], r[4]);
}

/* c = a x b for poses as rows (turn 3 rows, then the place): v (a x b) = (v a) b. */
static void pose_mul(const float a[12], const float b[12], float c[12]) {
    float t[12];
    int i, j;
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 3; j++) {
            t[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j] + (i == 3 ? b[9 + j] : 0.0f);
        }
    }
    memcpy(c, t, sizeof(t));
}

static void pose_identity(float p[12]) {
    memset(p, 0, 12 * sizeof(float));
    p[0] = p[4] = p[8] = 1.0f;
}

/* ---- Group= and GroupMethod (spec_scene_reflets 6; sub_5DF780, sub_5E8C70, sub_5CF470, sub_5CF650, sub_5CF7A0,
   sub_5CF8F0, sub_5CE060, sub_5C8470, sub_5CEDC0, sub_5CDE10, sub_5CDEF0, sub_5EAB50) ----
   A Group= block names instances, lights, linked groups and adjacent groups. Once the scene is read, each group in turn
   takes the instances it names: the scene's first instance of that name (its moving top-level instances searched before
   the fixed ones, each instance's children before itself); a top-level one leaves the scene's ordinary list, and the
   group draws it with its children. It takes the lights it names out of the scene's omni list (a light found first among
   the directional ones stays): they no longer light anything. It finds its linked and adjacent groups by name, and makes
   its bounds from every vertex of its instances' own meshes: the principal axes of their spread (Jacobi's rotations from
   the covariance), the box along them, its centre, the sphere about the centre that holds them all, the box's six faces
   facing in.
   Each view: without a method no group is drawn; LinkSingle draws the current group (kept while the camera is in its
   sphere, else the nearest of its adjacent groups whose faces hold the camera, else, when it has none, the nearest group
   not STORAGE whose sphere and faces hold it) and then each of its linked groups; with no current group, or Dynamic,
   every group not STORAGE. The game's test of a group against the view (its sphere, then its box's corners) only spares
   work: every instance is tested again, and a box wholly outside a side of the view has nothing in it to see. The port
   leaves it to its own test of each lot. */
#define SCG_STORAGE 0x40u
#define SCG_INSTANCE 0x80u
/* The loading screen's counts (loadbar.h, spec_affichage_restes 1.2): the MeshFile lines the game loads in file order
   (those of the instances its VisGroups keep, met before any line that drops the instance), counted while parse_scn
   reads the scene. */
static int g_scn_loads;
static MeshReq *req_room(int count);
enum { SCG_INST, SCG_LIGHT, SCG_LINK, SCG_ADJ, SCG_LISTS };

typedef struct ScgNames {
    int *off; /* into g_scg_pool */
    int n, cap;
} ScgNames;

typedef struct ScnGroup {
    char name[32];             /* upper case, 31 letters at most (sub_5CDDA0) */
    unsigned flags;            /* SCG_STORAGE, SCG_INSTANCE: the last Type line (another value: 0) */
    ScgNames names[SCG_LISTS]; /* its Instance, Light, Link and Adjacent lines while the scene is read, each name once */
    int *link, nlink;          /* the groups its Link lines found: drawn with it */
    int *adj, nadj;            /* the groups its Adjacent lines found: where the camera goes from it */
    int members, lights;       /* instances and omni lights it took */
    float *pts;                /* its instances' vertices (world) while the scene loads */
    int npts, ptcap;
    int bounded;               /* it has vertices: the box, sphere and faces below are made */
    float corner[8][3], centre[3], radius, plane[6][4];
} ScnGroup;

typedef struct ScgPair {
    int group, next;
} ScgPair;

/* A MeshFile line of an instance the port does not read (hidden, without collision): read again for a group's bounds. */
typedef struct ScgUnread {
    int inst;
    char file[64];
} ScgUnread;

static ScnGroup *g_scg;
static int g_scg_n, g_scg_cap;
static char *g_scg_pool;
static size_t g_scg_pool_n, g_scg_pool_cap;
static ScgPair *g_scg_pair;
static int g_scg_pair_n, g_scg_pair_cap;
static ScgUnread *g_scg_unread;
static int g_scg_unread_n, g_scg_unread_cap;
static int g_scg_method;   /* this frame's method: the SCN's GroupMethod, then the camera's (track_group_method) */
static int g_scg_cur = -1; /* the scene's current group (LinkSingle), kept from one view to the next; -1 none */
static uint8_t *g_scg_on;  /* per group: how many times this view draws it (0 none) */
static int g_scg_twice;    /* the most times a group is drawn in this view */
static int g_scg_said = -2;

static int scg_pool_add(const char *s) {
    size_t n = strlen(s) + 1, off;
    if (g_scg_pool_n + n > g_scg_pool_cap) {
        size_t cap = g_scg_pool_cap ? g_scg_pool_cap * 2 : 4096;
        char *grown;
        while (cap < g_scg_pool_n + n) cap *= 2;
        grown = realloc(g_scg_pool, cap);
        if (!grown) return -1;
        g_scg_pool = grown;
        g_scg_pool_cap = cap;
    }
    off = g_scg_pool_n;
    memcpy(g_scg_pool + off, s, n);
    g_scg_pool_n += n;
    return (int)off;
}

static const char *scg_pool(int off) {
    return off >= 0 && g_scg_pool ? g_scg_pool + off : "";
}

/* A name of a group's line as the game reads a value: its first piece (cut at '(' and ','), up to ')', in upper case. */
static int scg_value(const char *line, const char *key, char *out, size_t cap) {
    char v[96], *s, *e;
    size_t i;
    if (!scn_value(line, key, v, sizeof(v))) return 0;
    s = v;
    while (*s == '(' || *s == ' ' || *s == '\t') s++;
    e = s;
    while (*e && *e != ',' && *e != ')') e++;
    *e = 0;
    str_copy(out, cap, str_trim(s));
    for (i = 0; out[i]; i++) out[i] = (char)toupper((unsigned char)out[i]);
    return 1;
}

/* A Group= block opens: the group, its name kept on 31 letters in upper case. -1 without memory. */
static int scg_new(const char *name) {
    ScnGroup *g;
    size_t i;
    if (g_scg_n >= g_scg_cap) {
        int cap = g_scg_cap ? g_scg_cap * 2 : 16;
        ScnGroup *grown = realloc(g_scg, (size_t)cap * sizeof(ScnGroup));
        if (!grown) return -1;
        g_scg = grown;
        g_scg_cap = cap;
    }
    g = &g_scg[g_scg_n];
    memset(g, 0, sizeof(*g));
    str_copy(g->name, sizeof(g->name), name);
    for (i = 0; g->name[i]; i++) g->name[i] = (char)toupper((unsigned char)g->name[i]);
    return g_scg_n++;
}

static int scg_names_has(const ScgNames *l, const char *name) {
    int i;
    for (i = 0; i < l->n; i++) {
        if (strcmp(scg_pool(l->off[i]), name) == 0) return 1;
    }
    return 0;
}

/* A line of a Group= block (sub_5DF780): Type, and the names of its Instance, Light, Link and Adjacent lines (a name
   already there is not added again; 63 letters at most). */
static void scg_line(int gi, const char *p) {
    static const char *const keys[SCG_LISTS] = {"Instance", "Light", "Link", "Adjacent"};
    ScnGroup *g = &g_scg[gi];
    char v[64];
    int k;
    if (scg_value(p, "Type", v, sizeof(v))) g->flags = strcmp(v, "STORAGE") == 0 ? SCG_STORAGE : strcmp(v, "INSTANCE") == 0 ? SCG_INSTANCE : 0u;
    for (k = 0; k < SCG_LISTS; k++) {
        ScgNames *l = &g->names[k];
        int off;
        if (!scg_value(p, keys[k], v, sizeof(v)) || scg_names_has(l, v)) continue;
        if (l->n >= l->cap) {
            int cap = l->cap ? l->cap * 2 : 8;
            int *grown = realloc(l->off, (size_t)cap * sizeof(int));
            if (!grown) continue;
            l->off = grown;
            l->cap = cap;
        }
        off = scg_pool_add(v);
        if (off >= 0) l->off[l->n++] = off;
    }
}

/* A MeshFile line the port does not read: kept in case the instance's group needs its vertices. */
static void scg_note_unread(int inst, const char *file) {
    if (inst < 0 || !file[0]) return;
    if (g_scg_unread_n >= g_scg_unread_cap) {
        int cap = g_scg_unread_cap ? g_scg_unread_cap * 2 : 64;
        ScgUnread *grown = realloc(g_scg_unread, (size_t)cap * sizeof(ScgUnread));
        if (!grown) return;
        g_scg_unread = grown;
        g_scg_unread_cap = cap;
    }
    g_scg_unread[g_scg_unread_n].inst = inst;
    str_copy(g_scg_unread[g_scg_unread_n].file, sizeof(g_scg_unread[0].file), file);
    g_scg_unread_n++;
}

/* The scene's first instance of that name under s (-1: the top level) as the game searches it (sub_5D3370): each
   instance's children before the instance itself. */
static int scg_search(int s, const char *name, const int *first, const int *next, const int *top) {
    int c = s >= 0 ? first[s] : top[0], i = 0;
    while (c >= 0) {
        if (first[c] >= 0) {
            int r = scg_search(c, name, first, next, top);
            if (r >= 0) return r;
        }
        if (!g_sinst[c].dropped && strcasecmp(scg_pool(g_sinst[c].name_off), name) == 0) return c;
        c = s >= 0 ? next[c] : top[++i];
    }
    return -1;
}

static int scg_group_named(const char *name) {
    int i;
    for (i = 0; i < g_scg_n; i++) {
        if (strcmp(g_scg[i].name, name) == 0) return i;
    }
    return -1;
}

static void scg_add_group(int **list, int *n, int g) {
    int i, *grown;
    for (i = 0; i < *n; i++) {
        if ((*list)[i] == g) return;
    }
    grown = realloc(*list, (size_t)(*n + 1) * sizeof(int));
    if (!grown) return;
    *list = grown;
    (*list)[(*n)++] = g;
}

/* The groups take their instances, lights, links and neighbours (sub_5E8C70, after the scene is read); the meshes of
   their instances the port would not read are asked for their vertices alone. */
static void scg_resolve(MeshReq **reqs, int *count) {
    int *first, *next, *last, *top, ntop = 0, i, k, gi;
    if (!g_scg_n) return;
    first = malloc((size_t)(g_sinst_n + 1) * sizeof(int));
    next = malloc((size_t)(g_sinst_n + 1) * sizeof(int));
    last = malloc((size_t)(g_sinst_n + 1) * sizeof(int));
    top = malloc((size_t)(g_sinst_n + 1) * sizeof(int));
    if (!first || !next || !last || !top) {
        free(first);
        free(next);
        free(last);
        free(top);
        return;
    }
    for (i = 0; i < g_sinst_n; i++) first[i] = next[i] = last[i] = -1;
    for (i = 0; i < g_sinst_n; i++) {
        int p = g_sinst[i].parent;
        if (p < 0 || g_sinst[i].dropped) continue;
        if (last[p] >= 0) next[last[p]] = i;
        else first[p] = i;
        last[p] = i;
    }
    /* The scene's lists (sub_5D49D0): the moving top-level instances, then the fixed ones, each in file order. */
    for (k = 1; k >= 0; k--) {
        for (i = 0; i < g_sinst_n; i++) {
            if (g_sinst[i].parent < 0 && !g_sinst[i].dropped && (g_sinst[i].moveable != 0) == k) top[ntop++] = i;
        }
    }
    top[ntop] = -1;
    for (gi = 0; gi < g_scg_n; gi++) {
        ScnGroup *g = &g_scg[gi];
        for (k = 0; k < g->names[SCG_INST].n; k++) {
            int s = ntop ? scg_search(-1, scg_pool(g->names[SCG_INST].off[k]), first, next, top) : -1, p, dup = 0;
            if (s < 0) continue;
            for (p = g_sinst[s].scg_head; p >= 0; p = g_scg_pair[p].next) dup |= g_scg_pair[p].group == gi;
            if (!dup) {
                if (g_scg_pair_n >= g_scg_pair_cap) {
                    int cap = g_scg_pair_cap ? g_scg_pair_cap * 2 : 64;
                    ScgPair *grown = realloc(g_scg_pair, (size_t)cap * sizeof(ScgPair));
                    if (!grown) continue;
                    g_scg_pair = grown;
                    g_scg_pair_cap = cap;
                }
                g_scg_pair[g_scg_pair_n].group = gi;
                g_scg_pair[g_scg_pair_n].next = g_sinst[s].scg_head;
                g_sinst[s].scg_head = g_scg_pair_n++;
                g->members++;
            }
            if (g_sinst[s].parent < 0) g_sinst[s].taken = 1;
        }
        for (k = 0; k < g->names[SCG_LIGHT].n; k++) g->lights += omni_take(scg_pool(g->names[SCG_LIGHT].off[k]));
        for (k = 0; k < g->names[SCG_LINK].n; k++) {
            int o = scg_group_named(scg_pool(g->names[SCG_LINK].off[k]));
            if (o >= 0) scg_add_group(&g->link, &g->nlink, o);
        }
        for (k = 0; k < g->names[SCG_ADJ].n; k++) {
            int o = scg_group_named(scg_pool(g->names[SCG_ADJ].off[k]));
            if (o >= 0) scg_add_group(&g->adj, &g->nadj, o);
        }
    }
    free(first);
    free(next);
    free(last);
    free(top);
    /* The meshes of a group's instances that are not read: their vertices only. */
    for (i = 0; i < g_scg_unread_n; i++) {
        const ScgUnread *u = &g_scg_unread[i];
        MeshReq *q;
        if (g_sinst[u->inst].scg_head < 0 || !req_room(*count)) continue;
        *reqs = g_reqs;
        q = &(*reqs)[*count];
        memset(q, 0, sizeof(*q));
        str_copy(q->file, sizeof(q->file), u->file);
        str_copy(q->name, sizeof(q->name), scg_pool(g_sinst[u->inst].name_off));
        q->flags = MESH_HIDDEN;
        q->obj_type = q->obj_number = q->dyn = q->sky_rec = -1;
        q->sky_own = q->sky_under = -1;
        q->reflect = -1;
        q->inst = u->inst;
        q->game_loads = g_scn_loads;
        q->bounds_only = 1;
        (*count)++;
    }
}

/* A mesh of a group's instance (world vertices): its vertices join each group that took the instance. */
static void scg_points(const GmtMesh *mesh, int inst) {
    int p, i, v;
    if (!g_scg_n || inst < 0 || inst >= g_sinst_n) return;
    for (p = g_sinst[inst].scg_head; p >= 0; p = g_scg_pair[p].next) {
        ScnGroup *g = &g_scg[g_scg_pair[p].group];
        for (i = 0; i < mesh->prim_count; i++) {
            const GmtPrim *prim = &mesh->prims[i];
            if (!prim->verts) continue;
            if (g->npts + prim->vcount > g->ptcap) {
                int cap = g->ptcap ? g->ptcap : 1024;
                float *grown;
                while (cap < g->npts + prim->vcount) cap *= 2;
                grown = realloc(g->pts, (size_t)cap * 3 * sizeof(float));
                if (!grown) continue;
                g->pts = grown;
                g->ptcap = cap;
            }
            for (v = 0; v < prim->vcount; v++) memcpy(g->pts + (size_t)(g->npts + v) * 3, prim->verts + (size_t)v * 8, 3 * sizeof(float));
            g->npts += prim->vcount;
        }
    }
}

/* The ways a mesh of an instance is drawn: by the ordinary list (0) while its top-level instance is in it, and by each
   group that took the instance or one above it (1 + the group). */
static int scg_paths(int inst, int out[SCG_PATHS]) {
    int n = 0, s = inst, p;
    if (!g_scg_n || inst < 0 || inst >= g_sinst_n) {
        out[0] = 0;
        return 1;
    }
    while (g_sinst[s].parent >= 0) s = g_sinst[s].parent;
    if (!g_sinst[s].taken) out[n++] = 0;
    for (s = inst; s >= 0; s = g_sinst[s].parent) {
        for (p = g_sinst[s].scg_head; p >= 0 && n < SCG_PATHS; p = g_scg_pair[p].next) out[n++] = 1 + g_scg_pair[p].group;
    }
    return n;
}

/* The eigenvalues and eigenvectors of a symmetric 3 x 3 matrix by Jacobi's rotations as the game does them (sub_5C8470:
   at most 50 sweeps, a threshold of sum / 45 in the first four, an off-diagonal element dropped from the sixth sweep when
   it no longer changes the diagonal; the rotations made from the identity, no sorting). v's columns: the vectors. */
static void scg_jacobi(double a[3][3], double d[3], double v[3][3]) {
    double b[3], z[3];
    int p, q, j, sweep;
    for (p = 0; p < 3; p++) {
        for (q = 0; q < 3; q++) v[p][q] = p == q ? 1.0 : 0.0;
        b[p] = d[p] = a[p][p];
        z[p] = 0.0;
    }
    for (sweep = 0; sweep < 50; sweep++) {
        double sum = fabs(a[0][1]) + fabs(a[0][2]) + fabs(a[1][2]), tresh;
        if (sum == 0.0) break;
        tresh = sweep < 4 ? sum * (0.2 / 9.0) : 0.0;
        for (p = 0; p < 2; p++) {
            for (q = p + 1; q < 3; q++) {
                double apq = fabs(a[p][q]), g = 100.0 * apq;
                if (sweep > 4 && fabs(d[p]) == fabs(d[p] + g) && fabs(d[q]) == fabs(d[q] + g)) {
                    a[p][q] = 0.0;
                } else if (tresh < apq) {
                    double h = d[q] - d[p], t, c, s, tau;
                    if (fabs(h) == g + fabs(h)) {
                        t = a[p][q] / h;
                    } else {
                        double theta = h / a[p][q] * 0.5;
                        t = 1.0 / (sqrt(theta * theta + 1.0) + fabs(theta));
                        if (theta < 0.0) t = -t;
                    }
                    c = 1.0 / sqrt(t * t + 1.0);
                    s = c * t;
                    tau = s / (c + 1.0);
                    h = t * a[p][q];
                    z[p] -= h;
                    z[q] += h;
                    d[p] -= h;
                    d[q] += h;
                    a[p][q] = 0.0;
#define SCG_ROT(m, i, k, l, n)                         \
    do {                                               \
        double x_ = m[i][k], y_ = m[l][n];             \
        m[i][k] = x_ - (tau * x_ + y_) * s;            \
        m[l][n] = y_ + (x_ - tau * y_) * s;            \
    } while (0)
                    for (j = 0; j < p; j++) SCG_ROT(a, j, p, j, q);
                    for (j = p + 1; j < q; j++) SCG_ROT(a, p, j, j, q);
                    for (j = q + 1; j < 3; j++) SCG_ROT(a, p, j, q, j);
                    for (j = 0; j < 3; j++) SCG_ROT(v, j, p, j, q);
#undef SCG_ROT
                }
            }
        }
        for (p = 0; p < 3; p++) {
            b[p] += z[p];
            d[p] = b[p];
            z[p] = 0.0;
        }
    }
}

/* A group's bounds from its vertices (sub_5CE060). */
static void scg_bound(ScnGroup *g) {
    static const int tri[6][3] = {{0, 1, 5}, {1, 2, 6}, {2, 3, 7}, {3, 0, 4}, {7, 4, 5}, {2, 1, 0}};
    double sx = 0, sy = 0, sz = 0, sxx = 0, syy = 0, szz = 0, sxy = 0, sxz = 0, syz = 0, inv, c[3][3], d[3], v[3][3];
    double lo[3] = {1e12, 1e12, 1e12}, hi[3] = {-1e12, -1e12, -1e12}, r2 = 0.0, ax[3][3], mid[3];
    int i, k, j;
    g->bounded = 0;
    if (g->npts <= 0) return;
    for (i = 0; i < g->npts; i++) {
        const float *p = g->pts + (size_t)i * 3;
        double x = p[0], y = p[1], z = p[2];
        sxx += x * x;
        syy += y * y;
        szz += z * z;
        sxy += y * x;
        sxz += z * x;
        syz += z * y;
        sx += x;
        sy += y;
        sz += z;
    }
    inv = 1.0 / (double)g->npts;
    c[0][0] = inv * sxx - sx * inv * (sx * inv);
    c[0][1] = c[1][0] = inv * sxy - inv * sy * (sx * inv);
    c[0][2] = c[2][0] = inv * sxz - inv * sz * (sx * inv);
    c[1][1] = inv * syy - inv * sy * (inv * sy);
    c[1][2] = c[2][1] = inv * syz - inv * sz * (inv * sy);
    c[2][2] = inv * szz - inv * sz * (inv * sz);
    scg_jacobi(c, d, v);
    /* The box's axes: the vectors (rows); each vertex along them. */
    for (k = 0; k < 3; k++) {
        for (j = 0; j < 3; j++) ax[k][j] = v[j][k];
    }
    for (i = 0; i < g->npts; i++) {
        const float *p = g->pts + (size_t)i * 3;
        for (k = 0; k < 3; k++) {
            double t = ax[k][0] * p[0] + ax[k][1] * p[1] + ax[k][2] * p[2];
            if (t < lo[k]) lo[k] = t;
            if (t > hi[k]) hi[k] = t;
        }
    }
    {
        /* The corners (x, y, z along the axes): 0 (+ - -), 1 (+ - +), 2 (- - +), 3 (- - -), 4 (+ + -), 5 (+ + +), 6 (- + +),
           7 (- + -). */
        static const int sgn[8][3] = {{1, 0, 0}, {1, 0, 1}, {0, 0, 1}, {0, 0, 0}, {1, 1, 0}, {1, 1, 1}, {0, 1, 1}, {0, 1, 0}};
        for (i = 0; i < 8; i++) {
            for (j = 0; j < 3; j++) {
                double w = 0.0;
                for (k = 0; k < 3; k++) w += (sgn[i][k] ? hi[k] : lo[k]) * ax[k][j];
                g->corner[i][j] = (float)w;
            }
        }
    }
    for (k = 0; k < 3; k++) mid[k] = (lo[k] + hi[k]) * 0.5;
    for (j = 0; j < 3; j++) g->centre[j] = (float)(ax[0][j] * mid[0] + ax[1][j] * mid[1] + ax[2][j] * mid[2]);
    for (i = 0; i < g->npts; i++) {
        const float *p = g->pts + (size_t)i * 3;
        double dx = g->centre[0] - p[0], dy = g->centre[1] - p[1], dz = g->centre[2] - p[2], e = dx * dx + dy * dy + dz * dz;
        if (e >= r2) r2 = e;
    }
    g->radius = (float)sqrt(r2);
    for (i = 0; i < 6; i++) {
        const float *a = g->corner[tri[i][0]], *b = g->corner[tri[i][1]], *cc = g->corner[tri[i][2]];
        double e1[3], e2[3], n[3], l;
        for (j = 0; j < 3; j++) {
            e1[j] = (double)b[j] - a[j];
            e2[j] = (double)cc[j] - b[j];
        }
        n[0] = e1[1] * e2[2] - e1[2] * e2[1];
        n[1] = e1[2] * e2[0] - e1[0] * e2[2];
        n[2] = e1[0] * e2[1] - e1[1] * e2[0];
        l = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        l = l > 0.0 ? 1.0 / l : 0.0;
        for (j = 0; j < 3; j++) g->plane[i][j] = (float)(n[j] * l);
        g->plane[i][3] = -(g->plane[i][0] * a[0] + g->plane[i][1] * a[1] + g->plane[i][2] * a[2]);
    }
    g->bounded = 1;
}

static void scg_bounds(void) {
    int i;
    for (i = 0; i < g_scg_n; i++) {
        scg_bound(&g_scg[i]);
        free(g_scg[i].pts);
        g_scg[i].pts = 0;
        g_scg[i].npts = g_scg[i].ptcap = 0;
    }
}

static float scg_d2(const ScnGroup *g, const float p[3]) {
    float dx = p[0] - g->centre[0], dy = p[1] - g->centre[1], dz = p[2] - g->centre[2];
    return dz * dz + (dy * dy + dx * dx);
}

/* The camera in front of the box's six faces (each facing in). */
static int scg_inside(const ScnGroup *g, const float p[3]) {
    int k;
    if (!g->bounded) return 0;
    for (k = 0; k < 6; k++) {
        if (g->plane[k][0] * p[0] + g->plane[k][2] * p[2] + g->plane[k][1] * p[1] + g->plane[k][3] < 0.0f) return 0;
    }
    return 1;
}

/* The current group for a camera (sub_5CEDC0). */
static void scg_current(const float eye[3]) {
    float best_d = 1.0e12f;
    int best = -1, i;
    if (g_scg_cur >= 0) {
        const ScnGroup *c = &g_scg[g_scg_cur];
        if (c->bounded && c->radius * c->radius > scg_d2(c, eye)) return;
        if (c->nadj > 0) {
            for (i = 0; i < c->nadj; i++) {
                const ScnGroup *g = &g_scg[c->adj[i]];
                float d2 = scg_d2(g, eye);
                if (g->bounded && d2 < best_d && scg_inside(g, eye)) {
                    best_d = d2;
                    best = c->adj[i];
                }
            }
            g_scg_cur = best;
            return;
        }
    }
    for (i = 0; i < g_scg_n; i++) {
        const ScnGroup *g = &g_scg[i];
        float d2;
        if ((g->flags & SCG_STORAGE) || !g->bounded) continue;
        d2 = scg_d2(g, eye);
        if (g->radius * g->radius > d2 && d2 < best_d && scg_inside(g, eye)) {
            best_d = d2;
            best = i;
        }
    }
    g_scg_cur = best;
}

/* The groups a view draws, and how many times (sub_5EAB50). */
static void scg_view(const float eye[3]) {
    int i, m = g_scg_method & 0x3000;
    g_scg_twice = 0;
    if (!g_scg_n || !g_scg_on) return;
    memset(g_scg_on, 0, (size_t)g_scg_n);
    if (!m) return;
    if (m == 0x1000) {
        scg_current(eye);
        if (g_scg_cur >= 0) {
            const ScnGroup *c = &g_scg[g_scg_cur];
            g_scg_on[g_scg_cur]++;
            for (i = 0; i < c->nlink; i++) g_scg_on[c->link[i]]++;
        }
    }
    if (m != 0x1000 || g_scg_cur < 0) {
        for (i = 0; i < g_scg_n; i++) {
            if (!(g_scg[i].flags & SCG_STORAGE)) g_scg_on[i]++;
        }
    }
    for (i = 0; i < g_scg_n; i++) {
        if (g_scg_on[i] > g_scg_twice) g_scg_twice = g_scg_on[i];
    }
    if (g_scg_twice < 2) g_scg_twice = 0;
    if (m == 0x1000 && g_scg_cur != g_scg_said) {
        /* Said in the log whenever the current group changes (tests). */
        char line[120];
        g_scg_said = g_scg_cur;
        snprintf(line, sizeof(line), "groups: current %s at (%.1f %.1f %.1f)", g_scg_cur >= 0 ? g_scg[g_scg_cur].name : "none", eye[0], eye[1], eye[2]);
        glview_log(line);
    }
}

/* The reflection mapper whose map a view draws (1 + its index; 0 an ordinary view, spec_scene_reflets 5.4): such a view
   draws only that mapper's lots (scg -(1 + its index): the Reflect meshes of its Reflector instances), an ordinary view
   never draws them. */
static int g_refl_draw;

/* How many times this view draws a lot (0: not at all). */
static int scg_times(const Batch *b) {
    if (b->scg < 0 || g_refl_draw) return b->scg == -g_refl_draw;
    return b->scg && g_scg_on ? g_scg_on[b->scg - 1] : 1;
}

/* A lot this view does not draw: VisGroups outside the run's mask, or its group not drawn. */
static int lot_off(const Batch *b) {
    return (b->vis & ~g_run_mask) || !scg_times(b);
}

/* ---- ReflectionMapper= (spec_scene_reflets 5.4: sub_5DF950 reads the block, sub_5EDCB0 / sub_5ED800 make the mapper
   and its views, sub_5ED0D0 its map, sub_5ED430 its reflectors, sub_5ED490 renders it before each view, sub_58D060
   gives WORLDREF its car) ----
   A block's first part (until TrackingIns, which ends it) gives Type (PLANAR, SPHERICAL, CUBIC: the default), the side
   TextureSize (32; a power of 2), UpdateRate (s of real time, 1) and StaticSwitch (the radius, 1 m); then each
   Reflector= line names an instance read before it. The map is a render target named RMAP<rank, %03d>TEX: a material
   of the scene or of a car takes it by that texture name (2D for PLANAR and SPHERICAL, a cube for CUBIC). Before each
   view, once its UpdateRate has run, a mapper that follows a moving instance (TrackingIns of a Moveable one, or
   WORLDREF's car), a PLANAR one, or one never drawn is drawn again: at its centre (the instance's place; the origin
   without one) if the camera is within StaticSwitch of it (a PLANAR one: from the main camera, through the scene's
   plane), with only the Reflect meshes of its Reflector instances whose sphere meets its own (radius: its views' far
   plane x sqrt 2 x tan of half their field), whatever their LOD: CUBIC six views of 90.005 degrees (Direct3D's faces,
   planes 0.3 to 2 000 m, grey 0x808080), SPHERICAL one of 170 x 170 degrees along +z (1 to 1 000 m, grey), PLANAR the
   main camera's (black). The maps are kept from one track to the next (a car may still hold one), by rank. */
enum { RMAP_PLANAR = 16, RMAP_SPHERICAL = 32, RMAP_CUBIC = 64 };
typedef struct RmapName {
    char name[64];
    int before; /* instances read before its line: the ones it may find */
} RmapName;
typedef struct Mapper {
    char name[64];
    int type, size;
    float rate, radius;      /* UpdateRate (s), StaticSwitch (m) */
    int head;                /* the block's first part is being read (until TrackingIns) */
    RmapName track;          /* TrackingIns */
    int track_inst;          /* its instance, -1 none */
    RmapName *rname;
    int rname_n, rname_cap;
    int *refl;               /* its Reflector instances (each once) */
    int refl_n;
    float center[3], reach;
    int drawn;               /* drawn once (the game's flag 2) */
    uint64_t last_us;        /* its timer's start (real time) */
    int ok;                  /* its map was made */
} Mapper;
typedef struct RmapMap {
    int type, size;
    GlTarget face[6];        /* CUBIC: the six faces; PLANAR, SPHERICAL: face[0] */
    unsigned cube;           /* CUBIC: the cube the materials read */
} RmapMap;
static Mapper *g_rmap;
static int g_rmap_n, g_rmap_cap, g_rmap_swallow = -1;
static RmapMap *g_rmap_map; /* by rank, kept for the run */
static int g_rmap_map_n;
static float g_rmap_car[3];
static int g_rmap_car_on, g_rmap_car_given;

static int rmap_new(const char *name) {
    Mapper *m;
    if (g_rmap_n >= g_rmap_cap) {
        int cap = g_rmap_cap ? g_rmap_cap * 2 : 4;
        Mapper *grown = realloc(g_rmap, (size_t)cap * sizeof(Mapper));
        if (!grown) return -1;
        g_rmap = grown;
        g_rmap_cap = cap;
    }
    m = &g_rmap[g_rmap_n];
    memset(m, 0, sizeof(*m));
    str_copy(m->name, sizeof(m->name), name);
    m->type = RMAP_CUBIC;
    m->size = 32;
    m->rate = 1.0f;
    m->radius = 1.0f;
    m->head = 1;
    m->track_inst = -1;
    return g_rmap_n++;
}

/* A name as a value: trimmed, without its parentheses. */
static char *rmap_word(char *v) {
    char *s = str_trim(v);
    size_t n;
    if (*s == '(') s = str_trim(s + 1);
    n = strlen(s);
    if (n && s[n - 1] == ')') s[n - 1] = 0;
    return str_trim(s);
}

/* One line of a mapper's block, or of the lines its reader takes past a block without TrackingIns. */
static void rmap_line(int k, const char *p) {
    Mapper *m;
    char v[96];
    float f;
    if (k < 0 || k >= g_rmap_n) return;
    m = &g_rmap[k];
    if (m->head) {
        if (scn_value(p, "Type", v, sizeof(v))) {
            const char *t = rmap_word(v);
            if (strcasecmp(t, "PLANAR") == 0) m->type = RMAP_PLANAR;
            else if (strcasecmp(t, "SPHERICAL") == 0) m->type = RMAP_SPHERICAL;
            else if (strcasecmp(t, "CUBIC") == 0) m->type = RMAP_CUBIC;
        }
        if (scn_floats(p, "TextureSize", &f, 1) == 1) m->size = file_ftoi(f);
        if (scn_floats(p, "UpdateRate", &f, 1) == 1) m->rate = f;
        if (scn_floats(p, "StaticSwitch", &f, 1) == 1) m->radius = f;
        if (scn_value(p, "TrackingIns", v, sizeof(v))) {
            str_copy(m->track.name, sizeof(m->track.name), rmap_word(v));
            m->track.before = g_sinst_n;
            m->head = 0;
        }
        return;
    }
    if (scn_value(p, "Reflector", v, sizeof(v))) {
        if (m->rname_n >= m->rname_cap) {
            int cap = m->rname_cap ? m->rname_cap * 2 : 8;
            RmapName *grown = realloc(m->rname, (size_t)cap * sizeof(RmapName));
            if (!grown) return;
            m->rname = grown;
            m->rname_cap = cap;
        }
        str_copy(m->rname[m->rname_n].name, sizeof(m->rname[0].name), rmap_word(v));
        m->rname[m->rname_n].before = g_sinst_n;
        m->rname_n++;
    }
}

/* The instance of that name among the first `before` read (file order), -1 none. */
static int rmap_find(const char *name, int before) {
    int i;
    if (!name[0]) return -1;
    for (i = 0; i < before && i < g_sinst_n; i++) {
        if (strcasecmp(scg_pool(g_sinst[i].name_off), name) == 0) return i;
    }
    return -1;
}

static int rmap_pow2(int v) {
    return v > 0 && v <= 4096 && (v & (v - 1)) == 0;
}

/* After the scene's read: the instances the mappers name, and their maps (made by rank, kept for the run). The map
   texture goes into the scene's table under RMAPnnnTEX (frame 0 and -1 for a 2D map and a stage's map, "cube" for a
   cube), where a material of the scene, or a car's through the scene's names (track_borrow_tex), finds it. */
static int tex_room(void);
/* Port tool (test word "rmaptest"): a scene without a mapper gets the one a test SCN would give (WORLDREF, CUBIC 128,
   UpdateRate 0.2 s, StaticSwitch 3 000 m, the grandstands and pit walls as Reflector instances, their meshes taken as
   Reflect=True), so that a machine is tried on the installed tracks without writing a file of the game. */
static int g_rmap_test;
void track_rmap_test(int on) {
    g_rmap_test = on;
}

static void rmap_test_mapper(void) {
    int k, i;
    if (!g_rmap_test || g_rmap_n) return;
    k = rmap_new("WORLDREF");
    if (k < 0) return;
    g_rmap[k].size = 128;
    g_rmap[k].rate = 0.2f;
    g_rmap[k].radius = 3000.0f;
    g_rmap[k].head = 0;
    for (i = 0; i < g_sinst_n; i++) {
        const char *n = scg_pool(g_sinst[i].name_off);
        if (strncasecmp(n, "GSTAND", 6) != 0 && strncasecmp(n, "PITWALL", 7) != 0) continue;
        if (g_rmap[k].rname_n >= g_rmap[k].rname_cap) {
            int cap = g_rmap[k].rname_cap ? g_rmap[k].rname_cap * 2 : 8;
            RmapName *grown = realloc(g_rmap[k].rname, (size_t)cap * sizeof(RmapName));
            if (!grown) return;
            g_rmap[k].rname = grown;
            g_rmap[k].rname_cap = cap;
        }
        str_copy(g_rmap[k].rname[g_rmap[k].rname_n].name, sizeof(g_rmap[k].rname[0].name), n);
        g_rmap[k].rname[g_rmap[k].rname_n++].before = g_sinst_n;
    }
}

static void rmap_resolve(void) {
    int k, i;
    rmap_test_mapper();
    for (k = 0; k < g_rmap_n; k++) {
        Mapper *m = &g_rmap[k];
        RmapMap *mp;
        char name[32], line[300];
        int faces = m->type == RMAP_CUBIC ? 6 : 1, f, made = 1;
        m->track_inst = rmap_find(m->track.name, m->track.before);
        free(m->refl);
        m->refl = m->rname_n ? malloc((size_t)m->rname_n * sizeof(int)) : 0;
        m->refl_n = 0;
        for (i = 0; i < m->rname_n && m->refl; i++) {
            int s = rmap_find(m->rname[i].name, m->rname[i].before), j;
            if (s < 0) {
                snprintf(line, sizeof(line), "reflection mapper %s: Reflector %s: Invalid reflector instance pointer", m->name, m->rname[i].name);
                glview_log(line);
                continue;
            }
            for (j = 0; j < m->refl_n && m->refl[j] != s; j++) {
            }
            if (j == m->refl_n) m->refl[m->refl_n++] = s;
        }
        /* Its views' reach (sub_5ED800: far x sqrt(tan^2 fx/2 + tan^2 fy/2), the largest of its views). */
        if (m->type == RMAP_CUBIC) m->reach = 2000.0f * sqrtf(2.0f) * tanf(0.5f * 1.5708897f);
        else if (m->type == RMAP_SPHERICAL) m->reach = 1000.0f * sqrtf(2.0f) * tanf(0.5f * 2.967236f);
        else m->reach = 1e30f;
        if (m->size <= 0) continue; /* no map (sub_5DF950 makes one for a size above 0) */
        if (!rmap_pow2(m->size)) {
            /* sub_5D0D80: "Texture %s is not power of 2 size", "Error creating reflection mapper": the block's read
               fails, so does the scene's (sub_5E0AF0 stops, sub_5E0FF0, sub_5EA4F0 "Error initializing scene file"),
               and the session's load stops there (sub_4900B0 "CUBE error loading scene file", sub_463B40). */
            snprintf(line, sizeof(line), "reflection mapper %s: Texture RMAP%03dTEX is not power of 2 size (%d): Error creating reflection mapper %s", m->name,
                     k, m->size, m->name);
            glview_log(line);
            g_scn.rmap_fail = 1;
            continue;
        }
        if (k >= g_rmap_map_n) {
            RmapMap *grown = realloc(g_rmap_map, (size_t)(k + 1) * sizeof(RmapMap));
            if (!grown) continue;
            memset(grown + g_rmap_map_n, 0, (size_t)(k + 1 - g_rmap_map_n) * sizeof(RmapMap));
            g_rmap_map = grown;
            g_rmap_map_n = k + 1;
        }
        mp = &g_rmap_map[k];
        if (mp->type != m->type || mp->size != m->size) {
            /* Another kind of map at this rank: the targets made again (a car may still hold the cube: kept). */
            for (f = 0; f < 6; f++) {
                if (mp->face[f].tex) gfx_target_free(&mp->face[f]);
            }
            mp->type = m->type;
            mp->size = m->size;
        }
        for (f = 0; f < faces; f++) {
            if (!mp->face[f].tex && !gfx_target_create(&mp->face[f], m->size, m->size, 1)) made = 0;
        }
        if (!made) {
            snprintf(line, sizeof(line), "reflection mapper %s: Error allocating reflection mapper target surface", m->name);
            glview_log(line);
            continue;
        }
        /* The cube made at once (blank until its first drawing), so that the materials hold it. */
        if (m->type == RMAP_CUBIC && !mp->cube) mp->cube = gfx_cube_from_targets(0, 0, m->size);
        m->ok = 1;
        /* Its timer starts with it (sub_5ECFF0), at the scene's load: the first frame finds it due. */
        m->last_us = thread_now_us();
        snprintf(name, sizeof(name), "RMAP%03dTEX", k);
        {
            static const char *const kinds2d[3] = {"0", "-1", "s"};
            int n = m->type == RMAP_CUBIC ? 1 : 3, j;
            for (j = 0; j < n && tex_room(); j++) {
                tex_key(name, m->type == RMAP_CUBIC ? "cube" : kinds2d[j], g_tex_name[g_tex_count], sizeof(g_tex_name[0]));
                g_tex[g_tex_count++] = m->type == RMAP_CUBIC ? mp->cube : mp->face[0].tex;
            }
        }
        snprintf(line, sizeof(line), "reflection mapper %s: %s %dx%d (%s), UpdateRate %.3f s, StaticSwitch %.2f m, TrackingIns %s, %d reflector(s) of %d named",
                 m->name, m->type == RMAP_CUBIC ? "CUBIC" : m->type == RMAP_SPHERICAL ? "SPHERICAL" : "PLANAR", m->size, m->size, name, m->rate,
                 m->radius, m->track_inst >= 0 ? m->track.name : "none", m->refl_n, m->rname_n);
        glview_log(line);
    }
}

/* The mappers' ways of drawing a mesh of an instance (lot keys scg -(1 + k)): those whose Reflector it is. */
static int rmap_paths(int inst, int *out, int room) {
    int k, j, n = 0;
    for (k = 0; k < g_rmap_n && n < room; k++) {
        const Mapper *m = &g_rmap[k];
        if (!m->ok) continue;
        for (j = 0; j < m->refl_n; j++) {
            if (m->refl[j] == inst) {
                out[n++] = -(1 + k);
                break;
            }
        }
    }
    return n;
}

/* A mapper's map in use (track_unload and the borrowers keep it: it is the run's). */
static int rmap_tex(unsigned tex) {
    int k, f;
    for (k = 0; tex && k < g_rmap_map_n; k++) {
        if (g_rmap_map[k].cube == tex) return 1;
        for (f = 0; f < 6; f++) {
            if (g_rmap_map[k].face[f].tex == tex) return 1;
        }
    }
    return 0;
}

static void rmap_clear(void) {
    int k;
    for (k = 0; k < g_rmap_n; k++) {
        free(g_rmap[k].rname);
        free(g_rmap[k].refl);
    }
    g_rmap_n = 0;
    g_rmap_swallow = -1;
    g_rmap_car_on = g_rmap_car_given = 0;
}

void track_mapper_follow(const float pos[3]) {
    g_rmap_car_on = pos != 0;
    if (pos) g_rmap_car_given = 1;
    if (pos) memcpy(g_rmap_car, pos, sizeof(g_rmap_car));
}

int track_mappers(void) {
    return g_rmap_n;
}

int track_planar_mapper(void) {
    int k;
    for (k = 0; k < g_rmap_n; k++) {
        if (g_rmap[k].type == RMAP_PLANAR && g_rmap[k].ok) return 1;
    }
    return 0;
}

/* Port tool (test word "rmapshow"): the maps' pictures shown over the HUD. */
static int g_rmap_show;
void track_rmap_show(int on) {
    g_rmap_show = on;
}

int track_rmap_faces(int k, unsigned out[6]) {
    int f, n;
    if (!g_rmap_show || k < 0 || k >= g_rmap_n || !g_rmap[k].ok || k >= g_rmap_map_n) return 0;
    n = g_rmap[k].type == RMAP_CUBIC ? 6 : 1;
    for (f = 0; f < n; f++) out[f] = g_rmap_map[k].face[f].tex;
    return n;
}

/* A mapper's map drawn now (sub_5ED490's end): its view(s) into its target(s), only its lots (g_refl_draw). */
static void rmap_render(int k, const float eye[3], const float target[3], const float up[3], float fov_y, float near_plane,
                        float far_plane) {
    /* Direct3D's faces (+x, -x, +y, -y, +z, -z): the axis looked along and the view's up (sub_5ED800's angles). */
    static const float k_dir[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    static const float k_up[6][3] = {{0, 1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {0, 1, 0}, {0, 1, 0}};
    const Mapper *m = &g_rmap[k];
    RmapMap *mp = &g_rmap_map[k];
    int n = m->size, f;
    g_refl_draw = k + 1;
    if (m->type == RMAP_CUBIC) {
        for (f = 0; f < 6; f++) {
            float t[3] = {m->center[0] + k_dir[f][0], m->center[1] + k_dir[f][1], m->center[2] + k_dir[f][2]};
            glview_target_bind(&mp->face[f], 0);
            track_set_lens(1.5708897f * 57.29578f, 0.3f);
            track_set_view_range(2000.0f, 1.0f);
            track_set_camera_up(k_up[f]);
            track_draw(0, 0, (float)n, (float)n, m->center, t, 0, 0);
        }
        glview_target_bind(0, 0);
        mp->cube = gfx_cube_from_targets(mp->cube, mp->face, n);
    } else if (m->type == RMAP_SPHERICAL) {
        static const float k_y[3] = {0, 1, 0};
        float t[3] = {m->center[0], m->center[1], m->center[2] + 1.0f};
        glview_target_bind(&mp->face[0], 0);
        track_set_lens(2.967236f * 57.29578f, 1.0f);
        track_set_view_range(1000.0f, 1.0f);
        track_set_camera_up(k_y);
        track_draw(0, 0, (float)n, (float)n, m->center, t, 0, 0);
        glview_target_bind(0, 0);
    } else if (spin_scene_plane() || g_scn.plane_on) {
        /* PLANAR (mode 2: the reflected copies alone): the main camera through the scene's plane (the last read: a car's
           GEN after the track's SCN), the picture turned over sideways as the copies' would be. */
        const float *pl = spin_scene_plane() ? spin_scene_plane() : g_scn.plane;
        float e2[3], t2[3], u2[3], de = 2.0f * (pl[0] * eye[0] + pl[1] * eye[1] + pl[2] * eye[2] + pl[3]);
        float dt = 2.0f * (pl[0] * target[0] + pl[1] * target[1] + pl[2] * target[2] + pl[3]);
        float du = 2.0f * (pl[0] * up[0] + pl[1] * up[1] + pl[2] * up[2]);
        int c;
        for (c = 0; c < 3; c++) {
            e2[c] = eye[c] - de * pl[c];
            t2[c] = target[c] - dt * pl[c];
            u2[c] = up[c] - du * pl[c];
        }
        glview_target_bind(&mp->face[0], 1);
        track_set_lens(fov_y, near_plane);
        track_set_view_range(far_plane, 1.0f);
        track_set_camera_up(u2);
        track_draw(0, 0, (float)n, (float)n, e2, t2, 0, 0);
        glview_target_bind(0, 0);
    } else {
        /* PLANAR without a plane: mode 2 draws the copies through the scene's reflection, the identity without a
           plane: the reflectors as the main camera sees them, their culling turned over (the back faces shown). */
        glview_target_bind(&mp->face[0], 0);
        glview_scene_flip(1);
        track_set_lens(fov_y, near_plane);
        track_set_view_range(far_plane, 1.0f);
        track_set_camera_up(up);
        track_draw(0, 0, (float)n, (float)n, eye, target, 0, 0);
        glview_scene_flip(0);
        glview_target_bind(0, 0);
    }
    g_refl_draw = 0;
}

void track_mappers_frame(const float eye[3], const float target[3], const float up[3], float fov_y, float near_plane, float far_plane) {
    static unsigned targets_epoch;
    uint64_t now;
    int k;
    if (!g_loaded || !g_rmap_n) return;
    now = thread_now_us();
    if (gfx_targets_epoch() != targets_epoch) {
        /* The targets' pictures lost (the PC's device made again: its faces and cube cleared): a still mapper, drawn
           once, is drawn again at its timer's next turn, as the moving ones are. */
        targets_epoch = gfx_targets_epoch();
        for (k = 0; k < g_rmap_n; k++) g_rmap[k].drawn = 0;
    }
    for (k = 0; k < g_rmap_n; k++) {
        Mapper *m = &g_rmap[k];
        int car = 0, moving;
        if (!m->ok || k >= g_rmap_map_n) continue;
        /* WORLDREF has its car before the game's first picture (the cars are put on the track, sub_58D060, during the
           session's load); the port puts its field there a few frames in: WORLDREF waits for its first car. */
        if (!g_rmap_car_given && strcasecmp(m->name, "WORLDREF") == 0) continue;
        /* Its real-time timer, started with the mapper at the scene's load (sub_5ECFF0; sub_5E4630 / sub_5E4750): once
           UpdateRate has run since it started, it starts again (~Reflection Map Seconds: at most that often, the
           console's cost). */
        if (!m->last_us) m->last_us = now;
        if ((double)(now - m->last_us) < (double)fmaxf(m->rate, port_value(PORT_RMAP_SECONDS)) * 1e6) continue;
        m->last_us = now;
        /* WORLDREF follows the car of the last display mode change to 0 or 2 (sub_58D060): a moving instance. */
        car = g_rmap_car_on && strcasecmp(m->name, "WORLDREF") == 0;
        moving = car || (m->track_inst >= 0 && g_sinst[m->track_inst].moveable);
        if (!moving && m->type != RMAP_PLANAR && m->drawn) continue;
        if (m->type == RMAP_PLANAR) {
            /* The main view's sphere (its whole frustum): every reflector it may show. */
            memcpy(m->center, eye, sizeof(m->center));
            m->reach = 1e30f;
        } else {
            float d[3];
            int c;
            if (car) {
                memcpy(m->center, g_rmap_car, sizeof(m->center));
            } else if (m->track_inst >= 0) {
                /* The instance's place (sub_5ECD60 keeps the instance; sub_5ED490 takes its place): its first mesh's
                   origin as posed at its load, riding with its free object if it is one; an instance whose meshes the
                   port does not read: its Pos, else the middle of its meshes. */
                const ScnInst *si = &g_sinst[m->track_inst];
                float op[3], orot[9];
                if (si->obj >= 0 && objects_pose_drawn(si->obj, op, orot)) {
                    for (c = 0; c < 3; c++)
                        m->center[c] = op[c] + si->obj_off[0] * orot[c] + si->obj_off[1] * orot[3 + c] + si->obj_off[2] * orot[6 + c];
                } else if (si->place_req >= 0) {
                    memcpy(m->center, si->place, sizeof(m->center));
                } else {
                    for (c = 0; c < 3; c++) m->center[c] = si->own ? si->local[9 + c] : 0.5f * (si->ext_lo[c] + si->ext_hi[c]);
                }
            }
            /* Drawn only with the camera within StaticSwitch of its centre. */
            for (c = 0; c < 3; c++) d[c] = m->center[c] - eye[c];
            if (m->radius * m->radius < d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) continue;
        }
        {
            /* Its cost, said in the log every 50 maps (port tool: the console's line, ~Reflection Map Seconds). */
            static unsigned drawn_n;
            static double drawn_ms, worst_ms;
            uint64_t t0 = thread_now_us();
            double ms;
            /* the "perf" lines' zone of the reflections (gfx_gpu_zone) */
            int zone = gfx_gpu_zone(GFX_ZONE_REFLECTIONS);
            rmap_render(k, eye, target, up, fov_y, near_plane, far_plane);
            gfx_gpu_zone(zone);
            ms = (double)(thread_now_us() - t0) * 1e-3;
            drawn_ms += ms;
            if (ms > worst_ms) worst_ms = ms;
            if (++drawn_n % 50u == 0u) {
                char line[160];
                snprintf(line, sizeof(line), "reflection mappers: %u maps drawn, %.2f ms each on average (the last 50), worst %.2f ms",
                         drawn_n, drawn_ms / 50.0, worst_ms);
                glview_log(line);
                drawn_ms = worst_ms = 0;
            }
        }
        if (!m->drawn) {
            /* Said once in the log (tests). */
            char line[200];
            snprintf(line, sizeof(line), "reflection mapper %s: first drawn at (%.1f %.1f %.1f)%s", m->name, m->center[0], m->center[1], m->center[2],
                     car ? ", following WORLDREF's car" : "");
            glview_log(line);
        }
        m->drawn = 1;
    }
}

/* A lot of the mapper being drawn: its mesh's sphere (carried by mv, a Dyn's matrix; 0 for the fixed scene) meets the
   mapper's (sub_5ED490). */
static int rmap_lot_in(const Batch *b, const float *mv) {
    const Mapper *m;
    float c[3], dx, dy, dz, r;
    int k;
    if (g_refl_draw <= 0 || g_refl_draw > g_rmap_n) return 0;
    m = &g_rmap[g_refl_draw - 1];
    if (b->rs[3] > 0.0f) {
        for (k = 0; k < 3; k++) c[k] = mv ? mv[k] * b->rs[0] + mv[4 + k] * b->rs[1] + mv[8 + k] * b->rs[2] + mv[12 + k] : b->rs[k];
        r = b->rs[3];
    } else {
        memcpy(c, b->c, sizeof(c));
        r = sqrtf(b->e[0] * b->e[0] + b->e[1] * b->e[1] + b->e[2] * b->e[2]);
    }
    dx = c[0] - m->center[0];
    dy = c[1] - m->center[1];
    dz = c[2] - m->center[2];
    r += m->reach;
    return dx * dx + dy * dy + dz * dz < r * r;
}

/* The groups as the load left them, said in the log (tests). */
static void scg_log(void) {
    int i, k, taken = 0;
    char line[600];
    for (i = 0; i < g_sinst_n; i++) taken += g_sinst[i].taken;
    snprintf(line, sizeof(line), "groups: %d groups, GroupMethod %s, %d top-level instances taken from the ordinary list", g_scg_n,
             g_scn.group_method == 0x2000 ? "Dynamic" : g_scn.group_method == 0x1000 ? "LinkSingle" : "none", taken);
    glview_log(line);
    for (i = 0; i < g_scg_n; i++) {
        const ScnGroup *g = &g_scg[i];
        size_t n;
        /* The box's diagonal, corner 3 (- - -) to corner 5 (+ + +). */
        float dx = g->corner[5][0] - g->corner[3][0], dy = g->corner[5][1] - g->corner[3][1], dz = g->corner[5][2] - g->corner[3][2];
        n = (size_t)snprintf(line, sizeof(line), "group %s: %s, %d instances, %d lights taken, centre (%.2f %.2f %.2f), radius %.2f, diagonal %.2f, links",
                             g->name, g->flags & SCG_STORAGE ? "STORAGE" : g->flags & SCG_INSTANCE ? "INSTANCE" : "no type", g->members, g->lights,
                             g->centre[0], g->centre[1], g->centre[2], g->radius, sqrtf(dx * dx + dy * dy + dz * dz));
        for (k = 0; k < g->nlink && n < sizeof(line) - 40; k++) n += (size_t)snprintf(line + n, sizeof(line) - n, " %s", g_scg[g->link[k]].name);
        if (n < sizeof(line) - 20) n += (size_t)snprintf(line + n, sizeof(line) - n, ", adjacent");
        for (k = 0; k < g->nadj && n < sizeof(line) - 40; k++) n += (size_t)snprintf(line + n, sizeof(line) - n, " %s", g_scg[g->adj[k]].name);
        if (!g->bounded && n < sizeof(line) - 20) snprintf(line + n, sizeof(line) - n, " (no vertex: never current)");
        glview_log(line);
    }
}

/* The names go once the groups have taken what they name; the bounds once made. */
static void scg_names_free(void) {
    int i, k;
    for (i = 0; i < g_scg_n; i++) {
        for (k = 0; k < SCG_LISTS; k++) {
            free(g_scg[i].names[k].off);
            memset(&g_scg[i].names[k], 0, sizeof(ScgNames));
        }
    }
    free(g_scg_pool);
    g_scg_pool = 0;
    g_scg_pool_n = g_scg_pool_cap = 0;
    free(g_scg_unread);
    g_scg_unread = 0;
    g_scg_unread_n = g_scg_unread_cap = 0;
}

static void scg_free(void) {
    int i;
    scg_names_free();
    for (i = 0; i < g_scg_n; i++) {
        free(g_scg[i].link);
        free(g_scg[i].adj);
        free(g_scg[i].pts);
    }
    free(g_scg);
    free(g_scg_pair);
    free(g_scg_on);
    g_scg = 0;
    g_scg_pair = 0;
    g_scg_on = 0;
    g_scg_n = g_scg_cap = g_scg_pair_n = g_scg_pair_cap = 0;
    g_scg_cur = -1;
    g_scg_said = -2;
    g_scg_twice = 0;
}

void track_group_method(int method) {
    if (method == 0x1000 || method == 0x2000) g_scg_method = method;
}

/* A new Dyn, the table grown when it is full (the game has no bound); -1 without memory. */
static int dyn_new(void) {
    if (g_dyn_count >= g_dyn_cap) {
        int cap = g_dyn_cap ? g_dyn_cap * 2 : 64;
        Dyn *grown = realloc(g_dyn, (size_t)cap * sizeof(Dyn));
        if (!grown) return -1;
        g_dyn = grown;
        if (g_dyn_list) {
            /* The Dyn's lists of omni lights (spec_eclairage 2.4) grow with them. */
            OmniList *lists = realloc(g_dyn_list, (size_t)cap * sizeof(OmniList));
            if (!lists) return -1;
            memset(lists + g_dyn_cap, 0, (size_t)(cap - g_dyn_cap) * sizeof(OmniList));
            g_dyn_list = lists;
        }
        g_dyn_cap = cap;
    }
    memset(&g_dyn[g_dyn_count], 0, sizeof(Dyn));
    g_dyn[g_dyn_count].obj = -1;
    g_dyn[g_dyn_count].base[0] = g_dyn[g_dyn_count].base[4] = g_dyn[g_dyn_count].base[8] = 1.0f;
    return g_dyn_count++;
}

/* A ROTATE instance's law from its name, read as the game reads it (spec_scene_reflets 4, sub_4971E0): a moveable
   instance whose name holds ROTATE anywhere; the axis from ROTATEX, ROTATEY, ROTATEZ (else y); the text from the 7th
   letter of the name (6th without an axis letter) up to the first '_' cut into tokens on '_', 'P' and 'D', in order:
   speed (rev/min, signed), the sweep's angle (degrees: its time = angle / speed), the pause (s). Without a '_' nothing is
   read: 0.2 rad/s, endless. 0 when the name has no ROTATE. */
static int rotate_spec(const char *name, Dyn *d) {
    char up[72], *s, *e;
    double v[3];
    int off, n = 0;
    size_t i;
    str_copy(up, sizeof(up), name);
    for (i = 0; up[i]; i++) up[i] = (char)toupper((unsigned char)up[i]);
    if (!strstr(up, "ROTATE")) return 0;
    d->rot = 1;
    d->axis = 1;
    d->speed = 0.2f;
    d->dur = 1.0e12f;
    d->pause = 0.0f;
    if (strstr(up, "ROTATEX")) d->axis = 0, off = 7;
    else if (strstr(up, "ROTATEY")) off = 7;
    else if (strstr(up, "ROTATEZ")) d->axis = 2, off = 7;
    else off = 6;
    if ((size_t)off >= strlen(up)) return 1;
    s = up + off;
    e = strchr(s, '_');
    if (!e) return 1;
    *e = 0;
    while (*s && n < 3) {
        char *t, *end;
        while (*s == '_' || *s == 'P' || *s == 'D') s++;
        if (!*s) break;
        t = s;
        while (*s && *s != '_' && *s != 'P' && *s != 'D') s++;
        if (*s) *s++ = 0;
        v[n] = strtod(t, &end);
        if (end == t) v[n] = 0.0;
        n++;
    }
    if (n >= 1) d->speed = (float)(v[0] * 0.1047197551196598);
    if (n >= 2) d->dur = (float)(v[1] * 0.01745432987809181 / (double)d->speed);
    if (n >= 3) d->pause = (float)v[2];
    return 1;
}

/* The game's plane of reflection from ReflectPlane=(a, b, c, d) (sub_5E9100): the normal normalised, d kept; all four
   zero takes it off. */
static int reflect_plane(const float v[4], float out[4]) {
    float l2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2], k;
    if (v[0] == 0.0f && v[1] == 0.0f && v[2] == 0.0f && v[3] == 0.0f) {
        out[0] = out[1] = out[2] = 0.0f;
        out[3] = v[3];
        return 0;
    }
    k = 1.0f / sqrtf(l2);
    out[0] = v[0] * k;
    out[1] = v[1] * k;
    out[2] = v[2] * k;
    out[3] = v[3];
    return 1;
}

/* The game's closing line of a scene file (sub_5DE5A0, sub_5DD7A0; spec_petits_systemes 7.2), on a line whose comment
   next_line took off: without its '\r' and its trailing spaces (not its tabs), its last character is '}'. Such a line
   closes the innermost open block and is read for nothing else; a block opens at its own line (Instance=, View=,
   Light=, Group=, ReflectionMapper=), a '{' line being a line without a key. */
static int scn_closing(const char *line) {
    size_t n = strlen(line);
    if (n > 0 && line[n - 1] == '\r') n--;
    while (n > 0 && line[n - 1] == ' ') n--;
    return n > 0 && line[n - 1] == '}';
}

/* The game's total before it reads the scene (sub_5DFC10): every MeshFile line inside an Instance block, nested ones
   too, whatever its VisGroups. */
static int scn_meshfile_lines(const char *text) {
    unsigned char *inst = 0; /* per open block: 1 when it is an Instance's (no bound on the depth, as the game) */
    int depth = 0, cap = 0, pending = 0, n = 0;
    const char *cursor = text;
    while (*cursor) {
        char line[512], name[64];
        const char *p;
        int opens = 0;
        cursor = next_line(cursor, line, sizeof(line));
        p = skip_ws(line);
        if (!*p) continue;
        if (scn_closing(line)) {
            if (depth > 0) depth--;
            continue;
        }
        if (scn_value(p, "Instance", name, sizeof(name))) pending = 1, opens = 1;
        else if (scn_find(p, "View") || scn_find(p, "Light") || scn_find(p, "Group") || scn_find(p, "ReflectionMapper")) pending = 0, opens = 1;
        if (opens) {
            if (depth >= cap) {
                int c = cap ? cap * 2 : 64;
                unsigned char *grown = realloc(inst, (size_t)c);
                if (!grown) break;
                inst = grown;
                cap = c;
            }
            inst[depth++] = (unsigned char)pending;
            pending = 0;
        }
        if (depth > 0 && inst[depth - 1] && scn_find(p, "MeshFile")) n++;
    }
    free(inst);
    return n;
}

/* Room for one more mesh request (the game has no bound: 52 of the 139 installed scenes have more than 3 072 meshes). */
static MeshReq *req_room(int count) {
    if (count >= g_req_cap) {
        int cap = g_req_cap ? g_req_cap * 2 : 4096;
        MeshReq *grown = realloc(g_reqs, (size_t)cap * sizeof(MeshReq));
        if (!grown) return 0;
        g_reqs = grown;
        g_req_cap = cap;
    }
    return &g_reqs[count];
}

static int sinst_new(int parent) {
    if (g_sinst_n >= g_sinst_cap) {
        int cap = g_sinst_cap ? g_sinst_cap * 2 : 1024;
        ScnInst *grown = realloc(g_sinst, (size_t)cap * sizeof(ScnInst));
        if (!grown) return -1;
        g_sinst = grown;
        g_sinst_cap = cap;
    }
    memset(&g_sinst[g_sinst_n], 0, sizeof(ScnInst));
    g_sinst[g_sinst_n].parent = parent;
    g_sinst[g_sinst_n].ext_level = -1;
    g_sinst[g_sinst_n].ci = -1;
    g_sinst[g_sinst_n].name_off = -1;
    g_sinst[g_sinst_n].scg_head = -1;
    g_sinst[g_sinst_n].place_req = -1;
    g_sinst[g_sinst_n].obj = -1;
    pose_identity(g_sinst[g_sinst_n].local);
    return g_sinst_n++;
}

/* The Dyn an instance's lines ask for (spec_scene_reflets 3, 4): a Billboard or a Stamp turned to each view, a moveable
   ROTATE instance turning by its law; inherited from a parent's otherwise (its children turn with it). */
static void frame_dyn(Frame *top, const Frame *parent) {
    int inherited = parent && top->dyn >= 0 && top->dyn == parent->dyn;
    if (top->face) {
        if (top->dyn < 0 || inherited) {
            int d = dyn_new();
            if (d < 0) return;
            top->dyn = d;
            g_dyn[d].vis = top->vis;
            if (rotate_spec(top->name, &g_dyn[d])) g_scn.rotates++;
        }
        g_dyn[top->dyn].kind = top->face == 2 ? DYN_STAMP : DYN_BILLBOARD;
    } else if (top->moveable && (top->dyn < 0 || inherited)) {
        Dyn probe;
        memset(&probe, 0, sizeof(probe));
        if (rotate_spec(top->name, &probe)) {
            int d = dyn_new();
            if (d < 0) return;
            probe.obj = -1;
            probe.kind = DYN_ROTATE;
            probe.base[0] = probe.base[4] = probe.base[8] = 1.0f;
            probe.vis = top->vis;
            g_dyn[d] = probe;
            top->dyn = d;
            g_scn.rotates++;
        }
    }
}

/* An instance named XPITIN, XPITOUT, XFINISH, XSECTOR1 or XSECTOR2 (without case) is a timing trigger, whatever its
   lines (sub_48BD00 finds the five by name, sub_444640 leaves them out of the fixed collision and puts them in the
   search grid as triggers, spec_collisions_joueur 3.1, 26): none of its meshes is a wall; each of its CollTarget
   meshes, of any LOD, is a trigger plane the cars' segments cut (sub_5DD440); a cut answers only when the instance has
   a response of the vehicle's (Response=VEHICLE,TIMING or ...,PITSTOP), else it does nothing. Its meshes are drawn as
   its lines say (all installed triggers have Render=False). Until 1 December 2026 the port made only the instance's
   last mesh the trigger: RallyWorld's two-plane triggers (xsector1.gmt then xsector1001.gmt, 274 instances in 93
   scenes) kept their first plane as an invisible wall across the road. */
static void trigger_close(const Frame *f, MeshReq *reqs, int first, int count) {
    int r, bit = trigger_for(f->name);
    for (r = first; r < count; r++) {
        MeshReq *q = &reqs[r];
        if (q->inst != f->inst) continue;
        q->moveable = 0;
        q->flags &= ~MESH_COLL;
        q->trigger = q->mesh_coll && f->resp ? bit : 0;
    }
    g_sinst[f->inst].trigger = 1;
}

typedef struct ScnRead {
    MeshReq **reqs;
    int *count;
    int obj_counter[OBJ_TYPES];
    int view_done, light_done, depth;
} ScnRead;

static void parse_scn_text(const char *text, ScnRead *rd);

/* IncludeFile (spec_scene_reflets 7): the scene file read in full at this place, through the scene's window. A file
   that includes itself makes the game recurse without end; the port stops at 16 levels (said in the log). */
static void scn_include(const char *name, ScnRead *rd) {
    uint8_t *data = 0;
    size_t size = 0;
    char *text;
    if (rd->depth >= 16) {
        g_scn.include_fail = 1;
        return;
    }
    if (!pull(name, &data, &size)) {
        char line[160];
        snprintf(line, sizeof(line), "circuit: IncludeFile %s not found: the scene's load stops (the game's error)", name);
        glview_log(line);
        g_scn.include_fail = 1;
        return;
    }
    text = realloc(data, size + 1);
    if (!text) {
        free(data);
        g_scn.include_fail = 1;
        return;
    }
    text[size] = 0;
    g_scn.includes++;
    rd->depth++;
    parse_scn_text(text, rd);
    rd->depth--;
    free(text);
}

/* The SCN, line by line as the game reads it (spec_circuits 1.1-1.6; spec_scene_reflets 1): keys without case; a line
   with MeshFile= sets up that mesh, any other line inside an Instance block sets up the instance. */
static void parse_scn_text(const char *text, ScnRead *rd) {
    Frame *stack = 0;
    int cap = 0, depth = 0;
    int pending = 0;
    char pending_name[64] = "";
    int pending_obj = -1, pending_num = -1, pending_main = 0;
    int swallow = 0; /* a ReflectionMapper block that closed before its TrackingIns: the game reads on to the next '}' */
    /* The Light= block being read (spec_eclairage 1.1): name, type, position, colour, range, Intensity, Active,
       Moveable, as the game's reader takes them (upper case: names compared so). */
    char light_name[64] = "";
    int light_type = 0, light_active = 1, light_moveable = 0;
    float light_pos[3] = {0, 0, 0}, light_color[3] = {0, 0, 0}, light_range = 100.0f, light_i = 1.0f;
    const char *cursor = text;
    while (*cursor) {
        char line[512];
        char value[96];
        char path_value[PATH_CAP];
        const char *p;
        Frame *top;
        int closing;
        cursor = next_line(cursor, line, sizeof(line));
        p = skip_ws(line);
        if (!*p) {
            continue;
        }
        /* The game's line rule (scn_closing): a closing line closes the innermost block and is read for nothing else;
           a block opens at its own line. */
        closing = scn_closing(line);
        if (swallow) {
            /* The mapper's reader takes these lines for its Reflector= ones (sub_5DF950). */
            if (closing) swallow = 0;
            else rmap_line(g_rmap_swallow, p);
            continue;
        }
        if (closing) goto close_block;
        top = depth ? &stack[depth - 1] : 0;
        if (top && (top->kind == 5 || top->kind == 6)) {
            /* A Group= or ReflectionMapper= block: its lines name instances, they make none (sub_5DF780, sub_5DF950). */
            if (top->kind == 6 && scn_find(p, "TrackingIns")) top->req = 1;
            if (top->kind == 6) rmap_line(top->gi, p);
            if (top->kind == 5 && top->gi >= 0) scg_line(top->gi, p);
        } else if (scn_value(p, "Instance", pending_name, sizeof(pending_name))) {
            /* Every Instance= line of a free object's type numbers it in that type, in file order (spec 4.1). */
            pending = 1;
            pending_obj = objects_type_of(pending_name);
            pending_num = pending_obj >= 0 ? rd->obj_counter[pending_obj]++ : -1;
        } else if (scn_value(p, "View", value, sizeof(value))) {
            pending = strcasecmp(value, "rearview") == 0 ? 4 : 2;
            pending_main = strcasecmp(value, "mainview") == 0;
            /* The rear view exists only with this view (sub_43A380 looks for REARVIEW; spec_retros_cockpit 1.8). */
            if (pending == 4) cockpit_mirror_view();
        } else if (scn_find(p, "Light")) {
            pending = 3;
            if (!scn_value(p, "Light", light_name, sizeof(light_name))) light_name[0] = 0;
        } else if (!depth && scn_value(p, "Group", pending_name, sizeof(pending_name))) {
            pending = 5;
        } else if (!depth && scn_value(p, "ReflectionMapper", pending_name, sizeof(pending_name))) {
            pending = 6;
        }
        if (pending) {
            Frame *parent = depth ? &stack[depth - 1] : 0;
            Frame *f;
            if (depth >= cap) {
                int ncap = cap ? cap * 2 : 32;
                Frame *grown = realloc(stack, (size_t)ncap * sizeof(Frame));
                if (!grown) break;
                stack = grown;
                cap = ncap;
                parent = depth ? &stack[depth - 1] : 0;
            }
            f = &stack[depth++];
            memset(f, 0, sizeof(*f));
            f->kind = pending;
            f->mainview = pending_main;
            f->sky = (parent && parent->sky) || (pending == 1 && strcasecmp(pending_name, "SKYBOXI") == 0);
            f->skip = parent ? parent->skip : 0;
            f->vis = parent ? parent->vis : 0;
            f->req = pending == 6 ? 0 : -1;
            f->req_first = *rd->count;
            f->obj_type = pending == 1 ? pending_obj : -1;
            f->obj_number = pending == 1 ? pending_num : -1;
            f->dyn = parent ? parent->dyn : -1;
            f->inst = -1;
            str_copy(f->name, sizeof(f->name), pending == 1 ? pending_name : "");
            /* The sky's blocks (spec_ciel 2.1, 4.1). */
            f->srec = pending == 1 ? sky_rec_open(pending_name, parent ? parent->srec : -1, parent == 0) : -1;
            if (pending == 5 || pending == 6) str_copy(f->group, sizeof(f->group), pending_name);
            /* A Group= block: the scene's group, in the order of the blocks (sub_5DF780). */
            f->gi = pending == 5 ? scg_new(pending_name) : pending == 6 ? rmap_new(pending_name) : -1;
            if (pending == 1 && !f->skip) f->inst = sinst_new(parent && parent->kind == 1 ? parent->inst : -1);
            f->sv = pending == 1 && g_sv.on ? sv_inst_open(pending_name, parent && parent->kind == 1 ? parent->sv : -1, depth - 1) : -1;
            /* Its name, for the groups' search (the game keeps every instance's). */
            if (f->inst >= 0) g_sinst[f->inst].name_off = scg_pool_add(pending_name);
            /* The glow it is in (spec_eclairage 5: NIGHTLIGHT<suffix>GLOW, itself or a parent). */
            f->glow[0] = 0;
            if (pending == 1 && strlen(pending_name) > 14 && strncasecmp(pending_name, "NIGHTLIGHT", 10) == 0 &&
                strcasecmp(pending_name + strlen(pending_name) - 4, "GLOW") == 0) {
                str_copy(f->glow, sizeof(f->glow), pending_name);
            } else if (parent) {
                str_copy(f->glow, sizeof(f->glow), parent->glow);
            }
            if (pending == 3) {
                /* A light: the game's defaults (sub_5DEA20); no installed SCN has a light inside an instance. */
                light_type = 0;
                light_active = 1;
                light_moveable = 0;
                light_range = 100.0f;
                light_i = 1.0f;
                memcpy(light_pos, f->pos, sizeof(light_pos));
                light_color[0] = light_color[1] = light_color[2] = 0.0f;
            }
            pending = pending_main = 0;
            pending_obj = pending_num = -1;
        }
        top = depth ? &stack[depth - 1] : 0;
        if (depth == 0) {
            float c[4];
            if (scn_value(p, "IncludeFile", value, sizeof(value)) && value[0]) scn_include(value, rd);
            if (scn_window_value(p, "SearchPath", path_value, sizeof(path_value))) {
                int ok = mas_search_path(&g_files, path_value);
                if (g_sv.on) sv_window(0, path_value, ok, ok ? g_files.dirs[g_files.dir_count - 1].path : "");
            }
            if (scn_window_value(p, "MASFile", path_value, sizeof(path_value))) {
                int ok = mas_search_mas(&g_files, path_value);
                if (g_sv.on) sv_window(1, path_value, ok, ok ? g_files.mas[g_files.mas_count - 1].path : "");
            }
            if (scn_value(p, "GroupMethod", value, sizeof(value))) {
                /* sub_5E0AF0: DYNAMIC on 7 letters, LINKSINGLE on 10; anything else leaves the method. */
                if (strncasecmp(value, "DYNAMIC", 7) == 0) g_scn.group_method = 0x2000;
                else if (strncasecmp(value, "LINKSINGLE", 10) == 0) g_scn.group_method = 0x1000;
            }
            if (scn_floats(p, "AmbientColor", c, 3) == 3) {
                g_scene.ambient[0] = c[0] / 255.0f;
                g_scene.ambient[1] = c[1] / 255.0f;
                g_scene.ambient[2] = c[2] / 255.0f;
            }
            /* FogMode LINEAR / EXP / EXP2 (spec_shaders 5.8): 1, 2, 3; anything else none. */
            if (scn_value(p, "FogMode", value, sizeof(value))) {
                g_fog = strcasecmp(value, "LINEAR") == 0 ? 1 : strcasecmp(value, "EXP") == 0 ? 2 : strcasecmp(value, "EXP2") == 0 ? 3 : 0;
            }
            if (scn_floats(p, "FogDensity", c, 1) == 1) g_fog_density = c[0];
            if (scn_floats(p, "FogIn", c, 1) == 1) g_fog_in = c[0];
            if (scn_floats(p, "FogOut", c, 1) == 1) g_fog_out = c[0];
            /* MaxShadowRange (spec_ombres 1.5): how far from the camera a shadow is still made and projected. */
            if (scn_floats(p, "MaxShadowRange", c, 1) == 1) g_max_shadow_range = c[0];
            if (scn_floats(p, "FogColor", c, 3) == 3) {
                g_fog_color[0] = c[0] / 255.0f;
                g_fog_color[1] = c[1] / 255.0f;
                g_fog_color[2] = c[2] / 255.0f;
            }
            /* The scene's plane of reflection (spec_scene_reflets 5.1). */
            if (scn_floats(p, "ReflectPlane", c, 4) == 4) g_scn.plane_on = reflect_plane(c, g_scn.plane);
        } else if ((top->kind == 2 && depth == 1) || top->kind == 4) {
            /* The main view (until its block closes) and the rear view, a child of it in every installed SCN. */
            float v[3];
            int rear = top->kind == 4;
            if (!rear && !rd->view_done && scn_floats(p, "FOV", v, 2) == 2) {
                g_scene.fov_y = v[1];
            }
            if (scn_floats(p, "ClipPlanes", v, 2) == 2) {
                if (rear) {
                    g_rear_near = v[0];
                    g_rear_far = v[1];
                } else if (!rd->view_done) {
                    g_scene.near_plane = v[0];
                    g_scene.far_plane = v[1];
                }
            }
            /* Clear and Color (spec_scene_reflets 8, sub_5DE600, sub_5FF900). */
            if ((rear || !rd->view_done) && scn_value(p, "Clear", value, sizeof(value))) {
                g_scn.clear[rear] = strcasecmp(str_trim(value), "TRUE") == 0;
            }
            if ((rear || !rd->view_done) && scn_floats(p, "Color", v, 3) == 3) {
                g_scn.color[rear][0] = (float)file_ftoi(v[0]) / 255.0f;
                g_scn.color[rear][1] = (float)file_ftoi(v[1]) / 255.0f;
                g_scn.color[rear][2] = (float)file_ftoi(v[2]) / 255.0f;
            }
        }
        if (top && top->mainview) {
            /* The view MAINVIEW's ClipPlanes, its block's last such line (sub_5DE600): the far plane CamMan::Init puts
               into every vehicle camera (sub_475FD0, sub_434370; spec_reglages 4.1). */
            float v[2];
            if (scn_floats(p, "ClipPlanes", v, 2) == 2) g_main_view_far = v[1];
        }
        if (top && top->kind == 3) {
            /* Every light of the scene (spec_eclairage 1.1). */
            float v[3];
            char w[32];
            if (scn_value(p, "Type", w, sizeof(w))) {
                light_type = strcasecmp(w, "DIRECTIONAL") == 0 ? OMNI_DIRECTIONAL : strcasecmp(w, "OMNI") == 0 ? OMNI_OMNI
                             : strcasecmp(w, "VOLUME") == 0 ? OMNI_VOLUME : strcasecmp(w, "SPOT") == 0 ? OMNI_SPOT : 0;
            }
            if (scn_floats(p, "Pos", v, 3) == 3) {
                int k;
                for (k = 0; k < 3; k++) light_pos[k] = top->pos[k] + v[k];
            }
            if (scn_floats(p, "Color", v, 3) == 3) {
                int k;
                for (k = 0; k < 3; k++) light_color[k] = v[k] / 255.0f;
            }
            /* Range=(a, b): b is the range, a is not used; a single value leaves the default (the reader's second slot). */
            if (scn_floats(p, "Range", v, 2) == 2) light_range = v[1];
            if (scn_floats(p, "Intensity", v, 1) == 1) light_i = v[0];
            if (scn_value(p, "Active", w, sizeof(w))) {
                if (strcasecmp(w, "TRUE") == 0) light_active = 1;
                else if (strcasecmp(w, "FALSE") == 0) light_active = 0;
            }
            if (scn_value(p, "Moveable", w, sizeof(w))) {
                if (strcasecmp(w, "TRUE") == 0) light_moveable = 1;
                else if (strcasecmp(w, "FALSE") == 0) light_moveable = 0;
            }
        }
        if (top && top->kind == 3 && !rd->light_done && scn_is(p, "Type", "DIRECTIONAL")) {
            float v[3];
            if (scn_floats(p, "Dir", v, 3) == 3) {
                g_scene.light_dir[0] = v[0];
                g_scene.light_dir[1] = v[1];
                g_scene.light_dir[2] = v[2];
            }
            if (scn_floats(p, "Color", v, 3) == 3) {
                g_scene.light_color[0] = v[0] / 255.0f;
                g_scene.light_color[1] = v[1] / 255.0f;
                g_scene.light_color[2] = v[2] / 255.0f;
            }
            rd->light_done = 1;
        }
        /* A MeshFile line of a kept instance: the game loads it (the loading screen's count). */
        if (top && top->kind == 1 && !top->skip && scn_find(p, "MeshFile")) g_scn_loads++;
        if (top && top->kind == 1 && !scn_find(p, "MeshFile")) {
            /* An instance line (spec 1.4; spec_scene_reflets 1.2). */
            const Frame *parent = depth > 1 ? &stack[depth - 2] : 0;
            int r;
            float v[4];
            if (scn_value(p, "VisGroups", value, sizeof(value))) {
                /* A bit outside the load mask drops the instance and its whole block; the rest is kept for the run mask. */
                const char *vg = value[0] == '(' ? value + 1 : value;
                unsigned vis = (unsigned)strtoul(vg, 0, 10);
                if (vis & ~visgroup_mask()) top->skip = 1;
                top->vis |= vis;
                for (r = top->req_first; r < *rd->count; r++) (*rd->reqs)[r].vis |= vis;
                if (top->dyn >= 0 && !(parent && parent->kind == 1 && parent->dyn == top->dyn)) g_dyn[top->dyn].vis |= vis;
            }
            /* Moveable, Stamp, Billboard (sub_5DFD30): TRUE sets, another value takes off (Stamp and Billboard their own
               flag only, the moveable one stays). */
            if (scn_value(p, "Moveable", value, sizeof(value))) top->moveable = strcasecmp(str_trim(value), "TRUE") == 0;
            if (scn_value(p, "Stamp", value, sizeof(value))) {
                if (strcasecmp(str_trim(value), "TRUE") == 0) top->face |= 2, top->moveable = 1;
                else top->face &= ~2;
            }
            if (scn_value(p, "Billboard", value, sizeof(value))) {
                if (strcasecmp(str_trim(value), "TRUE") == 0) top->face |= 1, top->moveable = 1;
                else top->face &= ~1;
            }
            if (top->face == 3) top->face = 2; /* both: the Stamp is tested first (sub_5D3620) */
            if (!top->skip) frame_dyn(top, parent && parent->kind == 1 ? parent : 0);
            /* Render= on an instance's own line (sub_5DFD30, its branch of the lines without MeshFile): a value other than
               TRUE sets the instance's flag 0x40000, TRUE clears it. A mesh whose instance has the flag fails the view's
               test (sub_5E6F00 reads it through the mesh's instance, +0x15C) and is not drawn, wherever the line stands in
               the block (the test reads the flag at each frame: applied to the meshes met before at the block's close);
               its collision stays; the children are instances of their own and stay drawn (sub_5D2FC0 hides "the
               instance alone" by the same flag, spec_ciel 3.2). Visible= is a MeshFile line's only. Until 18 November
               2026 (5cb5d21 to here) the port passed the key over on an instance line: the scenes' collision walls and
               triggers ("Render=False VisGroups=(32)" on the instance's line: 122 935 instances in 134 of the 150
               installed SCN, Brianza_JR's Collision_NN among them) were drawn; before 5cb5d21 it hid the children too. */
            if (scn_value(p, "Render", value, sizeof(value))) top->unrendered = strcasecmp(str_trim(value), "TRUE") != 0;
            if (scn_value(p, "Special2", value, sizeof(value))) top->special2 = atoi(value[0] == '(' ? value + 1 : value);
            /* An instance's ReflectPlane is its own and the scene's (sub_5D3040, sub_5E9100); the game reads it into the
               same numbers as Pos, which a later Orient line then takes as the place. */
            if (scn_floats(p, "ReflectPlane", v, 4) == 4) {
                g_scn.plane_on = reflect_plane(v, g_scn.plane);
                top->pos[0] = v[0];
                top->pos[1] = v[1];
                top->pos[2] = v[2];
            }
            if (scn_floats(p, "Planes", v, 1) == 1 && v[0] <= 4.0f) g_scn.planes_small++;
            /* Pos / Orient: the instance's pose is the pair as the lines left them; it replaces the GMT's (spec 2). */
            {
                int has_pos = scn_floats(p, "Pos", v, 3), has_ang;
                if (has_pos) {
                    int k;
                    for (k = 0; k < has_pos; k++) top->pos[k] = v[k];
                }
                has_ang = scn_floats(p, "Orient", v, 3);
                if (has_ang) {
                    int k;
                    for (k = 0; k < has_ang; k++) top->ang[k] = v[k];
                }
                if ((has_pos || has_ang) && top->inst >= 0) {
                    ScnInst *si = &g_sinst[top->inst];
                    ypr_rows(top->ang, si->local);
                    si->local[9] = top->pos[0];
                    si->local[10] = top->pos[1];
                    si->local[11] = top->pos[2];
                    si->own = 1;
                }
            }
            /* A response of the vehicle's (spec_collisions_joueur 26): timing or pit events. An instance named as one
               of the five triggers is made one at its block's close, every mesh of it (trigger_close); another one with
               such a response keeps the port's older rule (its last mesh answers instead of a wall). */
            if (scn_value(p, "Response", value, sizeof(value)) && ci_contains(value, "VEHICLE") &&
                (ci_contains(value, "TIMING") || ci_contains(value, "PITSTOP"))) {
                top->resp = 1;
                if (!trigger_for(top->name) && top->req >= 0 && (*rd->reqs)[top->req].lod_in <= 0.0f) {
                    MeshReq *tq = &(*rd->reqs)[top->req];
                    tq->trigger = 0;
                    tq->flags = MESH_HIDDEN;
                    tq->moveable = 0;
                    if (top->inst >= 0) g_sinst[top->inst].trigger = 1;
                }
            }
        } else if (top && top->kind == 1 && top->skip) {
            /* An instance Track Detail leaves out (its VisGroups): the survey notes its line. */
            if (g_sv.on && top->sv >= 0 && scn_value(p, "MeshFile", value, sizeof(value))) {
                sv_mesh_line(top->sv, value, (scn_is(p, "CollTarget", "TRUE") ? SVM_COLL : 0) | (scn_is(p, "HATTarget", "TRUE") ? SVM_HAT : 0), 0, 0, -1,
                             SVW_DETAIL);
            }
        } else if (top && top->kind == 1 && !top->skip && !req_room(*rd->count)) {
            /* No memory for one more mesh: not loaded, and said (track_load's collision check). */
            g_cc.scn_over++;
            if (g_sv.on && top->sv >= 0 && scn_value(p, "MeshFile", value, sizeof(value))) sv_mesh_line(top->sv, value, 0, 0, 0, -1, SVW_NOMEM);
        } else if (top && top->kind == 1 && !top->skip) {
            /* A MeshFile line sets up its mesh (spec 1.4). An instance is in the fixed collision list only when its first
               mesh is CollTarget (spec_collisions_joueur 3.1), and never when moveable. A ShadowObject is never drawn: it is
               the shadow's mesh when the scene makes the shadows of its instance's category (the fixed ones for a fixed
               instance, the moving ones for a Moveable one, spec_ombres 1.2), else it is kept only for its collision. */
            MeshReq *q = &(*rd->reqs)[*rd->count];
            float lod[1] = {0}, lod_out[1] = {0};
            int coll = scn_is(p, "CollTarget", "TRUE");
            int hat = scn_is(p, "HATTarget", "TRUE");
            ShadowSpec shadow;
            char blot[64] = "";
            int cast = scn_shadow(p, "ShadowObject", &shadow, blot, sizeof(blot)) ? 2
                       : scn_shadow(p, "ShadowCaster", &shadow, blot, sizeof(blot)) ? 1 : 0;
            int made = cast && shadows_category(top->moveable);
            int recv = shadows_level() > 0 && scn_receiver(p) && (!top->moveable || shadows_mobile_receivers());
            int hidden = scn_is(p, "Visible", "FALSE") || scn_is(p, "Render", "FALSE") || cast == 2 || top->unrendered;
            int drawn = !hidden;
            int moving = top->moveable || top->dyn >= 0;
            int object = top->moveable && top->obj_type >= 0;
            int mesh_index = top->meshes, mesh_coll = coll;
            float zb[1];
            if (top->meshes++ == 0) top->coll_first = coll;
            /* The fixed list takes an instance whose first mesh is CollTarget; a trigger's every CollTarget mesh is
               tested whatever its first (sub_444640, sub_5DD440). */
            if (!top->coll_first && !trigger_for(top->name)) coll = 0;
            /* The instance's CollTarget bit (sub_5DFD30): each line that gives the key sets or clears it. */
            if (top->inst >= 0 && scn_value(p, "CollTarget", value, sizeof(value))) g_sinst[top->inst].coll_bit = strcasecmp(str_trim(value), "TRUE") == 0;
            memset(q, 0, sizeof(*q));
            q->mesh_index = mesh_index;
            q->mesh_coll = (uint8_t)mesh_coll;
            q->game_loads = g_scn_loads;
            scn_floats(p, "LODIn", lod, 1);
            scn_floats(p, "LODOut", lod_out, 1);
            scn_value(p, "MeshFile", q->file, sizeof(q->file));
            q->lod_in = lod[0];
            q->lod_out = lod_out[0];
            q->pit = pit_object(top->name);
            if (q->pit >= 1 + PIT_BOX * PIT_OBJ_PITS && q->pit < 1 + (PIT_BOX + 1) * PIT_OBJ_PITS) {
                g_box_inst[q->pit - 1 - PIT_BOX * PIT_OBJ_PITS] = 1;
            }
            q->vis = top->vis;
            q->light = signal_kind(top->name);
            q->moveable = moving;
            q->obj_type = object ? top->obj_type : -1;
            q->obj_number = object ? top->obj_number : -1;
            /* A free object keeps its ROTATE law too (spec_scene_reflets 4, SIGNROTATEX...). */
            q->dyn = top->dyn;
            str_copy(q->name, sizeof(q->name), top->name);
            /* The first mesh of a Special2 instance sounds (spec_son 7); so does the HELICOPTER instance's (sub_48BD00). */
            q->special2 = top->meshes != 1 ? 0 : strcasecmp(top->name, "HELICOPTER") == 0 ? 200 : top->special2;
            q->sky_rec = top->srec;
            q->inst = top->inst;
            q->reflect = -1;
            /* Loading the mesh poses the instance at the GMT's own pivot and turn (sub_5D4A10): a Pos / Orient line
               before it is undone. */
            if (top->inst >= 0) g_sinst[top->inst].own = 0;
            if (scn_value(p, "Reflect", value, sizeof(value))) {
                q->reflect = strcasecmp(str_trim(value), "TRUE") == 0;
                g_scn.reflect_meshes += q->reflect;
            }
            if (scn_floats(p, "ZBias", zb, 1) == 1 && zb[0] != 0.0f) g_scn.zbias++;
            if (scn_is(p, "ZBuffer", "FALSE")) g_scn.zbuffer_off++;
            q->inst_meshes = 0;
            str_copy(q->glow, sizeof(q->glow), top->glow);
            /* A sounding object's mesh is read for its place alone (spec_son 7: the crowd's regions are not drawn). */
            if (made) {
                q->cast = (uint8_t)cast;
                q->shadow = shadow;
                str_copy(q->blot, sizeof(q->blot), blot);
            }
            q->recv = (uint8_t)(recv && drawn ? (top->moveable ? 2 : 1) : 0);
            if (q->file[0] && lod[0] <= 0.0f && (drawn || coll || hat || object || made || q->special2 > 0)) {
                q->flags = (top->sky ? MESH_SKY : 0) | (hat ? MESH_HAT : 0) | (coll && !top->sky ? MESH_COLL : 0) | (drawn ? 0 : MESH_HIDDEN);
                q->trigger = 0;
                top->req = (*rd->count)++;
            } else if (q->file[0] && lod[0] > 0.0f && ((drawn && !top->sky) || (coll && !top->sky))) {
                /* A distant LOD stand-in is drawn; a CollTarget one is also in the collision: the game tests every
                   CollTarget mesh of the instance, whatever its LOD (sub_5DD440, spec_collisions_joueur 25.3). */
                q->flags = (coll ? MESH_COLL : 0) | (drawn ? 0 : MESH_HIDDEN);
                q->trigger = 0;
                top->req = (*rd->count)++;
            } else {
                /* Not read by the port (hidden, without collision): a group may still need its vertices. */
                scg_note_unread(top->inst, q->file);
            }
            if (g_sv.on && top->sv >= 0) {
                unsigned bits = (mesh_coll ? SVM_COLL : 0) | (hat ? SVM_HAT : 0) | (scn_is(p, "Visible", "FALSE") ? SVM_VISFALSE : 0) |
                                (scn_is(p, "Render", "FALSE") ? SVM_RENDFALSE : 0) | (cast == 2 ? SVM_SHADOWOBJ : 0) |
                                (made ? SVM_SHADOWMADE : 0) | (scn_is(p, "Deformable", "TRUE") ? SVM_DEFORM : 0) | (top->sky ? SVM_SKY : 0);
                int read = top->req >= 0 && top->req == *rd->count - 1 && strcmp((*rd->reqs)[top->req].file, q->file) == 0 &&
                           (*rd->reqs)[top->req].mesh_index == mesh_index && (*rd->reqs)[top->req].inst == top->inst;
                sv_mesh_line(top->sv, q->file, bits, lod[0], lod_out[0], read ? top->req : -1, !q->file[0] ? SVW_NOFILE : read ? SVW_READ : SVW_UNREAD);
            }
        }
    close_block:
        if (closing && depth > 0) {
            Frame *f = &stack[depth - 1];
            if (f->kind == 2 && depth == 1) {
                rd->view_done = 1;
            }
            if (f->kind == 3) omni_scene_light(light_name, light_type, light_pos, light_color, light_range, light_i, light_active, light_moveable);
            /* An instance dropped by a VisGroups line after its block opened is not loaded: no group finds it. */
            if (f->kind == 1 && f->skip && f->inst >= 0) g_sinst[f->inst].dropped = 1;
            if (f->kind == 1 && !f->skip && f->inst >= 0 && trigger_for(f->name)) trigger_close(f, *rd->reqs, f->req_first, *rd->count);
            if (f->kind == 1 && f->sv >= 0 && f->sv < g_sv.inst_n) {
                /* The survey's instance as its block left it. */
                SvInst *si = &g_sv.inst[f->sv];
                si->vis = f->vis;
                si->moveable = (uint8_t)f->moveable;
                si->unrendered = (uint8_t)f->unrendered;
                si->skip = (uint8_t)f->skip;
                si->face = (uint8_t)f->face;
                si->obj_type = (int8_t)(f->moveable ? f->obj_type : -1);
                si->sinst = f->skip ? -1 : f->inst;
            }
            if (f->kind == 1 && f->unrendered && !f->skip) g_scn.unrendered++;
            if (f->kind == 1 && f->unrendered && f->inst >= 0) {
                /* Its Render=False line came after a MeshFile line (2 instances of the installed scenes, R-DESERT's timing
                   triggers): those meshes are not drawn either; its children's are. (A Render=True line after a hidden
                   MeshFile line would show again a mesh the port did not read for drawing: no installed scene has one.) */
                int r;
                for (r = f->req_first; r < *rd->count; r++) {
                    if ((*rd->reqs)[r].inst != f->inst) continue;
                    (*rd->reqs)[r].flags |= MESH_HIDDEN;
                    (*rd->reqs)[r].recv = 0;
                }
            }
            if (f->kind == 1 && !f->skip) {
                if (g_inst_count >= g_inst_cap) {
                    int ncap = g_inst_cap ? g_inst_cap * 2 : 4096;
                    unsigned *grown = realloc(g_inst_vis, (size_t)ncap * sizeof(unsigned));
                    if (grown) {
                        g_inst_vis = grown;
                        g_inst_cap = ncap;
                    }
                }
                if (g_inst_count < g_inst_cap) g_inst_vis[g_inst_count] = f->vis;
                g_inst_count++;
                g_inst_moveable += f->moveable;
                if (f->inst >= 0) g_sinst[f->inst].moveable = (uint8_t)f->moveable;
                g_scn.billboards += f->face == 1;
                g_scn.stamps += f->face == 2;
                g_scn.own_poses += f->inst >= 0 && g_sinst[f->inst].own;
            }
            if (f->kind == 5) g_scn.groups++;
            if (f->kind == 6) {
                g_scn.mappers++;
                /* No TrackingIns: the game's reader of the Reflector lines goes on past this block (sub_5DF950). */
                if (!f->req) {
                    swallow = 1;
                    g_rmap_swallow = f->gi;
                }
            }
            if (f->srec >= 0 && g_srec) {
                /* The game's search order is the order the blocks close (children before their parent). */
                g_srec[f->srec].close = g_srec_closes++;
                memcpy(g_srec[f->srec].pos, f->pos, sizeof(f->pos));
            }
            depth--;
        }
    }
    free(stack);
}

/* Each request's pose (spec_scene_reflets 2): its instance's given pose (Pos / Orient after the last MeshFile) times the
   given poses above it. A pose taken from a GMT's own pivot is the one already in the vertices; a parent's GMT pivot is
   not composed into its children (the only installed one is skyboxi's: the sky is placed by its own rule). */
static void scn_poses(MeshReq *reqs, int count) {
    int i;
    for (i = 0; i < count; i++) {
        MeshReq *q = &reqs[i];
        int s = q->inst, above = 0;
        float w[12];
        pose_identity(w);
        q->own = s >= 0 && g_sinst[s].own;
        while (s >= 0) {
            if (g_sinst[s].own) {
                pose_mul(w, g_sinst[s].local, w);
                if (s != q->inst) above = 1;
            }
            s = g_sinst[s].parent;
        }
        q->posed = q->own || above;
        memcpy(q->pose, w, sizeof(w));
    }
}

static int parse_scn(const char *text, const char *scn_dir, MeshReq **reqs, int *count) {
    ScnRead rd;
    char root[PATH_CAP];
    char base[320];
    memset(&rd, 0, sizeof(rd));
    rd.reqs = reqs;
    rd.count = count;
    scene_folders(scn_dir, root, sizeof(root), base, sizeof(base));
    g_scn_loads = 0;
    shaders_init(root);
    mas_search_free(&g_files);
    mas_search_init(&g_files, root, base);
    memset(&g_scn, 0, sizeof(g_scn));
    g_scn.color[0][0] = g_scn.color[0][1] = g_scn.color[0][2] = 72.0f / 255.0f;
    g_scn.color[1][0] = g_scn.color[1][1] = g_scn.color[1][2] = 72.0f / 255.0f;
    rmap_clear();
    parse_scn_text(text, &rd);
    /* The groups take what they name (spec_scene_reflets 6), the reflection mappers theirs (5.4), then the names go. */
    scg_resolve(reqs, count);
    rmap_resolve();
    scg_names_free();
    scn_poses(*reqs, *count);
    return *count;
}

/* The move from a mesh's vertices as gmt.c laid them (the GMT's own matrix) to the scene's (spec_scene_reflets 2):
   0 when there is none. */
static int req_move(const MeshReq *req, const GmtMesh *mesh, float mv[12]) {
    if (!req->posed) return 0;
    if (req->own) {
        /* Undo the GMT's own pose (rows: an orthonormal turn), then the instance's given one. */
        float undo[12];
        int i, j;
        for (i = 0; i < 3; i++)
            for (j = 0; j < 3; j++) undo[i * 3 + j] = mesh->basis[j * 3 + i];
        for (j = 0; j < 3; j++) undo[9 + j] = -(mesh->origin[0] * undo[j] + mesh->origin[1] * undo[3 + j] + mesh->origin[2] * undo[6 + j]);
        pose_mul(undo, req->pose, mv);
    } else {
        memcpy(mv, req->pose, 12 * sizeof(float));
    }
    return 1;
}

static void move_point(const float mv[12], float *p) {
    float x = p[0], y = p[1], z = p[2];
    p[0] = x * mv[0] + y * mv[3] + z * mv[6] + mv[9];
    p[1] = x * mv[1] + y * mv[4] + z * mv[7] + mv[10];
    p[2] = x * mv[2] + y * mv[5] + z * mv[8] + mv[11];
}

static void move_dir(const float mv[12], float *p) {
    float x = p[0], y = p[1], z = p[2];
    p[0] = x * mv[0] + y * mv[3] + z * mv[6];
    p[1] = x * mv[1] + y * mv[4] + z * mv[7];
    p[2] = x * mv[2] + y * mv[5] + z * mv[8];
}

/* A mesh's vertices (place, normal, tangents) moved to its instance's pose; its pivot and turn follow. */
static void mesh_move(GmtMesh *mesh, const float mv[12]) {
    int i, v;
    float t[12];
    for (i = 0; i < mesh->prim_count; i++) {
        GmtPrim *prim = &mesh->prims[i];
        for (v = 0; v < prim->vcount; v++) {
            move_point(mv, prim->verts + (size_t)v * 8);
            move_dir(mv, prim->verts + (size_t)v * 8 + 3);
            if (prim->bump) {
                move_dir(mv, prim->bump + (size_t)v * 6);
                move_dir(mv, prim->bump + (size_t)v * 6 + 3);
            }
        }
    }
    /* The file's sphere is where the vertices are (spec_eclairage 2.1): it moves with them. */
    move_point(mv, mesh->sphere);
    memcpy(t, mesh->basis, 9 * sizeof(float));
    memcpy(t + 9, mesh->origin, 3 * sizeof(float));
    pose_mul(t, mv, t);
    memcpy(mesh->basis, t, 9 * sizeof(float));
    memcpy(mesh->origin, t + 9, 3 * sizeof(float));
}

/* Slots are position then orientation (pitch, yaw, roll); only yaw is kept. */
static void aiw_slot(const char *p, float (*slots)[4], int *count) {
    float v[4];
    if (*count >= GRID_SLOTS) {
        return;
    }
    if (starts_key(p, "Pos=") && floats_after(p, "Pos=", v, 3) == 3) {
        slots[*count][0] = v[0];
        slots[*count][1] = v[1];
        slots[*count][2] = v[2];
        slots[*count][3] = 0;
    } else if (starts_key(p, "Ori=") && floats_after(p, "Ori=", v, 3) == 3) {
        slots[*count][3] = v[1];
        (*count)++;
    }
}

/* A line of [GRID]: GridIndex=i names the slot of the Pos and Ori lines that follow (0 to 103: the game leaves a
   larger index out). */
static void aiw_grid(const char *p) {
    float v[4];
    int i = g_grid_at >= 0 ? g_grid_at : g_grid_count;
    if (starts_key(p, "GridIndex=")) {
        g_grid_at = atoi(strchr(p, '=') + 1);
        return;
    }
    if (i < 0 || i >= GAME_FIELD_MAX || i >= GRID_SLOTS) return;
    if (starts_key(p, "Pos=") && floats_after(p, "Pos=", v, 3) == 3) {
        g_grid[i][0] = v[0];
        g_grid[i][1] = v[1];
        g_grid[i][2] = v[2];
        g_grid[i][3] = 0;
        g_grid_on[i] = v[0] != 0 || v[1] != 0 || v[2] != 0;
    } else if (starts_key(p, "Ori=") && floats_after(p, "Ori=", v, 3) == 3) {
        g_grid[i][3] = v[1];
        g_grid_on[i] |= v[0] != 0 || v[1] != 0 || v[2] != 0;
        if (g_grid_on[i] && i + 1 > g_grid_count) g_grid_count = i + 1;
        g_grid_at = -1;
    }
}

/* A line of [ALTGRID], as [GRID]'s. */
static void aiw_altgrid(const char *p) {
    float v[4];
    int i = g_alt_at >= 0 ? g_alt_at : g_alt_next;
    if (starts_key(p, "GridIndex=")) {
        g_alt_at = atoi(strchr(p, '=') + 1);
        return;
    }
    if (i < 0 || i >= GAME_FIELD_MAX || i >= GRID_SLOTS) return;
    if (starts_key(p, "Pos=") && floats_after(p, "Pos=", v, 3) == 3) {
        g_alt[i][0] = v[0];
        g_alt[i][1] = v[1];
        g_alt[i][2] = v[2];
    } else if (starts_key(p, "Ori=") && floats_after(p, "Ori=", v, 3) == 3) {
        g_alt[i][3] = v[1];
        g_alt_next = i + 1;
        g_alt_at = -1;
    }
}

void track_set_start_loc(int loc) {
    g_start_loc = loc;
}

int track_start_loc(void) {
    return g_start_loc;
}

static void ai_reset(void) {
    memset(&g_ai, 0, sizeof(g_ai));
    g_ai.lines = 1;
    g_ai.pit_path = 7;
    g_ai.worst = 0.8f;
    g_ai.mid = 1.0f;
    g_ai.best = 1.2f;
    g_ai.range = 0.1f;
    g_ai.slow = 1.0f;
    g_ai.lane = 4.5f;
    g_ai.stiff[0] = 1.0f;
    g_ai.stiff[1] = 1.0f;
    g_ai.stiff[2] = 0.9f;
}

static int one_float(const char *line, const char *key, float *out) {
    float v;
    char *end;
    const char *p;
    if (floats_after(line, key, &v, 1) == 1) {
        *out = v;
        return 1;
    }
    p = strchr(line, '=');
    if (!p) return 0;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '(' || *p == '"') return 0;
    v = strtof(p, &end);
    if (end == p) return 0;
    *out = v;
    return 1;
}

/* Inside and outside lines as the game puts them (spec_safetycar 3.1, sub_432510 as a landmark). The game counts every
   line latitude from the dry line point E (wp_pos + wp_perp x dry) and stores wp_multipathlat from E as the file wrote
   it: a locked line (wp_lockedLats bit 1 inside, bit 2 outside) sits at the file's wp_path[0] + its value, measured
   from wp_pos, and stays there when the smoothing moves E (the game takes the move off the stored value). An unlocked
   line is rebuilt from E at each use: with wl' = width_l - 1.5 + dry and wr' = width_r - 1.5 - dry, the inside
   I = max(-wl', S >= wr' ? wr' - S : 0) and the outside X = min(I + S, wr'), S = LaneSpacing; with only the inside
   locked, the outside is that inside + S (within wr'). The result is kept from wp_pos, like x,y,z. Before 12 November
   (evening) the locked values were taken from wp_pos: Brianza_JR's inside was 3.99 m off (its wp_path[0] at point 0). */
static void resolve_line(Wp *w) {
    float spacing = g_ai.lane > 0 ? g_ai.lane : 4.5f;
    float edge_l = w->width_l - 1.5f + w->dry, edge_r = w->width_r - 1.5f - w->dry, in, out;
    if (w->locked & 1) {
        in = w->lock_in - w->dry;
    } else {
        in = spacing >= edge_r ? edge_r - spacing : 0;
        if (in < -edge_l) in = -edge_l;
    }
    if (w->locked & 2) out = w->lock_out - w->dry;
    else out = fminf(in + spacing, edge_r);
    w->inlat = w->dry + in;
    w->outlat = w->dry + out;
}

/* The line adjustment's move of a point (spec_ai_physics 15, sub_41E7A0 as a landmark; ai.c line_smooth): line 0 puts
   the dry line's point E of waypoint index at lat (from wp_pos): a locked inside or outside stays where the file put it
   (the game takes the move off wp_multipathlat, which counts from E), an unlocked one is rebuilt from the new E. Line 1
   puts a locked inside at lat (from wp_pos), the outside following it when unlocked. The move stays for as long as the
   AIW is loaded: the game adds the moves of every build (each vehicle type at each session, the player's car each time
   it takes the track). Returns 0 for anything else. Before 16 November (night) the port moved the lines once, when
   the AIW was read, by its own criterion (the lowest highest curvature, in index order). */
int track_line_move(int index, int line, float lat) {
    Wp *w;
    if (!g_wp || index < 0 || index >= g_wp_count) return 0;
    w = &g_wp[index];
    if (line == 0) {
        w->dry = lat;
        w->x = w->cx + w->px * lat;
        w->y = w->cy + w->py * lat;
        w->z = w->cz + w->pz * lat;
    } else if (line == 1 && (w->locked & 1)) {
        w->lock_in = lat;
    } else {
        return 0;
    }
    resolve_line(w);
    return 1;
}

unsigned track_lines_serial(void) {
    return g_lines_serial;
}

int track_pit_side(int index) {
    return index >= 0 && index < g_wp_count && g_wp[index].pit_side;
}

static void wp_clear(void) {
    free(g_wp);
    g_wp = 0;
    g_wp_count = g_wp_cap = 0;
    g_lap_len = 0;
    g_lap_key = 0;
    g_pitlanes = 0;
    g_wp_span = 0;
    g_wp_open = 0;
}

/* The AIW's points, as many as the file has: the game makes its table of number_waypoints entries (sub_41CFE0, 0x1CC
   bytes each) and has no bound. Until 1 December 2026 the port kept the first 8192 (a bound of the first Vita version):
   Targa Florio's three AIWs hold 14,773, rondecevenole's 8,660, PUECHARNAL's 8,549; their path stopped short, and with
   it the AI's line, the lap's distance and the corridor of the water map, before the grid of Targa_rally (its point
   14,581). */
static void wp_commit(void) {
    Wp *w;
    int i;
    if (!g_wp_open) return;
    g_wp_open = 0;
    if (g_wp_count >= g_wp_cap) {
        int cap = g_wp_cap ? g_wp_cap * 2 : 256;
        Wp *grown;
        grown = realloc(g_wp, (size_t)cap * sizeof(Wp));
        if (!grown) return;
        g_wp = grown;
        g_wp_cap = cap;
    }
    i = g_wp_count++;
    w = &g_wp[i];
    w->cx = g_wp_pos[0];
    w->cy = g_wp_pos[1];
    w->cz = g_wp_pos[2];
    w->px = g_wp_perp[0];
    w->py = g_wp_perp[1];
    w->pz = g_wp_perp[2];
    w->dry = g_wp_dry;
    w->wet = g_wp_wet;
    /* wp_multipathlat counts from E, the file's dry line: put it back on wp_pos. Without the key both are 0 from E. */
    w->lock_in = g_wp_dry + g_wp_in;
    w->lock_out = g_wp_dry + g_wp_out;
    w->inlat = w->lock_in;
    w->outlat = w->lock_out;
    w->width_l = g_wp_wl;
    w->width_r = g_wp_wr;
    w->far_l = g_wp_fl;
    w->far_r = g_wp_fr;
    w->cut_l = g_wp_cut_l;
    w->cut_r = g_wp_cut_r;
    w->coll_l = g_wp_coll_l;
    w->coll_r = g_wp_coll_r;
    w->nx = g_wp_normal[0];
    w->ny = g_wp_normal[1];
    w->nz = g_wp_normal[2];
    w->locked = (unsigned char)g_wp_locked;
    w->wpse = (unsigned char)g_wp_wpse;
    w->score = g_wp_score;
    w->path0 = g_wp_dry;
    w->glat = g_wp_glat;
    w->galpha = g_wp_galpha;
    w->x = w->cx + w->px * w->dry;
    w->y = w->cy + w->py * w->dry;
    w->z = w->cz + w->pz * w->dry;
    w->along = 0;
    w->prev = g_wp_prev;
    w->next = g_wp_next;
    w->link = g_wp_link;
    w->pit_to = -1;
    w->branch = (unsigned char)(g_wp_branch < 0 ? 0 : g_wp_branch > 255 ? 255 : g_wp_branch);
    w->nonpath = (unsigned char)(g_wp_bits & 1);
}

static void wp_begin(float x, float y, float z) {
    if (g_wp_open) wp_commit();
    g_wp_open = 1;
    g_wp_pos[0] = x;
    g_wp_pos[1] = y;
    g_wp_pos[2] = z;
    g_wp_perp[0] = g_wp_perp[1] = g_wp_perp[2] = 0;
    g_wp_dry = g_wp_wet = g_wp_in = g_wp_out = 0;
    g_wp_wl = g_wp_wr = g_wp_fl = g_wp_fr = 0;
    g_wp_cut_l = g_wp_cut_r = 0;
    g_wp_coll_l = g_wp_coll_r = 0;
    g_wp_normal[0] = g_wp_normal[2] = 0;
    g_wp_normal[1] = 1.0f;
    g_wp_locked = 0;
    g_wp_wpse = 0;
    g_wp_score = -1.0f;
    g_wp_glat = g_wp_galpha = 0;
    g_wp_prev = g_wp_next = g_wp_link = -1;
    g_wp_branch = 0;
    g_wp_bits = 0;
}

/* Distance along each chain, and which main point opens onto a pit branch. */
static void wp_finish(void) {
    unsigned char *seen;
    int i, scored = 1;
    wp_commit();
    g_lap_len = 0;
    if (!g_wp || g_wp_count <= 0) return;
    /* The lines as the file gives them, inside and outside from E (the game moves them later, per vehicle type: ai.c
       line_smooth). */
    for (i = 0; i < g_wp_count; i++) resolve_line(&g_wp[i]);
    g_lines_serial++;
    /* A main point opens onto the waypoint its WP_PTRS third value names, when that one is on another branch: the
       game follows that link when the car has chosen the link's branch (spec_steer 0, spec_safetycar 2). Before
       12 November (evening) the port gave a main point the first branch point whose previous point it was: at
       Jacksonville500 the garage path (branch 1, previous 0) gave point 0 a pit entry the file does not have (the only
       change over the 37 installed AIW). */
    for (i = 0; i < g_wp_count; i++) {
        int link = g_wp[i].link;
        g_wp[i].pit_to = -1;
        if (g_wp[i].branch == 0 && link >= 0 && link < g_wp_count && g_wp[link].branch != 0) g_wp[i].pit_to = link;
        if (!(g_wp[i].score >= 0)) scored = 0;
    }
    /* The pit side of each point of a pit lane (sub_41ACB0, at the end of the AIW's read, branch 1..pitlanes): from the
       point, along the lane, the first point whose WP_PTRS third value names a point of the lap, or whose next point is
       on the lap, gives where the lane joins it; the byte is set when that last lane point lies on the negative side of
       the joined point's wp_perp ((lane wp_pos - lap wp_pos) . wp_perp < 0). After 1000 steps, or a chain that ends,
       it stays 0. The Automap moves a car in the lane on such a point up, on any other point of a branch down. */
    for (i = 0; i < g_wp_count; i++) {
        int cur = i, join = -1, steps = 0;
        g_wp[i].pit_side = 0;
        if (g_wp[i].branch == 0 || g_wp[i].branch > g_pitlanes) continue;
        for (;;) {
            int l = g_wp[cur].link, n = g_wp[cur].next;
            if (l >= 0 && l < g_wp_count && g_wp[l].branch == 0) {
                join = l;
                break;
            }
            if (n < 0 || n >= g_wp_count) break;
            if (g_wp[n].branch == 0) {
                join = n;
                break;
            }
            if (++steps > 1000) break;
            cur = n;
        }
        if (join >= 0) {
            const Wp *a = &g_wp[cur], *b = &g_wp[join];
            g_wp[i].pit_side = (a->cx - b->cx) * b->px + (a->cy - b->cy) * b->py + (a->cz - b->cz) * b->pz < 0;
        }
    }
    seen = calloc((size_t)g_wp_count, 1);
    if (!seen) return;
    for (i = 0; i < g_wp_count; i++) {
        int cur = i, guard = 0;
        float dist = 0;
        if (seen[i]) continue;
        while (cur >= 0 && cur < g_wp_count && !seen[cur] && g_wp[cur].branch == g_wp[i].branch && guard++ < g_wp_count) {
            int nxt = g_wp[cur].next;
            float dx, dz;
            g_wp[cur].along = dist;
            seen[cur] = 1;
            if (nxt < 0 || nxt >= g_wp_count || g_wp[nxt].branch != g_wp[cur].branch || nxt == i) {
                if (nxt == i) {
                    dx = g_wp[nxt].x - g_wp[cur].x;
                    dz = g_wp[nxt].z - g_wp[cur].z;
                    dist += sqrtf(dx * dx + dz * dz);
                }
                if (g_wp[i].branch == 0 && dist > g_lap_len) g_lap_len = dist;
                break;
            }
            dx = g_wp[nxt].x - g_wp[cur].x;
            dz = g_wp[nxt].z - g_wp[cur].z;
            dist += sqrtf(dx * dx + dz * dz);
            cur = nxt;
        }
    }
    free(seen);
    /* Lap distance and lap as the game has them (spec_safetycar 3.5.2, sub_595920 and sub_4840F0 as landmarks):
       along is the point's wp_score distance into the lap, from 0 near the timing line up to lap_length, the AIW's
       lap, which the game uses as the track length (results' TrackLength, automap, the HUD's flag icons 100 m from
       the line, lap distance wrap, queue position n x L + s). A car's lap distance is the wp_score of its waypoint
       plus its projection along the waypoints. Before 12 November (evening) the port summed the dry line from point 0
       (4031.5 m at Jacksonville500 for 4046.7, 2423.6 at Brianza_JR for 2418.1) and counted along from point 0,
       which is not where the lap starts (2028 m into it at Jacksonville500, 2264 at Brianza_JR). Port's fallback for
       an AIW without these keys (none installed): the dry line summed from point 0, pit points taking the distance of
       their link; the game would keep its defaults (a 3 m lap). */
    if (scored) {
        for (i = 0; i < g_wp_count; i++) g_wp[i].along = g_wp[i].score;
    } else {
        for (i = 0; i < g_wp_count; i++) {
            int link = g_wp[i].link;
            if (g_wp[i].branch != 0 && link >= 0 && link < g_wp_count) g_wp[i].along = g_wp[link].along;
        }
    }
    if (g_lap_key > 1.0f) g_lap_len = g_lap_key;
}

static void parse_aiw(const char *text) {
    const char *cursor = text;
    enum { SEC_OTHER, SEC_GRID, SEC_ALTGRID, SEC_TELEPORT, SEC_PITS, SEC_AUX } sec = SEC_OTHER;
    int team = -1;
    wp_clear();
    ai_reset();
    while (*cursor) {
        char line[256];
        const char *p;
        float v[4];
        cursor = next_line(cursor, line, sizeof(line));
        p = skip_ws(line);
        if (starts_key(p, "wp_pos=") && floats_after(p, "wp_pos=", v, 3) == 3) {
            wp_begin(v[0], v[1], v[2]);
            continue;
        }
        if (g_wp_open && starts_key(p, "wp_perp=") && floats_after(p, "wp_perp=", v, 3) == 3) {
            g_wp_perp[0] = v[0];
            g_wp_perp[1] = v[1];
            g_wp_perp[2] = v[2];
            continue;
        }
        if (g_wp_open && starts_key(p, "wp_path=")) {
            int n = floats_after(p, "wp_path=", v, 2);
            if (n >= 1) g_wp_dry = v[0];
            if (n >= 2) g_wp_wet = v[1];
            if (n >= 1) continue;
        }
        if (g_wp_open && starts_key(p, "wp_multipathlat=") && floats_after(p, "wp_multipathlat=", v, 2) == 2) {
            g_wp_in = v[0];
            g_wp_out = v[1];
            continue;
        }
        if (g_wp_open && starts_key(p, "wp_score=") && floats_after(p, "wp_score=", v, 2) == 2) {
            g_wp_score = v[1];
            continue;
        }
        if (g_wp_open && starts_key(p, "wp_galpha=") && floats_after(p, "wp_galpha=", v, 1) == 1) {
            g_wp_galpha = v[0];
            continue;
        }
        if (g_wp_open && starts_key(p, "wp_groove_lat=") && floats_after(p, "wp_groove_lat=", v, 1) == 1) {
            g_wp_glat = v[0];
            continue;
        }
        if (!g_wp_open && starts_key(p, "lap_length=") && one_float(p, "lap_length=", &v[0])) {
            g_lap_key = v[0];
            continue;
        }
        if (!g_wp_open && starts_key(p, "pitlanes=") && one_float(p, "pitlanes=", &v[0])) {
            g_pitlanes = file_ftoi(v[0]);
            continue;
        }
        if (g_wp_open && starts_key(p, "wp_width=")) {
            int nw = floats_after(p, "wp_width=", v, 4);
            if (nw >= 2) {
                g_wp_wl = v[0];
                g_wp_wr = v[1];
                g_wp_fl = nw >= 3 ? v[2] : 0;
                g_wp_fr = nw >= 4 ? v[3] : 0;
                continue;
            }
        }
        /* wp_dwidth: collision left, collision right, cut left, cut right (the AIW's own comment); the cut margins make
           the steward's cut track limits (spec_penalites 3.2, sub_4327A0 as a landmark). */
        if (g_wp_open && starts_key(p, "wp_dwidth=")) {
            int nd = floats_after(p, "wp_dwidth=", v, 4);
            g_wp_coll_l = nd >= 1 ? v[0] : 0;
            g_wp_coll_r = nd >= 2 ? v[1] : 0;
            g_wp_cut_l = nd >= 3 ? v[2] : 0;
            g_wp_cut_r = nd >= 4 ? v[3] : 0;
            if (nd >= 1) continue;
        }
        if (g_wp_open && starts_key(p, "wp_normal=") && floats_after(p, "wp_normal=", v, 3) == 3) {
            g_wp_normal[0] = v[0];
            g_wp_normal[1] = v[1];
            g_wp_normal[2] = v[2];
            continue;
        }
        if (g_wp_open && starts_key(p, "wp_lockedLats=")) {
            int bits = 0;
            ints_after(p, "wp_lockedLats=", &bits, 1);
            g_wp_locked = bits;
            continue;
        }
        if (!g_wp_open && starts_key(p, "WorstAdjust=") && one_float(p, "WorstAdjust=", &v[0])) {
            if (v[0] < 0.80000001f) v[0] = 0.80000001f;
            g_ai.worst = v[0];
            continue;
        }
        if (!g_wp_open && starts_key(p, "MidAdjust=") && one_float(p, "MidAdjust=", &g_ai.mid)) continue;
        /* The weather's fog and wet band (spec_meteo 3.4, 4.4); the colours and RainyDarkness are kept for the log. */
        if (!g_wp_open && starts_key(p, "IntermediateFogLevel=") && one_float(p, "IntermediateFogLevel=", &v[0])) {
            g_wfog.level = v[0];
            g_wfog.have_level = 1;
            continue;
        }
        if (!g_wp_open && starts_key(p, "IntermediateFogPlanes=") && floats_after(p, "IntermediateFogPlanes=", v, 2) == 2) {
            g_wfog.inter[0] = v[0];
            g_wfog.inter[1] = v[1];
            g_wfog.have_inter = 1;
            continue;
        }
        if (!g_wp_open && starts_key(p, "RainyFogPlanes=") && floats_after(p, "RainyFogPlanes=", v, 2) == 2) {
            g_wfog.rainy[0] = v[0];
            g_wfog.rainy[1] = v[1];
            g_wfog.have_rainy = 1;
            continue;
        }
        if (!g_wp_open && starts_key(p, "FogDensity=") && floats_after(p, "FogDensity=", v, 2) == 2) {
            g_wfog.dens[0] = v[0];
            g_wfog.dens[1] = v[1];
            g_wfog.have_dens = 1;
            continue;
        }
        if (!g_wp_open && starts_key(p, "IntermediateFogColor=") && floats_after(p, "IntermediateFogColor=", v, 3) == 3) {
            memcpy(g_wfog.inter_color, v, sizeof(g_wfog.inter_color));
            g_wfog.have_inter_color = 1;
            continue;
        }
        if (!g_wp_open && starts_key(p, "RainyFogColor=") && floats_after(p, "RainyFogColor=", v, 3) == 3) {
            memcpy(g_wfog.rainy_color, v, sizeof(g_wfog.rainy_color));
            g_wfog.have_rainy_color = 1;
            continue;
        }
        if (!g_wp_open && starts_key(p, "RainyDarkness=") && floats_after(p, "RainyDarkness=", v, 2) == 2) {
            g_wfog.darkness[0] = v[0];
            g_wfog.darkness[1] = v[1];
            g_wfog.have_darkness = 1;
            continue;
        }
        if (!g_wp_open && starts_key(p, "GrooveWidth=") && one_float(p, "GrooveWidth=", &v[0])) {
            g_wfog.groove_dry = v[0];
            continue;
        }
        if (!g_wp_open && starts_key(p, "GrooveHeightOffset=") && one_float(p, "GrooveHeightOffset=", &v[0])) {
            g_wfog.groove_h = v[0];
            continue;
        }
        if (!g_wp_open && starts_key(p, "GrooveWidthWet=") && one_float(p, "GrooveWidthWet=", &v[0])) {
            g_wfog.groove_wet = v[0];
            continue;
        }
        if (!g_wp_open && starts_key(p, "BestAdjust=") && one_float(p, "BestAdjust=", &v[0])) {
            if (v[0] > 1.2f) v[0] = 1.2f;
            g_ai.best = v[0];
            continue;
        }
        if (!g_wp_open && starts_key(p, "AIRange=") && one_float(p, "AIRange=", &g_ai.range)) continue;
        if (!g_wp_open && starts_key(p, "slowwhenpushed=") && one_float(p, "slowwhenpushed=", &v[0])) {
            if (v[0] < 0) v[0] = 0;
            if (v[0] > 1.0f) v[0] = 1.0f;
            g_ai.slow = v[0];
            continue;
        }
        if (!g_wp_open && starts_key(p, "LaneSpacing=") && one_float(p, "LaneSpacing=", &g_ai.lane)) continue;
        if (starts_key(p, "FuelUse=") && one_float(p, "FuelUse=", &g_ai.fuel_use)) continue;
        if (starts_key(p, "drivinglines=")) {
            float dl = 1.0f;
            if (one_float(p, "drivinglines=", &dl)) g_ai.lines = file_ftoi(dl);
            continue;
        }
        if (!g_wp_open && starts_key(p, "pitlanepaths=")) {
            /* Two integers (sub_41CFE0, defaults 7 and 9): the first is the line asked for at the XPITIN line and on the
               way out of a stall (sub_4292C0 event 4, sub_42C020 state 19); no AI function reads the second. */
            int v2[2] = {7, 9};
            if (ints_after(p, "pitlanepaths=", v2, 2) >= 1) g_ai.pit_path = v2[0];
            continue;
        }
        if (!g_wp_open && starts_key(p, "AIBrakingStiffness=")) {
            int ns = floats_after(p, "AIBrakingStiffness=", v, 3);
            if (ns >= 1) g_ai.stiff[0] = v[0];
            if (ns >= 2) g_ai.stiff[1] = v[1];
            if (ns >= 3) g_ai.stiff[2] = v[2];
            if (ns >= 1) continue;
        }
        if (g_wp_open && starts_key(p, "wp_wpse=")) {
            /* The waypoint's speed event (sub_41CFE0): 1 or 7 make it the pit lane's limit for good (kept as 1: its speed
               pointer on Vp, its deadline infinite), anything else none. */
            int e = 0;
            ints_after(p, "wp_wpse=", &e, 1);
            g_wp_wpse = e == 1 || e == 7;
            continue;
        }
        if (g_wp_open && starts_key(p, "wp_bitfields=")) {
            ints_after(p, "wp_bitfields=", &g_wp_bits, 1);
            continue;
        }
        if (!g_wp_open && starts_key(p, "waypointspan=") && one_float(p, "waypointspan=", &v[0])) {
            g_wp_span = v[0];
            continue;
        }
        if (g_wp_open && starts_key(p, "wp_branchID=")) {
            int b = 0;
            ints_after(p, "wp_branchID=", &b, 1);
            g_wp_branch = b;
            continue;
        }
        if (g_wp_open && starts_key(p, "WP_PTRS=")) {
            int q[4] = {-1, -1, -1, 0};
            if (ints_after(p, "WP_PTRS=", q, 4) >= 2) {
                g_wp_prev = q[0];
                g_wp_next = q[1];
                g_wp_link = q[2];
            }
            wp_commit();
            continue;
        }
        if (*p == '[') {
            sec = strncasecmp(p, "[GRID]", 6) == 0       ? SEC_GRID
                  : strncasecmp(p, "[ALTGRID]", 9) == 0  ? SEC_ALTGRID
                  : strncasecmp(p, "[TELEPORT]", 10) == 0 ? SEC_TELEPORT
                  : strncasecmp(p, "[PITS]", 6) == 0      ? SEC_PITS
                  : strncasecmp(p, "[AUX]", 5) == 0       ? SEC_AUX
                                                          : SEC_OTHER;
            continue;
        }
        if (starts_key(p, "startinggrid=")) {
            g_grid_size = atoi(strchr(p, '=') + 1);
            continue;
        }
        if (sec == SEC_GRID) {
            aiw_grid(p);
        } else if (sec == SEC_ALTGRID) {
            aiw_altgrid(p);
        } else if (sec == SEC_TELEPORT) {
            aiw_slot(p, g_teleport, &g_teleport_count);
        } else if (sec == SEC_AUX) {
            aiw_slot(p, g_aux, &g_aux_count);
        } else if (sec == SEC_PITS) {
            if (starts_key(p, "TeamIndex=")) {
                /* TeamIndex=0 has no parentheses; TeamIndex=(0) is accepted too. */
                const char *q = strchr(p, '=');
                char *end = 0;
                float tv;
                if (!q) continue;
                q = skip_ws(q + 1);
                if (*q == '(') q++;
                tv = strtof(q, &end);
                if (end == q) continue;
                team = file_ftoi(tv);
                if (team >= 0 && team < PIT_SLOTS && team >= g_pit_count) g_pit_count = team + 1;
            } else if (team < 0 || team >= PIT_SLOTS) {
                continue;
            } else if (starts_key(p, "PitPos=") && floats_after(p, "PitPos=", v, 3) == 3) {
                memcpy(g_pit[team], v, 3 * sizeof(float));
                g_pit_valid[team] |= v[0] != 0 || v[2] != 0;
            } else if (starts_key(p, "PitOri=") && floats_after(p, "PitOri=", v, 3) == 3) {
                g_pit[team][3] = v[1];
                g_pit_valid[team] |= v[0] != 0 || v[1] != 0 || v[2] != 0;
            } else if (starts_key(p, "GarPos=") && floats_after(p, "GarPos=", v, 4) == 4 && v[0] >= 0 && v[0] < GARAGE_SPOTS) {
                int s = (int)v[0];
                memcpy(g_garage[team][s], v + 1, 3 * sizeof(float));
                g_garage_valid[team][s] |= v[1] != 0 || v[3] != 0;
            } else if (starts_key(p, "GarOri=") && floats_after(p, "GarOri=", v, 4) == 4 && v[0] >= 0 && v[0] < GARAGE_SPOTS) {
                int s = (int)v[0];
                g_garage[team][s][3] = v[2];
                g_garage_valid[team][s] |= v[1] != 0 || v[2] != 0 || v[3] != 0;
            }
        }
    }
    wp_finish();
}

static int sibling(const char *gdb_path, const char *ext, char *out, size_t cap) {
    char dir[PATH_CAP];
    char name[96];
    const char *slash = strrchr(gdb_path, '/');
    char *dot;
    parent_of(gdb_path, dir, sizeof(dir));
    str_copy(name, sizeof(name), slash ? slash + 1 : gdb_path);
    dot = strrchr(name, '.');
    if (dot) {
        *dot = 0;
    }
    if (strlen(name) + strlen(ext) + 1 >= sizeof(name)) {
        return 0;
    }
    strcat(name, ext);
    return find_ci(dir, name, out, cap);
}

static void beam_lists_free(void);

void track_unload(void) {
    /* The track's hold on the registry of materials goes (the cars' stay with their models). */
    matreg_release(&g_matreg);
    int i;
    /* ~Wet Mirror View's target */
    glview_target_free(&g_wv.t);
    g_wv.on = 0;
    g_exit_have = 0;
    memset(g_actor, 0, sizeof(g_actor));
    crew_unload();
    /* spec_circuits 11: the animated maps, the steward's lamps, the number pylon. */
    free(g_banim);
    g_banim = 0;
    g_banim_n = g_banim_cap = 0;
    g_lamp_n = 0;
    g_lamp_want[0] = g_lamp_want[1] = 0;
    g_score_shown = 0;
    pylon_unload();
    shadows_scene_end();
    for (i = 0; i < g_cdraw_n; i++) {
        gfx_buf_free(&g_cdraw[i].vbo);
        gfx_buf_free(&g_cdraw[i].ibo);
    }
    free(g_cdraw);
    free(g_tcast);
    g_cdraw = 0;
    g_tcast = 0;
    g_cdraw_n = g_cdraw_cap = g_tcast_n = g_tcast_cap = 0;
    for (i = 0; i < g_blot_n; i++) {
        if (g_blot_tex[i]) glview_free_tex(g_blot_tex[i]);
    }
    g_blot_n = 0;
    for (i = 0; i < g_batch_count; i++) {
        gfx_buf_free(&g_batches[i].vbo);
        gfx_buf_free(&g_batches[i].ibo);
        lot_free_sized(g_batches[i].data, 0);
        lot_free_sized(g_batches[i].idx, 0);
    }
    lot_arenas_free(0);
    for (i = 0; i < g_chunk_count; i++) {
        gfx_buf_free(&g_chunk_vbo[i]);
        gfx_buf_free(&g_chunk_ibo[i]);
    }
    free(g_chunk_vbo);
    free(g_chunk_ibo);
    free(g_lot_idx);
    free(g_vis);
    free(g_piece);
    free(g_recv_mesh);
    free(g_recv_range);
    g_recv_mesh = 0;
    g_recv_range = 0;
    g_recv_mesh_n = g_recv_mesh_cap = g_recv_range_n = g_recv_range_cap = 0;
    beam_lists_free();
    movie_textures_close();
    g_chunk_vbo = g_chunk_ibo = 0;
    g_lot_idx = 0;
    g_vis = 0;
    g_piece = 0;
    g_piece_count = g_piece_cap = 0;
    g_chunk_count = 0;
    free(g_mats);
    g_mats = 0;
    g_mat_count = 0;
    free(g_mat_wet);
    g_mat_wet = 0;
    free(g_mat_frame[0]);
    free(g_mat_frame[1]);
    g_mat_frame[0] = g_mat_frame[1] = 0;
    for (i = 0; i < g_tex_count; i++) {
        /* A map a car still holds (spec_materiaux_textures 2) is freed when the car lets it go (track_return_tex). */
        if ((g_tex[i] & 0xFF000000u) != TEX_HOLD && !borrowed(g_tex[i]) && !rmap_tex(g_tex[i])) glview_free_tex(g_tex[i]);
    }
    free(g_tex_req);
    g_tex_req = 0;
    g_tex_defer = 0;
    g_tex_auto = 0;
    mas_search_free(&g_files);
    free(g_batches);
    free(g_slots);
    free(g_order);
    free(g_tex_name);
    free(g_tex);
    grid_free(&g_ground);
    grid_free(&g_walls);
    grid_free(&g_trig);
    sg_free();
    hat_free(&g_hat);
    water_free();
    water_gpu_free();
    free(g_hat_in);
    g_hat_in = 0;
    g_hat_in_n = g_hat_in_cap = 0;
    g_trig_gen++;
    g_batches = 0;
    g_slots = 0;
    g_order = 0;
    memset(g_order_start, 0, sizeof(g_order_start));
    g_tex_name = 0;
    g_tex = 0;
    g_batch_count = g_tex_count = 0;
    g_batch_cap = g_slot_cap = g_tex_cap = g_mat_cap = 0;
    g_grid_count = g_grid_size = 0;
    g_grid_at = -1;
    memset(g_grid_on, 0, sizeof(g_grid_on));
    memset(g_alt, 0, sizeof(g_alt));
    g_alt_at = -1;
    g_alt_next = 0;
    g_teleport_count = g_pit_count = g_aux_count = 0;
    wp_clear();
    ai_reset();
    g_reverse_pits = 0;
    g_race_laps = 0;
    g_race_minutes = 0;
    for (i = 0; i < g_dyn_count; i++) free(g_dyn[i].poses);
    free(g_dyn);
    free(g_dyn_batch);
    memset(g_girl, 0, sizeof(g_girl));
    for (i = 0; i < 2; i++) {
        if (g_sign_tex[i]) glview_free_tex(g_sign_tex[i]);
        g_sign_tex[i] = 0;
    }
    free(g_inst_vis);
    free(g_reqs);
    free(g_sinst);
    scg_free();
    rmap_clear();
    oset_free();
    omni_clear();
    shaders_omni(0);
    g_night_mat = -1;
    g_dyn = 0;
    g_dyn_batch = 0;
    g_inst_vis = 0;
    g_reqs = 0;
    g_sinst = 0;
    g_dyn_count = g_dyn_cap = g_inst_count = g_inst_cap = g_inst_moveable = g_req_cap = g_sinst_n = g_sinst_cap = 0;
    g_sounder_count = 0;
    g_session_mask = g_day_mask = ~0u;
    g_tod_session = -1;
    memset(g_box_inst, 0, sizeof(g_box_inst));
    memset(g_box_mat, 0, sizeof(g_box_mat));
    objects_clear();
    particles_reset();
    sky_reset();
    /* the sun's kept maps hold this track's casters */
    sun_keep_forget();
    g_loaded = 0;
}

/* The game's pit crew and lane worker (pitcrew.cpp, spec_stands 8.2 to 8.4): STARTBOX.GMT (the crew, from Pitcrew
   Detail 2) and TRACKWORKERLEFT / TRACKWORKERRIGHT.GMT (from 1), read from PitsDir's PITS.MAS (the game opens PitsDir
   as a folder of the search, TEAM.MAS and PITS.MAS; the scene's archives are shut by then: commonmaps.mas's own
   STARTBOX.GMT is not the one). Their maps are looked for in the scene's window with PitsDir and PITS.MAS behind it.
   Each is an instance drawn with the pose the race gives it (track_actor_pose), out of every collision. */
static void actors_load(void) {
    static const char *const meshes[3] = {"STARTBOX.GMT", "TRACKWORKERLEFT.GMT", "TRACKWORKERRIGHT.GMT"};
    char pits[PATH_CAP], mas[PATH_CAP + 16], line[PATH_CAP + 96];
    int detail = settings_pitcrew_detail(), k;
    MasSearch s;
    memset(g_actor, 0, sizeof(g_actor));
    if (detail < 1 || !g_dyn) return;
    rfm_config_value(g_files.dirs[0].path, "PitsDir", "GameData\\Scripts\\", pits, sizeof(pits));
    snprintf(mas, sizeof(mas), "%sPITS.MAS", pits);
    mas_search_init(&s, g_files.dirs[0].path, g_files.dirs[0].path);
    mas_search_path(&s, pits);
    mas_search_mas(&s, "TEAM.MAS");
    mas_search_mas(&s, mas);
    mas_search_path(&g_files, pits);
    mas_search_mas(&g_files, mas);
    for (k = detail >= 2 ? 0 : 1; k < 3; k++) {
        uint8_t *data = 0;
        size_t size = 0;
        GmtMesh *mesh;
        MeshReq req;
        int d;
        if (!mas_search_read(&s, meshes[k], &data, &size) || !data) {
            snprintf(line, sizeof(line), "pitcrew: %s not found in %s", meshes[k], mas);
            glview_log(line);
            continue;
        }
        mesh = calloc(1, sizeof(GmtMesh));
        d = mesh ? dyn_new() : -1;
        if (d < 0 || !gmt_parse_full_owned(data, size, mesh)) {
            if (d >= 0) g_dyn_count--;
            free(data);
            free(mesh);
            continue;
        }
        free(data);
        memset(&req, 0, sizeof(req));
        str_copy(req.file, sizeof(req.file), meshes[k]);
        str_copy(req.name, sizeof(req.name), k == 0 ? "PITCREWNORMAL" : k == 1 ? "PitDirLeft" : "PitDirRight");
        req.obj_type = -1;
        req.dyn = d;
        req.moveable = 1;
        req.inst = -1;
        req.reflect = -1;
        req.sky_rec = -1;
        req.sky_own = req.sky_under = -1;
        req.lod_in = mesh->lod_in;
        req.lod_out = mesh->lod_out;
        g_dyn[d].actor = 1;
        {
            /* Its materials, a generic one (the game's table, wcpitbody...) marked: the game loads the crew and the
               lane worker inside the player's car's load, so such a material wears that car's livery map of its slot
               (spec_modeles_voiture 6.7; set once the car is loaded, track_set_actor_livery). */
            char mats[400];
            int m, gen = 0;
            size_t len = 0;
            mats[0] = 0;
            for (m = 0; m < mesh->material_count && len + 2 < sizeof(mats); m++) {
                int slot = spin_generic_slot(mesh->materials[m].name), test = 0;
                if (slot < 0 && g_test_lv_slot >= 0 && strcasecmp(mesh->materials[m].name, g_test_lv_mat) == 0) {
                    slot = g_test_lv_slot;
                    test = 1;
                }
                snprintf(mats + len, sizeof(mats) - len, "%s%s%s", m ? ", " : "", mesh->materials[m].name,
                         test ? " (taken as generic by the test word actorlivery)" : slot >= 0 ? " (generic)" : "");
                len = strlen(mats);
                gen += slot >= 0;
            }
            snprintf(line, sizeof(line), "pitcrew: %s's materials: %s; %d of the car's livery (generic)", meshes[k], mats, gen);
            glview_log(line);
        }
        g_actor_livery = 1;
        adopt(mesh, &req, 0);
        g_actor_livery = 0;
        gmt_free(mesh);
        free(mesh);
        g_actor[k] = d + 1;
        snprintf(line, sizeof(line), "pitcrew: %s from %s (Pitcrew Detail %d), drawn within %.0f m", meshes[k], mas, detail,
                 g_dyn[d].lod ? sqrtf(g_dyn[d].lod_out2) : -1.0f);
        glview_log(line);
    }
    mas_search_free(&s);
}

/* The grid hostesses' models (sub_485650, spec_mods_seuls 8): the game opens <track>.MAS and <track>MAP.MAS, then
   VehiclesDir's CDB.MAS ("Could not load CDB.MAS": nothing) and CMAPS.MAS ("Could not load CMAPS.MAS": nothing), and
   loads GRIDGIRLA, B or C.GMT for each car and GGIRLSIGN.GMT for its sign at each race with a grid walkthrough or
   reconnaissance laps. The port reads the four models once with the track (the same files), each a Dyn drawn at the
   poses the race gives (track_grid_girls); their maps are looked for in the scene's window, CDB.MAS and CMAPS.MAS
   behind it (kept open with it, as PITS.MAS for the crew). */
static void girls_load(const char *gdb_path) {
    static const char *const files[4] = {"GRIDGIRLA.GMT", "GRIDGIRLB.GMT", "GRIDGIRLC.GMT", "GGIRLSIGN.GMT"};
    char vdir[PATH_CAP], rel[PATH_CAP + 16], base[PATH_CAP], line[PATH_CAP + 96], *dot;
    int k, cdb, cmaps;
    memset(g_girl, 0, sizeof(g_girl));
    memset(g_sign_tex, 0, sizeof(g_sign_tex));
    g_girl_mas_n = 0;
    if (!g_dyn || !gdb_path) return;
    str_copy(base, sizeof(base), gdb_path);
    dot = strrchr(base, '.');
    if (dot && dot > base) *dot = 0;
    parent_of(gdb_path, g_girl_dir, sizeof(g_girl_dir));
    snprintf(g_girl_mas[g_girl_mas_n++], PATH_CAP, "%s.MAS", base);
    snprintf(g_girl_mas[g_girl_mas_n++], PATH_CAP, "%sMAP.MAS", base);
    rfm_config_value(g_files.dirs[0].path, "VehiclesDir", "GameData\\Vehicles\\", vdir, sizeof(vdir));
    snprintf(rel, sizeof(rel), "%sCDB.MAS", vdir);
    cdb = g_files.mas_count < MAS_SEARCH_MAS && mas_search_mas(&g_files, rel);
    if (!cdb) {
        glview_log("gridgirls: Could not load CDB.MAS");
        return;
    }
    str_copy(g_girl_mas[g_girl_mas_n++], PATH_CAP, g_files.mas[g_files.mas_count - 1].path);
    snprintf(rel, sizeof(rel), "%sCMAPS.MAS", vdir);
    cmaps = g_files.mas_count < MAS_SEARCH_MAS && mas_search_mas(&g_files, rel);
    if (!cmaps) {
        glview_log("gridgirls: Could not load CMAPS.MAS");
        return;
    }
    str_copy(g_girl_mas[g_girl_mas_n++], PATH_CAP, g_files.mas[g_files.mas_count - 1].path);
    for (k = 0; k < 4; k++) {
        uint8_t *data = 0;
        size_t size = 0;
        GmtMesh *mesh;
        MeshReq req;
        int d, i, j;
        if (!mas_search_read(&g_files, files[k], &data, &size) || !data) {
            snprintf(line, sizeof(line), "gridgirls: CUBE error loading pitcrew mesh %s: not found", files[k]);
            glview_log(line);
            free(data);
            continue;
        }
        mesh = calloc(1, sizeof(GmtMesh));
        d = mesh ? dyn_new() : -1;
        if (d < 0 || !gmt_parse_full_owned(data, size, mesh)) {
            if (d >= 0) g_dyn_count--;
            free(data);
            free(mesh);
            continue;
        }
        free(data);
        g_girl_low[k] = 1e30f;
        for (i = 0; i < mesh->prim_count; i++) {
            for (j = 0; j < mesh->prims[i].vcount; j++) {
                float y = mesh->prims[i].verts[(size_t)j * 8 + 1];
                if (y < g_girl_low[k]) g_girl_low[k] = y;
            }
        }
        if (!(g_girl_low[k] < 1e29f)) g_girl_low[k] = 0;
        memset(&req, 0, sizeof(req));
        str_copy(req.file, sizeof(req.file), files[k]);
        str_copy(req.name, sizeof(req.name), k < 3 ? "GridModel00" : "GridSign00");
        req.obj_type = -1;
        req.dyn = d;
        req.moveable = 1;
        req.inst = -1;
        req.reflect = -1;
        req.sky_rec = -1;
        req.sky_own = req.sky_under = -1;
        req.lod_in = mesh->lod_in;
        req.lod_out = mesh->lod_out;
        g_dyn[d].actor = 1;
        g_sign_loading = k == 3;
        adopt(mesh, &req, 0);
        g_sign_loading = 0;
        gmt_free(mesh);
        free(mesh);
        g_girl[k] = d + 1;
        snprintf(line, sizeof(line), "gridgirls: %s (lowest point %.3f m)", files[k], g_girl_low[k]);
        glview_log(line);
    }
}

int track_grid_girls_ready(void) {
    return g_girl[0] || g_girl[1] || g_girl[2] || g_girl[3];
}

float track_grid_girl_low(int model) {
    return model >= 0 && model < 4 ? g_girl_low[model] : 0;
}

/* The poses of one model (rows then place, 12 floats each); n 0 takes it away. */
void track_grid_girls_pose(int model, const float (*poses)[12], int n) {
    Dyn *d;
    if (model < 0 || model > 3 || !g_girl[model]) return;
    d = &g_dyn[g_girl[model] - 1];
    if (n > d->pose_cap) {
        float(*z)[12] = realloc(d->poses, (size_t)n * sizeof(*z));
        if (!z) return;
        d->poses = z;
        d->pose_cap = n;
    }
    if (!d->poses) {
        d->poses = calloc(1, sizeof(*d->poses));
        if (!d->poses) return;
        d->pose_cap = 1;
    }
    if (n > 0) memcpy(d->poses, poses, (size_t)n * sizeof(*poses));
    d->pose_n = n;
}

/* sub_5BDDC0 on the signs' global materials: the first of the names found (the track's archives, CDB.MAS, CMAPS.MAS,
   then a loose file of the track's folder) becomes the map of every WCNUMBER (which 0) or WCFLAG (1) batch of the sign;
   none found: the message of the game and the map kept. */
int track_grid_sign_map(int which, const char *const *names, int n) {
    int c, k, i;
    char line[300];
    if (which < 0 || which > 1 || !g_girl[3]) return 0;
    for (c = 0; c < n; c++) {
        uint8_t *data = 0;
        size_t size = 0;
        char path[PATH_CAP];
        if (!names[c] || !names[c][0]) continue;
        for (k = 0; k < g_girl_mas_n && !data; k++) {
            MasIndex idx;
            if (mas_index_open(&idx, g_girl_mas[k])) {
                if (!mas_index_extract(&idx, names[c], &data, &size)) data = 0;
                mas_index_free(&idx);
            }
        }
        if (!data && find_ci(g_girl_dir, names[c], path, sizeof(path))) {
            if (!read_file(path, &data, &size)) data = 0;
        }
        if (data) {
            unsigned tex = glview_upload_encoded(names[c], data, size, 1).tex;
            free(data);
            if (!tex) continue;
            if (g_sign_tex[which]) glview_free_tex(g_sign_tex[which]);
            g_sign_tex[which] = tex;
            for (i = 0; i < g_batch_count; i++) {
                if (g_batches[i].gsign == which + 1) g_batches[i].tex = tex;
            }
            return 1;
        }
    }
    snprintf(line, sizeof(line), "gridgirls: Unable to adjust texture for material: %s, tex0=%s, tex1=%s, tex2=%s", which ? "WCFLAG" : "WCNUMBER",
             n > 0 && names[0] ? names[0] : "", n > 1 && names[1] ? names[1] : "", n > 2 && names[2] ? names[2] : "");
    glview_log(line);
    return 0;
}

int track_pit_exit_objects(float out[2][3]) {
    int n = 0, k;
    for (k = 0; k < 2; k++) {
        if (g_exit_have & (1 << k)) memcpy(out[n++], g_exit_obj[k], 3 * sizeof(float));
    }
    return n;
}

void track_actor_prof_line(char *out, size_t cap, int frames) {
    float f = frames > 0 ? 1.0f / (float)frames : 0.0f;
    size_t n;
    n = (size_t)snprintf(out, cap, "prof pitcrew: %d of 3 loaded (crew %d), %.2f instances %.1f draws %.0f tris, %.3f ms per frame",
                         (g_actor[0] > 0) + (g_actor[1] > 0) + (g_actor[2] > 0), g_actor[0] > 0, (float)g_actor_shown * f, (float)g_actor_draws * f,
                         (float)g_actor_tris * f, (float)g_actor_us / 1000.0f * f);
    g_actor_shown = g_actor_draws = g_actor_tris = 0;
    g_actor_us = 0;
    /* the port's animated crew (crew.h) */
    if (n < cap) crew_prof_tail(out + n, cap - n, frames);
}
int track_actor(int which) {
    return which >= 0 && which < 3 && g_actor[which] > 0;
}

void track_actor_pose(int which, int shown, const float pos[3], const float rot[9]) {
    Dyn *d;
    if (!track_actor(which)) return;
    d = &g_dyn[g_actor[which] - 1];
    d->shown = shown;
    if (pos) memcpy(d->apos, pos, sizeof(d->apos));
    if (rot) memcpy(d->arot, rot, sizeof(d->arot));
}

/* ---- Port tool: the track survey (test word "tracksurvey"; apps.c apps_track_survey) ---- */

static void *sv_grow(void *p, int *cap, int need, size_t size) {
    if (need <= *cap) return p;
    {
        int c = *cap ? *cap * 2 : 256;
        void *g;
        while (c < need) c *= 2;
        g = realloc(p, (size_t)c * size);
        if (!g) return 0;
        *cap = c;
        return g;
    }
}

static void sv_clear(void) {
    free(g_sv.inst);
    free(g_sv.mesh);
    free(g_sv.win);
    free(g_sv.tex);
    free(g_sv.req_mesh);
    {
        int on = g_sv.on;
        memset(&g_sv, 0, sizeof(g_sv));
        g_sv.on = on;
    }
}

void track_survey_begin(int on) {
    sv_clear();
    g_sv.on = on;
}

static int sv_inst_open(const char *name, int parent, int depth) {
    SvInst *g = sv_grow(g_sv.inst, &g_sv.inst_cap, g_sv.inst_n + 1, sizeof(SvInst));
    SvInst *s;
    if (!g) return -1;
    g_sv.inst = g;
    s = &g_sv.inst[g_sv.inst_n];
    memset(s, 0, sizeof(*s));
    str_copy(s->name, sizeof(s->name), name);
    s->parent = parent;
    s->depth = depth;
    s->obj_type = -1;
    s->sinst = -1;
    s->mesh0 = -1;
    return g_sv.inst_n++;
}

static void sv_mesh_line(int inst, const char *file, unsigned bits, float lod_in, float lod_out, int req, int why) {
    SvMesh *g = sv_grow(g_sv.mesh, &g_sv.mesh_cap, g_sv.mesh_n + 1, sizeof(SvMesh));
    SvMesh *m;
    if (!g || inst < 0) return;
    g_sv.mesh = g;
    m = &g_sv.mesh[g_sv.mesh_n];
    memset(m, 0, sizeof(*m));
    m->inst = inst;
    str_copy(m->file, sizeof(m->file), file);
    m->bits = (uint16_t)bits;
    m->lod_in = lod_in;
    m->lod_out = lod_out;
    m->req = req;
    m->why = (uint8_t)why;
    if (g_sv.inst[inst].mesh0 < 0) g_sv.inst[inst].mesh0 = g_sv.mesh_n;
    g_sv.inst[inst].meshes++;
    if (req >= 0) {
        int old = g_sv.req_cap, k;
        int *r = sv_grow(g_sv.req_mesh, &g_sv.req_cap, req + 1, sizeof(int));
        if (r) {
            g_sv.req_mesh = r;
            for (k = old; k < g_sv.req_cap; k++) r[k] = -1;
            r[req] = g_sv.mesh_n;
        }
    }
    g_sv.mesh_n++;
}

/* A folder's path compared without case and with either separator (the window's are resolved on the disk's names). */
static int sv_same_dir(const char *a, const char *b) {
    for (; *a && *b; a++, b++) {
        char x = *a == '\\' ? '/' : (char)tolower((unsigned char)*a), y = *b == '\\' ? '/' : (char)tolower((unsigned char)*b);
        if (x != y) return 0;
    }
    while (*a == '/' || *a == '\\') a++;
    while (*b == '/' || *b == '\\') b++;
    return !*a && !*b;
}

static void sv_window(int mas, const char *value, int ok, const char *path) {
    SvWin *g = sv_grow(g_sv.win, &g_sv.win_cap, g_sv.win_n + 1, sizeof(SvWin));
    SvWin *w;
    if (!g) return;
    g_sv.win = g;
    w = &g_sv.win[g_sv.win_n++];
    w->mas = (uint8_t)mas;
    w->ok = (uint8_t)ok;
    str_copy(w->value, sizeof(w->value), value);
    str_copy(w->path, sizeof(w->path), path ? path : "");
    if (!ok && !mas) {
        /* A SearchPath not added: the folder is already in the window (the game ignores it too), or there is none. */
        char rel[PATH_CAP], cand[PATH_CAP];
        size_t n;
        int k, j;
        str_copy(rel, sizeof(rel), value);
        str_trim(rel);
        n = strlen(rel);
        while (n > 0 && (rel[n - 1] == '\\' || rel[n - 1] == '/')) rel[--n] = 0;
        for (k = 0; k < 2 && w->ok != 2; k++) {
            const char *from = k == 0 ? g_files.dirs[0].path : g_files.base;
            if (!from[0]) continue;
            if (!strcmp(rel, ".") || !rel[0]) snprintf(cand, sizeof(cand), "%s", from);
            else snprintf(cand, sizeof(cand), "%s/%s", from, rel);
            for (j = 1; j < g_files.dir_count; j++) {
                if (sv_same_dir(cand, g_files.dirs[j].path)) {
                    w->ok = 2;
                    str_copy(w->path, sizeof(w->path), g_files.dirs[j].path);
                }
            }
        }
    }
}

static void sv_tex(char kind, const char *name) {
    char (*g)[72] = sv_grow(g_sv.tex, &g_sv.tex_cap, g_sv.tex_n + 1, sizeof(*g_sv.tex));
    if (!g) return;
    g_sv.tex = g;
    g_sv.tex[g_sv.tex_n][0] = kind;
    str_copy(g_sv.tex[g_sv.tex_n] + 1, sizeof(g_sv.tex[0]) - 1, name);
    g_sv.tex_n++;
}

static void sv_req_result(int req, int status, const GmtMesh *mesh) {
    SvMesh *m;
    if (req < 0 || req >= g_sv.req_cap || g_sv.req_mesh[req] < 0) return;
    m = &g_sv.mesh[g_sv.req_mesh[req]];
    m->status = (uint8_t)status;
    if (mesh) {
        /* Its place: the centre of its vertices' box (as the scene places them) and half its diagonal (the file's own
           sphere is not always the mesh's: Targa_rally's xsector1.GMT says 9.7 km). */
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, mv[12];
        int i, v, k, moved = req_move(&g_reqs[req], mesh, mv);
        for (i = 0; i < mesh->prim_count; i++) {
            for (v = 0; v < mesh->prims[i].vcount; v++) {
                float pnt[3];
                memcpy(pnt, mesh->prims[i].verts + (size_t)v * 8, sizeof(pnt));
                if (moved) move_point(mv, pnt);
                for (k = 0; k < 3; k++) {
                    if (!(pnt[k] == pnt[k])) continue;
                    if (pnt[k] < lo[k]) lo[k] = pnt[k];
                    if (pnt[k] > hi[k]) hi[k] = pnt[k];
                }
            }
        }
        if (lo[0] <= hi[0]) {
            for (k = 0; k < 3; k++) m->sph[k] = 0.5f * (lo[k] + hi[k]);
            m->sph[3] = 0.5f * sqrtf((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) + (hi[2] - lo[2]) * (hi[2] - lo[2]));
        }
        if (trigger_for(g_reqs[req].name)) {
            /* The trigger's planes: its triangles' centres, gathered. */
            for (i = 0; i < mesh->prim_count; i++) {
                const GmtPrim *pr = &mesh->prims[i];
                int t;
                for (t = 0; t + 2 < pr->icount; t += 3) {
                    float c[3] = {0, 0, 0};
                    int j, near = -1;
                    for (j = 0; j < 3; j++) {
                        float pnt[3];
                        memcpy(pnt, pr->verts + (size_t)pr->indices[t + j] * 8, sizeof(pnt));
                        if (moved) move_point(mv, pnt);
                        for (k = 0; k < 3; k++) c[k] += pnt[k] / 3.0f;
                    }
                    if (!(c[0] == c[0]) || !(c[1] == c[1]) || !(c[2] == c[2])) continue;
                    for (j = 0; j < m->spots && near < 0; j++) {
                        float dx = m->spot[j][0] - c[0], dz = m->spot[j][2] - c[2];
                        if (dx * dx + dz * dz < 2500.0f) near = j;
                    }
                    if (near >= 0) {
                        m->spot_n[near]++;
                    } else if (m->spots < SV_SPOTS) {
                        memcpy(m->spot[m->spots], c, sizeof(c));
                        m->spot_n[m->spots++] = 1;
                    }
                }
            }
        }
    }
}

/* Where the window gives a file: "<path>" for a loose one, "<MAS path>:<member as its directory has it>"; with the mod
   archive that holds the loose file or the MAS ("archive <name>") or "folder". 0 when the window has no such file. */
static int sv_where(const char *name, char *out, size_t cap) {
    MasWhere w;
    char arc[256];
    if (!name || !name[0] || !mas_search_where(&g_files, name, &w)) return 0;
    if (!modfs_archive_of(w.path, arc, sizeof(arc))) str_copy(arc, sizeof(arc), "folder");
    else {
        char tmp[300];
        snprintf(tmp, sizeof(tmp), "archive %s", arc);
        str_copy(arc, sizeof(arc), tmp);
    }
    if (w.mas >= 0) snprintf(out, cap, "%s:%s [%s]", w.path, w.member, arc);
    else snprintf(out, cap, "%s [%s]", w.path, arc);
    return 1;
}

/* A map's file as the scene's loaders look for it (base_file's order for a base map; the .dds then the name for a stage
   or a cube map). */
static int sv_tex_where(const char *kind_name, char *out, size_t cap, char *file, size_t fcap) {
    int step;
    if (kind_name[0] == 'b' || kind_name[0] == 'a') {
        int frame = kind_name[0] == 'a' ? atoi(kind_name + 1) : -1;
        const char *name = kind_name[0] == 'a' && strlen(kind_name) > 4 ? kind_name + 4 : kind_name + 1;
        for (step = 0; base_file(name, frame, step, file, fcap); step++) {
            if (sv_where(file, out, cap)) return 1;
        }
        return 0;
    }
    {
        char base[72];
        char *dot;
        str_copy(base, sizeof(base), kind_name + 1);
        dot = strrchr(base, '.');
        if (dot) *dot = 0;
        snprintf(file, fcap, "%s.dds", base);
        if (sv_where(file, out, cap)) return 1;
        str_copy(file, fcap, kind_name + 1);
        return sv_where(file, out, cap);
    }
}

static float seg_tri(const float a[3], const float d[3], const float *t, float n_out[3]);
static int hat_surface(float x, float z, float y_hint, float *y, float normal[3], const TrackTerrain **terrain, unsigned *tests);
static int ground_probe(float x, float y, float z, float up, int any, int *tri, float *gy, float normal[3], const TrackTerrain **terrain,
                        unsigned *tests);

/* The fixed collision instances a car's box at a place cuts (walls grid): 16 segments of the box (from the place, the
   nose's point, 4.2 m back, 1.8 m wide, from 0.2 to 1.3 m above y). Each instance's ScnInst once in hit[] (n at most
   room); the count of triangles cut. */
static int sv_box_walls(const float p[3], float y, float yaw, int *hit, int *n, int room) {
    float f[3] = {-sinf(yaw), 0, -cosf(yaw)}, l[3] = {cosf(yaw), 0, -sinf(yaw)};
    float c[8][3];
    static const int e[16][2] = {{0, 1}, {1, 3}, {3, 2}, {2, 0}, {4, 5}, {5, 7}, {7, 6}, {6, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7},
                                 {0, 7}, {1, 6}, {0, 5}, {2, 7}};
    int k, s, tris = 0;
    for (k = 0; k < 8; k++) {
        float back = (k & 1) ? 4.2f : 0.0f, side = (k & 2) ? 0.9f : -0.9f, up = (k & 4) ? 1.3f : 0.2f;
        int a;
        for (a = 0; a < 3; a++) c[k][a] = p[a] - f[a] * back + l[a] * side;
        c[k][1] = y + up;
    }
    *n = 0;
    if (!g_walls.start || !g_walls.items) return 0;
    for (s = 0; s < 16; s++) {
        const float *a = c[e[s][0]], *b = c[e[s][1]];
        float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        int cx0 = (int)((fminf(a[0], b[0]) - g_walls.x0) / HAT_CELL), cx1 = (int)((fmaxf(a[0], b[0]) - g_walls.x0) / HAT_CELL);
        int cz0 = (int)((fminf(a[2], b[2]) - g_walls.z0) / HAT_CELL), cz1 = (int)((fmaxf(a[2], b[2]) - g_walls.z0) / HAT_CELL);
        int cx, cz, i;
        if (cx1 < 0 || cz1 < 0 || cx0 >= g_walls.w || cz0 >= g_walls.h) continue;
        if (cx0 < 0) cx0 = 0;
        if (cz0 < 0) cz0 = 0;
        if (cx1 >= g_walls.w) cx1 = g_walls.w - 1;
        if (cz1 >= g_walls.h) cz1 = g_walls.h - 1;
        for (cz = cz0; cz <= cz1; cz++) {
            for (cx = cx0; cx <= cx1; cx++) {
                int cell = cz * g_walls.w + cx;
                for (i = g_walls.start[cell]; i < g_walls.start[cell + 1]; i++) {
                    int t = g_walls.items[i], ci, rank, j, seen = 0;
                    float nn[3];
                    if (seg_tri(a, d, g_walls.tri + (size_t)t * 9, nn) < 0) continue;
                    tris++;
                    ci = g_walls.ci ? g_walls.ci[t] : -1;
                    rank = ci >= 0 && ci < g_ci_n ? g_ci[ci].rank : -1;
                    for (j = 0; j < *n; j++) seen |= hit[j] == rank;
                    if (!seen && *n < room) hit[(*n)++] = rank;
                }
            }
        }
    }
    return tris;
}

/* One place of the AIW: its ground as the placement probes it (the nearest surface no more than 1.2 m above, any
   distance below), the highest ground over it (a car put under the ground), the walls its box cuts, the free objects in
   it, the nearest point of the AI's path. */
static void sv_place(TrackSurveyOut out, void *ctx, const char *kind, int index, const float pos[3], float yaw, const int *sv_of_sinst, int counts[6]) {
    char line[1200], names[700] = "";
    float gy = 0, top = 0, ny[3];
    int tri = 0, have, above, hit[16], nh = 0, tris, k, objs = 0, near_wp = -1;
    float best = 1e30f, y;
    have = ground_probe(pos[0], pos[1], pos[2], 1.2f, 0, &tri, &gy, ny, 0, &(unsigned){0});
    /* Under the ground: no surface the placement takes (none below, none within 1.2 m above) but one higher up. */
    above = !have && hat_surface(pos[0], pos[2], pos[1] + 200.0f, &top, 0, 0, &(unsigned){0}) && top > pos[1] + 1.2f;
    y = have ? gy : pos[1];
    tris = sv_box_walls(pos, y, yaw, hit, &nh, 16);
    for (k = 0; k < nh; k++) {
        size_t n = strlen(names);
        int s = hit[k] >= 0 && sv_of_sinst ? sv_of_sinst[hit[k]] : -1;
        snprintf(names + n, sizeof(names) - n, "%s%s", n ? "," : "", s >= 0 ? g_sv.inst[s].name : "?");
    }
    {
        float f[3] = {-sinf(yaw), 0, -cosf(yaw)};
        float cc[3] = {pos[0] - f[0] * 2.1f, y + 0.7f, pos[2] - f[2] * 2.1f};
        for (k = 0; k < objects_count(); k++) {
            float op[3], r[9], d;
            if (!objects_pose(k, op, r)) continue;
            d = sqrtf((op[0] - cc[0]) * (op[0] - cc[0]) + (op[1] - cc[1]) * (op[1] - cc[1]) + (op[2] - cc[2]) * (op[2] - cc[2]));
            if (d < 2.3f + objects_radius(k)) objs++;
        }
    }
    for (k = 0; k < g_wp_count; k++) {
        float dx = g_wp[k].x - pos[0], dy = g_wp[k].y - pos[1], dz = g_wp[k].z - pos[2], d = dx * dx + dy * dy + dz * dz;
        if (d < best) {
            best = d;
            near_wp = k;
        }
    }
    snprintf(line, sizeof(line), "place %s %d (%.2f %.2f %.2f) yaw %.3f ground %s%.2f dy %.2f%s%s walls %d (%d triangles)%s%s objects %d path %.1f m (point %d)",
             kind, index, pos[0], pos[1], pos[2], yaw, have ? "" : "none ", have ? gy : 0.0f, have ? pos[1] - gy : 0.0f,
             above ? " UNDER-GROUND " : "", above ? "" : "", nh, tris, nh ? " " : "", names, objs, near_wp >= 0 ? sqrtf(best) : -1.0f, near_wp);
    out(ctx, line);
    counts[0]++;
    if (!have) counts[1]++;
    if (above) counts[2]++;
    if (nh) counts[3]++;
    if (objs) counts[4]++;
    if (near_wp < 0 || best > 30.0f * 30.0f) counts[5]++;
}

static const char *sv_mesh_bits(unsigned b, char *out, size_t cap) {
    snprintf(out, cap, "%s%s%s%s%s%s%s%s", b & SVM_COLL ? " coll" : "", b & SVM_HAT ? " hat" : "", b & SVM_VISFALSE ? " visible=false" : "",
             b & SVM_RENDFALSE ? " render=false" : "", b & SVM_SHADOWOBJ ? " shadowobject" : "", b & SVM_SHADOWMADE ? " shadow-made" : "",
             b & SVM_DEFORM ? " deformable" : "", b & SVM_SKY ? " sky" : "");
    return out;
}

static int sv_trigger_name(const char *name) {
    return trigger_for(name) != 0;
}

void track_survey_write(TrackSurveyOut out, void *ctx, TrackSurveyCounts *cn) {
    static const int k_ses[4] = {1, 5, 6, 7};
    static const char *const k_why[6] = {"scn", "session", "trigger", "unloaded", "far-lod", "other"};
    char line[1600], where[PATH_CAP + 400], bits[160], file[112];
    int *sv_of_sinst, *drawn, *anymesh, i, k, s;
    unsigned char *coll, *fail, *lodonly;
    int pc[6] = {0, 0, 0, 0, 0, 0};
    memset(cn, 0, sizeof(*cn));
    sv_of_sinst = malloc((size_t)(g_sinst_n > 0 ? g_sinst_n : 1) * sizeof(int));
    drawn = calloc((size_t)(g_sv.inst_n > 0 ? g_sv.inst_n : 1), sizeof(int));
    anymesh = calloc((size_t)(g_sv.inst_n > 0 ? g_sv.inst_n : 1), sizeof(int));
    coll = calloc((size_t)(g_sv.inst_n > 0 ? g_sv.inst_n : 1), 1);
    fail = calloc((size_t)(g_sv.inst_n > 0 ? g_sv.inst_n : 1), 1);
    lodonly = calloc((size_t)(g_sv.inst_n > 0 ? g_sv.inst_n : 1), 1);
    if (!sv_of_sinst || !drawn || !anymesh || !coll || !fail || !lodonly) {
        out(ctx, "survey: no memory");
        goto done;
    }
    /* The file window. */
    for (i = 0; i < g_sv.win_n; i++) {
        const SvWin *w = &g_sv.win[i];
        char arc[256];
        if (w->ok == 1 && !modfs_archive_of(w->path, arc, sizeof(arc))) str_copy(arc, sizeof(arc), "folder");
        if (w->ok == 2) {
            snprintf(line, sizeof(line), "window %s \"%s\" -> already in the window (%s)", w->mas ? "MASFile" : "SearchPath", w->value, w->path);
        } else {
            snprintf(line, sizeof(line), "window %s \"%s\" -> %s%s%s%s", w->mas ? "MASFile" : "SearchPath", w->value, w->ok ? w->path : "NOT FOUND",
                     w->ok ? " [" : "", w->ok ? (strcmp(arc, "folder") ? arc : "folder") : "", w->ok ? "]" : "");
        }
        out(ctx, line);
        if (!w->ok) cn->windows_missing++;
    }
    for (i = 0; i < g_sinst_n; i++) sv_of_sinst[i] = -1;
    for (i = 0; i < g_sv.inst_n; i++) {
        if (g_sv.inst[i].sinst >= 0 && g_sv.inst[i].sinst < g_sinst_n) sv_of_sinst[g_sv.inst[i].sinst] = i;
    }
    /* What the port made of each instance: its collision (a fixed one, the road or a wall, or a free object) and the
       sessions in which one of its meshes is drawn (day; its children's count for it). */
    for (i = 0; i < g_sv.mesh_n; i++) {
        const SvMesh *m = &g_sv.mesh[i];
        const MeshReq *q;
        unsigned mask[4];
        if (m->req < 0) continue;
        q = &g_reqs[m->req];
        if (m->status != SVS_LOADED) {
            if (!(q->flags & MESH_HIDDEN) && m->status != SVS_EMPTY) fail[m->inst] = 1;
            continue;
        }
        if ((q->flags & MESH_COLL) && !q->moveable && !q->trigger) coll[m->inst] |= 1;
        if (q->obj_type >= 0 && q->inst >= 0 && q->inst < g_sinst_n && g_sinst[q->inst].obj >= 0) coll[m->inst] |= 2;
        if ((q->flags & (MESH_HIDDEN | MESH_SKY)) || q->bounds_only) continue;
        for (s = 0; s < 4; s++) {
            mask[s] = session_mask(k_ses[s]) & ~1024u;
            if (!(q->vis & ~mask[s])) {
                if (q->lod_in > 0.0f) lodonly[m->inst] = 1;
                else drawn[m->inst] |= 1 << s;
            }
            /* At night (bit 512 off, 1024 on): a mesh of the night alone is a session's too. */
            if (!(q->vis & ~(session_mask(k_ses[s]) & ~512u)) && q->lod_in <= 0.0f) drawn[m->inst] |= 16 << s;
        }
        anymesh[m->inst] = 1;
    }
    /* A child's drawing counts for its parents (children come after their parent in the file). */
    for (i = g_sv.inst_n - 1; i >= 0; i--) {
        int p = g_sv.inst[i].parent;
        if (p >= 0 && p < i) {
            drawn[p] |= drawn[i];
            anymesh[p] |= anymesh[i];
        }
    }
    for (i = 0; i < g_sv.inst_n; i++) {
        const SvInst *si = &g_sv.inst[i];
        const SvMesh *m0 = si->mesh0 >= 0 ? &g_sv.mesh[si->mesh0] : 0;
        const float *sph = 0;
        int why = -1, missing = 0;
        for (k = si->mesh0; k >= 0 && k < g_sv.mesh_n && g_sv.mesh[k].inst == i; k++) {
            if (g_sv.mesh[k].status == SVS_LOADED && !sph) sph = g_sv.mesh[k].sph;
        }
        cn->instances++;
        if (coll[i]) cn->coll_insts++;
        if (coll[i]) {
            /* Drawn in a session by day: its letter; by night only (VisGroups 1024): counted as the session's own. */
            for (s = 0; s < 4; s++) missing |= (drawn[i] & (1 << s)) ? 0 : 1 << s;
        }
        if (missing) {
            why = sv_trigger_name(si->name) ? 2 : drawn[i] ? 1 : fail[i] ? 3 : lodonly[i] ? 4 : 0;
            if (why == 0) {
                /* The SCN's own: every mesh of it hidden by its lines (Render, Visible, ShadowObject, the instance's
                   Render=False); else something else. */
                int scn = 1;
                for (k = si->mesh0; k >= 0 && k < g_sv.mesh_n && g_sv.mesh[k].inst == i; k++) {
                    const SvMesh *m = &g_sv.mesh[k];
                    if (!(si->unrendered || (m->bits & (SVM_VISFALSE | SVM_RENDFALSE | SVM_SHADOWOBJ)))) scn = 0;
                }
                why = scn ? 0 : 5;
            }
            for (s = 0; s < 4; s++) cn->nodraw[s] += (missing >> s) & 1;
            cn->nodraw_why[why]++;
        }
        snprintf(line, sizeof(line), "inst %d \"%s\" parent %d vis %u%s%s%s%s%s at (%.1f %.1f %.1f) r %.1f coll %s drawn %c%c%c%c%s%s",
                 i, si->name, si->parent, si->vis, si->skip ? " DROPPED(Track Detail)" : "", si->moveable ? " moveable" : "",
                 si->unrendered ? " render=false" : "", si->obj_type >= 0 ? " object" : "", sv_trigger_name(si->name) ? " trigger" : "",
                 sph ? sph[0] : 0.0f, sph ? sph[1] : 0.0f, sph ? sph[2] : 0.0f, sph ? sph[3] : 0.0f,
                 coll[i] == 2 ? "object" : coll[i] ? "fixed" : "-", drawn[i] & 1 ? 'P' : '-', drawn[i] & 2 ? 'Q' : '-', drawn[i] & 4 ? 'W' : '-',
                 drawn[i] & 8 ? 'R' : '-', missing ? " NODRAW-COLL " : "", missing ? k_why[why] : "");
        out(ctx, line);
        (void)m0;
        for (k = si->mesh0; k >= 0 && k < g_sv.mesh_n && g_sv.mesh[k].inst == i; k++) {
            const SvMesh *m = &g_sv.mesh[k];
            int found = sv_where(m->file, where, sizeof(where));
            static const char *const k_status[5] = {"not tried", "loaded", "ABSENT", "NOT READ", "empty (no primitive)"};
            static const char *const k_whyread[5] = {"", "not loaded (Track Detail)", "not read by the port (hidden, no collision)", "no memory", "no file name"};
            cn->mesh_lines++;
            if (!found) cn->lines_absent++;
            if (m->req >= 0) {
                cn->read++;
                cn->loaded += m->status == SVS_LOADED;
                cn->absent += m->status == SVS_ABSENT;
                cn->unread += m->status == SVS_UNREAD;
                cn->empty += m->status == SVS_EMPTY;
            }
            snprintf(line, sizeof(line), "  mesh \"%s\"%s lod %g/%g -> %s%s %s", m->file, sv_mesh_bits(m->bits, bits, sizeof(bits)), m->lod_in, m->lod_out,
                     m->req >= 0 ? k_status[m->status < 5 ? m->status : 0] : k_whyread[m->why < 5 ? m->why : 0], found ? "," : (m->req >= 0 ? "" : ", FILE ABSENT"),
                     found ? where : "");
            out(ctx, line);
            {
                int j;
                for (j = 0; j < m->spots; j++) {
                    snprintf(line, sizeof(line), "    triangles near (%.1f %.1f %.1f): %d%s", m->spot[j][0], m->spot[j][1], m->spot[j][2], m->spot_n[j],
                             m->req >= 0 && g_reqs[m->req].trigger ? " (a trigger plane)" : m->req >= 0 && (g_reqs[m->req].flags & MESH_COLL) ? " (a wall)" : "");
                    out(ctx, line);
                }
            }
        }
    }
    /* The maps the materials asked for. */
    for (i = 0; i < g_sv.tex_n; i++) {
        int dup = 0;
        for (k = 0; k < i && !dup; k++) dup = strcasecmp(g_sv.tex[k], g_sv.tex[i]) == 0;
        if (dup) continue;
        cn->maps++;
        if (sv_tex_where(g_sv.tex[i], where, sizeof(where), file, sizeof(file))) {
            /* Found: its kind, read or not (spec_materiaux_textures 12). */
            uint8_t head[128];
            size_t got = 0, full = 0;
            char kind[160] = "";
            int read = mas_search_peek(&g_files, file, head, sizeof(head), &got, &full) && image_describe(file, head, got, full, kind, sizeof(kind));
            if (!read) cn->maps_unread++;
            snprintf(line, sizeof(line), "map %c \"%s\" -> %s%s%s%s", g_sv.tex[i][0], g_sv.tex[i] + 1, where, read ? "" : " (FOUND, NOT READ: ", kind,
                     read ? "" : ")");
        } else {
            cn->maps_missing++;
            snprintf(line, sizeof(line), "map %c \"%s\" -> NOT FOUND", g_sv.tex[i][0], g_sv.tex[i] + 1);
        }
        out(ctx, line);
    }
    /* The AIW's places. */
    for (i = 0; i < g_grid_count && i < GRID_SLOTS; i++) {
        if (g_grid_on[i]) sv_place(out, ctx, "grid", i, g_grid[i], g_grid[i][3], sv_of_sinst, pc);
    }
    for (i = 0; i < GRID_SLOTS; i++) {
        if (g_alt[i][0] != 0 || g_alt[i][2] != 0) sv_place(out, ctx, "altgrid", i, g_alt[i], g_alt[i][3], sv_of_sinst, pc);
    }
    for (i = 0; i < g_teleport_count; i++) sv_place(out, ctx, "teleport", i, g_teleport[i], g_teleport[i][3], sv_of_sinst, pc);
    for (i = 0; i < g_pit_count; i++) {
        if (g_pit_valid[i]) sv_place(out, ctx, "pit", i, g_pit[i], g_pit[i][3], sv_of_sinst, pc);
        for (k = 0; k < GARAGE_SPOTS; k++) {
            if (g_garage_valid[i][k]) sv_place(out, ctx, k ? "garage+" : "garage", i, g_garage[i][k], g_garage[i][k][3], sv_of_sinst, pc);
        }
    }
    for (i = 0; i < g_aux_count; i++) sv_place(out, ctx, "aux", i, g_aux[i], g_aux[i][3], sv_of_sinst, pc);
    cn->places = pc[0];
    cn->no_ground = pc[1];
    cn->under_ground = pc[2];
    cn->in_walls = pc[3];
    cn->on_objects = pc[4];
    cn->off_path = pc[5];
    cn->path_points = g_wp_count;
    snprintf(line, sizeof(line),
             "counts: instances %d, MeshFile lines %d (files absent %d), read %d, loaded %d, absent %d, not read %d, empty %d; windows missing %d; maps %d, "
             "not found %d, found and not read %d; collision instances %d, drawn by none of their meshes P/Q/W/R %d/%d/%d/%d (scn %d, session %d, trigger %d, unloaded %d, "
             "far-lod %d, other %d); places %d: no ground %d, under the ground %d, in walls %d, on objects %d, off the path %d; path points %d",
             cn->instances, cn->mesh_lines, cn->lines_absent, cn->read, cn->loaded, cn->absent, cn->unread, cn->empty, cn->windows_missing, cn->maps,
             cn->maps_missing, cn->maps_unread, cn->coll_insts, cn->nodraw[0], cn->nodraw[1], cn->nodraw[2], cn->nodraw[3], cn->nodraw_why[0], cn->nodraw_why[1],
             cn->nodraw_why[2], cn->nodraw_why[3], cn->nodraw_why[4], cn->nodraw_why[5], cn->places, cn->no_ground, cn->under_ground,
             cn->in_walls, cn->on_objects, cn->off_path, cn->path_points);
    out(ctx, line);
done:
    free(sv_of_sinst);
    free(drawn);
    free(anymesh);
    free(coll);
    free(fail);
    free(lodonly);
}

int track_load(const char *gdb_path, TrackProgress progress, void *ctx) {
    MeshReq *reqs;
    static GmtMesh mesh;
    char scn[320];
    char aiw[320];
    char scn_dir[PATH_CAP];
    uint8_t *text = 0;
    size_t size = 0;
    int count = 0;
    int i;
    int loaded = 0, coll_refuse;
    uint64_t t_start = prof_now(), t_scn, t_gmt = 0, t_lots, t_grids, t_aiw, t_screen = 0, prog0 = shaders_compile_us();
    uint64_t io0, zlib0, io1, zlib1;
    unsigned opens0, opens1;
    track_unload();
    /* A scene's one registry of textures starts empty: the texture MIRROR is not made yet (spec_retros_cockpit 1.8). */
    cockpit_mirror_scene();
    memset(&g_cc, 0, sizeof(g_cc));
    g_ld_read_us = g_ld_tex_us = 0;
    mas_stats(&io0, &zlib0, &opens0);
    g_scene.fov_y = 62.5f;
    g_scene.near_plane = 0.5f;
    g_scene.far_plane = 800.0f;
    g_rear_near = 0.05f;
    g_rear_far = 150.0f;
    g_main_view_far = 0.0f;
    g_scene.ambient[0] = g_scene.ambient[1] = g_scene.ambient[2] = 0.4f;
    g_scene.light_dir[0] = 0.28f;
    g_scene.light_dir[1] = -0.93f;
    g_scene.light_dir[2] = -0.23f;
    g_scene.light_color[0] = g_scene.light_color[1] = g_scene.light_color[2] = 1.0f;
    g_fog = 0;
    g_fog_density = 0;
    /* The scene's texts (SCN, TDF, GDB) are game data: asked like game geometry (mem_need) until the meshes begin. */
    mem_need(1);
    if (!sibling(gdb_path, ".scn", scn, sizeof(scn)) || !read_file(scn, &text, &size)) {
        mem_need(0);
        snprintf(g_status, sizeof(g_status), "SCN not found for %s", gdb_path);
        return 0;
    }
    g_batch_cap = 6144;
    g_slot_cap = 16384;
    g_mat_cap = 2048;
    g_tex_cap = 1024;
    g_batches = calloc((size_t)g_batch_cap, sizeof(Batch));
    g_mats = calloc((size_t)g_mat_cap, sizeof(TMat));
    g_mat_wet = calloc((size_t)g_mat_cap, sizeof(TMatWet));
    g_mat_frame[0] = calloc((size_t)g_mat_cap, sizeof(unsigned));
    g_mat_frame[1] = calloc((size_t)g_mat_cap, sizeof(unsigned));
    g_slots = malloc((size_t)g_slot_cap * sizeof(int));
    g_tex_name = calloc((size_t)g_tex_cap, sizeof(*g_tex_name));
    g_tex = calloc((size_t)g_tex_cap, sizeof(unsigned));
    g_tex_req = calloc((size_t)g_tex_cap, sizeof(TexReq));
    g_tex_defer = g_tex_req != 0;
    g_tex_auto = 0;
    g_tex_skip = settings_texture_skip();
    g_dyn_cap = 64;
    g_dyn = calloc((size_t)g_dyn_cap, sizeof(Dyn));
    g_inst_cap = 4096;
    g_inst_vis = calloc((size_t)g_inst_cap, sizeof(unsigned));
    if (!g_batches || !g_mats || !g_slots || !g_tex_name || !g_tex || !g_dyn || !g_inst_vis) {
        mem_need(0);
        free(text);
        track_unload();
        str_copy(g_status, sizeof(g_status), "not enough memory");
        return 0;
    }
    for (i = 0; i < g_slot_cap; i++) {
        g_slots[i] = -1;
    }
    memset(&g_wfog, 0, sizeof(g_wfog));
    g_wfog.groove_wet = 4.0f;
    g_wfog.groove_dry = 4.0f;
    g_wfog.groove_h = 0;
    parent_of(scn, scn_dir, sizeof(scn_dir));
    {
        /* Which track this is, by content (docs/MULTIPLAYER.md, "Same name, other content"): the GDB and the SCN read,
           the archive each came from (none: a loose file) and their SHA-256, said once per load. Two tracks of one name
           differ here even when their names agree. */
        char line[PATH_CAP * 2 + 256], arc_gdb[96], arc_scn[96], hex[2][17];
        uint8_t sha[2][32], *gdb = 0;
        size_t gsize = 0;
        int k;
        memset(sha, 0, sizeof(sha));
        if (read_file(gdb_path, &gdb, &gsize)) net_sha256(gdb, gsize, sha[0]);
        free(gdb);
        net_sha256(text, size, sha[1]);
        for (k = 0; k < 2; k++) {
            int b;
            for (b = 0; b < 8; b++) snprintf(hex[k] + 2 * b, 3, "%02x", sha[k][b]);
        }
        if (!modfs_archive_of(gdb_path, arc_gdb, sizeof(arc_gdb)) || !arc_gdb[0]) str_copy(arc_gdb, sizeof(arc_gdb), "a loose file");
        if (!modfs_archive_of(scn, arc_scn, sizeof(arc_scn)) || !arc_scn[0]) str_copy(arc_scn, sizeof(arc_scn), "a loose file");
        snprintf(line, sizeof(line), "track: %s (%u bytes, SHA-256 %s..., from %s), SCN %s (%u bytes, SHA-256 %s..., from %s)", gdb_path,
                 (unsigned)gsize, hex[0], arc_gdb, scn, (unsigned)size, hex[1], arc_scn);
        glview_log(line);
    }
    t_scn = prof_now();
    /* Each folder the scene's lookups walk (game folder, SearchPaths, MASFiles, TDF) is listed once while the scene's
       files are read: fsutil.c gives the same answers as without (nothing is written to them meanwhile). */
    fs_cache_begin();
    /* The scene's shadows (shadows.c): the PLR's choices are read now, as the game reads them at the scene's load. */
    shadows_scene_begin();
    g_max_shadow_range = 350.0f;
    tdf_load(gdb_path);
    if (progress) {
        /* The game's loading screen (loadbar.h): the scene's MeshFile lines counted, then its file opened (the colour, the
           picture, a first picture at once). */
        uint64_t t0 = prof_now();
        loadbar_scene_start(scn, scn_meshfile_lines((const char *)text));
        loadbar_scene_file();
        t_screen += prof_now() - t0;
    }
    parse_scn((char *)text, scn_dir, &g_reqs, &count);
    reqs = g_reqs;
    shadows_set_range(g_max_shadow_range);
    sky_resolve(reqs, count);
    sky_cloud_maps(gdb_path);
    {
        /* The scene's lights (spec_eclairage): with an omni light the materials take a program with them; the meshes of
           each instance are counted (an instance of several meshes takes the list of its last one in view). */
        char line[300];
        int max_inst = -1;
        shaders_omni(omni_count() > 0);
        for (i = 0; i < count; i++) {
            if (reqs[i].inst > max_inst) max_inst = reqs[i].inst;
        }
        g_group_n = max_inst + 1;
        if (g_group_n > 0) {
            int *n_of = calloc((size_t)g_group_n, sizeof(int));
            g_group_first = malloc((size_t)g_group_n * sizeof(int));
            g_group_pick = malloc((size_t)g_group_n * sizeof(int));
            g_group_view = calloc((size_t)g_group_n, sizeof(unsigned));
            if (!n_of || !g_group_first || !g_group_pick || !g_group_view) {
                free(n_of);
                free(g_group_first);
                free(g_group_pick);
                free(g_group_view);
                g_group_first = g_group_pick = 0;
                g_group_view = 0;
                g_group_n = 0;
            } else {
                for (i = 0; i < count; i++) {
                    if (reqs[i].inst >= 0) n_of[reqs[i].inst]++;
                }
                for (i = 0; i < count; i++) reqs[i].inst_meshes = reqs[i].inst >= 0 ? n_of[reqs[i].inst] : 0;
                for (i = 0; i < g_group_n; i++) g_group_first[i] = g_group_pick[i] = -1;
                free(n_of);
            }
        }
        if (g_dyn) g_dyn_list = calloc((size_t)g_dyn_cap, sizeof(OmniList));
        omni_status(line, sizeof(line));
        glview_log(line);
    }
    mem_need(0);
    free(text);
    text = 0;
    if (g_scn.include_fail) {
        /* An IncludeFile the scene's window has not (or one more than 16 deep): the game's load stops there. */
        fs_cache_end();
        track_unload();
        snprintf(g_status, sizeof(g_status), "IncludeFile not found in %s", scn);
        return 0;
    }
    if (g_scn.rmap_fail) {
        /* A reflection mapper's map that cannot be made: the game's scene load stops in error. */
        fs_cache_end();
        track_unload();
        snprintf(g_status, sizeof(g_status), "Error initializing scene file %s (ReflectionMapper)", scn);
        return 0;
    }
    ground_load(scn, reqs, count, &mesh);
    t_scn = prof_now() - t_scn - t_screen;
    /* The SCN's fog is the dry state of the weather's (spec_meteo 3.4). */
    g_wfog.dry[0] = g_fog_in;
    g_wfog.dry[1] = g_fog_out;
    g_wfog.dry[2] = g_fog_density;
    {
        /* The lots' block (see lot_realloc), from the bytes of the scene's GMT files. */
        size_t gmt_sum = 0, want;
        char line[160];
        for (i = 0; i < count; i++) {
            uint8_t head[4];
            size_t got = 0, full = 0;
            if (mas_search_peek(&g_files, reqs[i].file, head, 0, &got, &full)) gmt_sum += full;
        }
        want = gmt_sum / LOT_SHARE_DEN * LOT_SHARE_NUM;
        want = (want + (2u << 20)) & ~(size_t)((1u << 20) - 1u);
        if (want > (72u << 20)) want = 72u << 20;
        /* No block of their own any more: the lots are large blocks of the heap (main.c's large-block space).
           "lotarena" in vita3k.txt (tests) takes the block as before. */
        if (glview_compat_word("lotarena") && !lot_arena_add(want)) lot_arena_add(LOT_MORE);
        snprintf(line, sizeof(line), "track lots: %d GMT files of %u KiB in all, %u KiB reserved for the lots in %d blocks", count,
                 (unsigned)(gmt_sum / 1024u), g_arena_n ? (unsigned)(want / 1024u) : 0u, g_arena_n);
        glview_log(line);
    }
    /* The number pylon's font and picture, read from the scene's window, and the steward's lamps by name, before the
       batches are made (spec_circuits 11). */
    pylon_load(pull);
    lamps_prepare(reqs, count);
    /* From here to the last mesh, game geometry that finds no room takes it from the lots (lots_give_up). */
    mem_set_relief(lots_give_up);
    /* Test word "collrefuse=N" (vita3k.txt): the file of the Nth game mesh is taken as not read, to see the load
       refuse a track whose collision is short. */
    coll_refuse = glview_compat_value("collrefuse", 0);
    for (i = 0; i < count; i++) {
        uint8_t *data = 0;
        size_t bytes = 0;
        /* A game mesh: the fixed ground, collision and triggers, and the free objects (see g_cc). Its file and its
           triangles are asked before anything drawn. */
        const MeshReq *q = &reqs[i];
        int game = q->obj_type >= 0 || (!q->moveable && ((q->flags & (MESH_HAT | MESH_COLL)) || q->trigger));
        int ok;
        if (game) {
            g_cc.meshes++;
            mem_need(1);
            gmt_need_geometry(1);
        }
        ok = !(game && g_cc.meshes == coll_refuse) && pull(reqs[i].file, &data, &bytes);
        mem_need(0);
        if (ok) {
            uint64_t t0 = prof_now();
            /* Port load peak: an encrypted file is decrypted in its own buffer, and the file goes as soon as it is
               parsed, before its meshes join the lots (the same meshes: gmt.c). */
            int parsed = gmt_parse_full_owned(data, bytes, &mesh);
            unsigned got0 = g_cc.got;
            t_gmt += prof_now() - t0;
            free(data);
            data = 0;
            g_cc.limit = 0;
            if (g_sv.on) {
                /* A GMT of no primitive (its count at 0x174): nothing to draw or to test, for the game too. */
                uint8_t head[0x178];
                size_t got = 0, full = 0;
                int empty = !parsed && mas_search_peek(&g_files, reqs[i].file, head, sizeof(head), &got, &full) && got >= sizeof(head) &&
                            (head[0x174] | head[0x175] | head[0x176] | head[0x177]) == 0;
                sv_req_result(i, parsed ? SVS_LOADED : empty ? SVS_EMPTY : SVS_UNREAD, parsed ? &mesh : 0);
            }
            if (parsed) {
                /* The scene's one registry of materials by name (spec_materiaux_textures 1): a name read before keeps
                   its first definition. */
                if (matreg_mesh(&mesh, &g_matreg)) g_matreg_taken++;
                {
                    /* The track, loaded first, can make the scene's texture MIRROR: primitive by primitive, each one's
                       material (spec_retros_cockpit 1.8). */
                    CockpitIo io = {0, mirror_read, 0};
                    int pi;
                    for (pi = 0; pi < mesh.prim_count; pi++) {
                        int mt = mesh.prims[pi].material;
                        if (mt >= 0 && mt < mesh.material_count) cockpit_mirror_note(&mesh.materials[mt], &io);
                    }
                }
                g_cur_trigger = reqs[i].trigger;
                g_cur_pit = reqs[i].pit;
                adopt(&mesh, &reqs[i], i);
                g_cur_trigger = g_cur_pit = 0;
                loaded++;
            }
            if (game) {
                g_cc.want += (unsigned)mesh.file_tris;
                g_cc.nodraw += mesh.nodraw;
                if (g_cc.got - got0 != (unsigned)mesh.file_tris) {
                    /* Short for want of memory (the load fails), or because a table of the port is full (said, and the
                       load goes on as it always did). */
                    if (!mesh.lost && (mesh.over || g_cc.limit)) {
                        g_cc.over_meshes++;
                        cc_name(reqs[i].file, "beyond a table of the port");
                    } else {
                        g_cc.short_meshes++;
                        cc_name(reqs[i].file, "triangles left out");
                    }
                }
            }
            gmt_free(&mesh);
        } else if (g_sv.on && !game) {
            uint8_t head[4];
            size_t got = 0, full = 0;
            sv_req_result(i, mas_search_peek(&g_files, reqs[i].file, head, 0, &got, &full) ? SVS_UNREAD : SVS_ABSENT, 0);
        }
        if (!ok && game) {
            /* Not in the scene's folders and archives (the game has no such mesh either), or there and not read. */
            uint8_t head[4];
            size_t got = 0, full = 0;
            if (mas_search_peek(&g_files, reqs[i].file, head, 0, &got, &full)) {
                g_cc.unread++;
                cc_name(reqs[i].file, "file not read");
                if (g_sv.on) sv_req_result(i, SVS_UNREAD, 0);
            } else {
                g_cc.absent++;
                if (g_sv.on) sv_req_result(i, SVS_ABSENT, 0);
            }
        }
        gmt_need_geometry(0);
        /* The game's loading screen: the meshes it has loaded once this one is; a picture when more than a second has
           passed since the last (loadbar.h). */
        if (progress) {
            uint64_t t0 = prof_now();
            loadbar_scene_meshes(reqs[i].game_loads);
            t_screen += prof_now() - t0;
        }
    }
    if (progress) {
        /* The MeshFile lines after the last mesh the port loads. */
        uint64_t t0 = prof_now();
        loadbar_scene_meshes(g_scn_loads);
        t_screen += prof_now() - t0;
    }
    /* The player's pit crew and lane worker (spec_stands 8.2 to 8.4), with the scene's instances. */
    actors_load();
    /* The grid hostesses' models (spec_mods_seuls 8), when VehiclesDir has CDB.MAS and CMAPS.MAS. */
    girls_load(gdb_path);
    if (g_scg_n) {
        /* The groups' bounds from their instances' vertices (spec_scene_reflets 6, sub_5CE060); the SCN's method until a
           camera sets its own. */
        scg_bounds();
        g_scg_on = calloc((size_t)g_scg_n, 1);
        g_scg_method = g_scn.group_method;
        scg_log();
    }
    mem_set_relief(0);
    /* GPU memory budget (port): the scene's geometry first, whole; then its maps, at the level their sizes allow;
       then the effects' maps (raindrop.tga, wetline.tga... of commonmaps.mas), which belong to the essentials. All
       while the scene's files are open. */
    t_lots = prof_now();
    {
        int was = glview_mem_category(GLM_TRACK_GEO);
        upload_batches();
        glview_budget_done(GLM_TRACK_GEO);
        t_grids = prof_now();
        t_lots = t_grids - t_lots;
        /* The effects (spec_effets 19.5): their maps (sized from their files) and their vertices at Special FX 4 are held
           back before the scene's maps take what is left; their maps load after the scene's plan (until then the
           scene's maps are only noted, TEX_HOLD), with Texture Detail's skip unless NoReduceDetail. */
        tdf_window(1);
        particles_plan(track_texture_kib);
        tdf_window(0);
        flush_textures();
        glview_mem_category(GLM_EFFECTS);
        tdf_window(1);
        particles_load_textures(track_texture);
        tdf_window(0);
        glview_mem_category(was);
    }
    fs_cache_end();
    t_grids = prof_now();
    sg_finish();
    grid_build(&g_ground);
    grid_build(&g_walls);
    grid_build(&g_trig);
    g_trig_gen++;
    t_aiw = prof_now();
    t_grids = t_aiw - t_grids;
    track_occupy_pit(-1);
    memset(g_pit_valid, 0, sizeof(g_pit_valid));
    memset(g_garage_valid, 0, sizeof(g_garage_valid));
    g_pit_count = 0;
    if (sibling(gdb_path, ".aiw", aiw, sizeof(aiw))) {
        /* The AIW (grid, pits, the AI's path) is game data: asked like game geometry. */
        int ok;
        mem_need(1);
        ok = read_file(aiw, &text, &size);
        mem_need(0);
        if (ok) {
            /* Twelve installed AIW (Essington, Joesville, Mills, Sardian Heights, Toban) carry NUL bytes in their header
               comment, as most .cam files do: read as blanks (race.c reads the .cam so), the game's lines go on past
               them. Before 15 November the parse stopped at the first one: those tracks had no grid, pits or AI path,
               and no AI car at all. */
            size_t k;
            for (k = 0; k < size; k++) {
                if (!text[k]) text[k] = ' ';
            }
            parse_aiw((char *)text);
            free(text);
        } else {
            g_cc.aiw_unread = 1;
            cc_name("AIW", "file not read");
        }
    }
    /* The free objects find their road on the AIW (spec_circuits 4.4). */
    objects_finish();
    t_aiw = prof_now() - t_aiw;
    /* ~Standing Water: the water map over the AIW's corridor, from the ground just built (port.h). */
    water_load(scn, reqs, count, &mesh);
    /* The weather's fog states (spec_meteo 3.4): the AIW's, or the game's defaults (175 / 675 m, 0 / 150 m, the
       intermediate density dry + (0.01 - dry) L, the deluge's 0.01, L = 0.125 held to [0.01, 0.99]). */
    {
        float L = g_wfog.have_level ? g_wfog.level : 0.125f;
        g_wfog.level = L < 0.01f ? 0.01f : L > 0.99f ? 0.99f : L;
        if (!g_wfog.have_inter) {
            g_wfog.inter[0] = 175.0f;
            g_wfog.inter[1] = 675.0f;
        }
        if (!g_wfog.have_rainy) {
            g_wfog.rainy[0] = 0;
            g_wfog.rainy[1] = 150.0f;
        }
        g_wfog.inter[2] = g_wfog.have_dens ? g_wfog.dens[0] : g_wfog.dry[2] + (0.01f - g_wfog.dry[2]) * g_wfog.level;
        g_wfog.rainy[2] = g_wfog.have_dens ? g_wfog.dens[1] : 0.01f;
    }
    /* The effects' reserves, the groove and the wet band (spec_effets 2, 11; spec_meteo 4). */
    {
        ParticlesTrack pt;
        pt.groove_width = g_wfog.groove_dry;
        pt.groove_height = g_wfog.groove_h;
        pt.groove_wet_width = g_wfog.groove_wet;
        particles_track_ready(&pt);
    }
    {
        /* AIDryGrip / AIWetGrip without the GDB key: Dry and Wet of the material under grid slot 0, by a vertical ray
           (spec_circuits 2.4). */
        float gy, n[3];
        const TrackTerrain *t = 0;
        if (g_grid_count > 0 && track_surface(g_grid[0][0], g_grid[0][2], g_grid[0][1] + 2.0f, &gy, n, &t) && t) {
            char v[32];
            snprintf(v, sizeof(v), "%g", t->dry);
            gdb_put("AIDryGrip", v);
            snprintf(v, sizeof(v), "%g", t->wet);
            gdb_put("AIWetGrip", v);
        }
    }
    {
        /* The collision triangles of the player's pass: the walls plus the CollTarget ground; the share of that ground
           whose face (as track_feelers winds it) looks up. The moveable instances and the free objects; the instances
           each session hides (practice, qualifying, warm-up, race). */
        static const int k_ses[4] = {1, 5, 6, 7};
        int road = 0, up = 0, rot = 0, hidden[4] = {0, 0, 0, 0}, s, n = g_inst_count < g_inst_cap ? g_inst_count : g_inst_cap;
        for (i = 0; i < g_ground.count; i++) {
            const float *t = g_ground.tri + (size_t)i * 9;
            if (!g_ground.coll[i]) continue;
            road++;
            if ((t[8] - t[2]) * (t[3] - t[0]) - (t[6] - t[0]) * (t[5] - t[2]) > 0) up++;
        }
        int near_id = -1;
        float near_d = 1.0e30f, near_p[3] = {0, 0, 0};
        for (i = 0; i < g_dyn_count; i++) rot += g_dyn[i].kind == DYN_ROTATE && g_dyn[i].count > 0;
        for (s = 0; s < 4; s++) {
            unsigned m = session_mask(k_ses[s]);
            for (i = 0; i < n; i++) hidden[s] += (g_inst_vis[i] & ~m) != 0;
        }
        /* The free object nearest grid slot 0 (where to look for one in a test). */
        for (i = 0; i < objects_count() && g_grid_count > 0; i++) {
            float p[3], r[9], d;
            if (!objects_pose(i, p, r)) continue;
            d = (p[0] - g_grid[0][0]) * (p[0] - g_grid[0][0]) + (p[2] - g_grid[0][2]) * (p[2] - g_grid[0][2]);
            if (d < near_d) {
                near_d = d;
                near_id = i;
                memcpy(near_p, p, sizeof(near_p));
            }
        }
        {
            /* The scene's keys of spec_scene_reflets (g3), said once per load. */
            char line[640];
            int bb = 0, rb = 0, k;
            for (k = 0; k < g_dyn_count; k++) {
                bb += (g_dyn[k].kind == DYN_BILLBOARD || g_dyn[k].kind == DYN_STAMP) && g_dyn[k].count > 0;
                rb += g_dyn[k].rot && g_dyn[k].obj >= 0;
            }
            snprintf(line, sizeof(line),
                     "scene keys: %d MeshFile lines, Billboard %d, Stamp %d (%d drawn turned to the view), ROTATE %d (%d free objects), "
                     "Pos/Orient poses %d, Reflect meshes %d, ReflectPlane %s (%.3f %.3f %.3f %.3f), GroupMethod %s, Group %d, "
                     "ReflectionMapper %d, IncludeFile %d, Planes<=4 %d, ZBias %d, ZBuffer=False %d, Clear %d/%d (%.0f %.0f %.0f / %.0f %.0f %.0f), "
                     "Render=False on an instance line %d (not drawn)",
                     count, g_scn.billboards, g_scn.stamps, bb, g_scn.rotates, rb, g_scn.own_poses, g_scn.reflect_meshes,
                     g_scn.plane_on ? "on" : "off", g_scn.plane[0], g_scn.plane[1], g_scn.plane[2], g_scn.plane[3],
                     g_scn.group_method == 0x2000 ? "Dynamic" : g_scn.group_method == 0x1000 ? "LinkSingle" : "none", g_scn.groups,
                     g_scn.mappers, g_scn.includes, g_scn.planes_small, g_scn.zbias, g_scn.zbuffer_off, g_scn.clear[0], g_scn.clear[1],
                     g_scn.color[0][0] * 255.0f, g_scn.color[0][1] * 255.0f, g_scn.color[0][2] * 255.0f, g_scn.color[1][0] * 255.0f,
                     g_scn.color[1][1] * 255.0f, g_scn.color[1][2] * 255.0f, g_scn.unrendered);
            glview_log(line);
        }
        snprintf(g_status, sizeof(g_status), "track: %d/%d meshes, %d batches, %d materials, %d tex, vertices %u KiB, %s, ground %d, walls %d, %d terrains, grid %d, pits %d, "
                 "collision %d (ground %d, %d %% facing up), instances %d of which %d movable, objects %d (cones %d, posts %d, signs %d), "
                 "rotations %d, hidden practice/qualifying/warm-up/race %d/%d/%d/%d, object %d at %.0f m from the grid (%.1f %.2f %.1f)",
                 loaded, count, g_batch_count, g_mat_count, g_tex_count, (unsigned)(g_vertex_bytes / 1024u), shaders_status(), g_hat.count, g_walls.count, g_ter_count, g_grid_count, g_pit_count,
                 g_walls.count + road, road, road ? (int)(100.0f * (float)up / (float)road + 0.5f) : 0, g_inst_count, g_inst_moveable,
                 objects_count(), objects_of_type(OBJ_CONE), objects_of_type(OBJ_POST), objects_of_type(OBJ_SIGN), rot, hidden[0],
                 hidden[1], hidden[2], hidden[3], near_id, near_id >= 0 ? sqrtf(near_d) : 0.0f, near_p[0], near_p[1], near_p[2]);
        {
            /* Where the load's time went (ms), kept short (race.c's status holds this line): loading screen frames, SCN
               and TDF with the MAS directories, files read (of which archive reads, inflating, files opened), GMT
               parsing, textures given to the GPU, programs made (compiles or cache), then batches, grids and AIW. */
            size_t n = strlen(g_status);
            mas_stats(&io1, &zlib1, &opens1);
            snprintf(g_status + n, sizeof(g_status) - n,
                     ", loading %u ms (screen/scn/read/gmt/tex/prog/end %u/%u/%u/%u/%u/%u/%u; read: io %u zlib %u, %u opened)",
                     (unsigned)((prof_now() - t_start) / 1000u), (unsigned)(t_screen / 1000u), (unsigned)(t_scn / 1000u),
                     (unsigned)(g_ld_read_us / 1000u), (unsigned)(t_gmt / 1000u), (unsigned)(g_ld_tex_us / 1000u),
                     (unsigned)((shaders_compile_us() - prog0) / 1000u), (unsigned)((t_lots + t_grids + t_aiw) / 1000u),
                     (unsigned)((io1 - io0) / 1000u), (unsigned)((zlib1 - zlib0) / 1000u), opens1 - opens0);
            n = strlen(g_status);
            snprintf(g_status + n, sizeof(g_status) - n, ", %d GMT drawn with the definition of a material read before", g_matreg_taken);
            {
                char line[200];
                matreg_line(line, sizeof(line));
                glview_log(line);
            }
            /* ~Wet Track Look: the track's roads and what draws them (the "wet:" lines, race.c) */
            if (port_on(PORT_WET_TRACK_LOOK)) {
                char line[1400];
                track_wet_survey(line, sizeof(line));
                if (line[0]) glview_log(line);
            }
        }
    }
    {
        /* The collision check (see g_cc): one line per load, the triangles of the game meshes' files against those
           given to the grids and the objects. A short count is not a session to start: the track is unloaded and the
           load fails with its message (main.c shows track_status and writes it to the log). */
        char line[800];
        int bad = g_cc.unread || g_cc.short_meshes || g_cc.tri_refused || g_cc.grids_failed || g_cc.objects_lost || g_cc.aiw_unread;
        int tables = g_cc.over_meshes || g_cc.scn_over;
        snprintf(line, sizeof(line),
                 "collision check: %s: %d game meshes (ground, collision, triggers, free objects), %u triangles in their files, %u kept "
                 "(grids: ground %d, walls %d, triggers %d; %d free objects); files not found %d, not read %d; meshes short of triangles "
                 "for want of memory %d; triangles a grid refused %d; grids without cells %d, without boxes %d; objects not made %d; "
                 "AIW %s; beyond the port's tables: %d meshes, %d MeshFile lines; given up for the collision: %u lots of drawn vertices "
                 "(%u KiB), %d primitives kept without their drawing%s%s",
                 bad ? "INCOMPLETE, THE TRACK IS NOT STARTED" : tables ? "complete but for the port's tables" : "complete", g_cc.meshes,
                 g_cc.want, g_cc.got, g_ground.count, g_walls.count, g_trig.count, objects_count(), g_cc.absent, g_cc.unread,
                 g_cc.short_meshes, g_cc.tri_refused, g_cc.grids_failed, g_cc.grids_slow, g_cc.objects_lost,
                 g_cc.aiw_unread ? "not read" : "read", g_cc.over_meshes, g_cc.scn_over, g_cc.lots_given, g_cc.lots_given_kib, g_cc.nodraw,
                 g_cc.names[0] ? "; " : "", g_cc.names);
        glview_log(line);
        if (bad) {
            glview_log(g_status);
            track_unload();
            /* Short: the menus' message line holds 95 characters (apps.c); the figures are in the log line above. */
            str_copy(g_status, sizeof(g_status), "Track not loaded: no memory for its collision. Quit and restart the game.");
            return 0;
        }
    }
    g_loaded = loaded > 0;
    /* The sky's end of the load (spec_ciel 4.1): its keys, its clouds' draws, its line. */
    if (g_loaded) sky_loaded();
    /* The port's animated pit crew (crew.h), where the game makes its crew (STARTBOX.GMT loaded). */
    if (g_loaded) crew_load(g_actor[0] > 0);
    return g_loaded;
}

int track_loaded(void) {
    return g_loaded;
}

const char *track_status(void) {
    return g_status;
}

int track_grid_count(void) {
    int n = g_grid_size > GAME_FIELD_MAX ? g_grid_size : GAME_FIELD_MAX;
    return g_grid_count <= 0 ? 0 : n < GRID_SLOTS ? n : GRID_SLOTS;
}

int track_grid(int index, float pos[3], float *yaw) {
    int j, k;
    if (g_grid_count <= 0) {
        pos[0] = pos[1] = pos[2] = 0;
        *yaw = 0;
        return 0;
    }
    if (index < 0 || index >= track_grid_count()) {
        index = 0;
    }
    if (!g_grid_on[index]) {
        /* A slot the file does not give: its column goes on at the spacing of its last two slots (the last given one, j,
           and j - 2), with j's heading; with fewer than two in the column, slot 0. */
        for (j = index - 2; j >= 0 && !g_grid_on[j]; j -= 2) {
        }
        if (j >= 2 && g_grid_on[j - 2]) {
            float f = (float)(index - j) * 0.5f;
            for (k = 0; k < 3; k++) pos[k] = g_grid[j][k] + (g_grid[j][k] - g_grid[j - 2][k]) * f;
            *yaw = g_grid[j][3];
            return 1;
        }
        index = 0;
    } else if (g_start_loc != 0) {
        pos[0] = g_alt[index][0];
        pos[1] = g_alt[index][1];
        pos[2] = g_alt[index][2];
        *yaw = g_alt[index][3];
        return 1;
    }
    pos[0] = g_grid[index][0];
    pos[1] = g_grid[index][1];
    pos[2] = g_grid[index][2];
    *yaw = g_grid[index][3];
    return 1;
}

int track_height(float x, float z, float y_hint, float *y, float normal[3]) {
    return track_surface(x, z, y_hint, y, normal, 0);
}

static int hat_surface(float x, float z, float y_hint, float *y, float normal[3], const TrackTerrain **terrain, unsigned *tests);

/* track_height for the drawing (spin's debris): the same answer, without the counters, which belong to the steps'
   thread (simthread.h). */
int track_height_draw(float x, float z, float y_hint, float *y, float normal[3]) {
    unsigned tests = 0;
    return hat_surface(x, z, y_hint, y, normal, 0, &tests);
}

static const TrackTerrain *terrain_of(uint8_t ter) {
    return ter < g_ter_count ? &g_ter[ter] : &k_default_terrain;
}

/* The "prof track:" line (port tool): the physics' queries of the track since the last line, calls and triangles looked
   at; the time of one call in 16, times 16. */
enum { TQ_SURFACE, TQ_FEELERS, TQ_TRIGGERS, TQ_N };
static unsigned g_tq_calls[TQ_N], g_tq_tests[TQ_N];
static uint64_t g_tq_us[TQ_N];
static unsigned g_trig_hits; /* track_triggers answered from its cache */

/* The highest surface of the game's ground at or under y_hint (hat.h: the game's query from y_hint with no reach
   upwards; the nearest under it is the highest). The height is the surface's (second degree, lowered by its
   material's Sink), without the material's relief; the normal is the surface's there. Reads the ground and the pit
   objects' switches only. */
static int hat_surface(float x, float z, float y_hint, float *y, float normal[3], const TrackTerrain **terrain, unsigned *tests) {
    double h = 0;
    int t;
    if (terrain) *terrain = &k_default_terrain;
    t = hat_query(&g_hat, (double)x, (double)y_hint, (double)z, 0.0, 0, 1, g_pit_on, &h, tests);
    if (!t) return 0;
    *y = (float)h;
    if (terrain) *terrain = terrain_of(g_hat.tri[t - 1].ter);
    if (normal) hat_normal(&g_hat.tri[t - 1], (double)x, (double)z, normal);
    return 1;
}

int track_surface(float x, float z, float y_hint, float *y, float normal[3], const TrackTerrain **terrain) {
    if (++g_tq_calls[TQ_SURFACE] & 15) return hat_surface(x, z, y_hint, y, normal, terrain, &g_tq_tests[TQ_SURFACE]);
    {
        uint64_t t0 = prof_now();
        int r = hat_surface(x, z, y_hint, y, normal, terrain, &g_tq_tests[TQ_SURFACE]);
        g_tq_us[TQ_SURFACE] += (prof_now() - t0) * 16u;
        return r;
    }
}

/* The workers' query (track.h): the same function, without the counters; nothing read but the ground and the pit
   objects' switches, nothing written but the answer. */
int track_surface_mt(float x, float z, float y_hint, float *y, float normal[3], const TrackTerrain **terrain) {
    unsigned tests = 0;
    return hat_surface(x, z, y_hint, y, normal, terrain, &tests);
}

/* The game's ground probe (sub_554130 and sub_5541F0 as landmarks; spec_sol_hat 4): from the point (x, y, z), the
   triangle under (x, z) whose surface is nearest y, above or below, none higher than y + up and no limit downwards;
   the first one met keeps a tie. *tri (1 + the triangle, 0 none) comes in as the triangle the same probe found last
   time: it is kept, without looking at any other, while (x, z) is in it and its surface is not higher than y + up;
   with any = 0 (the AI's wheels, the placements, the corners of the player's mesh: sub_554130) a triangle that lies
   over or under another (the game's flag) is not kept that way. Goes out as the triangle found, 0 with none (then 0 is
   returned and *y, normal are not written, *terrain is 0). Nothing written but the answer. */
static int ground_probe(float x, float y, float z, float up, int any, int *tri, float *gy, float normal[3], const TrackTerrain **terrain,
                        unsigned *tests) {
    double h = 0;
    int t, last = tri ? *tri : 0;
    if (terrain) *terrain = 0;
    if (tri) *tri = 0;
    t = hat_query(&g_hat, (double)x, (double)y, (double)z, (double)up, last, any, g_pit_on, &h, tests);
    if (!t) return 0;
    if (tri) *tri = t;
    *gy = (float)h;
    if (terrain) *terrain = terrain_of(g_hat.tri[t - 1].ter);
    if (normal) hat_normal(&g_hat.tri[t - 1], (double)x, (double)z, normal);
    return 1;
}

int track_ground(float x, float y, float z, float up, int *tri, float *gy, float normal[3], const TrackTerrain **terrain) {
    if (++g_tq_calls[TQ_SURFACE] & 15) return ground_probe(x, y, z, up, 0, tri, gy, normal, terrain, &g_tq_tests[TQ_SURFACE]);
    {
        uint64_t t0 = prof_now();
        int r = ground_probe(x, y, z, up, 0, tri, gy, normal, terrain, &g_tq_tests[TQ_SURFACE]);
        g_tq_us[TQ_SURFACE] += (prof_now() - t0) * 16u;
        return r;
    }
}

int track_ground_mt(float x, float y, float z, float up, int *tri, float *gy, float normal[3], const TrackTerrain **terrain) {
    unsigned tests = 0;
    return ground_probe(x, y, z, up, 0, tri, gy, normal, terrain, &tests);
}

int track_ground_any(float x, float y, float z, float up, int *tri, float *gy, const TrackTerrain **terrain) {
    if (++g_tq_calls[TQ_SURFACE] & 15) return ground_probe(x, y, z, up, 1, tri, gy, 0, terrain, &g_tq_tests[TQ_SURFACE]);
    {
        uint64_t t0 = prof_now();
        int r = ground_probe(x, y, z, up, 1, tri, gy, 0, terrain, &g_tq_tests[TQ_SURFACE]);
        g_tq_us[TQ_SURFACE] += (prof_now() - t0) * 16u;
        return r;
    }
}

int track_ground_any_mt(float x, float y, float z, float up, int *tri, float *gy, const TrackTerrain **terrain) {
    unsigned tests = 0;
    return ground_probe(x, y, z, up, 1, tri, gy, 0, terrain, &tests);
}

int track_ground_flagged(int tri) {
    return tri > 0 && tri <= g_hat.count && g_hat.tri[tri - 1].flag;
}

int track_terrain_number(const TrackTerrain *t) {
    if (!t) return 0;
    if (t == &k_default_terrain) return 1;
    if (t >= g_ter && t < g_ter + g_ter_count) return 2 + (int)(t - g_ter);
    return -1;
}

const TrackTerrain *track_terrain_by_number(int n, int *ok) {
    *ok = 1;
    if (n == 0) return 0;
    if (n == 1) return &k_default_terrain;
    if (n >= 2 && n - 2 < g_ter_count) return &g_ter[n - 2];
    *ok = 0;
    return 0;
}

void track_prof_line(char *out, size_t cap, int frames) {
    float f = frames > 0 ? 1.0f / (float)frames : 0.0f;
    snprintf(out, cap,
             "prof track: surface %.0f calls (%.0f tests) %.2f ms, feelers %.1f calls (%.0f tests) %.2f ms, triggers %.1f calls (%.0f tests) "
             "%.2f ms, %.1f answered again, per frame (time of 1 call in 16); feelers cut %u, %u of them kept by the game's order "
             "past the nearest cut (since the last line)",
             (float)g_tq_calls[TQ_SURFACE] * f, (float)g_tq_tests[TQ_SURFACE] * f, (float)g_tq_us[TQ_SURFACE] / 1000.0f * f,
             (float)g_tq_calls[TQ_FEELERS] * f, (float)g_tq_tests[TQ_FEELERS] * f, (float)g_tq_us[TQ_FEELERS] / 1000.0f * f,
             (float)g_tq_calls[TQ_TRIGGERS] * f, (float)g_tq_tests[TQ_TRIGGERS] * f, (float)g_tq_us[TQ_TRIGGERS] / 1000.0f * f,
             (float)g_trig_hits * f, g_sg_cut, g_sg_far);
    g_sg_cut = g_sg_far = 0;
    {
        size_t n = strlen(out);
        snprintf(out + n, cap > n ? cap - n : 0,
                 "; lots: largest draw %u indices, run list peak %u of %u, full %u; vertices reached %.0f a frame (largest draw %u)",
                 g_draw_imax, g_run_peak, (unsigned)RUN_CAP, g_run_full, (double)g_span_sum * f, g_span_max);
        g_draw_imax = g_run_peak = g_run_full = g_span_max = 0;
        g_span_sum = 0;
        n = strlen(out);
        snprintf(out + n, cap > n ? cap - n : 0,
                 "; view eye %.1f %.1f %.1f fwd %.2f %.2f %.2f up %.2f %.2f %.2f fov %.1f near %.3f far %.0f %gx%g",
                 g_dbg_view[0], g_dbg_view[1], g_dbg_view[2], g_dbg_view[3], g_dbg_view[4], g_dbg_view[5], g_dbg_view[6],
                 g_dbg_view[7], g_dbg_view[8], g_dbg_view[9], g_dbg_view[10], g_dbg_view[11], g_dbg_view[12], g_dbg_view[13]);
        /* The sky (spec_ciel): its vertices written again and sent (J, the clouds), and the time of that work. */
        n = strlen(out);
        snprintf(out + n, cap > n ? cap - n : 0, "; sky: %.2f batches sent again a frame (%.2f KiB), %.4f ms, %d follow the camera",
                 (double)g_sky_uploads * f, (double)g_sky_uploaded_bytes / 1024.0 * f, (double)g_sky_us / 1000.0 * f, g_sky_list_n);
        g_sky_uploads = g_sky_uploaded_bytes = 0;
        g_sky_us = 0;
        if (sky_enabled()) {
            /* The port's dynamic sky (sky.h): its clouds, the sun seen through them, the exposure (its own line). */
            char sl[1200];
            sky_status(sl, sizeof(sl));
            glview_log(sl);
            sky_fx_prof_line(sl, sizeof(sl));
            glview_log(sl);
            sky_rain_prof_line(sl, sizeof(sl));
            glview_log(sl);
            if (port_on(PORT_RAIN_LENS_DROPS) || port_on(PORT_RAIN_MIRROR_DROPS)) {
                /* the drops on the camera's lens and on the mirror (~Rain Lens Drops, ~Rain Mirror Drops, rainfx.h) */
                rainfx_lens_prof_line(sl, sizeof(sl));
                glview_log(sl);
            }
            if (port_on(PORT_RAIN_CAR_DRIPS)) {
                /* the drops leaving the cars (~Rain Car Drips, rainfx.h) */
                rainfx_drips_prof_line(sl, sizeof(sl));
                glview_log(sl);
            }
        }
        {
            /* The light's measure (light_line). */
            char ll[1024];
            light_line(ll, sizeof(ll));
            glview_log(ll);
        }
        if (g_lite_sky) {
            /* The light sky (~Light Sky): its tables and the processor's time (its own line). */
            char sl[400];
            sky_lite_prof_line(sl, sizeof(sl));
            glview_log(sl);
        }
        if (water_present()) {
            /* ~Standing Water (water.h): the session's water and the puddles' tiles (its own line); ~Dry Line's surface */
            char sl[640];
            water_prof_line(sl, sizeof(sl), frames);
            glview_log(sl);
        }
        if (port_on(PORT_DYNAMIC_SHADOWS) && sun_cascades_made()) {
            /* The port's sun cascades (~Dynamic Shadows): the processor's time of their draws (its own line). */
            char sl[1024];
            track_sun_prof_line(sl, sizeof(sl));
            glview_log(sl);
        }
        /* The scene's omni lights (spec_eclairage): the draws that took a program with them, the lights they read, the
           Dyn lists made again, and the lights on now. */
        n = strlen(out);
        snprintf(out + n, cap > n ? cap - n : 0, "; omni: %d on of %d, %.1f lit draws a frame (%.1f lights each), %.1f Dyn lists made",
                 omni_live(), omni_count(), (double)g_omni_draws * f, g_omni_draws ? (double)g_omni_lights / (double)g_omni_draws : 0.0,
                 (double)g_omni_made * f);
        g_omni_draws = g_omni_lights = g_omni_made = 0;
    }
    g_trig_hits = 0;
    memset(g_tq_calls, 0, sizeof(g_tq_calls));
    memset(g_tq_tests, 0, sizeof(g_tq_tests));
    memset(g_tq_us, 0, sizeof(g_tq_us));
}

/* Segment against triangle: fraction along a->b, or -1. */
static float seg_tri(const float a[3], const float d[3], const float *t, float n_out[3]) {
    float e1[3] = {t[3] - t[0], t[4] - t[1], t[5] - t[2]};
    float e2[3] = {t[6] - t[0], t[7] - t[1], t[8] - t[2]};
    float p[3], q[3], s[3], det, inv, u, v, f;
    p[0] = d[1] * e2[2] - d[2] * e2[1];
    p[1] = d[2] * e2[0] - d[0] * e2[2];
    p[2] = d[0] * e2[1] - d[1] * e2[0];
    det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
    if (fabsf(det) < 1e-12f) return -1.0f;
    inv = 1.0f / det;
    s[0] = a[0] - t[0];
    s[1] = a[1] - t[1];
    s[2] = a[2] - t[2];
    u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) * inv;
    if (u < 0 || u > 1) return -1.0f;
    q[0] = s[1] * e1[2] - s[2] * e1[1];
    q[1] = s[2] * e1[0] - s[0] * e1[2];
    q[2] = s[0] * e1[1] - s[1] * e1[0];
    v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;
    if (v < 0 || u + v > 1) return -1.0f;
    f = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
    if (f < 0 || f > 1) return -1.0f;
    if (n_out) {
        float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        float sgn = (n[0] * d[0] + n[1] * d[1] + n[2] * d[2]) > 0 ? -1.0f : 1.0f;
        n_out[0] = n[0] * sgn / len;
        n_out[1] = n[1] * sgn / len;
        n_out[2] = n[2] * sgn / len;
    }
    return f;
}

/* Closest hit on the segment in grid g; returns the triangle index or -1. */
/* The segment's box against a triangle's widened box. */
static int seg_misses(const float *bx, const float lo[3], const float hi[3]) {
    return bx && (hi[0] < bx[0] || lo[0] > bx[1] || hi[1] < bx[2] || lo[1] > bx[3] || hi[2] < bx[4] || lo[2] > bx[5]);
}

static int grid_segment(const TriGrid *g, const float a[3], const float b[3], float *t_out, float normal[3]) {
    float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    float lo[3] = {fminf(a[0], b[0]), fminf(a[1], b[1]), fminf(a[2], b[2])};
    float hi[3] = {fmaxf(a[0], b[0]), fmaxf(a[1], b[1]), fmaxf(a[2], b[2])};
    int cx0, cx1, cz0, cz1, cx, cz, k, hit = -1;
    float best = 2.0f;
    if (!g->start || !g->items) {
        return -1;
    }
    cx0 = (int)((fminf(a[0], b[0]) - g->x0) / HAT_CELL);
    cx1 = (int)((fmaxf(a[0], b[0]) - g->x0) / HAT_CELL);
    cz0 = (int)((fminf(a[2], b[2]) - g->z0) / HAT_CELL);
    cz1 = (int)((fmaxf(a[2], b[2]) - g->z0) / HAT_CELL);
    if (cx1 < 0 || cz1 < 0 || cx0 >= g->w || cz0 >= g->h) {
        return -1;
    }
    if (cx0 < 0) cx0 = 0;
    if (cz0 < 0) cz0 = 0;
    if (cx1 >= g->w) cx1 = g->w - 1;
    if (cz1 >= g->h) cz1 = g->h - 1;
    for (cz = cz0; cz <= cz1; cz++) {
        for (cx = cx0; cx <= cx1; cx++) {
            int c = cz * g->w + cx;
            for (k = g->start[c]; k < g->start[c + 1]; k++) {
                float n[3];
                float f;
                if (seg_misses(g->box ? g->box + (size_t)g->items[k] * 6 : 0, lo, hi)) continue;
                f = pit_off(g, g->items[k]) ? -1.0f : seg_tri(a, d, g->tri + (size_t)g->items[k] * 9, n);
                if (f >= 0 && f < best) {
                    best = f;
                    hit = g->items[k];
                    if (normal) memcpy(normal, n, sizeof(n));
                }
            }
        }
    }
    if (hit >= 0 && t_out) *t_out = best;
    return hit;
}

int track_collide(const float a[3], const float b[3], float *t, float normal[3], const TrackTerrain **terrain) {
    int hit = grid_segment(&g_walls, a, b, t, normal);
    if (hit < 0) {
        return 0;
    }
    if (terrain) *terrain = terrain_of(g_walls.tag[hit]);
    return 1;
}

/* One grid's part of track_feelers: the CollTarget triangles of the cells under the segments' box. The face normal is
   (c - a) x (b - a): the files wind their faces that way (on Brianza every road, kerb, wall and rail triangle so wound
   agrees with its vertex normals, the road's points up). */
static void feeler_grid(const TriGrid *g, const float s[3], const float (*ends)[3], int n, const float lo[3], const float hi[3],
                        PhysFeelerHit *hits, int *mask) {
    int cx0, cx1, cz0, cz1, cx, cz, k, j;
    int32_t klo[3], khi[3];
    if (!g->start || !g->items) return;
    for (j = 0; j < 3; j++) {
        klo[j] = fkey(lo[j]);
        khi[j] = fkey(hi[j]);
    }
    cx0 = (int)((lo[0] - g->x0) / HAT_CELL);
    cx1 = (int)((hi[0] - g->x0) / HAT_CELL);
    cz0 = (int)((lo[2] - g->z0) / HAT_CELL);
    cz1 = (int)((hi[2] - g->z0) / HAT_CELL);
    if (cx1 < 0 || cz1 < 0 || cx0 >= g->w || cz0 >= g->h) return;
    if (cx0 < 0) cx0 = 0;
    if (cz0 < 0) cz0 = 0;
    if (cx1 >= g->w) cx1 = g->w - 1;
    if (cz1 >= g->h) cz1 = g->h - 1;
    for (cz = cz0; cz <= cz1; cz++) {
        for (cx = cx0; cx <= cx1; cx++) {
            int c = cz * g->w + cx;
            g_tq_tests[TQ_FEELERS] += (unsigned)(g->start[c + 1] - g->start[c]);
            const int32_t *q = g->kbox ? g->kbox + (size_t)g->start[c] * 6 : 0;
            for (k = g->start[c]; k < g->start[c + 1]; k++, q += q ? 6 : 0) {
                int id;
                const float *t;
                float e1[3], e2[3], nn[3], ds;
                /* seg_misses on the packed box (the same six comparisons), before the triangle's own bytes */
                if (q && (khi[0] < q[0] || klo[0] > q[1] || khi[1] < q[2] || klo[1] > q[3] || khi[2] < q[4] || klo[2] > q[5])) continue;
                id = g->items[k];
                t = g->tri + (size_t)id * 9;
                if (!g->coll[id] || (!q && seg_misses(g->box ? g->box + (size_t)id * 6 : 0, lo, hi)) || pit_off(g, id)) continue;
                e1[0] = t[6] - t[0]; e1[1] = t[7] - t[1]; e1[2] = t[8] - t[2];
                e2[0] = t[3] - t[0]; e2[1] = t[4] - t[1]; e2[2] = t[5] - t[2];
                nn[0] = e1[1] * e2[2] - e1[2] * e2[1];
                nn[1] = e1[2] * e2[0] - e1[0] * e2[2];
                nn[2] = e1[0] * e2[1] - e1[1] * e2[0];
                /* The start in front of the face (n.S > d), else no segment of this set cuts it. */
                ds = nn[0] * (s[0] - t[0]) + nn[1] * (s[1] - t[1]) + nn[2] * (s[2] - t[2]);
                if (!(ds > 0)) continue;
                for (j = 0; j < n; j++) {
                    const float *f = ends[j];
                    float df = nn[0] * (f[0] - t[0]) + nn[1] * (f[1] - t[1]) + nn[2] * (f[2] - t[2]);
                    float u, h[3], p[3], q[3], w[3];
                    int a, in = 1;
                    if (!(df < 0)) continue;
                    u = ds / (ds - df);
                    if ((*mask >> j & 1) && u >= hits[j].t) continue;
                    for (a = 0; a < 3; a++) h[a] = s[a] + (f[a] - s[a]) * u;
                    /* Inside: H on the inner side of each edge, taken in the face's winding a -> c -> b. */
                    for (a = 0; a < 3 && in; a++) {
                        static const int from[3] = {0, 6, 3}, to[3] = {6, 3, 0};
                        const float *va = t + from[a], *vb = t + to[a];
                        p[0] = vb[0] - va[0]; p[1] = vb[1] - va[1]; p[2] = vb[2] - va[2];
                        q[0] = h[0] - va[0]; q[1] = h[1] - va[1]; q[2] = h[2] - va[2];
                        w[0] = p[1] * q[2] - p[2] * q[1];
                        w[1] = p[2] * q[0] - p[0] * q[2];
                        w[2] = p[0] * q[1] - p[1] * q[0];
                        in = w[0] * nn[0] + w[1] * nn[1] + w[2] * nn[2] >= 0;
                    }
                    if (!in) continue;
                    {
                        float len = sqrtf(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
                        if (!(len > 1e-12f)) continue;
                        hits[j].t = u;
                        hits[j].n[0] = nn[0] / len;
                        hits[j].n[1] = nn[1] / len;
                        hits[j].n[2] = nn[2] / len;
                        hits[j].terrain = terrain_of(g->tag[id]);
                        *mask |= 1 << j;
                    }
                }
            }
        }
    }
}

static int feelers_query(const float s[3], const float (*ends)[3], int n, PhysFeelerHit *hits) {
    float lo[3], hi[3];
    int mask = 0, j, a;
    if (n <= 0 || n > 31) return 0;
    for (a = 0; a < 3; a++) lo[a] = hi[a] = s[a];
    for (j = 0; j < n; j++) {
        for (a = 0; a < 3; a++) {
            lo[a] = fminf(lo[a], ends[j][a]);
            hi[a] = fmaxf(hi[a], ends[j][a]);
        }
    }
    feeler_grid(&g_walls, s, ends, n, lo, hi, hits, &mask);
    feeler_grid(&g_ground, s, ends, n, lo, hi, hits, &mask);
    return mask;
}

/* H inside the face t (a, b, c; normal nn = (c - a) x (b - a)) as the game tests it (sub_5DC310, spec_contact 16.2.1):
   on the axis where |nn| is largest (z on a tie, then y against x), each edge's (edge x (H - its start)) times nn's
   sign there is not positive. */
static int sg_inside(const float *t, const float nn[3], const float h[3]) {
    float ax = fabsf(nn[0]), ay = fabsf(nn[1]), az = fabsf(nn[2]), sg;
    int a, b, c3, e;
    if (ay >= ax) a = az >= ay ? 2 : 1;
    else a = az >= ax ? 2 : 0;
    sg = nn[a] > 0 ? 1.0f : -1.0f;
    b = (a + 1) % 3;
    c3 = (a + 2) % 3;
    for (e = 0; e < 3; e++) {
        const float *p = t + e * 3, *q = t + ((e + 1) % 3) * 3;
        float cr = (q[b] - p[b]) * (h[c3] - p[c3]) - (q[c3] - p[c3]) * (h[b] - p[b]);
        if (sg * cr > 0) return 0;
    }
    return 1;
}

/* Whether the query (centre p, radius rq) meets a fixed collision instance (sub_445F70): its sphere, then its slabs. */
static int sg_meets(const CollInst *ci, const float p[3], float rq) {
    double dx = (double)p[0] - ci->c[0], dy = (double)p[1] - ci->c[1], dz = (double)p[2] - ci->c[2], rr = (double)ci->r + rq;
    int d;
    if (dx * dx + dy * dy + dz * dz > rr * rr) return 0;
    if (!ci->has_slab) return 1;
    for (d = 0; d < 6; d++) {
        double x = k_slab_d[d][0] * p[0] + k_slab_d[d][1] * p[1] + k_slab_d[d][2] * p[2];
        if (x + rq < ci->slab[2 * d] || x - rq > ci->slab[2 * d + 1]) return 0;
    }
    return 1;
}

/* One grid's part of track_feelers_game: every cut of the cells under the segments' box, the game's last kept. */
static void feeler_grid_game(const TriGrid *g, const float p[3], float rq, const int q0[2], const float s[3], const float (*ends)[3], int n,
                             const float lo[3], const float hi[3], PhysFeelerHit *hits, uint64_t *key, float *tmin, int *mask) {
    int cx0, cx1, cz0, cz1, cx, cz, k, j;
    int32_t klo[3], khi[3];
    if (!g->start || !g->items) return;
    for (j = 0; j < 3; j++) {
        klo[j] = fkey(lo[j]);
        khi[j] = fkey(hi[j]);
    }
    cx0 = (int)((lo[0] - g->x0) / HAT_CELL);
    cx1 = (int)((hi[0] - g->x0) / HAT_CELL);
    cz0 = (int)((lo[2] - g->z0) / HAT_CELL);
    cz1 = (int)((hi[2] - g->z0) / HAT_CELL);
    if (cx1 < 0 || cz1 < 0 || cx0 >= g->w || cz0 >= g->h) return;
    if (cx0 < 0) cx0 = 0;
    if (cz0 < 0) cz0 = 0;
    if (cx1 >= g->w) cx1 = g->w - 1;
    if (cz1 >= g->h) cz1 = g->h - 1;
    for (cz = cz0; cz <= cz1; cz++) {
        for (cx = cx0; cx <= cx1; cx++) {
            int c = cz * g->w + cx;
            const int32_t *qb = g->kbox ? g->kbox + (size_t)g->start[c] * 6 : 0;
            g_tq_tests[TQ_FEELERS] += (unsigned)(g->start[c + 1] - g->start[c]);
            for (k = g->start[c]; k < g->start[c + 1]; k++, qb += qb ? 6 : 0) {
                int id, inst;
                const float *t;
                float e1[3], e2[3], nn[3], ds;
                uint64_t tk = 0;
                const CollInst *ci = 0;
                if (qb && (khi[0] < qb[0] || klo[0] > qb[1] || khi[1] < qb[2] || klo[1] > qb[3] || khi[2] < qb[4] || klo[2] > qb[5])) continue;
                id = g->items[k];
                t = g->tri + (size_t)id * 9;
                if (!g->coll[id] || (!qb && seg_misses(g->box ? g->box + (size_t)id * 6 : 0, lo, hi)) || pit_off(g, id)) continue;
                e1[0] = t[6] - t[0]; e1[1] = t[7] - t[1]; e1[2] = t[8] - t[2];
                e2[0] = t[3] - t[0]; e2[1] = t[4] - t[1]; e2[2] = t[5] - t[2];
                nn[0] = e1[1] * e2[2] - e1[2] * e2[1];
                nn[1] = e1[2] * e2[0] - e1[0] * e2[2];
                nn[2] = e1[0] * e2[1] - e1[1] * e2[0];
                /* The start in front of the face (n.S > d), else no segment of this set cuts it. */
                ds = nn[0] * (s[0] - t[0]) + nn[1] * (s[1] - t[1]) + nn[2] * (s[2] - t[2]);
                if (!(ds > 0)) continue;
                inst = g->ci ? g->ci[id] : -1;
                if (inst >= 0 && inst < g_ci_n) {
                    /* The order the game meets it in: the first cell of the query's square it shares (x, then z), its
                       instance's place in the scene, the mesh's place, the triangle's in the mesh's list. */
                    int ix, iz;
                    ci = &g_ci[inst];
                    ix = ci->ix0 > q0[0] ? ci->ix0 : q0[0];
                    iz = ci->iz0 > q0[1] ? ci->iz0 : q0[1];
                    tk = (uint64_t)ix << 61 | (uint64_t)iz << 58 | (uint64_t)((uint32_t)ci->rank & 0x3FFFFFFu) << 32 | (uint64_t)g->mt[id];
                }
                for (j = 0; j < n; j++) {
                    const float *f = ends[j];
                    float df = nn[0] * (f[0] - t[0]) + nn[1] * (f[1] - t[1]) + nn[2] * (f[2] - t[2]);
                    float u, h[3];
                    int a;
                    if (!(df < 0)) continue;
                    u = ds / (ds - df);
                    if ((*mask >> j & 1) && tk < key[j] && u >= tmin[j]) continue;
                    for (a = 0; a < 3; a++) h[a] = s[a] + (f[a] - s[a]) * u;
                    if (!sg_inside(t, nn, h)) continue;
                    if (ci && !sg_meets(ci, p, rq)) continue;
                    if (!(*mask >> j & 1) || u < tmin[j]) tmin[j] = u;
                    if ((*mask >> j & 1) && tk < key[j]) continue;
                    {
                        float len = sqrtf(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
                        if (!(len > 1e-12f)) continue;
                        hits[j].t = u;
                        hits[j].n[0] = nn[0] / len;
                        hits[j].n[1] = nn[1] / len;
                        hits[j].n[2] = nn[2] / len;
                        hits[j].terrain = terrain_of(g->tag[id]);
                        key[j] = tk;
                        *mask |= 1 << j;
                    }
                }
            }
        }
    }
}

int track_feelers_game(const float p[3], float rq, const float s[3], const float (*ends)[3], int n, PhysFeelerHit *hits) {
    float lo[3], hi[3], tmin[32];
    uint64_t key[32];
    int q0[2], mask = 0, j, a;
    uint64_t t0 = (++g_tq_calls[TQ_FEELERS] & 15) ? 0 : prof_now();
    if (n <= 0 || n > 31) return 0;
    for (a = 0; a < 3; a++) lo[a] = hi[a] = s[a];
    for (j = 0; j < n; j++) {
        for (a = 0; a < 3; a++) {
            lo[a] = fminf(lo[a], ends[j][a]);
            hi[a] = fmaxf(hi[a], ends[j][a]);
        }
    }
    /* The query's first cell (sub_446AE0): the square of side 2 rq about p. */
    q0[0] = sg_cell((double)p[0] - rq, g_sg_x0, g_sg_sx);
    q0[1] = sg_cell((double)p[2] - rq, g_sg_z0, g_sg_sz);
    feeler_grid_game(&g_walls, p, rq, q0, s, ends, n, lo, hi, hits, key, tmin, &mask);
    feeler_grid_game(&g_ground, p, rq, q0, s, ends, n, lo, hi, hits, key, tmin, &mask);
    for (j = 0; j < n; j++) {
        if (!(mask >> j & 1)) continue;
        g_sg_cut++;
        g_sg_far += hits[j].t > tmin[j];
    }
    if (t0) g_tq_us[TQ_FEELERS] += (prof_now() - t0) * 16u;
    return mask;
}

int track_feelers(const float s[3], const float (*ends)[3], int n, PhysFeelerHit *hits) {
    if (++g_tq_calls[TQ_FEELERS] & 15) return feelers_query(s, ends, n, hits);
    {
        uint64_t t0 = prof_now();
        int r = feelers_query(s, ends, n, hits);
        g_tq_us[TQ_FEELERS] += (prof_now() - t0) * 16u;
        return r;
    }
}

static int triggers_query(const float a[3], const float b[3]) {
    float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    float lo[3] = {fminf(a[0], b[0]), fminf(a[1], b[1]), fminf(a[2], b[2])};
    float hi[3] = {fmaxf(a[0], b[0]), fmaxf(a[1], b[1]), fmaxf(a[2], b[2])};
    int bits = 0, i;
    g_tq_tests[TQ_TRIGGERS] += (unsigned)g_trig.count;
    /* Few triangles: test them all rather than walk the grid. */
    for (i = 0; i < g_trig.count; i++) {
        if (seg_misses(g_trig.box ? g_trig.box + (size_t)i * 6 : 0, lo, hi)) continue;
        if (seg_tri(a, d, g_trig.tri + (size_t)i * 9, 0) >= 0) bits |= g_trig.tag[i];
    }
    return bits;
}

/* The crossings of the segment a -> b: a pure function of the segment and the trigger grid, asked up to four times
   with the same segment by an AI car's tick (its pit exit, the line, its sectors). The last four answers are kept with
   the segment's bits and the grid's number: a hit is the answer the triangles would give again. */
static struct {
    float ab[6];
    unsigned gen;
    int bits, on;
} g_trig_cache[4];
static unsigned g_trig_next;

int track_triggers(const float a[3], const float b[3]) {
    float ab[6] = {a[0], a[1], a[2], b[0], b[1], b[2]};
    int r, k;
    for (k = 0; k < 4; k++) {
        if (g_trig_cache[k].on && g_trig_cache[k].gen == g_trig_gen && !memcmp(g_trig_cache[k].ab, ab, sizeof(ab))) {
            g_trig_hits++;
            return g_trig_cache[k].bits;
        }
    }
    if (++g_tq_calls[TQ_TRIGGERS] & 15) {
        r = triggers_query(a, b);
    } else {
        uint64_t t0 = prof_now();
        r = triggers_query(a, b);
        g_tq_us[TQ_TRIGGERS] += (prof_now() - t0) * 16u;
    }
    k = (int)(g_trig_next++ & 3);
    memcpy(g_trig_cache[k].ab, ab, sizeof(ab));
    g_trig_cache[k].gen = g_trig_gen;
    g_trig_cache[k].bits = r;
    g_trig_cache[k].on = 1;
    return r;
}

int track_trigger_cuts(const float s[3], const float (*ends)[3], int n, int want, TrackTriggerCut out[TRIGGER_N]) {
    float d[32][3], lo[32][3], hi[32][3];
    int found = 0, i, j, k;
    if (n > 32) n = 32;
    for (j = 0; j < n; j++) {
        for (k = 0; k < 3; k++) {
            d[j][k] = ends[j][k] - s[k];
            lo[j][k] = fminf(s[k], ends[j][k]);
            hi[j][k] = fmaxf(s[k], ends[j][k]);
        }
    }
    for (i = 0; i < g_trig.count && (want & ~found); i++) {
        int tag = g_trig.tag[i] & want & ~found;
        if (!tag) continue;
        for (j = 0; j < n; j++) {
            float nn[3], f;
            if (seg_misses(g_trig.box ? g_trig.box + (size_t)i * 6 : 0, lo[j], hi[j])) continue;
            f = seg_tri(s, d[j], g_trig.tri + (size_t)i * 9, nn);
            if (f < 0) continue;
            for (k = 0; k < TRIGGER_N; k++) {
                if (!(tag >> k & 1)) continue;
                out[k].seg = j;
                memcpy(out[k].n, nn, sizeof(nn));
                out[k].p[0] = s[0] + f * d[j][0];
                out[k].p[1] = s[1] + f * d[j][1];
                out[k].p[2] = s[2] + f * d[j][2];
            }
            found |= tag;
            break;
        }
    }
    return found;
}

int track_has_triggers(void) {
    return g_trig.count > 0;
}

static int slot_of(float (*slots)[4], int count, int index, float pos[3], float *yaw) {
    if (index < 0 || index >= count) {
        return 0;
    }
    memcpy(pos, slots[index], 3 * sizeof(float));
    *yaw = slots[index][3];
    return 1;
}

int track_pit(int team, float pos[3], float *yaw) {
    return slot_of(g_pit, g_pit_count, team, pos, yaw);
}

void track_occupy_pits(const int *teams, int count) {
    int p, i;
    for (p = 0; p < PIT_OBJ_PITS; p++) {
        int taken = 0;
        for (i = 0; i < count; i++) {
            if (teams && teams[i] == p) taken = 1;
        }
        g_pit_on[1 + PIT_DOOR * PIT_OBJ_PITS + p] = (unsigned char)!taken;
        g_pit_on[1 + PIT_TENT * PIT_OBJ_PITS + p] = (unsigned char)taken;
        g_pit_on[1 + PIT_BOX * PIT_OBJ_PITS + p] = (unsigned char)taken;
    }
}

void track_occupy_pit(int team) {
    int one = team;
    track_occupy_pits(team >= 0 ? &one : 0, team >= 0 ? 1 : 0);
}

void track_open_pit(int team) {
    if (team < 0 || team >= PIT_OBJ_PITS) return;
    g_pit_on[1 + PIT_DOOR * PIT_OBJ_PITS + team] = 0;
    g_pit_on[1 + PIT_TENT * PIT_OBJ_PITS + team] = 1;
    g_pit_on[1 + PIT_BOX * PIT_OBJ_PITS + team] = 1;
}

int track_pitbox_any(void) {
    int p;
    for (p = 0; p < PIT_OBJ_PITS; p++) {
        if (g_box_inst[p] && g_box_mat[p]) return 1;
    }
    return 0;
}

int track_pitbox_ready(int pit) {
    return pit >= 0 && pit < PIT_OBJ_PITS && g_box_inst[pit] && g_box_mat[pit];
}

int track_set_pitbox(int pit, unsigned tex) {
    int i, n = 0;
    if (!tex || !track_pitbox_ready(pit)) return 0;
    for (i = 0; i < g_batch_count; i++) {
        if (g_batches[i].pitbox == pit + 1) {
            g_batches[i].tex = tex;
            n++;
        }
    }
    return n;
}

void track_test_actor_livery(const char *material, const char *slot) {
    char name[32];
    g_test_lv_slot = -1;
    g_test_lv_mat[0] = 0;
    if (!material || !material[0] || !slot || !slot[0]) return;
    snprintf(name, sizeof(name), "wc%s", slot);
    g_test_lv_slot = spin_generic_slot(slot) >= 0 ? spin_generic_slot(slot) : spin_generic_slot(name);
    str_copy(g_test_lv_mat, sizeof(g_test_lv_mat), material);
}

unsigned track_actor_liveries(void) {
    unsigned mask = 0;
    int i;
    for (i = 0; i < g_batch_count; i++) {
        if (g_batches[i].livery) mask |= 1u << (g_batches[i].livery - 1);
    }
    return mask;
}

int track_set_actor_livery(int slot, unsigned tex) {
    int i, n = 0;
    if (!tex || slot < 0) return 0;
    for (i = 0; i < g_batch_count; i++) {
        if (g_batches[i].livery == slot + 1) {
            g_batches[i].tex = tex;
            n++;
        }
    }
    return n;
}

int track_line_count(void) {
    return g_wp_count;
}

int track_pitlanes(void) {
    return g_pitlanes;
}

float track_lap_length(void) {
    return g_lap_len;
}

int track_line(int index, TrackPoint *out) {
    const Wp *w;
    if (!out || !g_wp || index < 0 || index >= g_wp_count) return 0;
    w = &g_wp[index];
    out->x = w->x;
    out->y = w->y;
    out->z = w->z;
    out->along = w->along;
    out->next = w->next;
    out->prev = w->prev;
    out->link = w->link;
    out->pit_to = w->pit_to;
    out->branch = w->branch;
    out->px = w->px;
    out->py = w->py;
    out->pz = w->pz;
    out->dry = w->dry;
    out->wet = w->wet;
    out->in_lat = w->inlat;
    out->out_lat = w->outlat;
    out->width_l = w->width_l;
    out->width_r = w->width_r;
    out->far_l = w->far_l;
    out->far_r = w->far_r;
    out->cut_l = w->width_l + w->cut_l;
    out->cut_r = w->width_r + w->cut_r;
    out->coll_l = w->coll_l;
    out->coll_r = w->coll_r;
    out->nx = w->nx;
    out->ny = w->ny;
    out->nz = w->nz;
    out->path0 = w->path0;
    out->groove_lat = w->glat;
    out->galpha = w->galpha;
    out->locked = w->locked;
    out->wpse = w->wpse;
    return 1;
}

int track_line_at(int index, float lat, TrackPoint *out) {
    Wp w;
    if (!track_line(index, out)) return 0;
    if (lat == out->dry) return 1;
    /* The line point E moved to lat (spec_meteo 6.2): a locked inside or outside stays where the file put it, an
       unlocked one is rebuilt from the new E (resolve_line). */
    w = g_wp[index];
    w.dry = lat;
    resolve_line(&w);
    out->x = w.cx + w.px * lat;
    out->y = w.cy + w.py * lat;
    out->z = w.cz + w.pz * lat;
    out->dry = lat;
    out->in_lat = w.inlat;
    out->out_lat = w.outlat;
    return 1;
}

/* Port, for the scans over every waypoint: the x, z and branch track_line (use_lat 0) or track_line_at (lat) gives,
   the same arithmetic, without the rest of the point. */
int track_line_xz(int index, int use_lat, float lat, float *x, float *z, int *branch) {
    const Wp *w;
    if (!g_wp || index < 0 || index >= g_wp_count) return 0;
    w = &g_wp[index];
    *branch = w->branch;
    if (!use_lat || lat == w->dry) {
        *x = w->x;
        *z = w->z;
    } else {
        *x = w->cx + w->px * lat;
        *z = w->cz + w->pz * lat;
    }
    return 1;
}

/* ---------- The game's nearest waypoint (sub_41AEE0 and sub_4322E0; spec_aides 7.8) ---------- */

/* How far p lies out of waypoint w's box (sub_4322E0), measured from its wp_pos: the lateral overshoot past its road
   widths (road) or its collision widths, then the overshoot along the segment to the next and to the previous waypoint
   past 0.51 of that segment, the largest of the three, or the two combined as a distance when the lateral one and the
   larger of the two along the segments are both positive; then its height off the waypoint's plane (wp_normal) less
   3 m when that is larger. Negative: inside. 50 when a neighbour lies on the waypoint (or there is none). */
static float wp_box_out(int i, const float p[3], int road) {
    const Wp *w = &g_wp[i];
    float r[3], lat, side, e, along = 0, vert;
    int k;
    r[0] = p[0] - w->cx;
    r[1] = p[1] - w->cy;
    r[2] = p[2] - w->cz;
    lat = r[0] * w->px + r[1] * w->py + r[2] * w->pz;
    if (lat >= 0) side = lat - (road ? w->width_r : w->coll_r);
    else side = -(lat + (road ? w->width_l : w->coll_l));
    e = side;
    for (k = 0; k < 2; k++) {
        int j = k ? w->prev : w->next;
        const Wp *q;
        float s[3], l, a;
        if (j < 0 || j >= g_wp_count) return 50.0f;
        q = &g_wp[j];
        s[0] = q->cx - w->cx;
        s[1] = q->cy - w->cy;
        s[2] = q->cz - w->cz;
        l = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
        if (l == 0.0f) return 50.0f;
        a = (s[0] * r[0] + s[1] * r[1] + s[2] * r[2]) / l - 0.51f * l;
        if (a > e) e = a;
        if (k == 0 || a > along) along = a;
    }
    if (along > 0 && side > 0) e = sqrtf(side * side + along * along);
    vert = fabsf(r[0] * w->nx + r[1] * w->ny + r[2] * w->nz) - 3.0f;
    return vert > e ? vert : e;
}

/* Whether the full search takes a waypoint: the lap and the first pit lane, the second only when the AIW has more than
   one (pitlanes); never the stalls' and the grid's stubs. */
static int wp_searched(const Wp *w) {
    return w->branch < 2 || (g_pitlanes > 1 && w->branch == 2);
}

static float wp_d3(const Wp *w, const float p[3]) {
    float dx = p[0] - w->cx, dy = (p[1] - w->cy) * 4.0f, dz = p[2] - w->cz;
    return dx * dx + dz * dz + dy * dy;
}

int track_nearest_wp(const float p[3], int hint, int road) {
    int n = g_wp_count, best = -1, boxbest = -1, k;
    float dbest = 3.4028235e38f, ebest = 1.0e9f, lim = 3.4028235e38f;
    if (!g_wp || n <= 0) return -1;
    if (hint >= 0 && hint < n) {
        /* From last time's waypoint: on by the next ones while the horizontal distance falls, then back from its previous
           one likewise; the result kept when its box holds the point. */
        float dh, dx, dz;
        int cur;
        best = hint;
        dx = p[0] - g_wp[hint].cx;
        dz = p[2] - g_wp[hint].cz;
        dh = dx * dx + dz * dz;
        for (cur = g_wp[hint].next; cur >= 0 && cur < n;) {
            int nx = g_wp[cur].next;
            float d;
            if (nx < 0 || nx == cur) break;
            dx = p[0] - g_wp[cur].cx;
            dz = p[2] - g_wp[cur].cz;
            d = dx * dx + dz * dz;
            if (d >= dh) break;
            best = cur;
            dh = d;
            cur = nx;
        }
        for (cur = g_wp[hint].prev; cur >= 0 && cur < n;) {
            int pv = g_wp[cur].prev, nearer;
            float d;
            if (pv < 0 || pv == cur) break;
            dx = p[0] - g_wp[cur].cx;
            dz = p[2] - g_wp[cur].cz;
            d = dx * dx + dz * dz;
            nearer = d < dh;
            dh = d;
            if (!nearer) break;
            best = cur;
            cur = pv;
        }
        ebest = wp_box_out(best, p, road);
        if (ebest < 0) return best;
        dbest = wp_d3(&g_wp[best], p);
        lim = (ebest + 30.0f) * (ebest + 30.0f);
        boxbest = best;
    }
    /* Every waypoint the search takes, by a distance in which the height counts four times: the nearest, and, while no
       box holds the point, the one whose box is overshot least among those within that overshoot + 30 m. */
    for (k = 0; k < n; k++) {
        const Wp *w = &g_wp[k];
        int ok = wp_searched(w);
        float d = wp_d3(w, p);
        if (d < dbest) {
            if (!ok) continue;
            dbest = d;
            best = k;
        }
        if (ebest > 0 && d < lim) {
            float e = wp_box_out(k, p, road);
            if (ebest >= e && ok) {
                boxbest = k;
                ebest = e;
                lim = (e + 30.0f) * (e + 30.0f);
            }
        }
    }
    if (best < 0) return boxbest;
    return wp_box_out(best, p, road) >= 0 ? boxbest : best;
}

void track_ai(TrackAi *out) {
    if (!out) return;
    *out = g_ai;
}

int track_pit_valid(int team) {
    return team >= 0 && team < g_pit_count && g_pit_valid[team];
}

int track_garage(int team, int spot, float pos[3], float *yaw) {
    if (team < 0 || team >= g_pit_count || spot < 0 || spot >= GARAGE_SPOTS || !g_garage_valid[team][spot]) {
        return 0;
    }
    memcpy(pos, g_garage[team][spot], 3 * sizeof(float));
    *yaw = g_garage[team][spot][3];
    return 1;
}

int track_reverse_pits(void) {
    return g_reverse_pits;
}

int track_pit_count(void) {
    return g_pit_count;
}

int track_teleport(int index, float pos[3], float *yaw) {
    return slot_of(g_teleport, g_teleport_count, index, pos, yaw);
}

int track_aux(int index, float pos[3], float *yaw) {
    return slot_of(g_aux, g_aux_count, index, pos, yaw);
}

float track_lens_fov(float fov_y) {
    return fov_y > 1.0f ? fov_y : g_scene.fov_y;
}

void track_set_lens(float fov_y, float near_plane) {
    g_lens_fov = fov_y;
    g_lens_near = near_plane;
}

float track_main_view_far(void) {
    return g_main_view_far;
}

static float render_distance_scale(void) {
    float range_scale = 16.0f;
    const char *scale_env = getenv("RF_RENDER_DISTANCE_SCALE");
    if (scale_env && scale_env[0]) {
        float v = strtof(scale_env, NULL);
        if (v >= 0.5f && v <= 16.0f) range_scale = v;
    }
    return range_scale;
}

void track_set_view_range(float far_plane, float lod_mult) {
    /* Keep far plane and per-object LOD ranges together: scaling only far would
       reveal an empty horizon while scenery still popped in too early.
       RF_RENDER_DISTANCE_SCALE=1 restores original per-camera values; clamp GPU cost. */
    float in_far = far_plane, in_lod = lod_mult;
    float range_scale = render_distance_scale();
    if (range_scale > 1.0f) {
        /* Equalize every camera mode.  A per-camera ClipPlanes/Lod short limit
           must not leave cockpit/nose/TV/swingman/trackside rendering shorter. */
        float target_far = 8000.0f;
        const char *far_env = getenv("RF_RENDER_DISTANCE_FAR");
        if (far_env && far_env[0]) {
            float v = strtof(far_env, NULL);
            if (v >= 100.0f && v <= 100000.0f) target_far = v;
        }
        far_plane = target_far;
        lod_mult = range_scale;
    } else {
        if (far_plane > 0.0f) far_plane *= range_scale;
        if (lod_mult > 0.0f) lod_mult *= range_scale;
    }
    g_lens_far = far_plane > 0 ? far_plane : 0;
    g_lod_mul = lod_mult > 0.01f ? 1.0f / (lod_mult * lod_mult) : 1.0f;
    {
        static unsigned range_logged;
        if (range_logged < 16) {
            char line[320];
            range_logged++;
            snprintf(line, sizeof(line),
                     "render range: in_far=%.1f in_lod=%.3f scale=%.3f far=%.1f lod=%.3f detail=%.3f lod_mul=%.5f mode=%s",
                     in_far, in_lod, range_scale, g_lens_far, lod_mult, g_detail_f, g_lod_mul,
                     range_scale > 1.0f ? "scaled-common" : "original");
            plat_log_echo(line);
        }
    }
}

void track_set_mirror_lens(float fov_x, float fov_y, float near_plane, float far_plane) {
    /* The horizontal field follows the target's aspect from the vertical one (spec_perf 1.5): Rearview Width only
       shapes the mirror at load, so fov_x is not used. */
    (void)fov_x;
    g_lens_fov_x = 0;
    g_lens_fov = fov_y;
    g_lens_near = near_plane > 0 ? near_plane : g_rear_near;
    g_lens_far = far_plane > 800.0f ? far_plane : 800.0f;
#if !MIRROR_LOD_MATCH
    g_lod_mul = 4.0f; /* rear view LOD scale 0.5 */
#endif
    /* MIRROR_LOD_MATCH: keep main view's g_lod_mul so mirror LOD selection matches main. */
    g_mirror_next = 1;
}

void track_set_camera_up(const float *up) {
    if (!up) {
        g_cam_up_on = 0;
        return;
    }
    g_cam_up[0] = up[0];
    g_cam_up[1] = up[1];
    g_cam_up[2] = up[2];
    g_cam_up_on = 1;
}

int track_race_laps(void) {
    return g_race_laps;
}

float track_race_minutes(void) {
    return g_race_minutes;
}

/* GL state last set by draw_batch within one track_draw; -1 forces the first call through. */
typedef struct DrawState {
    int mat;          /* material whose states are set, -1 */
    int prog;         /* 1 a program draws, 0 the fixed pipeline, -1 unknown */
    int textured, test, cull, src, dst;
    unsigned tex;
    unsigned mv;      /* model-view serial the bound program holds */
    unsigned vbo;     /* vertex buffer whose arrays are set for material arr_mat, 0 */
    int arr_mat;
    unsigned ibo;     /* index buffer bound, ~0 unknown */
    int last_prog;    /* program index of the last material (counters) */
    unsigned okey;    /* the omni lights its material was bound with (lit_key), ~0 unknown */
} DrawState;

/* The omni lights of the batch being bound (batch_prepare, material_states): the scene has one on, and the list. */
static int g_bind_omni;
static const OmniList *g_bind_list;

/* Model-view of the batches being drawn: the view, or the view times a Dyn's matrix (programs). g_ffp_view: the view
   for the basic program (the cars drawn inside the scene start from it). */
static float g_view_mv[16], g_dyn_mv[16], g_ffp_view[16];

const float *track_view_mv(void) {
    return g_ffp_view;
}
static const float *g_cur_mv = g_view_mv;
static unsigned g_mv_serial = 1;

static void state_reset(DrawState *st) {
    st->mat = st->prog = -1;
    st->textured = st->test = st->cull = st->src = st->dst = -1;
    st->tex = 0;
    st->mv = 0;
    st->vbo = 0;
    st->arr_mat = -1;
    st->ibo = ~0u;
    st->last_prog = -2;
    st->okey = ~0u;
}

static void set_cull(DrawState *st, int on) {
    if (on == st->cull) return;
    gfx_cull(on);
    st->cull = on;
}

/* A material's blend factor (D3DBLEND 1..10; anything else ONE). */
static int blend_factor(int d3d) {
    return d3d >= GFX_ZERO && d3d <= GFX_INV_DST_COLOR ? d3d : GFX_ONE;
}

/* The material's states (spec_shaders 6.1): culling unless double-sided (0x800), blending with its source and
   destination, the alpha test of a chroma stage (">=" its reference), its program or the fixed pipeline. */
static void material_states(const Batch *b, DrawState *st) {
    const TMat *t = &g_mats[b->mat];
    unsigned tex[RS_COUNT];
    int k, bound;
    memcpy(tex, t->tex, sizeof(tex));
    if (b->tex) tex[RS_T0] = b->tex;
    for (k = 0; k < 2; k++) {
        if (g_mat_frame[k] && g_mat_frame[k][b->mat]) tex[RS_T0 + k] = g_mat_frame[k][b->mat];
    }
    /* A video: the picture it shows now (taking it moves it, as in the game). */
    if (t->video) tex[RS_T0] = movie_texture(t->video);
    if (t->mirror) tex[RS_T0] = cockpit_mirror_shown(tex[RS_T0]);
    set_cull(st, t->r.cull);
    if (t->r.blend && (t->r.src != st->src || t->r.dst != st->dst)) {
        gfx_blend_func(blend_factor(t->r.src), blend_factor(t->r.dst));
        st->src = t->r.src;
        st->dst = t->r.dst;
    }
    glview_count(GLC_MAT, 1);
    if (t->r.prog != st->last_prog) {
        glview_count(GLC_PROG, 1);
        st->last_prog = t->r.prog;
    }
    if (tex[RS_T0] != st->tex) glview_count(GLC_TEX, 1);
    /* The vertex arrays follow the material's layout and program. */
    st->arr_mat = -1;
    /* ~Wet Track Look: a road of the track's TDF (GfxMatParams.road), for this bind only */
    shader_road_draw(g_mat_wet && g_mat_wet[b->mat].road);
    bound = !(g_gpu_test & 32) && shader_bind_lit(&t->r, tex, 0, 0, g_bind_omni, g_bind_list);
    shader_road_draw(0);
    if (bound) {
        if (shader_omni_used(&t->r, g_bind_omni, g_bind_list ? g_bind_list->n : 0)) {
            g_omni_draws++;
            g_omni_lights += g_bind_list ? (unsigned)g_bind_list->n : 0u;
        }
        st->prog = 1;
        st->mv = 0;
        st->tex = tex[RS_T0];
        if (st->test != 0) {
            gfx_basic_alpha_test(0, 0.0f);
            st->test = 0;
        }
    } else {
        int textured = tex[RS_T0] != 0;
        st->prog = 0;
        gfx_basic_color(1, 1, 1, 1);
        if (textured != st->textured) {
            gfx_basic_texture(textured);
            st->textured = textured;
        }
        if (textured) {
            /* With its stage's level bias (spec_materiaux_textures 5). */
            gfx_basic_bind(tex[RS_T0]);
            gfx_basic_bias(shader_map_bias(&t->r, RS_T0));
            st->tex = tex[RS_T0];
        }
        if (t->r.test) {
            gfx_basic_alpha_test(GFX_GEQUAL, t->r.ref);
            st->test = 1;
        } else if (st->test != 0) {
            gfx_basic_alpha_test(0, 0.0f);
            st->test = 0;
        }
    }
    /* A batch with its own base map (a signal lamp) sets its states again for the next one. */
    st->mat = b->tex ? -1 : b->mat;
}

/* States, model-view and vertex arrays of a batch's material, its vertex buffer bound (a chunk's or its own). */
/* The omni lights a batch is drawn with now (spec_eclairage 3): with a light on in the scene and a program with them
   for its material, its set's list (or its Dyn's); the key tells two lists apart within a view (0: none). */
static unsigned lit_key(const Batch *b, const OmniList **list) {
    *list = 0;
    g_bind_omni = omni_live() > 0;
    if (!g_bind_omni || g_mats[b->mat].r.prog_omni < 0) return 0;
    if (b->dyn && g_dyn_list && g_dyn[b->dyn - 1].omni) {
        *list = &g_dyn_list[b->dyn - 1];
        return 0x40000000u + (unsigned)b->dyn;
    }
    if (b->oset) {
        *list = oset_lights(b->oset - 1);
        return (unsigned)b->oset;
    }
    return 0x7FFFFFFFu;
}

static void batch_prepare(const Batch *b, DrawState *st) {
    const TMat *t = &g_mats[b->mat];
    unsigned vbo = b->chunk >= 0 ? g_chunk_vbo[b->chunk] : b->vbo;
    const OmniList *ol;
    unsigned okey = lit_key(b, &ol);
    g_bind_list = ol;
    /* the renderer's diagnostic label (gfx.h gfx_mark; its maps' files name the lot) */
    gfx_mark(b->cloud || b->sky_dome ? "the track's sky" : "the track's scene", -1);
    if (st->mat != b->mat || b->tex || st->okey != okey) {
        material_states(b, st);
        st->okey = okey;
    }
    if (st->prog == 1 && st->mv != g_mv_serial) {
        shader_modelview(g_cur_mv);
        st->mv = g_mv_serial;
        glview_count(GLC_MV, 1);
    }
    if (st->vbo == vbo && st->arr_mat == b->mat) return;
    gfx_bind_vertices(vbo);
    if (st->prog == 1) {
        shader_arrays(&t->r, 0);
    } else {
        int stride = rvert_stride(&t->r);
        gfx_basic_pointers(stride, 0, 3, 12, 28 + 8 * t->base_uv);
        glview_fetch_streams(3);
    }
    st->vbo = vbo;
    st->arr_mat = b->mat;
}

/* Port tool: the vertices a draw's indices may reach (from its lowest lot to the end of its highest), and the vertex
   bytes from vertex 0 to that end (glview_count_fetch). */
static void count_span(const Batch *first, const Batch *last) {
    int end = last->vlo + last->vcount, span = end - first->vlo;
    g_span_sum += (uint64_t)span;
    if ((unsigned)span > g_span_max) g_span_max = (unsigned)span;
    glview_count_fetch((size_t)end * (size_t)rvert_stride(&g_mats[first->mat].r));
    {
        int d;
        for (d = glview_compat_value("dup", 1) - 1; d > 0; d--) glview_count_fetch_again();
    }
}

/* Test word "drawmax=N" (vita3k.txt): no draw of more than N indices (split). */
static int g_drawmax = -1;
static int g_dup = -1;

static void gl_draw(int count, int first) {
    if (g_drawmax < 0) g_drawmax = glview_compat_value("drawmax", 0) / 3 * 3;
    while (g_drawmax > 0 && count > g_drawmax) {
        gfx_draw_indexed(first, g_drawmax);
        first += g_drawmax;
        count -= g_drawmax;
    }
    gfx_draw_indexed(first, count);
    /* Test word "dup=N" (vita3k.txt): every draw of the track N times over (same picture, N times the vertex bytes
       Vita3K copies). */
    if (g_dup < 0) g_dup = glview_compat_value("dup", 1);
    {
        int d;
        for (d = g_dup - 1; d > 0; d--) gfx_draw_indexed(first, count);
    }
}

static void draw_elements(DrawState *st, unsigned ibo, int count, int first) {
    if (st->ibo != ibo) {
        gfx_bind_indices(ibo);
        st->ibo = ibo;
    }
    gl_draw(count, first);
    if ((unsigned)count > g_draw_imax) g_draw_imax = (unsigned)count;
    glview_count_draw(count / 3, st->prog != 1);
    glview_count(GLC_LOT_DRAWS, 1);
}

/* Emulator tests (occl.h's reference picture): the lots drawn are also handed to it, with what was decided for each
   piece. g_ref_live: inside a scene being recorded, past the sky; g_ref_chunk: where vitaGL keeps each chunk's
   vertices. */
static int g_ref_live;
static const void **g_ref_chunk;
static uint8_t g_ref_drop[1024];
/* Occlusion (port, occl.h): track_draw opens the view the cars' parts are tested in (spin.c). The track's own batches
   keep the game's tests and the pieces' test of the view (lot_ranges), nothing more. Tried and taken out, measured at
   Nuerburg from the grid: a batch or a piece left out for want of a pixel centre saves few triangles (21 000 of
   540 000) and cuts the stretches of batches that were one draw into several; this frame's list of merged draws is
   full there, so each stretch past it is a draw of its own (90 more), and in Vita3K each of those copies its chunk's
   vertices again into the emulator's ring (76 MiB a frame became 130, past its 128). */

static void ref_chunks(void) {
    int c;
    if (g_ref_chunk || !g_chunk_count) return;
    g_ref_chunk = xmalloc((size_t)g_chunk_count * sizeof(void *));
    for (c = 0; c < g_chunk_count; c++) g_ref_chunk[c] = g_chunk_vbo[c] ? gfx_buf_peek(GFX_VERTICES, g_chunk_vbo[c]) : 0;
    gfx_bind_vertices(0);
}

static void ref_lot(const Batch *b, const void *verts, const uint16_t *idx, const uint8_t *drop, int drop_all) {
    OcclDraw d;
    int cls = order_class(b);
    if (cls == ORD_SKY || cls == ORD_SKY_BLEND) return;
    memset(&d, 0, sizeof(d));
    d.verts = verts;
    d.stride = rvert_stride(&g_mats[b->mat].r);
    d.idx = idx;
    d.count = b->icount;
    d.mv = g_cur_mv;
    d.kind = OCCL_TRACK;
    d.mode = cls == ORD_OPAQUE ? OCCL_OPAQUE : cls == ORD_TESTED ? OCCL_TESTED : OCCL_BLENDED;
    d.cull = g_mats[b->mat].r.cull;
    d.drop = drop;
    d.drop_all = drop_all;
    occl_ref_draw(&d);
}

static void ref_chunk_lot(const Batch *b, const uint8_t *drop, int drop_all) {
    ref_lot(b, g_ref_chunk ? g_ref_chunk[b->chunk] : 0, g_lot_idx + b->cpu, drop, drop_all);
}

/* The sun's cascades kept from one frame to the next (track_sun_shadows): what a draw_range takes (g_lot_pick: 0 every
   lot, 1 the fixed ones, 2 the moving ones: a lot whose animated map plays, stepping at each of its draws), and while
   g_sig points to a signature, what it draws is added to it (the lots, their stretches, a lamp's own map, a fixed
   animated map's image), not drawn when g_sig_dry. g_fp_on: the moving casters drawn are noted as they are (fp_add). */
static int g_lot_pick, g_sig_dry, g_fp_on;
static uint64_t *g_sig;

static int lot_moving(const Batch *b) {
    /* an animated map that steps (a lamp held or stopped shows the same image: fixed while it stays so) */
    const TexAnim *a;
    if (!b->anim) return 0;
    a = &g_banim[b->anim - 1].a;
    return a->clock >= 0 && !a->stop && !a->hold && !a->off && texanim_moves(a->type);
}

static int lot_picked(const Batch *b) {
    return !g_lot_pick || (g_lot_pick == 1) == !lot_moving(b);
}

static void sig_add(uint64_t v) {
    *g_sig = (*g_sig ^ v) * 0x100000001B3ull;
}

static void fp_add(const float c[3], float radius);

static void draw_batch(const Batch *b, DrawState *st) {
    /* A hidden cloud, dome or CLOUDY (spec_ciel 3.2 to 4.4). */
    if (b->cloud && sky_hidden(b)) return;
    /* Buffers refused for want of GPU memory (gfx_buf_data): nothing to draw. */
    if (b->chunk >= 0 ? !g_chunk_vbo[b->chunk] : !b->vbo) return;
    if (g_sig) {
        /* the lot, its map in place of the material's, a fixed animated map's image and state */
        const TexAnim *a = b->anim ? &g_banim[b->anim - 1].a : 0;
        sig_add(((uint64_t)(b - g_batches) << 32) ^ (uint64_t)b->tex);
        if (a) sig_add((uint64_t)texanim_file(a) | (uint64_t)a->off << 8 | (uint64_t)a->stop << 9 | (uint64_t)a->hold << 10);
        if (g_sig_dry) return;
    }
    /* An animated map steps at each draw of its mesh in a view (spec_circuits 11). */
    if (b->anim && !banim_drawn(&g_batches[b - g_batches])) return;
    if (g_ref_live) {
        if (b->chunk >= 0) {
            ref_chunk_lot(b, 0, 0);
        } else {
            const void *v = gfx_buf_peek(GFX_VERTICES, b->vbo);
            ref_lot(b, v, gfx_buf_peek(GFX_INDICES, b->ibo), 0, 0);
            st->vbo = 0;
            st->ibo = ~0u;
        }
    }
    batch_prepare(b, st);
    if (b->chunk >= 0) draw_elements(st, g_chunk_ibo[b->chunk], b->icount, b->first);
    else draw_elements(st, b->ibo, b->icount, 0);
    count_span(b, b);
    prof_count(PROFC_TRACK_DRAWS, 1);
    glview_count(GLC_LOTS, 1);
    glview_count(GLC_TRACK_TRIS, b->icount / 3);
}

/* Room for n indices in this frame's list of merged draws (three lists in turn: the GPU reads the two others); -1
   when it is full. */
static int run_reserve(int n) {
    unsigned frame = glview_frame_number();
    if (frame != g_run_frame) {
        g_run_frame = frame;
        g_run_slot = (int)(frame % RUN_RING);
        g_run_used = 0;
    }
    if (!g_run_mem[g_run_slot] || g_run_used + n > RUN_CAP) {
        g_run_full++;
        return -1;
    }
    g_run_used += n;
    if ((unsigned)g_run_used > g_run_peak) g_run_peak = (unsigned)g_run_used;
    return g_run_used - n;
}

/* The visible stretches list[0..n) of one material and one chunk (lots batches), in draw order, those side by side
   already joined (range_add): the indices of each, one after the other, are one draw; more than one stretch is copied
   into this frame's list. */
static void draw_lots(const Range *list, int n, int lots, DrawState *st) {
    const Batch *b0 = &g_batches[list[0].lot];
    int k, total = 0, at;
    if (g_sig) {
        sig_add((uint64_t)b0->chunk << 40 ^ (uint64_t)list[0].lot);
        for (k = 0; k < n; k++) sig_add((uint64_t)list[k].first << 32 | (uint32_t)list[k].count);
        if (g_sig_dry) return;
    }
    for (k = 0; k < n; k++) total += list[k].count;
    batch_prepare(b0, st);
    prof_count(PROFC_TRACK_DRAWS, lots);
    glview_count(GLC_LOTS, lots);
    glview_count(GLC_TRACK_TRIS, total / 3);
    if (n == 1) {
        draw_elements(st, g_chunk_ibo[b0->chunk], total, list[0].first);
        count_span(b0, &g_batches[list[0].lot_last]);
        return;
    }
    /* Test word "norun" (vita3k.txt): the lists of this frame are not used, every stretch is drawn from the chunk. */
    at = (glview_compat_flags() & GLVIEW_TEST_NORUN) ? -1 : run_reserve(total);
    if (at < 0) {
        /* No room left this frame: one draw for each stretch. */
        for (k = 0; k < n; k++) {
            draw_elements(st, g_chunk_ibo[b0->chunk], list[k].count, list[k].first);
            count_span(&g_batches[list[k].lot], &g_batches[list[k].lot_last]);
        }
        return;
    }
    count_span(b0, &g_batches[list[n - 1].lot_last]);
    {
        uint16_t *dst = g_run_mem[g_run_slot] + at;
        for (k = 0; k < n; k++) {
            memcpy(dst, g_lot_idx + list[k].cpu, (size_t)list[k].count * sizeof(uint16_t));
            dst += list[k].count;
        }
    }
    if (st->ibo != g_run_ibo) {
        gfx_bind_indices(g_run_ibo);
        st->ibo = g_run_ibo;
    }
    gfx_buf_block(GFX_INDICES, 0, g_run_mem[g_run_slot]);
    gl_draw(total, at);
    if ((unsigned)total > g_draw_imax) g_draw_imax = (unsigned)total;
    glview_count_draw(total / 3, st->prog != 1);
    glview_count(GLC_LOT_DRAWS, 1);
}

struct Frustum;
static int visible_sides(const Batch *b, const struct Frustum *fr, const float eye[3], unsigned *across);
static int piece_out(const Piece *p, const struct Frustum *fr, unsigned across);

/* One more stretch of batch `lot` after list[0..n): joined to the last one when it follows it in the chunk. */
static int range_add(Range *list, int n, int lot, int first, int cpu, int count) {
    if (n && list[n - 1].first + list[n - 1].count == first) {
        list[n - 1].count += count;
        list[n - 1].lot_last = lot;
        return n;
    }
    list[n].first = first;
    list[n].cpu = cpu;
    list[n].count = count;
    list[n].lot = list[n].lot_last = lot;
    return n + 1;
}

/* A visible batch's stretches: all of it, or its pieces that are not wholly outside a side of the view it reaches
   across (across: those sides, 0 when it lies inside them all). */
static int lot_ranges(Range *list, int n, int lot, const struct Frustum *fr, unsigned across) {
    static int off = -1;
    const Batch *b = &g_batches[lot];
    int p;
    if (off < 0) off = glview_compat_word("nopieces");
    if (!across || !b->piece_n || off || b->piece_n > (int)sizeof(g_ref_drop)) {
        if (g_ref_live) ref_chunk_lot(b, 0, 0);
        return range_add(list, n, lot, b->first, b->cpu, b->icount);
    }
    for (p = 0; p < b->piece_n; p++) {
        int i0 = p * PIECE_IDX, count = i0 + PIECE_IDX < b->icount ? PIECE_IDX : b->icount - i0;
        g_ref_drop[p] = 0;
        if (piece_out(&g_piece[b->piece + p], fr, across)) {
            glview_count(GLC_PIECE_TRIS, count / 3);
            g_ref_drop[p] = OCCL_BY_VIEW;
            continue;
        }
        n = range_add(list, n, lot, b->first + i0, b->cpu + i0, count);
    }
    if (g_ref_live) ref_chunk_lot(b, g_ref_drop, 0);
    return n;
}

/* Batches g_order[s..e): those that pass the view's tests (test 0: all, the sky), the visible batches of a material
   that share a chunk drawn together. A signal lamp's own map or a cloud's alpha stays one draw. */
/* Port measuring tool, never a game setting: "~GPU Test" (rfvita_options.ini; "gputest=N" in autotest.txt) takes one
   thing out of the picture so that the "prof pace:" line tells what it costs the GPU (PORTING "The newlib heap,
   decoding and raising the textures", performances). The values add up: 1 the 3D views at half their width and height
   (a quarter of the pixels, in a corner of the screen), 2 no rear view, 4 no blended lots of the track, 8 no sky, 16 no
   HUD, 32 the track's lots with the fixed pipeline (one texture, vertex lighting) instead of their programs, 64 no
   alpha-tested lots. 0 (the default): the game's picture. */

int track_gpu_test(void) {
    return g_gpu_test;
}

/* The sun's cascades (track_sun_shadows): a lot in a cascade's box is drawn whole (its pieces untested: fewer stretches,
   the draws' list of the frame kept for the views). */
static int g_whole_lots;

static void draw_range(int s, int e, const struct Frustum *fr, const float eye[3], DrawState *st, int test) {
    int i = s;
    while (i < e) {
        const Batch *b = &g_batches[g_order[i]];
        int j, n = 0, lots = 1;
        unsigned across = 0;
        if (!lot_picked(b) || (test && !visible_sides(b, fr, eye, &across)) || (b->chunk >= 0 && !g_chunk_vbo[b->chunk]) ||
            (b->glow && !omni_on(b->glow - 1))) {
            i++;
            continue;
        }
        if (g_fp_on && g_lot_pick == 2) fp_add(b->c, sqrtf(b->e[0] * b->e[0] + b->e[1] * b->e[1] + b->e[2] * b->e[2]));
        if (b->chunk < 0 || b->tex || b->cloud) {
            int t, times = scg_times(b);
            for (t = 0; t < times; t++) draw_batch(b, st);
            i++;
            continue;
        }
        n = lot_ranges(g_vis, 0, g_order[i], fr, test && !g_whole_lots ? across : 0u);
        for (j = i + 1; j < e; j++) {
            const Batch *c = &g_batches[g_order[j]];
            if (c->chunk != b->chunk || c->mat != b->mat || c->tex || c->cloud) break;
            /* Lots of other omni lights are another draw while the scene has a light on (spec_eclairage 3). */
            if (c->oset != b->oset && omni_live() > 0 && g_mats[b->mat].r.prog_omni >= 0) break;
            across = 0;
            if (!lot_picked(c) || (c->glow && !omni_on(c->glow - 1))) continue;
            if (test && !visible_sides(c, fr, eye, &across)) continue;
            if (g_fp_on && g_lot_pick == 2) fp_add(c->c, sqrtf(c->e[0] * c->e[0] + c->e[1] * c->e[1] + c->e[2] * c->e[2]));
            n = lot_ranges(g_vis, n, g_order[j], fr, test && !g_whole_lots ? across : 0u);
            lots++;
        }
        if (n) draw_lots(g_vis, n, lots, st);
        if (g_scg_twice) {
            /* A group this view draws more than once (the current group linked to itself, spec_scene_reflets 6): its lots
               of the run again, as many times. */
            int t, saved = g_ref_live;
            g_ref_live = 0;
            for (t = 2; t <= g_scg_twice; t++) {
                int k, n2 = 0, lots2 = 0;
                for (k = i; k < j; k++) {
                    const Batch *c = &g_batches[g_order[k]];
                    unsigned ac = 0;
                    if (scg_times(c) < t || !lot_picked(c) || (c->glow && !omni_on(c->glow - 1)) || (test && !visible_sides(c, fr, eye, &ac))) continue;
                    n2 = lot_ranges(g_vis, n2, g_order[k], fr, test ? ac : 0u);
                    lots2++;
                }
                if (n2) draw_lots(g_vis, n2, lots2, st);
            }
            g_ref_live = saved;
        }
        i = j;
    }
}

static void state_end(DrawState *st) {
    if (st->test > 0) gfx_basic_alpha_test(0, 0.0f);
    if (st->cull > 0) gfx_cull(0);
    gfx_bind_vertices(0);
    gfx_bind_indices(0);
    shader_unbind();
    state_reset(st);
}

/* GL column-major m = a x b. */
static void mat4_mul(const float *a, const float *b, float *m) {
    int r, c;
    for (c = 0; c < 4; c++) {
        for (r = 0; r < 4; r++) {
            m[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
        }
    }
}

/* Side and far planes of the view volume, as n.p + d >= 0 inside. */
typedef struct Frustum {
    float n[5][3];
    float d[5];
} Frustum;

static Frustum g_live_fr;
static const struct Frustum *live_frustum(void) {
    return &g_live_fr;
}

static void frustum_build(Frustum *fr, const float eye[3], const float f[3], const float r[3], const float u[3], float fov_y, float aspect,
                          float far_plane) {
    /* Slightly wider than the projection so nothing at the screen edge is lost. */
    float ty = tanf(fov_y * 0.5f * 3.14159265f / 180.0f) * 1.05f;
    float tx = ty * aspect;
    int i, k;
    for (k = 0; k < 3; k++) {
        fr->n[0][k] = f[k] * tx - r[k];
        fr->n[1][k] = f[k] * tx + r[k];
        fr->n[2][k] = f[k] * ty - u[k];
        fr->n[3][k] = f[k] * ty + u[k];
        fr->n[4][k] = -f[k];
    }
    for (i = 0; i < 5; i++) {
        fr->d[i] = -(fr->n[i][0] * eye[0] + fr->n[i][1] * eye[1] + fr->n[i][2] * eye[2]);
    }
    fr->d[4] += far_plane;
}

/* A piece's box wholly outside one of those sides of the view (bit i: side i), with visible's own test. */
static int piece_out(const Piece *p, const Frustum *fr, unsigned across) {
    int i;
    for (i = 0; i < 5; i++) {
        const float *n;
        if (!(across & (1u << i))) continue;
        n = fr->n[i];
        if (n[0] * p->c[0] + n[1] * p->c[1] + n[2] * p->c[2] + fr->d[i] + fabsf(n[0]) * p->e[0] + fabsf(n[1]) * p->e[1] +
                fabsf(n[2]) * p->e[2] < 0.0f)
            return 1;
    }
    return 0;
}

/* The view's tests on a batch (the game's, spec_perf 3.2); across: the sides of the view its box reaches across. */
static int visible_sides(const Batch *b, const Frustum *fr, const float eye[3], unsigned *across) {
    int i;
    *across = 0;
    if (b->pit && !g_pit_on[b->pit]) {
        return 0;
    }
    if (lot_off(b)) {
        return 0;
    }
    /* A mapper's view takes the reflector meshes whose sphere meets its own, whatever their LOD (sub_5ED490 puts them
       in the buckets itself, sub_5EA6B0). */
    if (g_refl_draw && !rmap_lot_in(b, 0)) {
        return 0;
    }
    if (b->lod && !g_refl_draw) {
        /* Drawn when LODIn m < d <= LODOut m (spec_perf 3.2). */
        float dx = b->lod_c[0] - eye[0], dy = b->lod_c[1] - eye[1], dz = b->lod_c[2] - eye[2];
        float d2 = (dx * dx + dy * dy + dz * dz) * track_lod_bias();
        if (d2 <= b->lod_in2 || d2 > b->lod_out2) {
            return 0;
        }
    }
    for (i = 0; i < 5; i++) {
        const float *n = fr->n[i];
        float s = n[0] * b->c[0] + n[1] * b->c[1] + n[2] * b->c[2] + fr->d[i];
        float reach = fabsf(n[0]) * b->e[0] + fabsf(n[1]) * b->e[1] + fabsf(n[2]) * b->e[2];
        if (s + reach < 0.0f) {
            return 0;
        }
        if (s - reach < 0.0f) *across |= 1u << i;
    }
    return 1;
}

static int sphere_in(const Frustum *fr, const float c[3], float radius) {
    int i;
    for (i = 0; i < 5; i++) {
        const float *n = fr->n[i];
        float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (len > 1e-8f && n[0] * c[0] + n[1] * c[1] + n[2] * c[2] + fr->d[i] < -radius * len) return 0;
    }
    return 1;
}

/* The view being drawn as the game's camera keeps it (spec_scene_reflets 3): pitch, yaw, roll of its turn. */
static float g_view_ypr[3];
/* The eye of the view being drawn (the headlights' pass tests the track's lots as the view does). */
static float g_live_eye[3];

/* A Dyn's model matrix (GL column-major), 0 when it is not drawn: a free object at its pose (gone once taken away),
   turned on by its ROTATE law while its pose stays; a ROTATE instance at its Euler angles; a Billboard or Stamp turned
   to the view (spec_scene_reflets 3, 4). The vertices were laid with the instance's turn (base): it is undone first. */
static int dyn_matrix(const Dyn *d, float m[16], float c[3]) {
    float n[9];
    int i, j, k;
    memset(m, 0, 16 * sizeof(float));
    m[15] = 1.0f;
    if (d->actor) {
        /* An actor at the pose the race gave it (its vertices are its GMT's, the instance's pose on top). */
        if (!d->shown) return 0;
        for (k = 0; k < 3; k++) {
            m[k] = d->arot[k];
            m[4 + k] = d->arot[3 + k];
            m[8 + k] = d->arot[6 + k];
            m[12 + k] = d->apos[k];
            c[k] = d->apos[k];
        }
        return 1;
    }
    if (d->obj >= 0) {
        float pos[3], rot[9];
        if (!objects_pose_drawn(d->obj, pos, rot)) return 0;
        if (d->rot) {
            float a[3];
            rows_ypr(rot, a);
            a[d->axis] += d->acc;
            ypr_rows(a, n);
        } else {
            memcpy(n, rot, sizeof(n));
        }
        for (k = 0; k < 3; k++) {
            m[k] = n[k];
            m[4 + k] = n[3 + k];
            m[8 + k] = n[6 + k];
            m[12 + k] = pos[k];
            c[k] = pos[k];
        }
        return 1;
    }
    if (d->kind == DYN_BILLBOARD) {
        float a[3] = {0.0f, 3.1415927f - g_view_ypr[1], 0.0f};
        ypr_rows(a, n);
    } else if (d->kind == DYN_STAMP) {
        float a[3] = {g_view_ypr[0], 3.1415927f - g_view_ypr[1], -g_view_ypr[2]};
        ypr_rows(a, n);
    } else {
        ypr_rows(d->ang, n);
    }
    /* Row vectors: v' = (v - p) base^T n + p; column-major m holds A = base^T n by rows. */
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            m[i * 4 + j] = d->base[i] * n[j] + d->base[3 + i] * n[3 + j] + d->base[6 + i] * n[6 + j];
        }
    }
    for (k = 0; k < 3; k++) {
        m[12 + k] = d->pivot[k] - (m[k] * d->pivot[0] + m[4 + k] * d->pivot[1] + m[8 + k] * d->pivot[2]);
        c[k] = d->pivot[k];
    }
    return 1;
}

/* A Dyn outside its meshes' LODIn / LODOut from the view's eye (its box centre carried by its matrix). */
static int dyn_lod_out(const Dyn *d, const float m[16], const float eye[3]) {
    float c[3], d2 = 0.0f;
    int k;
    if (!d->lod) return 0;
    for (k = 0; k < 3; k++) {
        c[k] = m[k] * d->lod_c[0] + m[4 + k] * d->lod_c[1] + m[8 + k] * d->lod_c[2] + m[12 + k] - eye[k];
        d2 += c[k] * c[k];
    }
    d2 *= track_lod_bias();
    return d2 <= d->lod_in2 || d2 > d->lod_out2;
}

/* The ROTATE laws of one picture (spec_scene_reflets 4, sub_497010): while the sweep's real-time clock is under the
   sweep's time, the axis's Euler angle takes speed x the picture's game time; then nothing until the pause is over,
   when the clock starts again (the next sweep goes on the same way). A free object's angle starts again from its pose
   whenever its physics moves it. */
static void dyn_laws(double dt) {
    uint64_t now = prof_now();
    int i;
    if (!(dt > 0.0)) dt = 0.0;
    for (i = 0; i < g_dyn_count; i++) {
        Dyn *d = &g_dyn[i];
        double t;
        if (!d->rot || !d->count) continue;
        if (d->obj >= 0) {
            float pos[3], rot[9], cur[12];
            if (objects_pose_drawn(d->obj, pos, rot)) {
                memcpy(cur, rot, sizeof(rot));
                memcpy(cur + 9, pos, sizeof(pos));
                if (memcmp(cur, d->obj_last, sizeof(cur)) != 0) {
                    memcpy(d->obj_last, cur, sizeof(cur));
                    d->acc = 0.0f;
                }
            }
        }
        t = (double)(now - d->t0) * 1.0e-6;
        if ((double)d->dur > t) {
            float step = (float)((double)d->speed * dt);
            if (d->obj >= 0) d->acc = fmodf(d->acc + step, 6.283185482f);
            else d->ang[d->axis] = fmodf(d->ang[d->axis] + step, 6.283185482f);
        } else if ((double)d->dur + (double)d->pause <= t) {
            d->t0 = now;
        }
    }
}

/* The Dyn batches of one pass (opaque and tested, or blended), each with its matrix. VisGroups as any instance. */
/* A Dyn's matrix for its pose rep: a grid model's poses (spec_mods_seuls 8), else dyn_matrix. */
static int dyn_matrix_at(const Dyn *d, int rep, float m[16], float c[3]) {
    int k;
    if (!d->poses) return dyn_matrix(d, m, c);
    memset(m, 0, 16 * sizeof(float));
    m[15] = 1.0f;
    for (k = 0; k < 3; k++) {
        m[k] = d->poses[rep][k];
        m[4 + k] = d->poses[rep][3 + k];
        m[8 + k] = d->poses[rep][6 + k];
        m[12 + k] = d->poses[rep][9 + k];
        c[k] = d->poses[rep][9 + k];
    }
    return 1;
}

/* The port's animated pit crew (crew.h): a man in the view being drawn, and within the game's crew's LOD distance
   (STARTBOX.GMT's LODOut, as its instance would be; spec_stands 8.2). */
static const Frustum *g_crew_fr;
static int crew_visible(const float c[3], float r) {
    int v = !g_crew_fr || sphere_in(g_crew_fr, c, r);
    if (v && g_fp_on) fp_add(c, r);
    return v;
}

int track_crew_near(const float c[3], const float eye[3], float margin) {
    const Dyn *d;
    float d2 = 0.0f, r;
    int k;
    if (!g_actor[0]) return 1;
    d = &g_dyn[g_actor[0] - 1];
    if (!d->lod) return 1;
    for (k = 0; k < 3; k++) d2 += (c[k] - eye[k]) * (c[k] - eye[k]);
    r = sqrtf(d->lod_out2) + margin;
    return d2 * track_lod_bias() <= r * r;
}

static int crew_lod_ok(const float c[3]) {
    const Dyn *d;
    float d2 = 0.0f;
    int k;
    if (!g_actor[0]) return 1;
    d = &g_dyn[g_actor[0] - 1];
    if (!d->lod) return 1;
    for (k = 0; k < 3; k++) d2 += (c[k] - g_live_eye[k]) * (c[k] - g_live_eye[k]);
    return d2 * track_lod_bias() <= d->lod_out2;
}

static void draw_dyn(int cls, const Frustum *fr, DrawState *st) {
    int i, k, rep;
    for (i = 0; i < g_dyn_count; i++)
    for (rep = 0; rep < (g_dyn[i].poses ? g_dyn[i].pose_n : 1); rep++) {
        const Dyn *d = &g_dyn[i];
        float m[16], c[3];
        int pushed = 0;
        uint64_t t_actor = d->actor ? prof_now() : 0;
        if (!d->count || (d->vis & ~g_run_mask) || !dyn_matrix_at(d, rep, m, c)) continue;
        /* A mapper's view tests each reflector mesh's sphere against its own, whatever the LOD (sub_5ED490). */
        if (!g_refl_draw && (!sphere_in(fr, c, d->radius) || dyn_lod_out(d, m, g_live_eye))) continue;
        if (d->omni && g_dyn_list && omni_live() > 0) {
            /* Its list in this view, from its sphere where it is now (spec_eclairage 2.4). */
            omni_list_for(c, d->radius, &g_dyn_list[i]);
            g_omni_made++;
        }
        for (k = 0; k < d->count; k++) {
            const Batch *b = &g_batches[g_dyn_batch[d->first + k]];
            int bc = order_class(b);
            if ((cls == ORD_OPAQUE ? bc != ORD_OPAQUE && bc != ORD_TESTED : bc != cls) || lot_off(b)) continue;
            if (g_refl_draw && !rmap_lot_in(b, m)) continue;
            if (b->glow && !omni_on(b->glow - 1)) continue;
            if (g_fp_on) {
                /* drawn into a kept sun cascade: its batch's box where the matrix puts it (a ROTATE's sphere is about its
                   pivot: a balloon's circle) */
                float bc[3];
                int q;
                for (q = 0; q < 3; q++) bc[q] = m[q] * b->c[0] + m[4 + q] * b->c[1] + m[8 + q] * b->c[2] + m[12 + q];
                fp_add(bc, sqrtf(b->e[0] * b->e[0] + b->e[1] * b->e[1] + b->e[2] * b->e[2]));
            }
            if (!pushed) {
                /* The basic program's model-view (as the GL stack had it), and the programs' (track.c's product). */
                float ffp[16];
                gfx_mat_mul(ffp, g_ffp_view, m);
                gfx_basic_modelview(ffp);
                mat4_mul(g_view_mv, m, g_dyn_mv);
                g_cur_mv = g_dyn_mv;
                g_mv_serial++;
                pushed = 1;
            }
            draw_batch(b, st);
            if (d->actor) {
                g_actor_draws++;
                g_actor_tris += (unsigned)(b->icount / 3);
            }
        }
        if (d->actor && pushed) {
            g_actor_shown++;
            g_actor_us += prof_now() - t_actor;
        }
        if (pushed) {
            gfx_basic_modelview(g_ffp_view);
            g_cur_mv = g_view_mv;
            g_mv_serial++;
        }
    }
}

int track_in_scene(void) {
    return g_live_on;
}

unsigned track_run_mask(void) {
    return g_live_on ? g_run_mask : ~0u;
}


int track_points_out_of_view(const float (*pts)[3], int n) {
    int i, k;
    if (!g_live_on) return 0;
    for (i = 0; i < 5; i++) {
        const float *pn = g_live_fr.n[i];
        for (k = 0; k < n; k++) {
            if (pn[0] * pts[k][0] + pn[1] * pts[k][1] + pn[2] * pts[k][2] + g_live_fr.d[i] >= 0.0f) break;
        }
        if (k == n) return 1;
    }
    return 0;
}

/* The base map a lot shows now (material_states): a signal lamp's own, the animated frame, else the material's. */
static unsigned lot_base_map(const Batch *b) {
    unsigned t = g_mats[b->mat].tex[RS_T0];
    if (b->tex) return b->tex;
    if (g_mat_frame[0] && g_mat_frame[0][b->mat]) t = g_mat_frame[0][b->mat];
    if (g_mats[b->mat].video) t = movie_texture(g_mats[b->mat].video);
    if (g_mats[b->mat].mirror) t = cockpit_mirror_shown(t);
    return t;
}

/* A receiving lot with the projection's program (spec_phares 6.4, 6.5): its material's culling and, blended, the
   projection mixed by alpha; base map, buffers and model-view. 0 when its layout has no program. */
static int project_lot_bind(const Batch *b, const LightsBeam *lb, unsigned *bound_vbo, int *bound_mat) {
    const TMat *t = &g_mats[b->mat];
    unsigned vbo = b->chunk >= 0 ? g_chunk_vbo[b->chunk] : b->vbo;
    GfxProjParams pp = lb->pp;
    pp.ref = t->r.test ? t->r.ref : 0.0f;
    pp.alpha = t->r.amb[3];
    if (!shader_proj_bind(&t->r, lot_base_map(b), t->tex[RS_SPEC], 1, lb->tex, &pp)) return 0;
    gfx_cull(t->r.cull);
    lights_receiver_blend(lb, t->r.blend);
    shader_modelview(g_cur_mv);
    if (*bound_vbo != vbo || *bound_mat != b->mat) {
        gfx_bind_vertices(vbo);
        shader_arrays(&t->r, 0);
        *bound_vbo = vbo;
        *bound_mat = b->mat;
    }
    return 1;
}

/* A beam's lists of receivers (spec_phares 6.4), kept from one of its refreshes to the next: the fixed scene's meshes and
   the moveable objects whose sphere reached its volume then. One per car (the beam's id + 2: -2 the safety car). */
typedef struct BeamLists {
    uint8_t *mesh, *dyn;
    int mesh_n, dyn_n;
    unsigned epoch;
} BeamLists;
static BeamLists g_beam_lists[GAME_SLOTS + 3];

static void beam_lists_free(void) {
    int i;
    for (i = 0; i < (int)(sizeof(g_beam_lists) / sizeof(g_beam_lists[0])); i++) {
        free(g_beam_lists[i].mesh);
        free(g_beam_lists[i].dyn);
    }
    memset(g_beam_lists, 0, sizeof(g_beam_lists));
}

/* The lists made again: every mesh, every moveable object against the beam's volume as it is now. */
static void beam_lists_make(BeamLists *bl, const LightsBeam *lb) {
    int i;
    if (bl->mesh_n != g_recv_mesh_n || !bl->mesh) {
        free(bl->mesh);
        bl->mesh = xmalloc((size_t)(g_recv_mesh_n + 8) / 8);
        bl->mesh_n = g_recv_mesh_n;
    }
    if (bl->dyn_n != g_dyn_count || !bl->dyn) {
        free(bl->dyn);
        bl->dyn = xmalloc((size_t)(g_dyn_count + 8) / 8);
        bl->dyn_n = g_dyn_count;
    }
    memset(bl->mesh, 0, (size_t)(g_recv_mesh_n + 8) / 8);
    memset(bl->dyn, 0, (size_t)(g_dyn_count + 8) / 8);
    for (i = 0; i < g_recv_mesh_n; i++) {
        if (!lights_sphere_out(lb, g_recv_mesh[i].c, g_recv_mesh[i].r)) bl->mesh[i >> 3] |= (uint8_t)(1u << (i & 7));
    }
    for (i = 0; i < g_dyn_count && lb->dyn; i++) {
        const Dyn *d = &g_dyn[i];
        float m[16], c[3];
        if (d->count && dyn_matrix(d, m, c) && !lights_sphere_out(lb, c, d->radius)) bl->dyn[i >> 3] |= (uint8_t)(1u << (i & 7));
    }
    bl->epoch = lb->epoch;
}

/* The port's choice PORT_BEAM_PIECES (the console): the receivers of a beam are the pieces of the fixed scene's lots that
   its volume and the view reach in this picture, and the moveable objects inside it now; no list is kept from one
   picture to the next (the game's lists of meshes, made again every 0.1033 s: track_project). The triangles drawn are
   those of the game's lists inside the volume; the console's GPU pays for each triangle sent. */
static void project_pieces(const LightsBeam *lb, unsigned *draws, unsigned *tris) {
    unsigned nd = 0, nt = 0, vbo = 0;
    int cls, i, mat = -1;
    g_cur_mv = g_view_mv;
    g_mv_serial++;
    for (cls = ORD_OPAQUE; cls < ORD_COUNT; cls++) {
        for (i = g_order_start[cls]; i < g_order_start[cls + 1]; i++) {
            const Batch *b = &g_batches[g_order[i]];
            unsigned across = 0, ibo;
            int p, run_first = -1, run_count = 0;
            if (b->cloud || (b->chunk >= 0 ? !g_chunk_vbo[b->chunk] : !b->vbo)) continue;
            if (!visible_sides(b, &g_live_fr, g_live_eye, &across) || lights_box_out(lb, b->c, b->e)) continue;
            if (!project_lot_bind(b, lb, &vbo, &mat)) continue;
            ibo = b->chunk >= 0 ? g_chunk_ibo[b->chunk] : b->ibo;
            gfx_bind_indices(ibo);
            if (!b->piece_n) {
                gfx_draw_indexed(b->chunk >= 0 ? b->first : 0, b->icount);
                nd++;
                nt += (unsigned)b->icount / 3;
                continue;
            }
            for (p = 0; p <= b->piece_n; p++) {
                int i0 = p * PIECE_IDX, count = i0 + PIECE_IDX < b->icount ? PIECE_IDX : b->icount - i0;
                int in = p < b->piece_n && !lights_box_out(lb, g_piece[b->piece + p].c, g_piece[b->piece + p].e) &&
                         !piece_out(&g_piece[b->piece + p], &g_live_fr, across);
                if (in && run_first >= 0 && run_first + run_count == i0) {
                    run_count += count;
                    continue;
                }
                if (run_first >= 0) {
                    gfx_draw_indexed((b->chunk >= 0 ? b->first : 0) + run_first, run_count);
                    nd++;
                    nt += (unsigned)run_count / 3;
                    run_first = -1;
                }
                if (in) {
                    run_first = i0;
                    run_count = count;
                }
            }
        }
    }
    if (lb->dyn) {
        for (i = 0; i < g_dyn_count; i++) {
            const Dyn *d = &g_dyn[i];
            float m[16], c[3];
            int k, pushed = 0;
            if (!d->count || (d->vis & ~g_run_mask) || !dyn_matrix(d, m, c) || !sphere_in(&g_live_fr, c, d->radius) ||
                lights_sphere_out(lb, c, d->radius))
                continue;
            for (k = 0; k < d->count; k++) {
                const Batch *b = &g_batches[g_dyn_batch[d->first + k]];
                if (order_class(b) <= ORD_SKY_BLEND || lot_off(b) || !b->vbo) continue;
                if (!pushed) {
                    mat4_mul(g_view_mv, m, g_dyn_mv);
                    g_cur_mv = g_dyn_mv;
                    g_mv_serial++;
                    pushed = 1;
                }
                if (!project_lot_bind(b, lb, &vbo, &mat)) continue;
                gfx_bind_indices(b->ibo);
                gfx_draw_indexed(0, b->icount);
                nd++;
                nt += (unsigned)b->icount / 3;
            }
            if (pushed) {
                g_cur_mv = g_view_mv;
                g_mv_serial++;
            }
        }
    }
    gfx_bind_vertices(0);
    gfx_bind_indices(0);
    *draws = nd;
    *tris = nt;
}

/* ---- shadows (spec_ombres; shadows.c) ---- */

int track_shadow_env(TrackShadowEnv *e) {
    if (!g_loaded) return 0;
    memset(e, 0, sizeof(*e));
    memcpy(e->light_dir, g_scene.light_dir, sizeof(e->light_dir));
    memcpy(e->ambient, g_scene.ambient, sizeof(e->ambient));
    memcpy(e->light_color, g_scene.light_color, sizeof(e->light_color));
    tod_load();
    e->tod_ok = g_tod.ok;
    e->day = (g_day_mask & 1024u) == 0;
    e->min_sine = g_tod.shadow_min;
    return 1;
}

void track_shadow_fog(float fog[4], float color[3]) {
    fog[0] = g_fog_in * g_fog_scale;
    fog[1] = g_fog_out * g_fog_scale;
    fog[2] = g_fog_density / g_fog_scale;
    fog[3] = g_fog ? (float)g_fog : 0.0f;
    memcpy(color, g_fog_color, 3 * sizeof(float));
}

int track_shadow_caster_pose(int tc, float centre[3]) {
    const TrackCaster *k;
    float m[16], c[3];
    int i;
    if (tc < 0 || tc >= g_tcast_n) return 0;
    k = &g_tcast[tc];
    if (k->vis & ~(g_session_mask & g_day_mask)) return 0;
    if (k->dyn < 0) {
        memcpy(centre, k->c, 3 * sizeof(float));
        return 1;
    }
    if (!dyn_matrix(&g_dyn[k->dyn], m, c)) return 0;
    for (i = 0; i < 3; i++) centre[i] = m[i] * k->c[0] + m[4 + i] * k->c[1] + m[8 + i] * k->c[2] + m[12 + i];
    return 1;
}

void track_shadow_caster_draw(int tc, const float light_view[16]) {
    const TrackCaster *k;
    float mv[16];
    int i;
    if (tc < 0 || tc >= g_tcast_n) return;
    k = &g_tcast[tc];
    memcpy(mv, light_view, sizeof(mv));
    if (k->dyn >= 0) {
        float m[16], c[3];
        if (!dyn_matrix(&g_dyn[k->dyn], m, c)) return;
        mat4_mul(light_view, m, mv);
    }
    gfx_basic_modelview(mv);
    gfx_basic_arrays_off(GFX_ARR_NRM | GFX_ARR_COL);
    gfx_basic_arrays_on(GFX_ARR_POS);
    if (k->texture) {
        /* TEXTURE: the alpha of the base map, added (ONE, ONE). */
        gfx_basic_arrays_on(GFX_ARR_UV);
        gfx_basic_texture(1);
        gfx_blend(1);
        gfx_blend_func(GFX_ONE, GFX_ONE);
    } else {
        gfx_basic_arrays_off(GFX_ARR_UV);
        gfx_basic_texture(0);
        gfx_blend(0);
    }
    for (i = 0; i < k->count; i++) {
        const CastDraw *d = &g_cdraw[k->first + i];
        if (k->texture) {
            unsigned t = d->mat >= 0 ? g_mats[d->mat].tex[RS_T0] : 0;
            if (d->mat >= 0 && g_mat_frame[0] && g_mat_frame[0][d->mat]) t = g_mat_frame[0][d->mat];
            if (!t || (t & 0xFF000000u) == TEX_HOLD) continue;
            gfx_basic_bind(t);
        }
        gfx_bind_vertices(d->vbo);
        gfx_basic_pointers(20, 0, 3, -1, k->texture ? 12 : -1);
        gfx_bind_indices(d->ibo);
        gfx_draw_indexed(0, d->icount);
    }
    if (k->texture) {
        gfx_basic_texture(0);
        gfx_blend(0);
    }
}

/* A receiving lot's draws: all of it, or its pieces inside the view and the shadow's volume. */
static void shadow_lot(const Batch *b, const ShadowProj *p, unsigned across, unsigned *nd, unsigned *nt) {
    int q, run_first = -1, run_count = 0;
    if (!b->piece_n) {
        gfx_draw_indexed(b->chunk >= 0 ? b->first : 0, b->icount);
        (*nd)++;
        *nt += (unsigned)b->icount / 3;
        return;
    }
    for (q = 0; q <= b->piece_n; q++) {
        int i0 = q * PIECE_IDX, count = i0 + PIECE_IDX < b->icount ? PIECE_IDX : b->icount - i0;
        int in = q < b->piece_n && !shadows_box_out(p, g_piece[b->piece + q].c, g_piece[b->piece + q].e) &&
                 !piece_out(&g_piece[b->piece + q], &g_live_fr, across);
        if (in && run_first >= 0 && run_first + run_count == i0) {
            run_count += count;
            continue;
        }
        if (run_first >= 0) {
            gfx_draw_indexed((b->chunk >= 0 ? b->first : 0) + run_first, run_count);
            (*nd)++;
            *nt += (unsigned)run_count / 3;
            run_first = -1;
        }
        if (in) {
            run_first = i0;
            run_count = count;
        }
    }
}

/* The receivers of a shadow (spec_ombres 6.2): the fixed scene's lots made of ShadowReceiver meshes that the view draws
   and the shadow's volume reaches (never the sky's, nor those of bucket 4: the game leaves the materials flagged
   0x40000 out), of each the pieces inside both, with the shadow's program and the fixed receivers' tests; then, for a
   shadow that falls on the moveable receivers, the receiving lots of the moveable instances (where they stand, at a
   free object's pose, turning), whole and without those tests. */
void track_shadow_receive(const ShadowProj *p) {
    GfxShadowParams sp = p->sp;
    unsigned nd = 0, nt = 0, vbo = 0;
    int cls, i, k, mat = -1, pass;
    if (!g_loaded || !g_live_on) return;
    g_cur_mv = g_view_mv;
    g_mv_serial++;
    for (pass = 1; pass <= (p->mobile ? 2 : 1); pass++) {
        int bound = 0;
        sp.dir[3] = pass == 1 && !(shadows_debug() & 1) ? 1.0f : 0.0f;
        for (cls = ORD_OPAQUE; cls < ORD_COUNT; cls++) {
            if (cls == ORD_B4) continue;
            for (i = g_order_start[cls]; i < g_order_start[cls + 1]; i++) {
                const Batch *b = &g_batches[g_order[i]];
                unsigned across = 0, v;
                if (b->recv != pass || b->cloud || (b->chunk >= 0 ? !g_chunk_vbo[b->chunk] : !b->vbo)) continue;
                if (!visible_sides(b, &g_live_fr, g_live_eye, &across) || shadows_box_out(p, b->c, b->e)) continue;
                if (!bound) {
                    if (!shader_shadow_bind(p->blot, p->blur, p->map, p->blot_tex, &sp)) return;
                    shader_modelview(g_cur_mv);
                    bound = 1;
                }
                v = b->chunk >= 0 ? g_chunk_vbo[b->chunk] : b->vbo;
                if (vbo != v || mat != b->mat) {
                    gfx_bind_vertices(v);
                    shader_arrays(&g_mats[b->mat].r, 0);
                    vbo = v;
                    mat = b->mat;
                }
                gfx_bind_indices(b->chunk >= 0 ? g_chunk_ibo[b->chunk] : b->ibo);
                shadow_lot(b, p, across, &nd, &nt);
            }
        }
    }
    if (p->mobile) {
        int bound = 0;
        sp.dir[3] = 0.0f;
        for (i = 0; i < g_dyn_count; i++) {
            const Dyn *d = &g_dyn[i];
            float m[16], c[3];
            int pushed = 0;
            if (!d->count || (d->vis & ~g_run_mask) || !dyn_matrix(d, m, c) || !sphere_in(&g_live_fr, c, d->radius) ||
                shadows_sphere_out(p, c, d->radius))
                continue;
            for (k = 0; k < d->count; k++) {
                const Batch *b = &g_batches[g_dyn_batch[d->first + k]];
                int bc = order_class(b);
                if (!b->recv || bc <= ORD_SKY_BLEND || bc == ORD_B4 || lot_off(b) || !b->vbo) continue;
                if (!bound) {
                    if (!shader_shadow_bind(p->blot, p->blur, p->map, p->blot_tex, &sp)) return;
                    bound = 1;
                }
                if (!pushed) {
                    mat4_mul(g_view_mv, m, g_dyn_mv);
                    g_cur_mv = g_dyn_mv;
                    g_mv_serial++;
                    shader_modelview(g_cur_mv);
                    pushed = 1;
                }
                gfx_bind_vertices(b->vbo);
                shader_arrays(&g_mats[b->mat].r, 0);
                vbo = b->vbo;
                mat = b->mat;
                gfx_bind_indices(b->ibo);
                gfx_draw_indexed(0, b->icount);
                nd++;
                nt += (unsigned)b->icount / 3;
            }
            if (pushed) {
                g_cur_mv = g_view_mv;
                g_mv_serial++;
            }
        }
    }
    shadows_count(1, nd, nt);
}

void track_project(const LightsBeam *lb, unsigned *draws, unsigned *tris) {
    unsigned nd = 0, nt = 0, vbo = 0;
    int cls, i, mat = -1;
    BeamLists *bl;
    *draws = *tris = 0;
    if (!g_loaded || !g_live_on || lb->car + 2 < 0 || lb->car + 2 >= (int)(sizeof(g_beam_lists) / sizeof(g_beam_lists[0]))) return;
    if (port_on(PORT_BEAM_PIECES)) {
        project_pieces(lb, draws, tris);
        return;
    }
    bl = &g_beam_lists[lb->car + 2];
    /* The game makes a projector's list again when 0.1033 s have passed since it last did (lights.c holds the clock:
       lb->refresh); between two, the list stays while the texture follows the car. */
    if (lb->refresh || !bl->mesh || bl->mesh_n != g_recv_mesh_n || bl->dyn_n != g_dyn_count || bl->epoch != lb->epoch) beam_lists_make(bl, lb);
    g_cur_mv = g_view_mv;
    g_mv_serial++;
    /* The fixed scene's lots, every bucket but the sky's, that the view draws: of each, the stretches of the meshes in
       the beam's list, whole (the GPU clips what the view does not show, as in the game, which draws the whole list). */
    for (cls = ORD_OPAQUE; cls < ORD_COUNT; cls++) {
        for (i = g_order_start[cls]; i < g_order_start[cls + 1]; i++) {
            const Batch *b = &g_batches[g_order[i]];
            unsigned across = 0, ibo = 0;
            int k, base, run_first = -1, run_count = 0, bound = 0; /* bound: 1 the lot's program and buffers, -1 none */
            /* Only the lots this view draws (a group's or a reflection mapper's own copies are not the view's). */
            if (b->cloud || !b->brecv_n || lot_off(b) || (b->chunk >= 0 ? !g_chunk_vbo[b->chunk] : !b->vbo)) continue;
            if (!visible_sides(b, &g_live_fr, g_live_eye, &across)) continue;
            base = b->chunk >= 0 ? b->first : 0;
            for (k = 0; k <= b->brecv_n; k++) {
                const RecvRange *rr = k < b->brecv_n ? &g_recv_range[b->brecv + k] : 0;
                int lo = 0, n = 0;
                if (rr && !(bl->mesh[rr->mesh >> 3] & (1u << (rr->mesh & 7)))) continue;
                {
                    if (rr) {
                        lo = rr->first;
                        n = rr->count;
                        if (run_first >= 0 && run_first + run_count == lo) {
                            run_count += n;
                            continue;
                        }
                    }
                    if (run_first >= 0) {
                        if (!bound) {
                            bound = project_lot_bind(b, lb, &vbo, &mat) ? 1 : -1;
                            if (bound > 0) {
                                ibo = b->chunk >= 0 ? g_chunk_ibo[b->chunk] : b->ibo;
                                gfx_bind_indices(ibo);
                            }
                        }
                        if (bound > 0) {
                            gfx_draw_indexed(base + run_first, run_count);
                            nd++;
                            nt += (unsigned)run_count / 3;
                        }
                        run_first = -1;
                    }
                    if (rr) {
                        run_first = lo;
                        run_count = n;
                    }
                }
            }
        }
    }
    /* The moveable objects (free props, turning instances) are the scene's moveable instances: lit with Headlights On
       Cars and Dyn=True only; those of the beam's list. */
    if (lb->dyn) {
        for (i = 0; i < g_dyn_count; i++) {
            const Dyn *d = &g_dyn[i];
            float m[16], c[3];
            int k, pushed = 0;
            if (!(bl->dyn[i >> 3] & (1u << (i & 7)))) continue;
            if (!d->count || (d->vis & ~g_run_mask) || !dyn_matrix(d, m, c) || !sphere_in(&g_live_fr, c, d->radius) ||
                dyn_lod_out(d, m, g_live_eye))
                continue;
            for (k = 0; k < d->count; k++) {
                const Batch *b = &g_batches[g_dyn_batch[d->first + k]];
                if (order_class(b) <= ORD_SKY_BLEND || lot_off(b) || !b->vbo) continue;
                if (!pushed) {
                    mat4_mul(g_view_mv, m, g_dyn_mv);
                    g_cur_mv = g_dyn_mv;
                    g_mv_serial++;
                    pushed = 1;
                }
                if (!project_lot_bind(b, lb, &vbo, &mat)) continue;
                gfx_bind_indices(b->ibo);
                gfx_draw_indexed(0, b->icount);
                nd++;
                nt += (unsigned)b->icount / 3;
            }
            if (pushed) {
                g_cur_mv = g_view_mv;
                g_mv_serial++;
            }
        }
    }
    gfx_bind_vertices(0);
    gfx_bind_indices(0);
    *draws = nd;
    *tris = nt;
}

/* The last sun cascade's cars (track_sun_shadows): a car whose shadow falls wholly where the cascade before reads it
   (its sphere, stretched by its shadow's length at the sun's height, inside g_live_hole's sphere) is not drawn there. */
static float g_live_hole[4], g_live_hole_k;

int track_sphere_visible(const float center[3], float radius) {
    int i;
    if (!g_live_on || !center) {
        return 1;
    }
    if (g_live_hole[3] > 0.0f) {
        float dx = center[0] - g_live_hole[0], dy = center[1] - g_live_hole[1], dz = center[2] - g_live_hole[2];
        if (sqrtf(dx * dx + dy * dy + dz * dz) + radius * g_live_hole_k < g_live_hole[3]) return 0;
    }
    for (i = 0; i < 5; i++) {
        const float *n = g_live_fr.n[i];
        float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        float s = n[0] * center[0] + n[1] * center[1] + n[2] * center[2] + g_live_fr.d[i];
        if (len < 1e-8f) {
            continue;
        }
        if (s < -radius * len) {
            return 0;
        }
    }
    /* a car (or a piece of one) drawn into a kept sun cascade: where it is drawn (track_sun_shadows) */
    if (g_fp_on) fp_add(center, radius);
    return 1;
}

/* Test word "carsolo" (track_test_car_solo): the cars alone in the main view, and the pictures drawn so far. */
static int g_car_solo;
static unsigned g_car_solo_pics;

void track_test_car_solo(int on) {
    g_car_solo = on;
}

/* A view's axes from its eye, its target and its up (0: level with the horizon): f toward the target, r and u the
   picture's right and up (track_draw's, and the cars' cover map's view volumes, track_car_cover_view). */
static void view_frame(const float eye[3], const float target[3], const float *up, float f[3], float r[3], float u[3]) {
    float len;
    int have_up = up != 0;
    f[0] = target[0] - eye[0];
    f[1] = target[1] - eye[1];
    f[2] = target[2] - eye[2];
    len = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (len < 1e-6f) {
        f[0] = 0;
        f[1] = 0;
        f[2] = 1;
    } else {
        f[0] /= len;
        f[1] /= len;
        f[2] /= len;
    }
    /* Swingman leaves this unset, so the chase stays level with the horizon.
       A cockpit, nose, onboard, mirror or monitor view passes the car's up. */
    if (have_up) {
        r[0] = up[1] * f[2] - up[2] * f[1];
        r[1] = up[2] * f[0] - up[0] * f[2];
        r[2] = up[0] * f[1] - up[1] * f[0];
        len = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
        if (len < 1e-4f) have_up = 0;
        else {
            r[0] /= len;
            r[1] /= len;
            r[2] /= len;
        }
    }
    if (!have_up) {
        r[0] = f[2];
        r[1] = 0;
        r[2] = -f[0];
        len = sqrtf(r[0] * r[0] + r[2] * r[2]);
        if (len < 1e-6f) {
            r[0] = 1;
            r[1] = 0;
            r[2] = 0;
        } else {
            r[0] /= len;
            r[2] /= len;
        }
    }
    u[0] = f[1] * r[2] - f[2] * r[1];
    u[1] = f[2] * r[0] - f[0] * r[2];
    u[2] = f[0] * r[1] - f[1] * r[0];
}

void track_draw(float x, float y, float w, float h, const float eye[3], const float target[3], TrackExtra extra, void *ctx) {
    float f[3], r[3], u[3], m[16], up_use[3];
    Frustum fr, saved_fr;
    DrawState st;
    uint64_t t_track;
    int saved_on, have_up, solo;
    int mirror_flip = 0;
    have_up = g_cam_up_on;
    if (have_up) {
        up_use[0] = g_cam_up[0];
        up_use[1] = g_cam_up[1];
        up_use[2] = g_cam_up[2];
    }
    g_cam_up_on = 0;
    if (!g_loaded) {
        return;
    }
    saved_fr = g_live_fr;
    saved_on = g_live_on;
    apply_signals();
    /* A view begins: the cars' animated maps step once in it (spin.c). The wet ground's own view (~Wet Mirror View),
       drawn just before the main view, takes the main view's serial: the maps step once for the two, as without it. */
    if (g_serial_lent) g_serial_lent = 0;
    else g_view_serial++;
    if (g_wet_view) g_serial_lent = 1;
    view_frame(eye, target, have_up ? up_use : 0, f, r, u);
    memset(m, 0, sizeof(m));
    m[0] = r[0]; m[4] = r[1]; m[8] = r[2];
    m[1] = u[0]; m[5] = u[1]; m[9] = u[2];
    m[2] = -f[0]; m[6] = -f[1]; m[10] = -f[2];
    m[12] = -(r[0] * eye[0] + r[1] * eye[1] + r[2] * eye[2]);
    m[13] = -(u[0] * eye[0] + u[1] * eye[1] + u[2] * eye[2]);
    m[14] = f[0] * eye[0] + f[1] * eye[1] + f[2] * eye[2];
    m[15] = 1;
    if (MIRROR_FLIP_RIGHT && g_mirror_next) {
        m[0] = -m[0];
        m[4] = -m[4];
        m[8] = -m[8];
        m[12] = -((-r[0]) * eye[0] + (-r[1]) * eye[1] + (-r[2]) * eye[2]);
    }

    {
        GlviewScene s = g_scene;
        if (g_lens_fov > 1.0f) s.fov_y = g_lens_fov;
        if (g_lens_near > 0.0f) s.near_plane = g_lens_near;
        if (g_lens_far > 0.0f) s.far_plane = g_lens_far;
        g_in_mirror = g_mirror_next;
        g_mirror_next = 0;
        mirror_flip = (MIRROR_FLIP_RIGHT && g_in_mirror) ? 1 : 0;
        if (mirror_flip) gfx_front_flip(1);
        /* A mesh of the texture MIRROR drawn inside the rear view (PORT_MIRROR_IN_MIRROR). */
        cockpit_mirror_drawing(g_in_mirror);
        /* The main view's far plane x f; the rear view keeps its own (spec_perf 2.5, 3.3). */
        if (!g_in_mirror && !g_refl_draw) s.far_plane *= g_detail_f;
        g_run_mask = g_session_mask & g_day_mask;
        /* A mapper's view puts its reflector meshes in the buckets itself, VisGroups untested (sub_5ED490). */
        if (g_refl_draw) g_run_mask = ~0u;
        s.fov_x = g_lens_fov_x;
        g_lens_fov = g_lens_near = g_lens_far = g_lens_fov_x = 0;
        g_gpu_test = (int)settings_value("~GPU Test", 0.0f);
        {
            /* "~GPU Test Cycle" = N (rfvita_options.ini; port measuring tool, 0 by default): ~GPU Test takes in turn 0, 1, 2,
               4, 64, 32, 8 and 16, N seconds each, again and again, so that one session on the console measures them all.
               The cycle starts again after a pause of more than 2 s between two 3D pictures (a load, the menu). */
            static const int seq[8] = {0, 1, 2, 4, 64, 32, 8, 16};
            static uint64_t t0, last;
            float cyc = settings_value("~GPU Test Cycle", 0.0f);
            if (cyc > 0.0f) {
                uint64_t now = thread_now_us();
                if (!t0 || now - last > 2000000u) t0 = now;
                last = now;
                g_gpu_test = seq[(unsigned)((now - t0) / (uint64_t)(cyc * 1000000.0f)) % 8u];
            }
        }
        {
            /* Said in the log whenever it changes: a picture taken with it is not the game's. */
            static int said;
            if (g_gpu_test != said) {
                char line[260];
                said = g_gpu_test;
                snprintf(line, sizeof(line),
                         "gpu test: ~GPU Test = %d%s%s%s%s%s%s%s%s", said, said ? " ACTIVE (not the game's picture):" : " (off: the game's picture)",
                         (said & 1) ? " 3D views at half size;" : "", (said & 2) ? " no rear view;" : "", (said & 4) ? " no blended track lots;" : "",
                         (said & 8) ? " no sky;" : "", (said & 16) ? " no HUD;" : "", (said & 32) ? " track lots with the fixed pipeline;" : "",
                         (said & 64) ? " no alpha-tested track lots;" : "");
                glview_log(line);
            }
        }
        if (g_gpu_test & 1) {
            w *= 0.5f;
            h *= 0.5f;
        }
        glview_begin_scene(x, y, w, h, &s);
        frustum_build(&fr, eye, f, r, u, s.fov_y, fmaxf(w, 8.0f) / fmaxf(h, 8.0f), s.far_plane);
        g_live_fr = fr;
        g_live_on = 1;
        memcpy(g_live_eye, eye, sizeof(g_live_eye));
        /* The scene's groups this view draws (spec_scene_reflets 6): the current group follows this view's camera. */
        if (!g_refl_draw) scg_view(g_wet_view ? g_wv.eye : eye);
        /* The view's turn as the game keeps a camera's (spec_scene_reflets 3): its axis of sight (-sin y cos x, sin x,
           cos y cos x), its right and up for the roll. Billboards and Stamps face it. */
        g_view_ypr[0] = asinf(f[1] < -1.0f ? -1.0f : f[1] > 1.0f ? 1.0f : f[1]);
        g_view_ypr[1] = atan2f(-f[0], f[2]);
        g_view_ypr[2] = atan2f(-r[1], u[1]);
        /* The cars drawn in this view are kept as the beams' receivers when a beam may light them (spin.c). */
        spin_receivers_begin(lights_cars_lit() || (!g_in_mirror && shadows_cars_receive()));
        if (!g_in_mirror && !g_refl_draw && !g_wet_view) {
            float d[14] = {eye[0], eye[1], eye[2], f[0], f[1], f[2], u[0], u[1], u[2], s.fov_y, s.near_plane, s.far_plane, w, h};
            memcpy(g_dbg_view, d, sizeof(d));
        }
    }
    /* "carsolo" (a test): the main view's cars alone, over black and white in turn (a pair of pictures gives the cars'
       own colour and coverage: tools/matte_pair.py). */
    solo = g_car_solo && !g_in_mirror && !g_refl_draw && !g_wet_view;
    /* glview_begin_scene has cleared depth already. The colour: a view with Clear=True clears to its Color
       (spec_scene_reflets 8, sub_5FF900); with Clear=False the game leaves what was there (undefined from one picture to
       the next), the port fills it with the fog's colour (PORT_VIEW_NO_CLEAR). */
    if (solo) {
        float c = (g_car_solo_pics++ & 1u) ? 1.0f : 0.0f, bg[4] = {c, c, c, 1};
        gfx_clear(GFX_CLEAR_COLOR, bg);
    } else {
        int v = g_in_mirror ? 1 : 0;
        float fog[4] = {g_fog_color[0], g_fog_color[1], g_fog_color[2], 1};
        if (g_scn.clear[v] && (!g_in_mirror || g_scn.color[v][0] + g_scn.color[v][1] + g_scn.color[v][2] > 0.05f)) {
            fog[0] = g_scn.color[v][0];
            fog[1] = g_scn.color[v][1];
            fog[2] = g_scn.color[v][2];
        } else if (g_in_mirror && fog[0] + fog[1] + fog[2] < 0.05f) {
            fog[0] = 0.68f; fog[1] = 0.76f; fog[2] = 0.86f;
        }
        if (g_refl_draw) {
            /* A mapper's view: its own colour (sub_5CBE50: grey 0x808080, black for a PLANAR one). */
            float c = g_rmap[g_refl_draw - 1].type == RMAP_PLANAR ? 0.0f : 128.0f / 255.0f;
            fog[0] = fog[1] = fog[2] = c;
            gfx_clear(GFX_CLEAR_COLOR, fog);
        } else if (g_in_mirror || g_scn.clear[v] || port_on(PORT_VIEW_NO_CLEAR)) gfx_clear(GFX_CLEAR_COLOR, fog);
    }
    /* The camera the sky is put over this frame: the main view's (the rear view, drawn before it, takes the one race.c
       gave for the frame; spec_ciel 2.2). */
    if (g_refl_draw || g_wet_view) {
    } else if (!g_in_mirror || !g_sky_eye_set) memcpy(g_sky_cam, eye, sizeof(g_sky_cam));
    else memcpy(g_sky_cam, g_sky_eye, sizeof(g_sky_cam));
    if (g_in_mirror && (glview_compat_flags() & GLVIEW_TEST_NOMIRROR)) {
        /* "nomirror" (vita3k.txt, tests): the rear view stays the fog's colour. */
        if (mirror_flip) gfx_front_flip(0);
        glview_end_scene();
        g_live_fr = saved_fr;
        g_live_on = saved_on;
        return;
    }
    memcpy(g_ffp_view, m, sizeof(g_ffp_view));
    gfx_basic_light(g_scene.light_dir, m);
    {
        /* The programs' frame: camera, sun (towards it), ambient and sun colours, fog. */
        RFrame rf;
        float l = sqrtf(g_scene.light_dir[0] * g_scene.light_dir[0] + g_scene.light_dir[1] * g_scene.light_dir[1] +
                        g_scene.light_dir[2] * g_scene.light_dir[2]);
        int k;
        memcpy(g_view_mv, m, sizeof(g_view_mv));
        g_cur_mv = g_view_mv;
        g_mv_serial++;
        memcpy(rf.view, m, sizeof(rf.view));
        glview_projection(rf.proj);
        for (k = 0; k < 3; k++) {
            rf.sun_dir[k] = l > 1e-6f ? -g_scene.light_dir[k] / l : 0.0f;
            rf.ambient[k] = g_scene.ambient[k];
            rf.sun_color[k] = g_scene.light_color[k];
            rf.fog_color[k] = g_fog_color[k];
        }
        rf.fog[0] = g_fog_in * g_fog_scale;
        rf.fog[1] = g_fog_out * g_fog_scale;
        rf.fog[2] = g_fog_density / g_fog_scale;
        rf.fog[3] = g_fog && !solo ? (float)g_fog : 0.0f;
        /* The port's sun shadows and clouds' shadows (~Dynamic Shadows, ~Cloud Shadows): the main view's programs read
           them, no other view's. */
        scene_light_params(rf.sun_dir);
        if (!g_in_mirror && !g_refl_draw && !g_wet_view) sun_view_params(m);
        else gfx_sun_shadow_set(0);
        if (g_wet_view) {
            memcpy(g_wv.view, rf.view, sizeof(g_wv.view));
            memcpy(g_wv.proj, rf.proj, sizeof(g_wv.proj));
        }
        shader_frame(&rf);
#ifdef __ANDROID__
        /* allow wet reflections in mirror too (not during reflection capture pass) */
        mf_refl_view(g_wet_view ? 1 : (!g_refl_draw ? 2 : 0), rf.view, g_wv.plane);
#endif
        /* The scene's omni lights in this view's eye space; the groups' lists are taken again (spec_eclairage 2.2). */
        omni_view(m);
        g_omni_view++;
    }
    gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
    gfx_basic_color(1, 1, 1, 1);
    if (occl_ref_on() && !g_wet_view) {
        float proj[16];
        ref_chunks();
        glview_projection(proj);
        occl_ref_begin(g_in_mirror, (int)w, (int)h, proj, glview_front_ccw(), glview_scene_near_plane(), glview_scene_far_plane());
    }
    state_reset(&st);

    /* The sky's buckets (spec_ciel 2.3, 2.4): drawn first, writing no depth, with a near plane of 1 m and a far plane of
       10 000 m whatever the view's (Auto Detail Framerate, the SCN's or the rear view's), and in the scene's fog like
       everything else; SKYBOXI and its children where the main camera puts them this frame (2.2), the vertices the sky
       writes again first (3.1, 4). The view's projection comes back after them. */
    sky_frame_vertices();
    gfx_basic_lighting(0);
    gfx_depth_write(0);
    if (g_fog) gfx_basic_fog(g_fog == 2 || g_fog == 3 ? g_fog : 1, g_fog_in * g_fog_scale, g_fog_out * g_fog_scale, g_fog_density / g_fog_scale, g_fog_color);
    gfx_blend(0);
    t_track = glview_now();
    {
        float far0 = glview_scene_far_plane(), proj[16];
        glview_scene_far(10000.0f);
        glview_projection_planes(1.0f, 10000.0f, proj);
        shader_projection(proj);
        if (!(g_gpu_test & 8) && !g_refl_draw && !g_wet_view && !solo) {
            sky_dome_pass(&st, eye);
            draw_range(g_order_start[ORD_SKY], g_order_start[ORD_SKY + 1], &fr, eye, &st, 0);
            sky_draw_class(ORD_SKY, &st);
            gfx_blend(1);
            draw_range(g_order_start[ORD_SKY_BLEND], g_order_start[ORD_SKY_BLEND + 1], &fr, eye, &st, 0);
            sky_draw_class(ORD_SKY_BLEND, &st);
        }
        glview_scene_far(far0);
        glview_projection(proj);
        shader_projection(proj);
        /* The model-view goes again with the next lot (programs take the projection with it). */
        st.mat = -1;
    }
    glview_time(GLT_TRACK, glview_now() - t_track);
    /* The game's depth states (spec_materiaux_textures 7): the test "<" for every material of the scene (set once at
       its start and never changed by a material), the depth written by the buckets 2 to 4 and not by 5 to 7; the sky
       neither tests nor writes it. */
    gfx_depth_write(1);
    gfx_depth_func(GFX_LESS);
    gfx_basic_lighting(1);
    gfx_blend(0);
    /* Bucket 3: plain opaque first, alpha-tested after (discards cost the tile hardware its hidden-surface removal). */
    g_ref_live = occl_ref_on() && !g_wet_view;
    {
        /* Occlusion (port, occl.h): ~Occlusion Culling="0" turns it off, ~Occlusion Parts keeps some of its tests. On
           by default on the console; off by default in the emulator, where Vita3K itself stopped (abort in the host
           process, no error of the game) in 7 runs of 14 at Brianza_JR around the start of the race with it, in none of
           3 without (PORTING.md): "occl=7" in autotest.txt, or the key at 1, turns it on there. Both are the port's
           choices PORT_OCCLUSION_CULLING and PORT_OCCLUSION_PARTS (port.h; 0 on the PC). */
        float proj[16];
        unsigned parts = port_on(PORT_OCCLUSION_CULLING) ? (unsigned)port_value(PORT_OCCLUSION_PARTS) : 0u;
        glview_projection(proj);
        occl_view_begin(g_in_mirror, (int)fmaxf(w, 8.0f), (int)fmaxf(h, 8.0f), proj, glview_scene_near_plane(), glview_scene_far_plane(), parts);
    }
    t_track = glview_now();
    if (!solo) {
        draw_range(g_order_start[ORD_OPAQUE], g_order_start[(g_gpu_test & 64) ? ORD_TESTED : ORD_TESTED + 1], &fr, eye, &st, 1);
        /* Free objects at their pose, ROTATE instances turning. */
        draw_dyn(ORD_OPAQUE, &fr, &st);
        if (!g_refl_draw && !g_wet_view) sky_draw_class(ORD_OPAQUE, &st);
    }
    state_end(&st);
    if (!g_refl_draw && !g_wet_view && !solo && crew_active()) {
        /* The port's animated pit crew (crew.h), with the opaque objects, where the game's crew would be drawn: in the
           view's frustum and the game's crew's LOD distance. */
        CrewDrawCtx cc;
        memset(&cc, 0, sizeof(cc));
        cc.view_mv = g_view_mv;
        cc.ffp_view = g_ffp_view;
        cc.eye = eye;
        cc.visible = crew_visible;
        cc.lod_ok = crew_lod_ok;
        cc.mirror = g_in_mirror;
        g_crew_fr = &fr;
        crew_draw(&cc);
        g_crew_fr = 0;
        state_reset(&st);
    }
    glview_time(GLT_TRACK, glview_now() - t_track);
    if (extra) {
        extra(ctx);
        shader_unbind();
        gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
        gfx_basic_lighting(1);
        gfx_basic_color(1, 1, 1, 1);
    }
    /* The blended buckets in order (spec 6.4): the track's, then the free objects', then the cars' of the same
       bucket. The depth is still written in bucket 4 (0x40000: blurred spokes, pit windows) and no longer from bucket
       5 on (sub_6017A0, spec_materiaux_textures 7), always tested "<". */
    gfx_blend(1);
    gfx_depth_func(GFX_LESS);
    {
        static const int k_cls[3] = {ORD_B4, ORD_B5, ORD_B7}, k_bucket[3] = {4, 5, 7};
        int c;
        for (c = 0; c < 3; c++) {
            if (k_bucket[c] == 7 && !g_in_mirror && !g_refl_draw && !g_wet_view && !solo) {
                /* The shadows, at the start of the last bucket (spec_ombres 6.6), never in the rear view. */
                state_end(&st);
                shadows_view_pass(eye, g_view_mv, track_lod_bias());
                gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
                gfx_blend(1);
                gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
                gfx_depth_write(0);
                gfx_depth_func(GFX_LEQUAL);
            }
            if (k_bucket[c] == 4 && !g_refl_draw && !g_wet_view && !solo) {
                /* The effects' systems without AlphaChannel at the start of bucket 4 (spec_effets_restants 6). */
                state_end(&st);
                particles_draw(g_in_mirror, 0);
                gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
                gfx_blend(1);
                gfx_depth_func(GFX_LESS);
            }
            gfx_depth_write(k_bucket[c] == 4);
            t_track = glview_now();
            if (!solo) {
                if (!(g_gpu_test & 4)) draw_range(g_order_start[k_cls[c]], g_order_start[k_cls[c] + 1], &fr, eye, &st, 1);
                draw_dyn(k_cls[c], &fr, &st);
                if (!g_refl_draw && !g_wet_view) sky_draw_class(k_cls[c], &st);
            }
            state_end(&st);
            glview_time(GLT_TRACK, glview_now() - t_track);
            if (!g_refl_draw) spin_draw_blended(k_bucket[c]);
            if (k_bucket[c] == 7 && !g_refl_draw && !g_wet_view && !solo) {
                /* The blended effects' systems (AlphaChannel) at the end of bucket 7, after every object of the view, in
                   the order they were made (spec_effets_restants 6); in the rear view with Rearview Particles. */
                state_end(&st);
                particles_draw(g_in_mirror, 1);
                /* The port's rain in the air (~Rain Streaks), after every blended object of the view. */
                if (sky_rain_streaks_on()) {
                    float fog4[4] = {g_fog_in * g_fog_scale, g_fog_out * g_fog_scale, g_fog_density / g_fog_scale, g_fog ? (float)g_fog : 0.0f};
                    sky_rain_draw(eye, g_view_mv, g_scene.ambient, g_scene.light_color, fog4, g_fog_color, !g_in_mirror);
                }
                /* The drops leaving the cars (~Rain Car Drips, rainfx.h), in the main view. */
                if (!g_in_mirror && port_on(PORT_RAIN_CAR_DRIPS)) {
                    float fog4[4] = {g_fog_in * g_fog_scale, g_fog_out * g_fog_scale, g_fog_density / g_fog_scale, g_fog ? (float)g_fog : 0.0f};
                    RainDripsView dv;
                    dv.eye = eye;
                    dv.view = g_view_mv;
                    dv.fog = fog4;
                    dv.fog_color = g_fog_color;
                    rainfx_drips_draw(&dv);
                }
            }
            gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
            gfx_blend(1);
            gfx_depth_func(GFX_LESS);
        }
    }
    gfx_depth_write(0);
    if (!g_refl_draw) spin_draw_blended(-1);
    state_end(&st);
    /* The headlights' beams, after every transparent bucket (spec_phares 6.3; lights.c). */
    if (!g_refl_draw && !g_wet_view && !solo) lights_view_pass(eye, g_view_mv, g_in_mirror);
    spin_receivers_end();
    gfx_basic_alpha_test(0, 0.0f);
    gfx_cull(0);
    gfx_basic_texture(1);
    g_lod_mul = 1.0f;
    gfx_depth_write(1);
    gfx_depth_func(GFX_LEQUAL);
    gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    gfx_basic_fog(0, 0, 0, 0, 0);
    occl_view_end();
    if (g_ref_live) {
        g_ref_live = 0;
        occl_ref_end(g_in_mirror ? "mirror" : "main", glview_log);
    }
    if (mirror_flip) gfx_front_flip(0);
    glview_end_scene();
    g_live_fr = saved_fr;
    g_live_on = saved_on;
    /* The sun's shadows were this view's only. */
    gfx_sun_shadow_set(0);
}

/* The wiper tool's studio (track.h track_studio_draw). */
static void studio_tris(const float *xyz, int n, float r, float g, float b, float a) {
    static float uv[2 * 600];
    static uint16_t idx[600];
    int i;
    for (i = 0; i < n && i < 600; i++) idx[i] = (uint16_t)i;
    gfx_basic_color(r, g, b, a);
    gfx_basic_client(xyz, uv);
    gfx_draw_indexed_client(idx, n < 600 ? n : 600);
}

static void studio_floor(const TrackStudio *s) {
    float xyz[3 * 600], y = s->floor_y, e = s->grid > 1.0f ? s->grid : 1.0f;
    int n = 0, i, ring;
    shader_unbind();
    gfx_basic_modelview(g_ffp_view);
    gfx_basic_texture(0);
    gfx_basic_lighting(0);
    gfx_basic_alpha_test(0, 0.0f);
    gfx_cull(0);
    gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_UV);
    gfx_basic_arrays_off(GFX_ARR_NRM | GFX_ARR_COL);
    /* the floor (a square under the grid, writing depth) */
    {
        float q[18] = {-e, y, -e, e, y, -e, e, y, e, -e, y, -e, e, y, e, -e, y, e};
        gfx_blend(0);
        gfx_depth_write(1);
        gfx_depth_test(1);
        gfx_depth_func(GFX_LEQUAL);
        studio_tris(q, 6, 0.30f, 0.31f, 0.33f, 1.0f);
    }
    /* the grid's lines, 0.5 m apart (every metre darker), 1 cm over it */
    gfx_blend(1);
    gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    gfx_depth_write(0);
    for (ring = 0; ring < 2; ring++) {
        float hw = ring ? 0.012f : 0.006f;
        for (i = -(int)(e * 2.0f); i <= (int)(e * 2.0f); i++) {
            float c = (float)i * 0.5f, q[36];
            int k;
            if (((i & 1) == 0) != (ring == 1)) continue;
            /* along z at x = c, then along x at z = c */
            float a[2][4] = {{c - hw, -e, c + hw, e}, {-e, c - hw, e, c + hw}};
            for (k = 0; k < 2; k++) {
                float x0 = a[k][0], z0 = a[k][1], x1 = a[k][2], z1 = a[k][3], yy = y + 0.002f;
                float t[18] = {x0, yy, z0, x1, yy, z0, x1, yy, z1, x0, yy, z0, x1, yy, z1, x0, yy, z1};
                memcpy(q + k * 18, t, sizeof(t));
            }
            memcpy(xyz + (size_t)n * 3, q, sizeof(q));
            n += 12;
            if (n + 12 > 600) {
                studio_tris(xyz, n, 0.16f, 0.17f, 0.19f, ring ? 0.9f : 0.55f);
                n = 0;
            }
        }
        if (n) studio_tris(xyz, n, 0.16f, 0.17f, 0.19f, ring ? 0.9f : 0.55f);
        n = 0;
    }
    /* the car's shadow: rings of an ellipse, darker inside (a soft edge) */
    for (ring = 0; ring < 6; ring++) {
        float k = 1.18f - 0.06f * (float)ring;
        int seg;
        n = 0;
        for (seg = 0; seg < 48; seg++) {
            float a0 = 6.2831853f * (float)seg / 48.0f, a1 = 6.2831853f * (float)(seg + 1) / 48.0f, yy = y + 0.004f;
            float t[9] = {s->shadow[0], yy, s->shadow[1], s->shadow[0] + cosf(a0) * s->shadow[2] * k, yy, s->shadow[1] + sinf(a0) * s->shadow[3] * k,
                          s->shadow[0] + cosf(a1) * s->shadow[2] * k, yy, s->shadow[1] + sinf(a1) * s->shadow[3] * k};
            memcpy(xyz + (size_t)n * 3, t, sizeof(t));
            n += 3;
        }
        studio_tris(xyz, n, 0.0f, 0.0f, 0.0f, 0.12f);
    }
    gfx_basic_arrays_off(GFX_ARR_POS | GFX_ARR_UV);
    gfx_basic_color(1, 1, 1, 1);
    gfx_basic_texture(1);
    gfx_blend(0);
    gfx_depth_write(1);
}

void track_studio_draw(float x, float y, float w, float h, const TrackStudio *s, TrackExtra car, void *ctx) {
    float f[3], r[3], u[3], m[16];
    Frustum saved_fr = g_live_fr;
    int saved_on = g_live_on;
    GlviewScene sc;
    RFrame rf;
    int k;
    g_view_serial++;
    view_frame(s->eye, s->target, s->have_up ? s->up : 0, f, r, u);
    memset(m, 0, sizeof(m));
    m[0] = r[0]; m[4] = r[1]; m[8] = r[2];
    m[1] = u[0]; m[5] = u[1]; m[9] = u[2];
    m[2] = -f[0]; m[6] = -f[1]; m[10] = -f[2];
    m[12] = -(r[0] * s->eye[0] + r[1] * s->eye[1] + r[2] * s->eye[2]);
    m[13] = -(u[0] * s->eye[0] + u[1] * s->eye[1] + u[2] * s->eye[2]);
    m[14] = f[0] * s->eye[0] + f[1] * s->eye[1] + f[2] * s->eye[2];
    m[15] = 1;
    /* a soft light: the sun from above, ahead and to the left, a strong ambient (the glass and the shapes seen) */
    memset(&sc, 0, sizeof(sc));
    sc.fov_y = s->fov_y > 1.0f ? s->fov_y : 40.0f;
    sc.near_plane = 0.03f;
    sc.far_plane = 300.0f;
    for (k = 0; k < 3; k++) {
        sc.ambient[k] = 0.62f;
        sc.light_color[k] = 0.75f;
    }
    sc.light_dir[0] = 0.45f;
    sc.light_dir[1] = -0.8f;
    sc.light_dir[2] = 0.4f;
    g_in_mirror = 0;
    g_run_mask = ~0u;
    glview_begin_scene(x, y, w, h, &sc);
    g_live_on = 0;
    memcpy(g_live_eye, s->eye, sizeof(g_live_eye));
    spin_receivers_begin(0);
    memcpy(g_ffp_view, m, sizeof(g_ffp_view));
    memcpy(g_view_mv, m, sizeof(g_view_mv));
    g_cur_mv = g_view_mv;
    g_mv_serial++;
    gfx_basic_light(sc.light_dir, m);
    memset(&rf, 0, sizeof(rf));
    memcpy(rf.view, m, sizeof(rf.view));
    glview_projection(rf.proj);
    {
        float l = sqrtf(sc.light_dir[0] * sc.light_dir[0] + sc.light_dir[1] * sc.light_dir[1] + sc.light_dir[2] * sc.light_dir[2]);
        for (k = 0; k < 3; k++) {
            rf.sun_dir[k] = -sc.light_dir[k] / l;
            rf.ambient[k] = sc.ambient[k];
            rf.sun_color[k] = sc.light_color[k];
        }
    }
    gfx_sun_shadow_set(0);
    shader_frame(&rf);
    studio_floor(s);
    gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
    gfx_basic_color(1, 1, 1, 1);
    gfx_basic_lighting(1);
    gfx_depth_write(1);
    gfx_depth_test(1);
    gfx_depth_func(GFX_LESS);
    gfx_blend(0);
    if (car) car(ctx);
    shader_unbind();
    gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
    gfx_basic_lighting(1);
    gfx_basic_color(1, 1, 1, 1);
    /* the cars' blended parts, bucket by bucket (track_draw's order without the track) */
    gfx_blend(1);
    gfx_depth_func(GFX_LESS);
    {
        static const int k_bucket[3] = {4, 5, 7};
        int c;
        for (c = 0; c < 3; c++) {
            gfx_depth_write(k_bucket[c] == 4);
            spin_draw_blended(k_bucket[c]);
            gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
            gfx_blend(1);
            gfx_depth_func(GFX_LESS);
        }
    }
    gfx_depth_write(0);
    spin_draw_blended(-1);
    spin_receivers_end();
    gfx_basic_alpha_test(0, 0.0f);
    gfx_cull(0);
    gfx_basic_texture(1);
    gfx_depth_write(1);
    gfx_depth_func(GFX_LEQUAL);
    gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    glview_end_scene();
    g_live_fr = saved_fr;
    g_live_on = saved_on;
}

/* The shadow maps of the frame (shadows_update), before the main view is drawn: the frustum of the track_draw to come
   (same eye, target, lens, range and camera's up, set as for it: none of them is used up here), against which a
   shadow's volume is tested. */
int track_shadow_maps(float w, float h, const float eye[3], const float target[3], ShadowsCarDraw draw_car, void *ctx) {
    float f[3] = {target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]}, r[3], u[3];
    float len = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]), fov_y, far_plane, bias;
    Frustum saved_fr = g_live_fr;
    int saved_on = g_live_on, saved_mirror = g_in_mirror, have_up = g_cam_up_on, made;
    unsigned saved_mask = g_run_mask;
    float saved_eye[3];
    if (!g_loaded || shadows_level() <= 0) return 0;
    memcpy(saved_eye, g_live_eye, sizeof(saved_eye));
    if (len < 1e-6f) {
        f[0] = 0;
        f[1] = 0;
        f[2] = 1;
    } else {
        f[0] /= len;
        f[1] /= len;
        f[2] /= len;
    }
    if (have_up) {
        r[0] = g_cam_up[1] * f[2] - g_cam_up[2] * f[1];
        r[1] = g_cam_up[2] * f[0] - g_cam_up[0] * f[2];
        r[2] = g_cam_up[0] * f[1] - g_cam_up[1] * f[0];
        len = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
        if (len < 1e-4f) have_up = 0;
        else {
            r[0] /= len;
            r[1] /= len;
            r[2] /= len;
        }
    }
    if (!have_up) {
        r[0] = f[2];
        r[1] = 0;
        r[2] = -f[0];
        len = sqrtf(r[0] * r[0] + r[2] * r[2]);
        if (len < 1e-6f) {
            r[0] = 1;
            r[1] = 0;
            r[2] = 0;
        } else {
            r[0] /= len;
            r[2] /= len;
        }
    }
    u[0] = f[1] * r[2] - f[2] * r[1];
    u[1] = f[2] * r[0] - f[0] * r[2];
    u[2] = f[0] * r[1] - f[1] * r[0];
    fov_y = g_lens_fov > 1.0f ? g_lens_fov : g_scene.fov_y;
    far_plane = (g_lens_far > 0.0f ? g_lens_far : g_scene.far_plane) * g_detail_f;
    if (g_gpu_test & 1) {
        w *= 0.5f;
        h *= 0.5f;
    }
    g_in_mirror = 0;
    g_run_mask = g_session_mask & g_day_mask;
    if (g_in_mirror) g_run_mask |= 0x20000000; /* include VisGroups=32 for mirrors */
    frustum_build(&g_live_fr, eye, f, r, u, fov_y, fmaxf(w, 8.0f) / fmaxf(h, 8.0f), far_plane);
    g_live_on = 1;
    memcpy(g_live_eye, eye, sizeof(g_live_eye));
    bias = track_lod_bias();
    made = shadows_update(eye, bias, draw_car, ctx);
    g_live_fr = saved_fr;
    g_live_on = saved_on;
    g_in_mirror = saved_mirror;
    g_run_mask = saved_mask;
    memcpy(g_live_eye, saved_eye, sizeof(g_live_eye));
    return made;
}

/* ---- the port's dynamic sun shadows (~Dynamic Shadows; PORTING "Dynamic sun shadows, cloud shadows and raindrops (the
   port's own)") ----
   Once a frame, before the main view: GFX_SUN_CASCADES orthographic maps from the sun, each about the main view's eye
   (a sphere of its reach: every direction of the view and of its side views is covered, and turning the camera
   changes nothing). Each map's texels lie on a lattice of the sun's plane that stays put in the world (Valient,
   "Stable Rendering of Cascaded Shadow Maps", ShaderX6, 2008; Microsoft, "Common Techniques to Improve Shadow Depth
   Maps"): its centre moves only by whole texels, and the lattice is anchored near the eye rather than at the world's
   origin, so that the sun turning with the hour turns it about the eye (a point of the map slides by its distance to
   the eye times the turn: 0.0025 texel a frame at most at the game's pace and 60 frames a second, where it slid 0.15
   texel a frame a kilometre from the origin), and the shadows' edges neither crawl nor shimmer when the camera, the
   car or the hour moves. Each is drawn
   at every frame with the track's opaque and alpha-tested lots, its free objects, the pit crew and the cars of the
   main view (race.c), culled by the map's box (its four sides and its side away from the sun; toward the sun the
   casters are taken as far as the hills), at the main view's LOD. The main view's programs then read them
   (gfx_sun_shadow_set). */
static struct {
    int on, made, mside; /* made: the cascades' side (-1 none on this machine); mside: their maps' (with the margin) */
    float radius[GFX_SUN_CASCADES], depth[GFX_SUN_CASCADES];
    double world[GFX_SUN_CASCADES][16]; /* world -> the map's coordinates (x, y 0..1) and depth (z 0..1) */
    double anchor[GFX_SUN_CASCADES][3]; /* the lattice's anchor in the world (within half a texel of the eye) */
    float anchor_texel[GFX_SUN_CASCADES]; /* the texel it was set for (0: not yet) */
    float strength, up;
    uint64_t us, us_k[GFX_SUN_CASCADES];
    unsigned frames;
} g_sun;

/* The casters' reach toward the sun beyond a cascade's sphere (m): the hills and the tall buildings far away. */
#define SUN_REACH 4000.0f

static int sun_cascades_made(void) {
    return g_sun.made > 0;
}

int track_sun_shadows_on(void) {
    return g_loaded && port_on(PORT_DYNAMIC_SHADOWS) && g_sun.made >= 0;
}

/* m = OpenGL's glOrtho(l, r, b, t, n, f), column-major. */
static void ortho_matrix(float l, float r, float b, float t, float n, float f, float m[16]) {
    memset(m, 0, 16 * sizeof(float));
    m[0] = 2.0f / (r - l);
    m[5] = 2.0f / (t - b);
    m[10] = -2.0f / (f - n);
    m[12] = -(r + l) / (r - l);
    m[13] = -(t + b) / (t - b);
    m[14] = -(f + n) / (f - n);
    m[15] = 1.0f;
}

/* GL column-major m = a x b, in double. */
static void mat4_mul_d(const double *a, const double *b, double *m) {
    int r, c;
    for (c = 0; c < 4; c++) {
        for (r = 0; r < 4; r++) {
            m[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
        }
    }
}

/* The sun's cascades kept from one frame to the next (perf/sun-shadows, 28 November 2026). Their fixed casters (the
   track's lots but those with an animated map or a signal lamp's own map) are drawn into a cascade's map once, with its
   sun's camera, and kept there while that camera may stay: the eye within the map's margin (each map spans its reach
   plus a sixteenth, SUN_MARGIN: the eye may move that much from where the map was centred, by whole texels of the same
   lattice as before, and every point the programs read keeps the texels a map about the eye would give it), the sun
   turned by less than SUN_KEEP_TURN texels over the map's span (its shadows move by less than that fraction of a texel
   for a caster within the map's box), the same fixed lots drawn with the same stretches (their signature: the LOD
   about the eye, the session's and the day's VisGroups, the lamps' glows), the same reach and side (measured, RTX 4090,
   Bryce Canyon at 19:00 and time scale 10, the sun turning as at 60 frames a second: a quarter texel kept the cascades
   at 0.55 ms a frame, half a texel 0.38, a texel 0.26, from 1.9 drawn at every frame). At each frame the
   moving casters are drawn over what the map keeps: the cars, the pit crew, the free objects and the moving lots,
   always at their place of this frame; where they were drawn the frame before (their spheres, SUN_RECTS rectangles at
   most), the fixed casters are drawn again first, cleared and clipped to those rectangles (the same lots, the same
   texels: a depth map holds the nearest of what is drawn in it, whatever the order). A map whose turn the sun calls
   for is drawn again whole; the sun's calls are spread one map a frame (the one it turned the most) until a map's turn
   reaches the bound. The maps are SUN_MARGIN wider than the cascades' side (its texels the same size). */
#define SUN_MARGIN 16
#define SUN_KEEP_TURN 0.5
#define SUN_RECTS 8
#define SUN_FP_MAX 256
static struct {
    int ok, side, nrect, full_next;
    float R;
    double md[16], world[16], C[3], f[3], r[3], u[3], cx, cy, cz;
    float m[16], P[16];
    uint64_t sig;
    int rect[SUN_RECTS][4];
    /* since the last "prof" line: frames kept, drawn whole (for the eye, the sun, the signature, the moving casters'
       area or the start), the rectangles drawn again and their texels */
    unsigned kept, drawn, why[5], rects;
    double rect_texels;
} g_sk[GFX_SUN_CASCADES];
/* The moving casters drawn into the cascade being drawn (fp_add): their rectangles (texels), and too many. */
static int g_fp[SUN_FP_MAX][4], g_fp_n, g_fp_over, g_fp_k, g_fp_side;

static void sun_keep_forget(void) {
    int k;
    for (k = 0; k < GFX_SUN_CASCADES; k++) g_sk[k].ok = 0;
}

/* A moving caster's sphere drawn into cascade g_fp_k: its rectangle of the map, two texels wider each way (the
   rasterisation's rounding, the slope's bias does not move a texel). */
static void fp_add(const float c[3], float radius) {
    const double *w = g_sk[g_fp_k].world;
    double x = (w[0] * c[0] + w[4] * c[1] + w[8] * c[2] + w[12]) * g_fp_side, y = (w[1] * c[0] + w[5] * c[1] + w[9] * c[2] + w[13]) * g_fp_side;
    /* its radius in texels: the map's x row is the sun's right over the map's span (2 Rm) */
    double rt = (double)radius * (double)g_fp_side * sqrt(w[0] * w[0] + w[4] * w[4] + w[8] * w[8]);
    int x0, y0, x1, y1;
    x0 = (int)floor(x - rt) - 2;
    x1 = (int)ceil(x + rt) + 2;
    y0 = (int)floor(y - rt) - 2;
    y1 = (int)ceil(y + rt) + 2;
    if (x1 <= 0 || y1 <= 0 || x0 >= g_fp_side || y0 >= g_fp_side) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > g_fp_side) x1 = g_fp_side;
    if (y1 > g_fp_side) y1 = g_fp_side;
    {
        /* a car's parts follow its own sphere: one inside a rectangle noted lately adds nothing */
        int i;
        for (i = g_fp_n - 1; i >= 0 && i >= g_fp_n - 8; i--) {
            const int *q = g_fp[i];
            if (x0 >= q[0] && y0 >= q[1] && x1 <= q[2] && y1 <= q[3]) return;
        }
    }
    if (g_fp_n >= SUN_FP_MAX) {
        g_fp_over = 1;
        return;
    }
    g_fp[g_fp_n][0] = x0 < 0 ? 0 : x0;
    g_fp[g_fp_n][1] = y0 < 0 ? 0 : y0;
    g_fp[g_fp_n][2] = x1 > g_fp_side ? g_fp_side : x1;
    g_fp[g_fp_n][3] = y1 > g_fp_side ? g_fp_side : y1;
    g_fp_n++;
}

static double rect_area(const int *a) {
    return (double)(a[2] - a[0]) * (double)(a[3] - a[1]);
}

/* The moving casters' rectangles of cascade k merged into SUN_RECTS at most (the two whose union adds the least first);
   when they would cover a third of the map, the next frame draws it whole. */
static void fp_keep(int k) {
    int n = g_fp_n, i, j, merged = 1;
    double total = 0.0;
    /* the ones that overlap or touch merged first (passes until none do) */
    while (merged && n > 1) {
        merged = 0;
        for (i = 0; i < n; i++) {
            for (j = i + 1; j < n; j++) {
                int *a = g_fp[i], *c = g_fp[j];
                if (c[0] > a[2] || a[0] > c[2] || c[1] > a[3] || a[1] > c[3]) continue;
                if (c[0] < a[0]) a[0] = c[0];
                if (c[1] < a[1]) a[1] = c[1];
                if (c[2] > a[2]) a[2] = c[2];
                if (c[3] > a[3]) a[3] = c[3];
                memmove(g_fp[j], g_fp[n - 1], sizeof(g_fp[0]));
                n--;
                j = i;
                merged = 1;
            }
        }
    }
    while (n > SUN_RECTS) {
        int bi = -1, bj = -1;
        double best = 1e300;
        for (i = 0; i < n; i++) {
            for (j = i + 1; j < n; j++) {
                int u[4];
                double add;
                u[0] = g_fp[i][0] < g_fp[j][0] ? g_fp[i][0] : g_fp[j][0];
                u[1] = g_fp[i][1] < g_fp[j][1] ? g_fp[i][1] : g_fp[j][1];
                u[2] = g_fp[i][2] > g_fp[j][2] ? g_fp[i][2] : g_fp[j][2];
                u[3] = g_fp[i][3] > g_fp[j][3] ? g_fp[i][3] : g_fp[j][3];
                add = rect_area(u) - rect_area(g_fp[i]) - rect_area(g_fp[j]);
                if (add < best) best = add, bi = i, bj = j;
            }
        }
        if (g_fp[bj][0] < g_fp[bi][0]) g_fp[bi][0] = g_fp[bj][0];
        if (g_fp[bj][1] < g_fp[bi][1]) g_fp[bi][1] = g_fp[bj][1];
        if (g_fp[bj][2] > g_fp[bi][2]) g_fp[bi][2] = g_fp[bj][2];
        if (g_fp[bj][3] > g_fp[bi][3]) g_fp[bi][3] = g_fp[bj][3];
        memmove(g_fp[bj], g_fp[n - 1], sizeof(g_fp[0]));
        n--;
    }
    for (i = 0; i < n; i++) {
        memcpy(g_sk[k].rect[i], g_fp[i], sizeof(g_fp[0]));
        total += rect_area(g_fp[i]);
    }
    g_sk[k].nrect = n;
    g_sk[k].full_next = g_fp_over || total * 3.0 > (double)g_fp_side * (double)g_fp_side;
}

void track_sun_shadows(const float eye[3], TrackExtra cars, void *ctx) {
    /* The reaches of the cascades, shares of ~Dynamic Shadow Range: a ratio of about 3 from one to the next (Zhang et
       al., "Parallel-Split Shadow Maps", 2006: a texel of each about as large on the screen at its far end as the
       next one's at its own), the first one 8 m about the eye at 800 m (4 mm a texel at 4,096: the car and its
       surroundings in a chase or a cockpit view). */
    static const float k_share[GFX_SUN_CASCADES] = {0.01f, 0.03f, 0.09f, 0.3f, 1.0f};
    double L[3], f[3], r[3], u[3], up[3] = {0, 1, 0}, len, turn[GFX_SUN_CASCADES], bound, most = 0.0;
    float range, saved_mv[16], saved_ffp[16], saved_eye[3];
    const float *saved_cur;
    Frustum saved_fr, fr;
    DrawState st;
    int saved_on = g_live_on, saved_mirror = g_in_mirror, k, side, mside, sun_pick = -1;
    unsigned saved_mask = g_run_mask;
    uint64_t t0 = prof_now();
    g_sun.on = 0;
    if (!track_sun_shadows_on()) return;
    side = (int)port_value(PORT_DYNAMIC_SHADOW_SIZE);
    side = side < 512 ? 512 : side > 8192 ? 8192 : side;
    side &= ~(SUN_MARGIN - 1);
    mside = side + side / SUN_MARGIN;
    if (g_sun.made != side) {
        char line[240];
        if (!gfx_sun_shadow_make(mside, GFX_SUN_CASCADES)) {
            /* This machine has none (the Vita, the null renderer): never asked again. */
            g_sun.made = -1;
            return;
        }
        g_sun.made = side;
        g_sun.mside = mside;
        sun_keep_forget();
        snprintf(line, sizeof(line), "shadows: the sun's %d cascades of %d x %d made (~Dynamic Shadows, range %.0f m; maps of %d x %d: a sixteenth of margin, kept from frame to frame)",
                 GFX_SUN_CASCADES, side, side, (double)port_value(PORT_DYNAMIC_SHADOW_RANGE), mside, mside);
        glview_log(line);
    }
    /* Toward the sun: where the scene's light comes from (the game's directional light, spec_meteo 2.3; the SCN's
       without Latitude), as the hour gives it at every frame. Under 1.2 degrees nothing (the sun's colour is gone by
       then); the shadow's strength rises up to 5 degrees. */
    len = sqrt((double)g_scene.light_dir[0] * g_scene.light_dir[0] + (double)g_scene.light_dir[1] * g_scene.light_dir[1] +
               (double)g_scene.light_dir[2] * g_scene.light_dir[2]);
    if (len < 1e-6) return;
    for (k = 0; k < 3; k++) L[k] = -g_scene.light_dir[k] / len;
    if (L[1] < 0.02) return;
    g_sun.strength = L[1] >= 0.087 ? 1.0f : (float)((L[1] - 0.02) / 0.067);
    for (k = 0; k < 3; k++) f[k] = -L[k];
    if (fabs(f[1]) > 0.99) {
        up[0] = 1.0;
        up[1] = 0.0;
    }
    if ((float)up[0] != g_sun.up) {
        /* the sun's frame built about another axis (the sun near the zenith): the lattices start again */
        memset(g_sun.anchor_texel, 0, sizeof(g_sun.anchor_texel));
        g_sun.up = (float)up[0];
        sun_keep_forget();
    }
    r[0] = f[1] * up[2] - f[2] * up[1];
    r[1] = f[2] * up[0] - f[0] * up[2];
    r[2] = f[0] * up[1] - f[1] * up[0];
    len = sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    for (k = 0; k < 3; k++) r[k] /= len;
    u[0] = r[1] * f[2] - r[2] * f[1];
    u[1] = r[2] * f[0] - r[0] * f[2];
    u[2] = r[0] * f[1] - r[1] * f[0];
    range = port_value(PORT_DYNAMIC_SHADOW_RANGE);
    range = range < 100.0f ? 100.0f : range > 3000.0f ? 3000.0f : range;
    /* The sun's turn since each kept map was drawn (radians), its bound (SUN_KEEP_TURN texels over the map's span:
       the same for every cascade), and the one map the sun calls back this frame: the one it turned the most, once it
       turned three quarters of the bound (a map past the bound is drawn again in any case): the maps drawn at the same
       frame (the first) part from one another, one a frame, instead of all coming back at the same frame. */
    bound = SUN_KEEP_TURN / (double)mside;
    for (k = 0; k < GFX_SUN_CASCADES; k++) {
        double d = g_sk[k].f[0] * f[0] + g_sk[k].f[1] * f[1] + g_sk[k].f[2] * f[2];
        turn[k] = g_sk[k].ok ? acos(d > 1.0 ? 1.0 : d) : 0.0;
        if (turn[k] >= 0.75 * bound && turn[k] < bound && turn[k] > most) most = turn[k], sun_pick = k;
    }
    /* What the main view's track_draw sets, kept and given back: its view, its frustum, its masks. */
    memcpy(saved_mv, g_view_mv, sizeof(saved_mv));
    memcpy(saved_ffp, g_ffp_view, sizeof(saved_ffp));
    memcpy(saved_eye, g_live_eye, sizeof(saved_eye));
    saved_cur = g_cur_mv;
    saved_fr = g_live_fr;
    g_in_mirror = 0;
    g_run_mask = g_session_mask & g_day_mask;
    memcpy(g_live_eye, eye, sizeof(g_live_eye));
    shader_caster_pass(1);
    spin_caster_pass(1);
    for (k = 0; k < GFX_SUN_CASCADES; k++) {
        /* Rm: the map's half span (its reach and the margin), texels of the same size as the cascade's side gives */
        float R = range * k_share[k], texel = 2.0f * R / (float)side, Rm = R * (float)mside / (float)side, P[16], m[16];
        double *A = g_sun.anchor[k], d[3], C[3], md[16], Pd[16], B[16], PB[16], world[16], cx, cy, cz, df;
        uint64_t tk = prof_now();
        int j, keep, kept, why = -1;
        /* The lattice: its anchor moved by whole texels of the sun's plane to within half a texel of the eye (a move
           along the light changes no texel); set at the eye the first time, or when the texel changed. */
        if (g_sun.anchor_texel[k] != texel) {
            for (j = 0; j < 3; j++) A[j] = eye[j];
            g_sun.anchor_texel[k] = texel;
            g_sk[k].ok = 0;
        }
        for (j = 0; j < 3; j++) d[j] = (double)eye[j] - A[j];
        {
            double nr = floor((r[0] * d[0] + r[1] * d[1] + r[2] * d[2]) / texel + 0.5);
            double nu = floor((u[0] * d[0] + u[1] * d[1] + u[2] * d[2]) / texel + 0.5);
            for (j = 0; j < 3; j++) A[j] += (r[j] * nr + u[j] * nu) * texel;
        }
        /* Kept? The eye within the margin of the kept map's centre (its sphere of reach inside the map's box), the sun's
           turn short of the bound and not called back, the same reach and side, the moving casters of the frame before
           not over a third of it. */
        if (!g_sk[k].ok || g_sk[k].R != R || g_sk[k].side != side) why = 4;
        else if (g_sk[k].full_next) why = 3;
        else if (turn[k] >= bound || k == sun_pick) why = 1;
        keep = why < 0;
        state_reset(&st);
        if (keep) {
            double e[3], m_r, m_u, m_f, room = (double)(Rm - R) - (double)texel;
            for (j = 0; j < 3; j++) e[j] = (double)eye[j] - g_sk[k].C[j];
            m_r = fabs(e[0] * g_sk[k].r[0] + e[1] * g_sk[k].r[1] + e[2] * g_sk[k].r[2]);
            m_u = fabs(e[0] * g_sk[k].u[0] + e[1] * g_sk[k].u[1] + e[2] * g_sk[k].u[2]);
            m_f = fabs(e[0] * g_sk[k].f[0] + e[1] * g_sk[k].f[1] + e[2] * g_sk[k].f[2]);
            if (m_r > room || m_u > room || m_f > room) keep = 0, why = 0;
        }
        if (keep) {
            /* the fixed lots it would draw now: the same as when it was drawn */
            uint64_t sig = 0xCBF29CE484222325ull;
            for (j = 0; j < 3; j++) {
                fr.n[0][j] = (float)g_sk[k].r[j];
                fr.n[1][j] = (float)-g_sk[k].r[j];
                fr.n[2][j] = (float)g_sk[k].u[j];
                fr.n[3][j] = (float)-g_sk[k].u[j];
                fr.n[4][j] = (float)-g_sk[k].f[j];
            }
            fr.d[0] = (float)-(g_sk[k].cx - Rm);
            fr.d[1] = (float)(g_sk[k].cx + Rm);
            fr.d[2] = (float)-(g_sk[k].cy - Rm);
            fr.d[3] = (float)(g_sk[k].cy + Rm);
            fr.d[4] = (float)(g_sk[k].cz + Rm);
            g_live_fr = fr;
            g_live_on = 1;
            g_whole_lots = k >= 2;
            g_lot_pick = 1;
            g_sig = &sig;
            g_sig_dry = 1;
            draw_range(g_order_start[ORD_OPAQUE], g_order_start[ORD_TESTED + 1], &fr, eye, &st, 1);
            g_sig = 0;
            g_sig_dry = 0;
            g_lot_pick = 0;
            if (sig != g_sk[k].sig) keep = 0, why = 2;
        }
        if (!keep) {
            /* A new map about the eye: the anchor taken along the light to the eye's depth, its centre. */
            for (j = 0; j < 3; j++) d[j] = (double)eye[j] - A[j];
            df = f[0] * d[0] + f[1] * d[1] + f[2] * d[2];
            for (j = 0; j < 3; j++) C[j] = A[j] + f[j] * df;
            cx = r[0] * C[0] + r[1] * C[1] + r[2] * C[2];
            cy = u[0] * C[0] + u[1] * C[1] + u[2] * C[2];
            cz = f[0] * C[0] + f[1] * C[1] + f[2] * C[2];
            /* The sun's camera at C looking along f (OpenGL's: -z forward), x along r, y along u. */
            memset(md, 0, sizeof(md));
            md[0] = r[0], md[4] = r[1], md[8] = r[2];
            md[1] = u[0], md[5] = u[1], md[9] = u[2];
            md[2] = -f[0], md[6] = -f[1], md[10] = -f[2];
            md[12] = -cx;
            md[13] = -cy;
            md[14] = cz;
            md[15] = 1.0;
            for (j = 0; j < 16; j++) m[j] = (float)md[j];
            /* Along the light, the depth range of a map about the eye (2 R + SUN_REACH: the same depths, the same
               precision) moved by the margin away from the sun: from SUN_REACH less the margin toward the sun beyond
               the reach (a caster farther than that is held at depth 0 as before: SUN_REACH is far past any
               penumbra's bound) to the reach and the margin beyond (the box's far side). */
            ortho_matrix(-Rm, Rm, -Rm, Rm, -(R + SUN_REACH) + (Rm - R), Rm, P);
            /* world -> the map: x, y and z from -1..1 to 0..1 (a target's row 0 at v = 0), in double (the main view's
               programs read it through the view's inverse: sun_view_params). */
            memset(Pd, 0, sizeof(Pd));
            Pd[0] = Pd[5] = 1.0 / Rm;
            Pd[10] = -2.0 / (2.0 * R + SUN_REACH);
            Pd[14] = (SUN_REACH - 2.0 * ((double)Rm - R)) / (2.0 * R + SUN_REACH);
            Pd[15] = 1.0;
            memset(B, 0, sizeof(B));
            B[0] = B[5] = B[10] = 0.5;
            B[12] = B[13] = B[14] = 0.5;
            B[15] = 1.0;
            mat4_mul_d(B, Pd, PB);
            mat4_mul_d(PB, md, world);
            g_sk[k].ok = 0;
            g_sk[k].R = R;
            g_sk[k].side = side;
            memcpy(g_sk[k].md, md, sizeof(md));
            memcpy(g_sk[k].world, world, sizeof(world));
            memcpy(g_sk[k].m, m, sizeof(m));
            memcpy(g_sk[k].P, P, sizeof(P));
            memcpy(g_sk[k].C, C, sizeof(C));
            memcpy(g_sk[k].f, f, sizeof(f));
            memcpy(g_sk[k].r, r, sizeof(r));
            memcpy(g_sk[k].u, u, sizeof(u));
            g_sk[k].cx = cx;
            g_sk[k].cy = cy;
            g_sk[k].cz = cz;
            g_sk[k].nrect = 0;
            g_sk[k].full_next = 0;
        }
        memcpy(m, g_sk[k].m, sizeof(m));
        memcpy(P, g_sk[k].P, sizeof(P));
        g_sun.radius[k] = R;
        g_sun.depth[k] = 2.0f * R + SUN_REACH;
        memcpy(g_sun.world[k], g_sk[k].world, sizeof(g_sun.world[k]));
        /* The box: its four sides and its far side (away from the sun). */
        for (j = 0; j < 3; j++) {
            fr.n[0][j] = (float)g_sk[k].r[j];
            fr.n[1][j] = (float)-g_sk[k].r[j];
            fr.n[2][j] = (float)g_sk[k].u[j];
            fr.n[3][j] = (float)-g_sk[k].u[j];
            fr.n[4][j] = (float)-g_sk[k].f[j];
        }
        fr.d[0] = (float)-(g_sk[k].cx - Rm);
        fr.d[1] = (float)(g_sk[k].cx + Rm);
        fr.d[2] = (float)-(g_sk[k].cy - Rm);
        fr.d[3] = (float)(g_sk[k].cy + Rm);
        fr.d[4] = (float)(g_sk[k].cz + Rm);
        g_live_fr = fr;
        g_live_on = 1;
        memcpy(g_view_mv, m, sizeof(g_view_mv));
        memcpy(g_ffp_view, m, sizeof(g_ffp_view));
        g_cur_mv = g_view_mv;
        g_mv_serial++;
        kept = gfx_sun_cascade_begin(k, P, keep);
        gfx_basic_modelview(m);
        gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
        gfx_basic_lighting(0);
        gfx_depth_write(1);
        gfx_depth_func(GFX_LESS);
        gfx_blend(0);
        state_reset(&st);
        /* The small cascades take the lots' pieces (384 indices) their box reaches, the large ones whole lots. */
        g_whole_lots = k >= 2;
        if (keep && kept) {
            /* Where the moving casters were drawn the frame before: cleared, the fixed ones drawn again there. */
            int i;
            g_sk[k].kept++;
            if (g_sk[k].nrect) gfx_sun_cascade_clear(&g_sk[k].rect[0][0], g_sk[k].nrect);
            g_whole_lots = 0;
            g_lot_pick = 1;
            for (i = 0; i < g_sk[k].nrect; i++) {
                const int *q = g_sk[k].rect[i];
                Frustum rf = fr;
                double x0 = g_sk[k].cx - Rm + q[0] * (double)texel, x1 = g_sk[k].cx - Rm + q[2] * (double)texel;
                double y0 = g_sk[k].cy - Rm + q[1] * (double)texel, y1 = g_sk[k].cy - Rm + q[3] * (double)texel;
                rf.d[0] = (float)-x0;
                rf.d[1] = (float)x1;
                rf.d[2] = (float)-y0;
                rf.d[3] = (float)y1;
                gfx_sun_cascade_scissor(q);
                draw_range(g_order_start[ORD_OPAQUE], g_order_start[ORD_TESTED + 1], &rf, eye, &st, 1);
                g_sk[k].rects++;
                g_sk[k].rect_texels += rect_area(q);
            }
            gfx_sun_cascade_scissor(0);
            g_lot_pick = 0;
            g_whole_lots = k >= 2;
        } else {
            /* The whole map: its fixed casters, and their signature. */
            uint64_t sig = 0xCBF29CE484222325ull;
            g_sk[k].drawn++;
            g_sk[k].why[why < 0 ? 4 : why]++;
            g_lot_pick = 1;
            g_sig = &sig;
            draw_range(g_order_start[ORD_OPAQUE], g_order_start[ORD_TESTED + 1], &fr, eye, &st, 1);
            g_sig = 0;
            g_lot_pick = 0;
            g_sk[k].sig = sig;
            g_sk[k].ok = 1;
        }
        /* The moving casters, at their place of this frame, noted where they are drawn (fp_add). */
        g_fp_k = k;
        g_fp_side = mside;
        g_fp_n = g_fp_over = 0;
        g_fp_on = 1;
        g_lot_pick = 2;
        draw_range(g_order_start[ORD_OPAQUE], g_order_start[ORD_TESTED + 1], &fr, eye, &st, 1);
        g_lot_pick = 0;
        draw_dyn(ORD_OPAQUE, &fr, &st);
        state_end(&st);
        if (crew_active()) {
            CrewDrawCtx cc;
            memset(&cc, 0, sizeof(cc));
            cc.view_mv = g_view_mv;
            cc.ffp_view = g_ffp_view;
            cc.eye = eye;
            cc.visible = crew_visible;
            cc.lod_ok = crew_lod_ok;
            g_crew_fr = &fr;
            crew_draw(&cc);
            g_crew_fr = 0;
            state_reset(&st);
        }
        if (cars) {
            /* The last cascade: the cars whose shadow lies wholly short of the blend into it (0.8 of the cascade
               before's reach) are read from the cascades before, and are left out of it (the most of its draws at a
               race's start). A car's own penumbra is never read from it (a car is too low), only a tall blocker's that
               would cover the car's shadow (a roof 45 m from the ground along the light): there the car's shadow is a
               little lighter. */
            if (k == GFX_SUN_CASCADES - 1) {
                float e = L[1] > 0.052 ? (float)L[1] : 0.052f;
                for (j = 0; j < 3; j++) g_live_hole[j] = eye[j];
                g_live_hole[3] = 0.8f * range * k_share[k - 1];
                g_live_hole_k = 1.0f + 2.0f * sqrtf(1.0f - e * e) / e;
            }
            cars(ctx);
            g_live_hole[3] = 0.0f;
            shader_unbind();
        }
        g_fp_on = 0;
        fp_keep(k);
        gfx_basic_alpha_test(0, 0.0f);
        gfx_cull(0);
        gfx_sun_cascade_end();
        g_sun.us_k[k] += prof_now() - tk;
    }
    g_whole_lots = 0;
    spin_caster_pass(0);
    shader_caster_pass(0);
    memcpy(g_view_mv, saved_mv, sizeof(g_view_mv));
    memcpy(g_ffp_view, saved_ffp, sizeof(g_ffp_view));
    memcpy(g_live_eye, saved_eye, sizeof(g_live_eye));
    g_cur_mv = saved_cur;
    g_mv_serial++;
    g_live_fr = saved_fr;
    g_live_on = saved_on;
    g_in_mirror = saved_mirror;
    g_run_mask = saved_mask;
    gfx_basic_modelview(g_ffp_view);
    gfx_basic_lighting(1);
    g_sun.on = 1;
    g_sun.us += prof_now() - t0;
    g_sun.frames++;
}

/* ---- ~Rain Car Shelter (port.h; PORTING "Puddles, reflections, lamps in the rain and splashes (the port's own)") ----
   Not the game's: the rain on the cars is the port's wet look. Once a frame before the main view, while its programs
   read the wet look or the rain (the track wet or the rain falling): the cars' cover map, an orthographic depth map
   seen from straight above, about the main view's eye (the choice's reach each way, COVER_TEXEL a texel, its centre held
   to whole texels so that the covers' edges do not crawl as the eye moves; from the eye's height plus the reach down to
   as much below it), of every part each car of the main view draws there at its LOD (race.c; spin.c's cover pass: the
   blended parts, the glass, too, and a car seen from its cockpit with its outside body as well). Each texel holds the
   highest car surface over it: the main view's programs read it (sun_view_params), so that the rain stops under a car's
   own body. The rings (27 November 2026): GFX_COVER_MAPS maps about the eye, the first the choice's reach at
   COVER_TEXEL, each next one COVER_RING times the reach and the texel of the one before, the same side (3,072 texels
   at 48 m): 48, 192 and 768 m. A ring holds the cars that are not wholly in the map before it (a car across the edge is
   in both); a point reads the first map whose box holds it. The texel then grows with the distance as a car's size on
   the screen shrinks: at a ring's outer edge a texel is seen as at the first map's (3 cm at 48 m, 12.5 cm at 192 m, 50
   cm at 768 m: about 1.5 pixels of a 1,440-pixel picture under the game's 34 degrees), at its inner edge four times
   that. */
#define COVER_TEXEL 0.03125f
#define COVER_RING 4.0f
static struct {
    int made[GFX_COVER_MAPS], on[GFX_COVER_MAPS];
    float cx[GFX_COVER_MAPS], cz[GFX_COVER_MAPS], reach[GFX_COVER_MAPS], top[GFX_COVER_MAPS], texel[GFX_COVER_MAPS];
    uint64_t us;
    unsigned frames;
    /* The main view's volumes (its pictures: one, or three with SubViews; track_car_cover_view), the map being drawn
       (its index + 1, 0 none), and the cars tested against them since the last "prof" line: drawn into each map, left
       out of sight, left to the map before (wholly in it). */
    Frustum vol[3];
    int vols, drawing;
    unsigned cars_in[GFX_COVER_MAPS], cars_out, cars_inner;
} g_cover;

void track_car_cover_view(const float eye[3], const float target[3], const float *up, float w, float h) {
    float f[3], r[3], u[3];
    /* The lens and the range the main view's track_draw takes (track_set_lens, track_set_view_range: set for it
       already), its far plane times the detail's factor, its picture's aspect (a GPU test's half size keeps it). */
    float fov = g_lens_fov > 1.0f ? g_lens_fov : g_scene.fov_y;
    float far = (g_lens_far > 0.0f ? g_lens_far : g_scene.far_plane) * g_detail_f;
    if (!eye) {
        g_cover.vols = 0;
        return;
    }
    if (g_cover.vols >= 3) return;
    view_frame(eye, target, up, f, r, u);
    frustum_build(&g_cover.vol[g_cover.vols++], eye, f, r, u, fov, fmaxf(w, 8.0f) / fmaxf(h, 8.0f), far);
}

int track_car_cover_seen(const float c[3], float radius) {
    int v, i, k = g_cover.drawing - 1;
    if (k < 0 || g_cover.vols <= 0) return 1;
    /* The texels its surfaces fill: a point reads the texel it lies in (car_open), within one texel's diagonal of them. */
    radius += 1.5f * g_cover.texel[k];
    if (k > 0) {
        /* A ring: a car wholly in the map before it (its sphere in that map's box, a texel of it inside its edge) is read
           there; its points never read this one. */
        float in = g_cover.reach[k - 1] - g_cover.texel[k - 1];
        if (fabsf(c[0] - g_cover.cx[k - 1]) + radius <= in && fabsf(c[2] - g_cover.cz[k - 1]) + radius <= in &&
            c[1] + radius <= g_cover.top[k - 1] && c[1] - radius >= g_cover.top[k - 1] - 2.0f * g_cover.reach[k - 1]) {
            g_cover.cars_inner++;
            return 0;
        }
    }
    for (v = 0; v < g_cover.vols; v++) {
        const Frustum *fr = &g_cover.vol[v];
        /* The capsule from the sphere down without end (a point under a car, however low, is under its cover) against
           each side of the volume grown by the radius: along the vertical line through c, n.p + d >= 0 is a lower or an
           upper bound on the height; the line meets the volume where the bounds leave room, at most c's height. */
        float lo = -1e30f, hi = c[1];
        int out = 0;
        for (i = 0; i < 5 && !out; i++) {
            const float *n = fr->n[i];
            float a = n[0] * c[0] + n[2] * c[2] + fr->d[i] + radius * sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (n[1] > 1e-6f) lo = fmaxf(lo, -a / n[1]);
            else if (n[1] < -1e-6f) hi = fminf(hi, -a / n[1]);
            else if (a < 0.0f) out = 1;
        }
        /* (1 cm of slack for the rounding of large coordinates.) */
        if (!out && lo <= hi + 0.01f) {
            g_cover.cars_in[k]++;
            return 1;
        }
    }
    g_cover.cars_out++;
    return 0;
}

int track_car_cover_on(void) {
    if (!g_loaded || g_cover.made[0] < 0 || port_value(PORT_RAIN_CAR_SHELTER) <= 0.0f) return 0;
    if (!port_on(PORT_WET_TRACK_LOOK) && !port_on(PORT_RAIN_STREAKS) && !port_on(PORT_RAIN_SPLASH_VEIL)) return 0;
    return weather_wet_on() > 0.01f || weather_rain() > 0.0f;
}

void track_car_cover(const float eye[3], TrackExtra cars, void *ctx) {
    float R0 = port_value(PORT_RAIN_CAR_SHELTER), P[16], m[16], saved_mv[16], saved_ffp[16], saved_eye[3];
    const float *saved_cur;
    Frustum saved_fr, fr;
    int saved_on = g_live_on, saved_mirror = g_in_mirror, side, k, maps = 0;
    unsigned saved_mask = g_run_mask;
    uint64_t t0 = prof_now();
    for (k = 0; k < GFX_COVER_MAPS; k++) g_cover.on[k] = 0;
    if (!cars || !track_car_cover_on()) return;
    R0 = R0 < 8.0f ? 8.0f : R0 > 128.0f ? 128.0f : R0;
    side = (int)(2.0f * R0 / COVER_TEXEL + 0.5f);
    /* Made, or made again (at another size, or after the device was lost and made again: the backend lets it go). */
    for (k = 0; k < GFX_COVER_MAPS; k++) {
        float R = R0 * powf(COVER_RING, (float)k), texel = COVER_TEXEL * powf(COVER_RING, (float)k);
        if (!gfx_car_cover_make(k, side)) {
            /* This machine has none (the Vita, the null renderer): never asked again; one that had it (a device being
               made again) is asked at the next frame. */
            if (g_cover.made[k] != side) g_cover.made[k] = -1;
            break;
        }
        if (g_cover.made[k] != side) {
            char line[200];
            g_cover.made[k] = side;
            snprintf(line, sizeof(line), "rain: the cars' cover map %d made, %d x %d (~Rain Car Shelter, %.0f m about the eye, %.3f m a texel)", k, side,
                     side, (double)R, (double)texel);
            glview_log(line);
        }
        g_cover.reach[k] = R;
        g_cover.texel[k] = texel;
        g_cover.cx[k] = floorf(eye[0] / texel + 0.5f) * texel;
        g_cover.cz[k] = floorf(eye[2] / texel + 0.5f) * texel;
        g_cover.top[k] = eye[1] + R;
        maps = k + 1;
    }
    if (!maps) return;
    /* What the main view's track_draw sets, kept and given back (as track_sun_shadows). */
    memcpy(saved_mv, g_view_mv, sizeof(saved_mv));
    memcpy(saved_ffp, g_ffp_view, sizeof(saved_ffp));
    memcpy(saved_eye, g_live_eye, sizeof(saved_eye));
    saved_cur = g_cur_mv;
    saved_fr = g_live_fr;
    g_in_mirror = 0;
    g_run_mask = g_session_mask & g_day_mask;
    memcpy(g_live_eye, eye, sizeof(g_live_eye));
    g_live_on = 1;
    shader_caster_pass(1);
    spin_caster_pass(2);
    for (k = 0; k < maps; k++) {
        float R = g_cover.reach[k];
        /* The camera at the top over the centre, looking down: x along the world's x, y along its -z, its depth the
           height under the top (0 to 2R). */
        memset(m, 0, sizeof(m));
        m[0] = 1.0f;
        m[9] = -1.0f;
        m[6] = 1.0f;
        m[12] = -g_cover.cx[k];
        m[13] = g_cover.cz[k];
        m[14] = -g_cover.top[k];
        m[15] = 1.0f;
        ortho_matrix(-R, R, -R, R, 0.0f, 2.0f * R, P);
        /* The box: its four sides and its floor. */
        memset(&fr, 0, sizeof(fr));
        fr.n[0][0] = 1.0f;
        fr.d[0] = -(g_cover.cx[k] - R);
        fr.n[1][0] = -1.0f;
        fr.d[1] = g_cover.cx[k] + R;
        fr.n[2][2] = 1.0f;
        fr.d[2] = -(g_cover.cz[k] - R);
        fr.n[3][2] = -1.0f;
        fr.d[3] = g_cover.cz[k] + R;
        fr.n[4][1] = 1.0f;
        fr.d[4] = -(g_cover.top[k] - 2.0f * R);
        g_live_fr = fr;
        memcpy(g_view_mv, m, sizeof(g_view_mv));
        memcpy(g_ffp_view, m, sizeof(g_ffp_view));
        g_cur_mv = g_view_mv;
        g_mv_serial++;
        gfx_car_cover_begin(k, P);
        gfx_basic_modelview(m);
        gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
        gfx_basic_lighting(0);
        gfx_depth_write(1);
        gfx_depth_func(GFX_LESS);
        gfx_blend(0);
        g_cover.drawing = k + 1;
        {
            unsigned was = g_cover.cars_in[k];
            cars(ctx);
            /* A ring with no car: not read (its map cleared, nothing over it). */
            g_cover.on[k] = k == 0 || g_cover.cars_in[k] != was;
        }
        g_cover.drawing = 0;
        shader_unbind();
        gfx_basic_alpha_test(0, 0.0f);
        gfx_cull(0);
        gfx_car_cover_end();
    }
    spin_caster_pass(0);
    shader_caster_pass(0);
    memcpy(g_view_mv, saved_mv, sizeof(g_view_mv));
    memcpy(g_ffp_view, saved_ffp, sizeof(g_ffp_view));
    memcpy(g_live_eye, saved_eye, sizeof(g_live_eye));
    g_cur_mv = saved_cur;
    g_mv_serial++;
    g_live_fr = saved_fr;
    g_live_on = saved_on;
    g_in_mirror = saved_mirror;
    g_run_mask = saved_mask;
    gfx_basic_modelview(g_ffp_view);
    gfx_basic_lighting(1);
    for (k = 0; k < maps; k++) g_cover.on[k] = g_cover.on[k] && gfx_car_cover_tex(k) != 0;
    g_cover.us += prof_now() - t0;
    g_cover.frames++;
}

/* ~Wet Reflections: the main view being drawn (its view and projection), and the last copies of the screen with the
   camera they were drawn from, the frame they were taken in, their place in the screen. */
static struct {
    float view[16], proj[16];
    int have;
    float pview[16], pproj[16], rview[4];
    unsigned color, depth, frame, now, now_frame;
    int sw, sh;
    uint64_t us;
    unsigned copies;
} g_hist;

/* A 4 x 4 matrix inverted (column-major); 0 when it has none. */
static int mat4_invert(const float m[16], float out[16]) {
    float a[16], d;
    int i;
    a[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    a[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    a[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    a[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    a[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    a[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    a[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    a[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    a[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    a[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    a[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    a[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    a[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    a[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    a[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    a[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    d = m[0] * a[0] + m[1] * a[4] + m[2] * a[8] + m[3] * a[12];
    if (fabsf(d) < 1e-30f) return 0;
    for (i = 0; i < 16; i++) out[i] = a[i] / d;
    return 1;
}

/* ~Wet Mirror View: the wet ground's own view's field past the main view's (the tangents of its half angles times
   this: the rays a sloping or cambered ground bends), its picture's side to the screen's (half: what a wet, rough
   mirror shows), the share of its half side over which its edges fade. */
#define WV_GUARD 1.15f
#define WV_SCALE 0.5f
#define WV_EDGE 0.08f

/* ~Directional Light (gfx.h GfxSceneLight, sky.h sky_dir_light): the light every view's programs read, made once a
   frame from the scene's ambient and sun as drawn (the sun toward sun_dir, world). */
static void scene_light_params(const float sun_dir[3]) {
    static GfxSceneLight l;
    static unsigned frame;
    static int made;
    if (!made || frame != gfx_frame_number()) {
        memset(&l, 0, sizeof(l));
        sky_dir_light(sun_dir, g_scene.ambient, g_scene.light_color, &l.on, l.sun, l.cube);
        frame = gfx_frame_number();
        made = 1;
    }
    gfx_scene_light_set(&l);
}

/* The main view's reading of the cascades and of the clouds' map (track_draw, before its frame): the world's maps
   turned to its eye space (view: world -> eye, a rigid turn). Any other view reads none. */
static void sun_view_params(const float view[16]) {
    GfxSunShadow s;
    float inv[16], cloud[16];
    unsigned cloud_tex = 0;
    int k, j, have_cloud = sky_cloud_shadow(cloud, &cloud_tex), wet = port_on(PORT_WET_TRACK_LOOK);
    memcpy(g_hist.view, view, sizeof(g_hist.view));
    glview_projection(g_hist.proj);
    g_hist.have = 1;
    if (!g_sun.on && !have_cloud && !wet) {
        GfxSunShadow z;
        memset(&z, 0, sizeof(z));
        gfx_sun_shadow_set(&z);
        return;
    }
    memset(&s, 0, sizeof(s));
    /* eye -> world: the transpose of the turn, and the eye's place. */
    memset(inv, 0, sizeof(inv));
    for (k = 0; k < 3; k++)
        for (j = 0; j < 3; j++) inv[k * 4 + j] = view[j * 4 + k];
    for (j = 0; j < 3; j++) inv[12 + j] = -(view[12] * view[j * 4] + view[13] * view[j * 4 + 1] + view[14] * view[j * 4 + 2]);
    inv[15] = 1.0f;
    if (g_sun.on) {
        /* the eye's inverse in double, the cascades' matrices composed in double (the world's large coordinates cancel
           there: the map's coordinates of a point stay put to a hundredth of a texel as the camera moves) */
        double invd[16], md[16];
        for (j = 0; j < 16; j++) invd[j] = inv[j];
        for (j = 0; j < 3; j++)
            invd[12 + j] = -((double)view[12] * view[j * 4] + (double)view[13] * view[j * 4 + 1] + (double)view[14] * view[j * 4 + 2]);
        for (k = 0; k < GFX_SUN_CASCADES; k++) {
            mat4_mul_d(g_sun.world[k], invd, md);
            for (j = 0; j < 16; j++) s.m[k][j] = (float)md[j];
            s.radius[k] = g_sun.radius[k];
            s.depth[k] = g_sun.depth[k];
        }
        s.k[0] = g_test_sun_read ? 1.0f : 0.0f;
        /* The sun's angular diameter (~Dynamic Shadow Sun Size, the real sun's 0.53 degrees): the penumbra a blocker
           gives at its height over the receiver; the smallest filter (~Dynamic Shadow Filter). */
        {
            float sun = port_value(PORT_DYNAMIC_SHADOW_SUN), filt = port_value(PORT_DYNAMIC_SHADOW_FILTER);
            sun = sun < 0.0f ? 0.0f : sun > 5.0f ? 5.0f : sun;
            s.k[1] = sun * 0.017453293f;
            s.filt[0] = filt < 0.5f ? 0.5f : filt > 3.0f ? 3.0f : filt;
            /* the cascades' side and their maps' (the margin of the kept maps: track_sun_shadows) */
            s.filt[1] = (float)g_sun.made;
            s.filt[2] = (float)g_sun.mside;
        }
        s.k[2] = g_sun.strength;
        s.k[3] = 0.8f;
    }
    if (have_cloud) {
        mat4_mul(cloud, inv, s.cloud);
        s.cl[0] = 1.0f;
        s.cloud_tex = cloud_tex;
        /* ~True Cloud Shadows: the sun's disc on the clouds' map (sky.h sky_cloud_shadow_penumbra) */
        s.cl[3] = sky_cloud_shadow_penumbra();
    }
    {
        float fade = port_value(PORT_SHADOW_LIGHTMAPS);
        s.cl[1] = fade < 0.0f ? 0.0f : fade > 1.0f ? 1.0f : fade;
    }
    /* the mods' light of the day in their c1 (vk_hlsl.c day_uses): the scene's, not the sun's share at the pixel */
    s.cl[2] = sky_day_scale();
    if (wet) {
        /* The wet look (~Wet Track Look): the dry line's wetness and the rain; its drops' rings on the scene's time
           (sky.h sky_scene_clock: a replay's own, so that they stand still at its pause as the splashes do; until 27
           November 2026 the frames' time, on which the rings went on in a paused replay). */
        s.wet[0] = weather_wet_on();
        s.wet[1] = weather_rain();
        s.wet[2] = (float)fmod(sky_scene_clock(), 1000.0);
        s.wet[3] = s.wet[0] > 0.01f || s.wet[1] > 0.0f || (port_on(PORT_PUDDLES) && water_any()) || water_surface_any() ? 1.0f : 0.0f;
    }
    for (k = 0; k < 3; k++) {
        s.cam[k] = inv[12 + k];
        s.sunc[k] = g_scene.light_color[k];
    }
    if (!mat4_invert(g_hist.proj, s.iproj)) memset(s.iproj, 0, sizeof(s.iproj));
    if (wet && s.wet[3] > 0.5f) {
        int sw, sh;
        gfx_screen_size(&sw, &sh);
        /* ~Wet Reflections: the last frame's copies, when taken in the frame just before at this screen's size. */
        if (port_on(PORT_WET_REFLECTIONS) && g_hist.depth && g_hist.frame + 1 == gfx_frame_number() && sw == g_hist.sw && sh == g_hist.sh) {
            float pv[16];
            mat4_mul(g_hist.pproj, g_hist.pview, pv);
            mat4_mul(pv, inv, s.reproj);
            s.refl[0] = 1.0f;
            s.refl[1] = g_hist.pproj[10];
            s.refl[2] = g_hist.pproj[14];
            s.refl[3] = 1.0f;
            memcpy(s.rview, g_hist.rview, sizeof(s.rview));
            s.hist_color = g_hist.color;
            s.hist_depth = g_hist.depth;
        }
        /* ~Wet Mirror View: the wet ground's own view, drawn this frame before this view (track_wet_view) */
        if (port_on(PORT_WET_REFLECTIONS) && g_wv.on && g_wv.frame == gfx_frame_number() && g_wv.color && g_wv.depth) {
            float pv[16];
            mat4_mul(g_wv.proj, g_wv.view, pv);
            mat4_mul(pv, inv, s.mirror);
            s.mref[0] = 1.0f;
            s.mref[1] = g_wv.proj[10];
            s.mref[2] = g_wv.proj[14];
            s.mref[3] = WV_EDGE;
            s.mirror_color = g_wv.color;
            s.mirror_depth = g_wv.depth;
        }
        /* ~Puddles: the map's water (~Standing Water; its textures below) */
        sky_puddle_params(s.puddle);
        /* the lamps' glints on the wet ground (the head lamps' are the beams' own with ~Beam Light, lights.c); a pair's
           two lamps each with its share of the colour */
        {
            LightsLamp lp[GFX_LAMPS];
            int n = lights_lamps_some(s.cam, lp, GFX_LAMPS, !lights_beam_light());
            for (k = 0; k < n; k++) {
                for (j = 0; j < 3; j++) {
                    s.lamp[k][j] = view[j] * lp[k].pos[0] + view[4 + j] * lp[k].pos[1] + view[8 + j] * lp[k].pos[2] + view[12 + j];
                    s.lamp2[k][j] = view[j] * lp[k].pos2[0] + view[4 + j] * lp[k].pos2[1] + view[8 + j] * lp[k].pos2[2] + view[12 + j];
                    s.lampd[k][j] = view[j] * lp[k].dir[0] + view[4 + j] * lp[k].dir[1] + view[8 + j] * lp[k].dir[2];
                }
                s.lamp2[k][3] = lp[k].pair ? 1.0f : 0.0f;
                s.lamp[k][3] = lp[k].head ? 60.0f : 25.0f;
                s.lampd[k][3] = lp[k].cosine;
                s.lampc[k][0] = lp[k].head ? 1.0f : 1.0f;
                s.lampc[k][1] = lp[k].head ? 0.93f : 0.07f;
                s.lampc[k][2] = lp[k].head ? 0.8f : 0.04f;
                s.lampc[k][3] = lp[k].head ? 1.0f : 0.0f;
                if (!lp[k].head)
                    for (j = 0; j < 3; j++) s.lampc[k][j] *= lights_tail_glint();
                if (lp[k].pair)
                    for (j = 0; j < 3; j++) s.lampc[k][j] *= lp[k].share;
            }
            s.lamps = n;
        }
    }
    /* ~Standing Water's textures for ~Puddles and ~Rain Shelter (its roofs: the rain and the wet ground read them, wet
       or not) */
    {
        float pd[4];
        sky_puddle_params(pd);
        if (pd[0] > 0.0f || (port_on(PORT_RAIN_SHELTER) && water_roofs() > 0) || (wet && water_surface_present())) water_gpu_params(&s);
        if (!s.water_tex[0] || !s.water_tex[1]) {
            s.puddle[0] = 0.0f;
            s.dry[0] = 0.0f;
        } else {
            /* the codes' base, and the ponds' levels' unit (~Puddles: the water over a surface no higher than its level) */
            s.wroof[1] = water_roof_base();
            s.wroof[3] = WATER_LEVEL_STEP;
            if (port_on(PORT_RAIN_SHELTER) && water_roofs() > 0) {
                s.wroof[0] = 1.0f;
                s.wroof[2] = 0.05f;
            }
        }
    }
    /* ~Rain Car Shelter: the cars' cover maps drawn for this frame (track_car_cover); a ring without a car is not read,
       nor any map when the first is not there */
    for (k = 0; k < GFX_COVER_MAPS && g_cover.on[0]; k++) {
        if (!g_cover.on[k]) continue;
        s.cover[k][0] = g_cover.cx[k];
        s.cover[k][1] = g_cover.cz[k];
        s.cover[k][2] = 0.5f / g_cover.reach[k];
        s.cover_y[k][0] = g_cover.top[k];
        s.cover_y[k][1] = 2.0f * g_cover.reach[k];
        s.cover_y[k][2] = g_cover.texel[k];
        s.cover_y[k][3] = (float)g_cover.made[k];
        s.cover_tex[k] = gfx_car_cover_tex(k);
    }
    gfx_sun_shadow_set(&s);
}

unsigned track_scene_copy(float x, float y, float w, float h, int want_copy) {
    int on = port_on(PORT_WET_REFLECTIONS) && port_on(PORT_WET_TRACK_LOOK) && g_hist.have &&
             (weather_wet_on() > 0.01f || weather_rain() > 0.0f || (port_on(PORT_PUDDLES) && water_any()));
    unsigned color, depth = 0;
    uint64_t t0;
    g_hist.have = 0;
    if (!on && !want_copy) return 0;
    t0 = prof_now();
    color = gfx_screen_copy();
    if (on && color) depth = gfx_screen_depth_copy();
    g_hist.now = color;
    g_hist.now_frame = gfx_frame_number();
    if (depth) {
        gfx_screen_size(&g_hist.sw, &g_hist.sh);
        memcpy(g_hist.pview, g_hist.view, sizeof(g_hist.pview));
        memcpy(g_hist.pproj, g_hist.proj, sizeof(g_hist.pproj));
        g_hist.color = color;
        g_hist.depth = depth;
        g_hist.frame = gfx_frame_number();
        g_hist.rview[0] = x / (float)g_hist.sw;
        g_hist.rview[1] = ((float)g_hist.sh - (y + h)) / (float)g_hist.sh;
        g_hist.rview[2] = w / (float)g_hist.sw;
        g_hist.rview[3] = h / (float)g_hist.sh;
        g_hist.copies++;
    }
    g_hist.us += prof_now() - t0;
    return color;
}

float track_view_depth(float d) {
    float z = -g_hist.proj[10] * d + g_hist.proj[14], w = d;
    if (!g_hist.proj[15] && w > 0.0f) {
        float n = z / w;
        return n < -1.0f ? 0.0f : n > 1.0f ? 1.0f : (n + 1.0f) * 0.5f;
    }
    return 0.0f;
}

unsigned track_scene_copy_now(void) {
    return g_hist.now_frame == gfx_frame_number() ? g_hist.now : 0;
}

/* ~Wet Mirror View: the plane's height, the ground the main view looks at: where its axis of sight meets the ground
   (steps of a quarter from 2 m, within 300 m) or the ground under the eye, the lower of the two (a camera on a bank
   over the track, a road rising ahead); fallback where neither answers. */
static float wet_view_plane(const float eye[3], const float target[3], float fallback) {
    float d[3], l, t, gy, nrm[3], at = 1e9f;
    const TrackTerrain *ter = 0;
    int k;
    for (k = 0; k < 3; k++) d[k] = target[k] - eye[k];
    l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l > 1e-4f && d[1] < -0.01f * l) {
        for (k = 0; k < 3; k++) d[k] /= l;
        for (t = 2.0f; t < 300.0f; t *= 1.25f) {
            float p[3];
            for (k = 0; k < 3; k++) p[k] = eye[k] + d[k] * t;
            if (track_surface_mt(p[0], p[2], eye[1] + 1.0f, &gy, nrm, &ter) && p[1] <= gy) {
                at = gy;
                break;
            }
        }
    }
    if (track_surface_mt(eye[0], eye[2], eye[1], &gy, nrm, &ter) && gy < at) at = gy;
    return at < 1e8f ? at : fallback;
}

int track_wet_view(const float eye[3], const float target[3], const float *up, float fov_y, float near_plane, float far_plane, float lod,
                   float fallback, float w, float h, TrackExtra cars, void *ctx) {
    float e2[3], t2[3], u2[3], fy, plane;
    int tw, th, zone;
    uint64_t t0;
    g_wv.on = 0;
#ifdef __ANDROID__
    /* the GLES wet road does not depend on the PC's wet options */
    mf_refl_picture(0);
    if (!g_loaded) return 0;
#else
    if (!g_loaded || !port_on(PORT_WET_MIRROR_VIEW) || !port_on(PORT_WET_REFLECTIONS) || !port_on(PORT_WET_TRACK_LOOK)) return 0;
#endif
    if (!(weather_wet_on() > 0.01f || weather_rain() > 0.0f || (port_on(PORT_PUDDLES) && water_any()))) return 0;
    plane = wet_view_plane(eye, target, fallback);
    if (eye[1] - plane < 0.05f || w < 32.0f || h < 32.0f) return 0;
    t0 = prof_now();
    tw = (int)(w * WV_SCALE * WV_GUARD + 0.5f);
    th = (int)(h * WV_SCALE * WV_GUARD + 0.5f);
    if (tw > 2048 || th > 2048) {
        float k = 2048.0f / (float)(tw > th ? tw : th);
        tw = (int)((float)tw * k);
        th = (int)((float)th * k);
    }
    if (g_wv.t.w != tw || g_wv.t.h != th || !g_wv.t.tex) {
        glview_target_free(&g_wv.t);
        if (!glview_target_create(&g_wv.t, tw, th, GFX_TARGET_DEPTH | GFX_TARGET_WORLD)) {
            g_wv.fails++;
            return 0;
        }
    }
    /* the camera mirrored in the plane y = plane: its eye, its target and its up (the main view's frustum mirrored) */
    e2[0] = eye[0], e2[1] = 2.0f * plane - eye[1], e2[2] = eye[2];
    t2[0] = target[0], t2[1] = 2.0f * plane - target[1], t2[2] = target[2];
    if (up) u2[0] = up[0], u2[1] = -up[1], u2[2] = up[2];
    else u2[0] = 0.0f, u2[1] = -1.0f, u2[2] = 0.0f;
    fy = 2.0f * atanf(tanf(track_lens_fov(fov_y) * 0.5f * 3.14159265f / 180.0f) * WV_GUARD) * 180.0f / 3.14159265f;
    memcpy(g_wv.eye, eye, sizeof(g_wv.eye));
    g_wv.plane = plane;
    zone = gfx_gpu_zone(GFX_ZONE_REFLECTIONS);
    /* turned over sideways as the rear view's picture is: the rear view's pipelines (the same winding of the front faces
       on its target), made ahead at a load once the rear view has drawn the material (vk_prog.c, the keys known); the
       programs read it through its own projection, which holds the turn */
    glview_target_bind(&g_wv.t, 1);
    track_set_lens(fy, near_plane);
    track_set_view_range(far_plane, lod);
    /* the scenery's details at half their distances, as the rear view's (spec_perf: its LOD scale 0.5) */
    g_lod_mul *= 4.0f;
    track_set_camera_up(u2);
    g_wet_view = 1;
    track_draw(0, 0, (float)tw, (float)th, e2, t2, cars, ctx);
    g_wet_view = 0;
    g_wv.depth = gfx_target_depth_copy();
    g_wv.color = g_wv.t.tex;
    glview_target_bind(0, 0);
    gfx_gpu_zone(zone);
    g_wv.us += prof_now() - t0;
#ifdef __ANDROID__
    /* GLES2 has no depth copy here: the colour picture alone is the reflection */
    mf_refl_picture(g_wv.color);
    return 1;
#endif
    if (!g_wv.depth) {
        g_wv.fails++;
        return 0;
    }
    g_wv.on = 1;
    g_wv.frame = gfx_frame_number();
    g_wv.views++;
    return 1;
}

void track_wet_view_take(unsigned *views, unsigned *fails, double *ms, float *plane) {
    *views = g_wv.views;
    *fails = g_wv.fails;
    *ms = (double)g_wv.us / 1000.0;
    *plane = g_wv.plane;
    g_wv.views = g_wv.fails = 0;
    g_wv.us = 0;
}

/* ~Wet Track Look's lines (track.h): what draws a material for the wet look (shaders.h shader_wet_kind). */
static const char *wet_kind_name(int k) {
    return k == 1 ? "the port's program, the wet look read" : k == 2 ? "the port's unlit program, no wet look" : k == 3 ? "a mod's own shader, no wet look"
                                                                                                         : "no program, no wet look";
}

/* A batch of the fixed scene the wet look may draw on (not the sky's, not a moving object's). */
static int wet_batch(const Batch *b) {
    return b->mat >= 0 && b->mat < g_mat_count && !b->dyn && !b->cloud && !b->sky_dome && !b->sky_follow && !b->given_up && !g_mats[b->mat].r.sky;
}

void track_wet_survey(char *out, size_t cap) {
    int *n, i, kinds[4] = {0, 0, 0, 0}, mats = 0, batches = 0, shown = 0;
    size_t len;
    out[0] = 0;
    if (!g_mat_wet || !g_mat_count) return;
    n = calloc((size_t)g_mat_count, sizeof(int));
    if (!n) return;
    for (i = 0; i < g_batch_count; i++) {
        const Batch *b = &g_batches[i];
        if (wet_batch(b) && g_mat_wet[b->mat].road) n[b->mat]++;
    }
    for (i = 0; i < g_mat_count; i++) {
        if (!n[i]) continue;
        mats++;
        batches += n[i];
        kinds[shader_wet_kind(&g_mats[i].r) & 3] += n[i];
    }
    snprintf(out, cap, "wet: the track's roads (the materials its TDF's paved and legal blocks name: the wet look takes them as asphalt whatever their colour) drawn by %d materials in %d batches: %d batches by the port's programs that read the wet look, %d by its unlit ones, %d by a mod's own shader, %d without a program",
             mats, batches, kinds[1], kinds[2], kinds[3], kinds[0]);
    /* the most drawn first, then those that do not read the wet look */
    for (;;) {
        int best = -1;
        for (i = 0; i < g_mat_count; i++) {
            if (n[i] > 0 && (best < 0 || n[i] > n[best] || (n[i] == n[best] && shader_wet_kind(&g_mats[i].r) != 1 && shader_wet_kind(&g_mats[best].r) == 1)))
                best = i;
        }
        if (best < 0) break;
        len = strlen(out);
        if (shown >= 8) {
            snprintf(out + len, cap > len ? cap - len : 0, "; and %d more", mats - shown);
            break;
        }
        snprintf(out + len, cap > len ? cap - len : 0, "%s %s (%s, %s, %d batches)", shown ? ";" : ":", g_mat_wet[best].name, g_mat_wet[best].shader,
                 wet_kind_name(shader_wet_kind(&g_mats[best].r)), n[best]);
        n[best] = -1;
        shown++;
    }
    free(n);
}

int track_wet_ground(float x, float y, float z, char *out, size_t cap) {
    int i, found[3], nf = 0, pass;
    size_t len;
    out[0] = 0;
    if (!g_mat_wet) return 0;
    /* the roads first, then any other material */
    for (pass = 0; pass < 2 && nf < 3; pass++) {
        for (i = 0; i < g_batch_count && nf < 3; i++) {
            const Batch *b = &g_batches[i];
            int k, seen = 0;
            if (!wet_batch(b) || (pass == 0) != (g_mat_wet[b->mat].road != 0)) continue;
            if (x < b->lo[0] || x > b->hi[0] || z < b->lo[2] || z > b->hi[2] || y < b->lo[1] - 0.5f || y > b->hi[1] + 0.5f) continue;
            for (k = 0; k < nf; k++) seen |= found[k] == b->mat;
            if (!seen) found[nf++] = b->mat;
        }
    }
    for (i = 0; i < nf; i++) {
        const TMatWet *w = &g_mat_wet[found[i]];
        len = strlen(out);
        snprintf(out + len, cap > len ? cap - len : 0, "%s%s (%s%s, %s)", i ? ", " : "", w->name, w->road ? "a road of the TDF, " : "", w->shader,
                 wet_kind_name(shader_wet_kind(&g_mats[found[i]].r)));
    }
    return nf;
}

void track_sun_prof_line(char *out, size_t cap) {
    double f = g_sun.frames ? 1000.0 * (double)g_sun.frames : 1.0;
    int k;
    size_t n;
    snprintf(out, cap, "prof sun shadows: %s, %u frames with cascades, processor %.3f ms a frame (the %d cascades' draws:", g_sun.made > 0 ? "on" : "off",
             g_sun.frames, (double)g_sun.us / f, GFX_SUN_CASCADES);
    for (k = 0; k < GFX_SUN_CASCADES; k++) {
        n = strlen(out);
        snprintf(out + n, cap > n ? cap - n : 0, " %.3f", (double)g_sun.us_k[k] / f);
        g_sun.us_k[k] = 0;
    }
    /* each map kept or drawn whole (why: the eye left its margin, the sun turned, its fixed lots changed, the moving
       casters covered a third of it, the start), the rectangles drawn again a kept frame and their share of the map */
    n = strlen(out);
    snprintf(out + n, cap > n ? cap - n : 0, "; kept / drawn whole (eye, sun, lots, moving, start), rectangles a kept frame (share):");
    for (k = 0; k < GFX_SUN_CASCADES; k++) {
        double side = g_sun.mside > 0 ? (double)g_sun.mside : 1.0;
        n = strlen(out);
        snprintf(out + n, cap > n ? cap - n : 0, " %u/%u (%u %u %u %u %u) %.1f (%.2f%%)", g_sk[k].kept, g_sk[k].drawn, g_sk[k].why[0], g_sk[k].why[1], g_sk[k].why[2],
                 g_sk[k].why[3], g_sk[k].why[4], g_sk[k].kept ? (double)g_sk[k].rects / g_sk[k].kept : 0.0,
                 g_sk[k].kept ? 100.0 * g_sk[k].rect_texels / ((double)g_sk[k].kept * side * side) : 0.0);
        g_sk[k].kept = g_sk[k].drawn = g_sk[k].rects = 0;
        g_sk[k].rect_texels = 0.0;
        memset(g_sk[k].why, 0, sizeof(g_sk[k].why));
    }
    n = strlen(out);
    snprintf(out + n, cap > n ? cap - n : 0,
             "); wet reflections' copies %u (%.3f ms each); the cars' cover maps %u frames (%.3f ms each; cars drawn %.1f %.1f %.1f a frame "
             "into the maps of %.0f, %.0f and %.0f m, %.1f left out of sight, %.1f left to the map before)",
             g_hist.copies, g_hist.copies ? (double)g_hist.us / 1000.0 / (double)g_hist.copies : 0.0, g_cover.frames,
             g_cover.frames ? (double)g_cover.us / 1000.0 / (double)g_cover.frames : 0.0,
             g_cover.frames ? (double)g_cover.cars_in[0] / (double)g_cover.frames : 0.0,
             g_cover.frames ? (double)g_cover.cars_in[1] / (double)g_cover.frames : 0.0,
             g_cover.frames ? (double)g_cover.cars_in[2] / (double)g_cover.frames : 0.0, (double)g_cover.reach[0], (double)g_cover.reach[1],
             (double)g_cover.reach[2], g_cover.frames ? (double)g_cover.cars_out / (double)g_cover.frames : 0.0,
             g_cover.frames ? (double)g_cover.cars_inner / (double)g_cover.frames : 0.0);
    g_sun.us = 0;
    g_sun.frames = 0;
    g_hist.us = 0;
    g_hist.copies = 0;
    g_cover.us = 0;
    g_cover.frames = 0;
    memset(g_cover.cars_in, 0, sizeof(g_cover.cars_in));
    g_cover.cars_out = g_cover.cars_inner = 0;
}

/* ---- the sky: SKYBOXI and its children, the day factor J, the clouds, the domes (spec_ciel.md) ----
   Once a frame the game puts SKYBOXI over the main camera (x and z times Skybox Positioning), raises its CLOUDS,
   CLOUDSNY and CLOUDRNY with the camera's height, writes the clouds' alpha and texture coordinates into their vertices,
   then the grey of J into the colours of the first meshes of SKYBOXI, CLOUDS and the clouds. The port keeps the
   vertices of those meshes (a few hundred to a few thousand) and writes them again when what they hold changes. */

static const char *const k_dome_name[4] = {"SUNRISE", "DAY", "SUNSET", "NIGHT"};
static int g_sky_first = 1, g_sky_grey = -1, g_sky_grey_pub = 0, g_sky_blend, g_sky_box_ok, g_sky_box_entry = -1;
static float g_sky_n_set = -1.0f, g_sky_n_pub, g_sky_P = 1.0f, g_sky_xmin, g_sky_xmax;
/* The port's dynamic sky (sky.h): the SKY instance's record under SKYBOXI, its batches drawn by the sky's program
   (g_dyn_sky: the program and its noise were made at the load), the dome's distance and the ground's height. */
static int g_sky_dome_rec = -1, g_dyn_sky, g_dyn_domes;
static float g_dyn_dome_dist = 1500.0f, g_dyn_ground;
static double g_sky_t_done;
static float g_sky_mv[16], g_sky_day_pivot[3];

/* A block of the SCN the sky's search may reach: SKYBOXI anywhere and everything under one, the top-level instances
   named CLOUDSNY... or CLOUDRNY... and what is under them. An instance named SKY anywhere is noted (3.3). */
static int sky_rec_open(const char *name, int parent, int top) {
    int r;
    if (strcasecmp(name, "SKY") == 0) g_sky_named = 1;
    if (parent < 0 && strcasecmp(name, "SKYBOXI") != 0 && !(top && (strncasecmp(name, "CLOUDSNY", 8) == 0 || strncasecmp(name, "CLOUDRNY", 8) == 0)))
        return -1;
    if (!g_srec) g_srec = calloc(SKY_RECS, sizeof(SkyRec));
    if (!g_srec || g_srec_n >= SKY_RECS) return -1;
    r = g_srec_n++;
    str_copy(g_srec[r].name, sizeof(g_srec[r].name), name);
    g_srec[r].parent = parent;
    g_srec[r].top = top;
    g_srec[r].close = -1;
    return r;
}

static int sky_rec_under(int r, int anc) {
    for (; r >= 0; r = g_srec[r].parent)
        if (r == anc) return 1;
    return 0;
}

/* The game's search by name (sub_5D3370 as a landmark): the instance whose block closes first, under `under` (not
   itself) or anywhere (-1). */
static int sky_find(const char *name, int under) {
    int i, best = -1;
    for (i = 0; i < g_srec_n; i++) {
        const SkyRec *s = &g_srec[i];
        if (s->close < 0 || strcasecmp(s->name, name) != 0) continue;
        if (under >= 0 && (i == under || !sky_rec_under(s->parent, under))) continue;
        if (best < 0 || s->close < g_srec[best].close) best = i;
    }
    return best;
}

static int sky_entry_add(int kind, int rec, int dome) {
    SkyEntry *e;
    if (rec < 0 || g_skye_n >= SKY_ENTRIES) return -1;
    e = &g_skye[g_skye_n];
    memset(e, 0, sizeof(*e));
    e->kind = kind;
    e->rec = rec;
    e->dome = dome;
    e->first_req = e->v0_batch = e->v0_vert = -1;
    e->hidden = kind == SKYE_CLOUDY;
    return g_skye_n++;
}

/* After the SCN: the game's instances (2.1, 3, 4.1) and each mesh's role. */
static void sky_resolve(MeshReq *reqs, int count) {
    int i, e, box, clouds = -1, sny = -1, rny = -1;
    g_skye_n = 0;
    g_sky_box_entry = -1;
    g_sky_day_rec = -1;
    box = g_srec ? sky_find("SKYBOXI", -1) : -1;
    g_sky_box_rec = box;
    if (box >= 0) {
        clouds = sky_find("CLOUDS", box);
        sny = sky_find("CLOUDSNY", box);
        rny = sky_find("CLOUDRNY", box);
    }
    /* The port's dynamic sky (sky.h) draws on the dome of the SKY instance under SKYBOXI (each track's own). */
    g_sky_dome_rec = box >= 0 ? sky_find("SKY", box) : -1;
    /* J's list in the game's order: SKYBOXI, CLOUDS, then the clouds' lists (the one under SKYBOXI first, then the
       top-level instances by their names' beginnings). */
    sky_entry_add(SKYE_J, box, 0);
    sky_entry_add(SKYE_J, clouds, 0);
    g_sky_box_entry = sky_entry_add(SKYE_SNY, sny, 0);
    for (i = 0; i < g_srec_n; i++)
        if (g_srec[i].top && strncasecmp(g_srec[i].name, "CLOUDSNY", 8) == 0) sky_entry_add(SKYE_SNY, i, 0);
    sky_entry_add(SKYE_RNY, rny, 0);
    for (i = 0; i < g_srec_n; i++)
        if (g_srec[i].top && strncasecmp(g_srec[i].name, "CLOUDRNY", 8) == 0) sky_entry_add(SKYE_RNY, i, 0);
    if (box >= 0) {
        for (i = 0; i < 4; i++) {
            int r = sky_find(k_dome_name[i], box);
            sky_entry_add(SKYE_DOME, r, i);
            if (i == 1 && r >= 0) {
                g_sky_day_rec = r;
                memcpy(g_sky_day_pivot, g_srec[r].pos, sizeof(g_sky_day_pivot));
            }
        }
        sky_entry_add(SKYE_CLOUDY, sky_find("CLOUDY", box), 0);
    }
    for (i = 0; i < count; i++) {
        MeshReq *q = &reqs[i];
        int r = q->sky_rec, a;
        q->sky_follow = q->sky_first = 0;
        q->sky_own = q->sky_under = -1;
        q->sky_dome = (uint8_t)(g_sky_dome_rec >= 0 && sky_rec_under(r, g_sky_dome_rec));
        if (r < 0) continue;
        if (box >= 0 && sky_rec_under(r, box)) {
            q->sky_follow = SKY_XZ;
            if ((clouds >= 0 && sky_rec_under(r, clouds)) || (sny >= 0 && sky_rec_under(r, sny)) || (rny >= 0 && sky_rec_under(r, rny))) q->sky_follow |= SKY_Y;
            if (g_sky_day_rec >= 0 && sky_rec_under(r, g_sky_day_rec)) q->sky_follow |= SKY_DAYROT;
        }
        for (e = 0; e < g_skye_n; e++) {
            if (g_skye[e].rec != r) continue;
            q->sky_own = (int8_t)e;
            if (g_skye[e].first_req < 0) {
                g_skye[e].first_req = i;
                q->sky_first = 1;
            }
            break;
        }
        for (a = r; a >= 0 && q->sky_under < 0; a = g_srec[a].parent)
            for (e = 0; e < g_skye_n; e++)
                if ((g_skye[e].kind == SKYE_SNY || g_skye[e].kind == SKYE_RNY) && g_skye[e].rec == a) {
                    q->sky_under = (int8_t)e;
                    break;
                }
    }
}

/* The place its instance's Pos gives a mesh (spec_scene_reflets 2: the pose that replaced the GMT's own), 0 without:
   what the sky's meshes are measured from (spec_ciel 4.1). */
static float req_place(const MeshReq *req, int k) {
    return req->posed ? req->pose[9 + k] : 0.0f;
}

/* Port tool, the journal: what of SKYBOXI follows the camera besides the SKY dome (the distant scenery, the horizon,
   the clouds' layers; sky_loaded's "sky: SKYBOXI's own meshes" line): each mesh's file, its materials, their base maps
   and blending, and how high its vertices stand over the ground seen from the camera (degrees), which tells a layer
   overhead from the scenery at the horizon. The vertices' heights and distances are kept until that line. */
#define SKY_NOTES 16
static struct {
    char what[320];
    float *yr; /* (height, horizontal distance) a vertex */
    int n;
} g_sky_note[SKY_NOTES];
static int g_sky_note_n;

static void sky_note_mesh(const GmtMesh *mesh, const MeshReq *req) {
    int i, v, n = 0, k;
    size_t at;
    if (g_sky_note_n >= SKY_NOTES) return;
    for (i = 0; i < mesh->prim_count; i++) n += mesh->prims[i].vcount;
    k = g_sky_note_n++;
    at = (size_t)snprintf(g_sky_note[k].what, sizeof(g_sky_note[k].what), "%s/%s", req->name, req->file);
    for (i = 0; i < mesh->material_count && at + 48 < sizeof(g_sky_note[k].what); i++) {
        const GmtMaterial *m = &mesh->materials[i];
        at += (size_t)snprintf(g_sky_note[k].what + at, sizeof(g_sky_note[k].what) - at, "%s %s (%s, blend %d/%d)", i ? "," : ":", m->name,
                               m->texture[0] ? m->texture : "no map", m->src_blend, m->dst_blend);
    }
    if (i < mesh->material_count && at < sizeof(g_sky_note[k].what))
        snprintf(g_sky_note[k].what + at, sizeof(g_sky_note[k].what) - at, " and %d more", mesh->material_count - i);
    g_sky_note[k].yr = n > 0 && n <= 65536 ? malloc((size_t)n * 2 * sizeof(float)) : 0;
    g_sky_note[k].n = 0;
    if (!g_sky_note[k].yr) return;
    for (i = 0; i < mesh->prim_count; i++)
        for (v = 0; v < mesh->prims[i].vcount; v++) {
            const float *p = &mesh->prims[i].verts[(size_t)v * 8];
            g_sky_note[k].yr[g_sky_note[k].n * 2] = p[1];
            g_sky_note[k].yr[g_sky_note[k].n * 2 + 1] = sqrtf(p[0] * p[0] + p[2] * p[2]);
            g_sky_note[k].n++;
        }
}

/* The line, at the load's end (the ground's height known), and the notes let go. */
static void sky_notes_said(float ground) {
    char line[2400];
    size_t at;
    int k, i;
    at = (size_t)snprintf(line, sizeof(line), "sky: SKYBOXI's own meshes (drawn as the game draws them, over the dome): %d", g_sky_note_n);
    for (k = 0; k < g_sky_note_n && at < sizeof(line); k++) {
        float lo = 90.0f, hi = -90.0f, rlo = 1e9f, rhi = 0.0f;
        for (i = 0; i < g_sky_note[k].n; i++) {
            float y = g_sky_note[k].yr[i * 2] - ground, r = g_sky_note[k].yr[i * 2 + 1];
            float e = atan2f(y, r) * 57.29578f;
            lo = fminf(lo, e);
            hi = fmaxf(hi, e);
            rlo = fminf(rlo, r);
            rhi = fmaxf(rhi, r);
        }
        at += (size_t)snprintf(line + at, sizeof(line) - at, "; %s, %d vertices %.0f..%.0f m away from %.1f to %.1f deg", g_sky_note[k].what,
                               g_sky_note[k].n, (double)(g_sky_note[k].n ? rlo : 0.0f), (double)rhi, (double)(g_sky_note[k].n ? lo : 0.0f),
                               (double)(g_sky_note[k].n ? hi : 0.0f));
        free(g_sky_note[k].yr);
        g_sky_note[k].yr = 0;
    }
    g_sky_note_n = 0;
    glview_log(line);
}

/* Port tool "skylayers=M" (the dynamic sky's pictures, sky.c sky_test_layers): bit 1 leaves SKYBOXI's own meshes out
   (all but the SKY dome), whatever draws the dome. */
static int g_sky_test_hide;
void track_test_sky_layers(int mask) {
    g_sky_test_hide = mask;
}

/* A mesh being read: the SKY material and the domes' materials (searched by name in the whole scene, 3.3), and the
   x span of the CLOUDSNY under SKYBOXI, in its meshes' frame (4.1). */
static void sky_adopt(const GmtMesh *mesh, const MeshReq *req, const int *mat_ids) {
    int i, k;
    for (i = 0; i < mesh->material_count; i++) {
        const char *n = mesh->materials[i].name;
        if (mat_ids[i] < 0) continue;
        if (strcasecmp(n, "SKY") == 0 && !g_sky_mat_named) {
            g_sky_mat_named = 1;
            g_sky_mat = mat_ids[i];
        }
        for (k = 0; k < 4; k++)
            if (g_dome_mat[k] < 0 && strcasecmp(n, k_dome_name[k]) == 0) g_dome_mat[k] = mat_ids[i];
    }
    if (req->sky_follow && !req->sky_dome) sky_note_mesh(mesh, req);
    if (req->sky_own >= 0 && req->sky_own == g_sky_box_entry) {
        for (i = 0; i < mesh->prim_count; i++) {
            const GmtPrim *p = &mesh->prims[i];
            int v;
            for (v = 0; v < p->vcount; v++) {
                float x = p->verts[(size_t)v * 8] - req_place(req, 0);
                if (!g_sky_box_ok || x < g_sky_xmin) g_sky_xmin = x;
                if (!g_sky_box_ok || x > g_sky_xmax) g_sky_xmax = x;
                g_sky_box_ok = 1;
            }
        }
    }
}

static SkyLive *sky_live_of(int batch) {
    int i;
    for (i = 0; i < g_skyl_n; i++)
        if (g_skyl[i].batch == batch) return &g_skyl[i];
    return 0;
}

/* A batch of a sky entry's mesh: its vertices are kept when the sky writes them (the first mesh of J's list and of the
   clouds, the clouds' groups of their own material), and where the mesh's vertex 0 went. */
static void sky_adopt_batch(Batch *b, const MeshReq *req, int v0, const char *mat_name) {
    const SkyEntry *e = req->sky_own >= 0 ? &g_skye[req->sky_own] : 0;
    int first = e && req->sky_first && e->kind <= SKYE_RNY;
    int scroll = e && ((e->kind == SKYE_SNY && strcasecmp(mat_name, "CLOUDSNY") == 0) || (e->kind == SKYE_RNY && strcasecmp(mat_name, "CLOUDRNY") == 0))
                     ? e->kind - SKYE_J
                     : 0;
    int index = (int)(b - g_batches);
    SkyLive *l;
    if (e && req->sky_first && v0 >= 0 && g_skye[req->sky_own].v0_batch < 0) {
        g_skye[req->sky_own].v0_batch = index;
        g_skye[req->sky_own].v0_vert = v0;
    }
    if (!first && !scroll) return;
    l = sky_live_of(index);
    if (!l) {
        if (g_skyl_n >= SKY_LIVE) return;
        l = &g_skyl[g_skyl_n++];
        memset(l, 0, sizeof(*l));
        l->batch = index;
        l->lx = req_place(req, 0);
    }
    l->first |= (uint8_t)first;
    if (scroll) l->scroll = (uint8_t)scroll;
}

/* At the upload: a kept batch's vertices, copied out of the lots' blocks (they go back to the heap). */
static int sky_keep(Batch *b, size_t stride) {
    SkyLive *l = sky_live_of((int)(b - g_batches));
    const RMat *r = &g_mats[b->mat].r;
    if (!l || l->cpu || !b->data || !b->vcount) return 0;
    l->cpu = malloc((size_t)b->vcount * stride);
    if (!l->cpu) return 0;
    memcpy(l->cpu, b->data, (size_t)b->vcount * stride);
    l->stride = (int)stride;
    l->vcount = b->vcount;
    l->col = rvert_color_at(r);
    l->uv = rvert_uv0_at(r);
    return 1;
}

static int sky_list_cmp(const void *a, const void *b) {
    int ca = order_class(&g_batches[*(const int *)a]), cb = order_class(&g_batches[*(const int *)b]);
    if (ca != cb) return ca < cb ? -1 : 1;
    return by_program(a, b);
}

static void sky_list_build(void) {
    int i;
    free(g_sky_list);
    g_sky_list = xmalloc((size_t)(g_batch_count + 1) * sizeof(int));
    g_sky_list_n = 0;
    g_sky_far_seen = 0.0f;
    for (i = 0; i < g_batch_count; i++) {
        const Batch *b = &g_batches[i];
        float d = 0.0f;
        int k;
        if (!b->icount || !b->sky_follow) continue;
        g_sky_list[g_sky_list_n++] = i;
        for (k = 0; k < 3; k++) {
            float m = fmaxf(fabsf(b->lo[k]), fabsf(b->hi[k]));
            d += m * m;
        }
        if (sqrtf(d) > g_sky_far_seen) g_sky_far_seen = sqrtf(d);
    }
    if (g_sky_list_n > 1) qsort(g_sky_list, (size_t)g_sky_list_n, sizeof(int), sky_list_cmp);
}

/* ~Sky Track Clouds 0 under the dynamic sky's clouds (sky_dome_loaded): the track's painted cloud layers (the
   CLOUDSNY and CLOUDRNY entries, with what hangs under them) left out. */
static int g_sky_no_track_clouds;

/* Hidden by its cloud (with its children, 4.4), or a dome's or CLOUDY's own mesh (3.2, 3.3); a cloud layer of the
   track's under the dynamic sky with ~Sky Track Clouds 0. */
static int sky_hidden(const Batch *b) {
    if (b->sky_under >= 0 && (g_skye[b->sky_under].hidden || g_sky_no_track_clouds)) return 1;
    if (b->sky_own >= 0) {
        const SkyEntry *e = &g_skye[b->sky_own];
        if ((e->kind == SKYE_DOME || e->kind == SKYE_CLOUDY) && e->hidden) return 1;
    }
    return 0;
}

/* At each update of the time of day: J's grey and the smoothed clouds, for the drawing. */
static void sky_publish(void) {
    double H = fmod((double)weather_day_hours() * 3600.0, 86400.0);
    float h, J;
    if (H < 0) H += 86400.0;
    h = (float)H;
    /* J (3.1): 0 before 4:00, up to 1 at 6:00, 1 to 18:00, down to 0 at 20:00. */
    if (h < 14400.0f) J = 0.0f;
    else if (h < 21600.0f) J = (h - 14400.0f) * 0.00013888889f;
    else if (h < 64800.0f) J = 1.0f;
    else if (h < 72000.0f) J = (72000.0f - h) * 0.00013888889f;
    else J = 0.0f;
    g_sky_grey_pub = (int)lrintf(J * 255.0f);
    g_sky_n_pub = weather_clouds_smooth();
    g_sky_pub++;
}

/* A cloud's alpha in the colours of its first mesh's vertices: A when slope is 0 (A >= 0), else per vertex from its x
   in the front's span (4.4). */
static void sky_alpha(int e, int A, float base, float slope, int range[2]) {
    int i, v;
    float inv = g_sky_xmax > g_sky_xmin ? 1.0f / (g_sky_xmax - g_sky_xmin) : 0.0f;
    for (i = 0; i < g_skyl_n; i++) {
        SkyLive *l = &g_skyl[i];
        if (!l->cpu || !l->first || g_batches[l->batch].sky_own != e) continue;
        for (v = 0; v < l->vcount; v++) {
            uint8_t *p = l->cpu + (size_t)v * (size_t)l->stride;
            int a = A;
            if (A < 0) {
                float x, t;
                memcpy(&x, p, sizeof(x));
                t = (x - l->lx - g_sky_xmin) * inv * slope + base;
                a = t <= 1.0f ? (t >= 0.0f ? (int)(t * 254.0f + 0.5f) : 0) : 254;
            }
            p[l->col + 3] = (uint8_t)a;
            if (a < range[0]) range[0] = a;
            if (a > range[1]) range[1] = a;
        }
        l->dirty = 1;
    }
}

/* Once a frame at the drawing, as the game's order has it: the clouds (alpha and visibility when n moved, 4.4; their
   texture coordinates, 4.3), then J (3.1); the changed vertices go to the GPU again. */
static void sky_frame_vertices(void) {
    int e, i, nj = 0;
    uint64_t t0;
    if (!g_skyl_n && !g_skye_n) return;
    if (g_sky_done == g_sky_pub && !g_sky_first) return;
    t0 = prof_now();
    g_sky_done = g_sky_pub;
    if (g_sky_first || g_sky_n_pub != g_sky_n_set) {
        float n = g_sky_n_pub;
        int rs[2] = {255, -1}, rr[2] = {255, -1}, hs = -1, hr = -1;
        g_sky_n_set = n;
        for (e = 0; e < g_skye_n; e++) {
            SkyEntry *s = &g_skye[e];
            if (s->kind == SKYE_SNY) {
                double a1 = 1.0 - (double)n;
                int A = a1 >= 0.5 ? 254 : (int)(0.5 + (a1 + a1) * 254.0);
                if (A < 0) A = 0;
                sky_alpha(e, A, 0.0f, 0.0f, rs);
                s->hidden = A == 0;
                hs = s->hidden;
            } else if (s->kind == SKYE_RNY && g_sky_box_ok && g_sky_xmin < g_sky_xmax) {
                float hi = n, lo = n;
                if (g_sky_blend) {
                    hi = n + n;
                    lo = hi - 1.0f;
                }
                sky_alpha(e, -1, lo, hi - lo, rr);
                s->hidden = !(hi > 0.0f || lo > 0.0f);
                hr = s->hidden;
            }
        }
        if ((hs >= 0 || hr >= 0) && g_sky_said < 8) {
            /* The first changes of a load, for the log (port tool). */
            char line[200];
            g_sky_said++;
            snprintf(line, sizeof(line), "sky: clouds at n %.3f (Cloud Blend %d): CLOUDSNY alpha %d..%d%s, CLOUDRNY alpha %d..%d%s", n, g_sky_blend,
                     rs[0] > rs[1] ? 0 : rs[0], rs[1] < 0 ? 0 : rs[1], hs == 1 ? " hidden" : hs < 0 ? " (none)" : "", rr[0] > rr[1] ? 0 : rr[0],
                     rr[1] < 0 ? 0 : rr[1], hr == 1 ? " hidden" : hr < 0 ? " (none)" : "");
            glview_log(line);
        }
    }
    {
        double dt = g_sky_t_pub - g_sky_t_done;
        g_sky_t_done = g_sky_t_pub;
        for (i = 0; i < g_skyl_n && dt != 0.0; i++) {
            SkyLive *l = &g_skyl[i];
            float du, dv;
            int v;
            if (!l->cpu || !l->scroll) continue;
            du = (float)(g_sky_speed[l->scroll - 1][0] * dt);
            dv = (float)(g_sky_speed[l->scroll - 1][1] * dt);
            if (du == 0.0f && dv == 0.0f) continue;
            for (v = 0; v < l->vcount; v++) {
                float uv[2];
                uint8_t *p = l->cpu + (size_t)v * (size_t)l->stride + l->uv;
                memcpy(uv, p, sizeof(uv));
                uv[0] += du;
                uv[1] += dv;
                memcpy(p, uv, sizeof(uv));
            }
            l->dirty = 1;
        }
    }
    if (g_sky_first || g_sky_grey_pub != g_sky_grey) {
        g_sky_grey = g_sky_grey_pub;
        for (e = 0; e < g_skye_n && nj < 16; e++) {
            const SkyEntry *s = &g_skye[e];
            const SkyLive *z;
            uint8_t a0 = 255;
            if (s->kind > SKYE_RNY) continue;
            nj++;
            z = s->v0_batch >= 0 ? sky_live_of(s->v0_batch) : 0;
            if (z && z->cpu && s->v0_vert < z->vcount) a0 = z->cpu[(size_t)s->v0_vert * (size_t)z->stride + z->col + 3];
            for (i = 0; i < g_skyl_n; i++) {
                SkyLive *l = &g_skyl[i];
                int v;
                if (!l->cpu || !l->first || g_batches[l->batch].sky_own != e) continue;
                for (v = 0; v < l->vcount; v++) {
                    uint8_t *p = l->cpu + (size_t)v * (size_t)l->stride + l->col;
                    p[0] = p[1] = p[2] = (uint8_t)g_sky_grey;
                    p[3] = a0;
                }
                l->dirty = 1;
            }
        }
    }
    g_sky_first = 0;
    for (i = 0; i < g_skyl_n; i++) {
        SkyLive *l = &g_skyl[i];
        Batch *b = &g_batches[l->batch];
        if (!l->dirty || !b->vbo) continue;
        l->dirty = 0;
        if (gfx_buf_data(b->vbo, GFX_VERTICES, (size_t)l->vcount * (size_t)l->stride, l->cpu, 1, "sky vertices")) {
            g_sky_uploads++;
            g_sky_uploaded_bytes += (unsigned)((size_t)l->vcount * (size_t)l->stride);
        }
    }
    g_sky_us += prof_now() - t0;
}

/* Where an instance of SKYBOXI is drawn this frame (2.2): x and z of the main camera times Skybox Positioning, its
   clouds at the camera's height too, DAY turned about its place (3.3). */
static void sky_matrix(int follow, float m[16]) {
    memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.0f;
    if (follow & SKY_DAYROT) {
        double a = fmod(0.005 * g_sky_t_pub, 6.283185307179586);
        float s = (float)sin(a), c = (float)cos(a), r[9] = {c, 0, -s, 0, 1, 0, s, 0, c};
        const float *p = g_sky_day_pivot;
        int k;
        for (k = 0; k < 3; k++) {
            m[k] = r[k];
            m[4 + k] = r[3 + k];
            m[8 + k] = r[6 + k];
            m[12 + k] = p[k] - (r[k] * p[0] + r[3 + k] * p[1] + r[6 + k] * p[2]);
        }
    }
    m[12] += g_sky_P * g_sky_cam[0];
    m[13] += (follow & SKY_Y) ? g_sky_cam[1] : 0.0f;
    m[14] += g_sky_P * g_sky_cam[2];
}

/* The batches of SKYBOXI of one class (ORD_OPAQUE: plain and tested), each where its instance is this frame. */
static void sky_draw_class(int cls, DrawState *st) {
    int i, last = -1;
    for (i = 0; i < g_sky_list_n; i++) {
        const Batch *b = &g_batches[g_sky_list[i]];
        int bc = order_class(b);
        if ((cls == ORD_OPAQUE ? bc != ORD_OPAQUE && bc != ORD_TESTED : bc != cls) || lot_off(b)) continue;
        if ((g_dyn_sky || g_lite_now) && b->sky_dome) continue;
        if (g_dyn_sky && b->sky_follow && !b->sky_dome) continue;
        if ((g_sky_test_hide & 1) && !b->sky_dome) continue;
        if (b->sky_follow != last) {
            float m[16], ffp[16];
            last = b->sky_follow;
            sky_matrix(last, m);
            gfx_mat_mul(ffp, g_ffp_view, m);
            gfx_basic_modelview(ffp);
            mat4_mul(g_view_mv, m, g_sky_mv);
            g_cur_mv = g_sky_mv;
            g_mv_serial++;
        }
        draw_batch(b, st);
    }
    if (last >= 0) {
        gfx_basic_modelview(g_ffp_view);
        g_cur_mv = g_view_mv;
        g_mv_serial++;
    }
}

/* The port's dynamic sky (sky.h, ~Dynamic Sky): the SKY instance's meshes drawn first in the sky's pass by the sky's
   program, opaque, where the game would draw its pictures; the rest of the sky (SKYBOXI's scenery, the clouds' layers,
   the horizon) is drawn over it as the game draws it. eye: the view's camera. The light sky (~Light Sky) the same, by
   its own program and table; where it draws nothing (no sun), the game's pictures. */
static void sky_dome_pass(DrawState *st, const float eye[3]) {
    GfxSkyParams sp;
    int i, last = -1, bound = 0, zone = GFX_ZONE_OTHER;
    g_lite_now = 0;
    if (!g_dyn_sky && !g_lite_sky) return;
    for (i = 0; i < g_sky_list_n; i++) {
        const Batch *b = &g_batches[g_sky_list[i]];
        const TMat *t = &g_mats[b->mat];
        unsigned vbo = b->chunk >= 0 ? g_chunk_vbo[b->chunk] : b->vbo, ibo = b->chunk >= 0 ? g_chunk_ibo[b->chunk] : b->ibo;
        if (!b->sky_dome || !b->icount || !vbo || lot_off(b)) continue;
        if (!bound) {
            float fog[4] = {g_fog_in * g_fog_scale, g_fog_out * g_fog_scale, g_fog_density / g_fog_scale, g_fog ? (float)g_fog : 0.0f};
            if (g_dyn_sky) {
                sky_params(eye, g_dyn_ground, fog, g_fog_color, g_dyn_dome_dist, &sp);
                if (!shader_sky_bind(&sp, sky_noise_tex())) return;
            } else {
                unsigned table = 0;
                if (!sky_lite_params(fog, g_dyn_dome_dist, &sp, &table) || !shader_sky_kind_bind(8, &sp, table)) return;
                g_lite_now = 1;
            }
            gfx_blend(0);
            bound = 1;
            /* The "perf" lines' zone of the sky and its clouds (gfx_gpu_zone), to the dome's last draw. */
            zone = gfx_gpu_zone(GFX_ZONE_SKY);
        }
        if (b->sky_follow != last) {
            float m[16];
            last = b->sky_follow;
            sky_matrix(last, m);
            mat4_mul(g_view_mv, m, g_sky_mv);
            shader_modelview(g_sky_mv);
        }
        gfx_bind_vertices(vbo);
        shader_arrays(&t->r, 0);
        gfx_bind_indices(ibo);
        gfx_draw_indexed(b->chunk >= 0 ? b->first : 0, b->icount);
        glview_count(GLC_LOTS, 1);
    }
    if (bound) {
        gfx_gpu_zone(zone);
        st->mat = -1;
        st->prog = -1;
        st->vbo = 0;
        st->arr_mat = -1;
        st->ibo = ~0u;
        st->mv = 0;
        st->okey = ~0u;
    }
}

/* At the end of the load: the dynamic sky's program and noise, when ~Dynamic Sky is on and the scene has a dome; the
   ground's height the clouds stand over (the AIW's mean height, else the SKYBOXI's), the dome's distance. */
static void sky_dome_loaded(char *line, size_t cap) {
    int i, n = 0;
    double ysum = 0;
    float far = 0;
    g_dyn_sky = 0;
    g_dyn_domes = 0;
    for (i = 0; i < g_sky_list_n; i++) {
        const Batch *b = &g_batches[g_sky_list[i]];
        float d = 0;
        int k;
        if (!b->sky_dome || !b->icount) continue;
        g_dyn_domes++;
        for (k = 0; k < 3; k++) {
            float m = fmaxf(fabsf(b->lo[k]), fabsf(b->hi[k]));
            d += m * m;
        }
        if (sqrtf(d) > far) far = sqrtf(d);
    }
    for (i = 0; i < g_wp_count; i++) {
        ysum += g_wp[i].y;
        n++;
    }
    g_dyn_ground = n ? (float)(ysum / n) : (g_sky_box_rec >= 0 && g_srec ? g_srec[g_sky_box_rec].pos[1] : 0.0f);
    /* A hemisphere's far corner is its radius times the root of three. */
    g_dyn_dome_dist = far > 0 ? far / 1.7320508f : 1500.0f;
    if (sky_dome_on() && g_dyn_domes) g_dyn_sky = shader_sky_ready() && sky_noise_tex() != 0;
    /* The light sky where the dynamic one is off or could not be made (the console's). */
    g_lite_sky = !g_dyn_sky && g_dyn_domes && port_on(PORT_LIGHT_SKY) && shader_sky_kind_ready(8);
    g_lite_now = 0;
    /* ~Sky Track Clouds: the track's painted cloud layers under the dynamic sky's clouds (the light sky has none: the
       track's layers stay over it). */
    {
        int nt = 0;
        for (i = 0; i < g_batch_count; i++)
            if (g_batches[i].icount && g_batches[i].cloud && g_batches[i].sky_under >= 0) nt++;
        g_sky_no_track_clouds = g_dyn_sky && nt > 0 && !port_on(PORT_SKY_TRACK_CLOUDS);
        snprintf(line, cap,
                 "sky: dynamic sky %s (~Dynamic Sky %d), light sky %s (~Light Sky %d): %d dome batches of SKY, dome %.0f m, ground %.1f m (%s); the "
                 "track's cloud layers %d batches%s",
                 g_dyn_sky ? "on" : "off", sky_dome_on(), g_lite_sky ? "on" : "off", port_on(PORT_LIGHT_SKY), g_dyn_domes, g_dyn_dome_dist, g_dyn_ground,
                 n ? "the AIW's mean height" : "SKYBOXI's", nt,
                 !nt ? "" : g_sky_no_track_clouds ? ", left out (~Sky Track Clouds 0)" : g_dyn_sky ? ", drawn over it (~Sky Track Clouds 1)" : ", drawn");
    }
}

/* The domes (3.3), only without the SKY instance or the SKY material: shown with the weight of their state (ambient
   alpha of their material = the weight in 1/255), their own meshes hidden at weight 0. */
static void sky_domes(const TodOut *o) {
    const float *R = g_tod.range;
    float s = o->sun_s, w[4];
    int show[4], e, k;
    if (!g_skye_n || (g_sky_named && g_sky_mat_named) || !o->tod_ok) return;
    show[2] = R[0] < s && s < R[3] && o->day_s > 43200.0f;
    show[0] = R[0] < s && s < R[3] && o->day_s < 43200.0f;
    w[0] = w[2] = s <= R[2] ? (s <= R[1] ? (s - R[0]) / (R[1] - R[0]) : 1.0f) : 1.0f - (s - R[2]) / (R[3] - R[2]);
    show[1] = s > R[2];
    w[1] = s <= R[3] ? (s - R[2]) / (R[3] - R[2]) : 1.0f;
    show[3] = s < R[1];
    w[3] = s >= R[0] ? 1.0f - (s - R[0]) / (R[1] - R[0]) : 1.0f;
    for (e = 0; e < g_skye_n; e++) {
        SkyEntry *d = &g_skye[e];
        if (d->kind != SKYE_DOME) continue;
        k = d->dome;
        d->hidden = !show[k];
        if (show[k] && g_dome_mat[k] >= 0) g_mats[g_dome_mat[k]].r.amb[3] = (float)lrintf(w[k] * 255.0f) / 255.0f;
    }
}

/* The main camera (race.c, once a frame before the views): the sky is put over it for every view of the frame. */
void track_sky_camera(const float eye[3]) {
    memcpy(g_sky_eye, eye, sizeof(g_sky_eye));
    g_sky_eye_set = 1;
}

/* At the load's start and the unload: nothing of the last scene's sky. */
static void sky_reset(void) {
    int i;
    for (i = 0; i < g_sky_note_n; i++) free(g_sky_note[i].yr);
    g_sky_note_n = 0;
    for (i = 0; i < g_skyl_n; i++) free(g_skyl[i].cpu);
    memset(g_skyl, 0, sizeof(g_skyl));
    g_skyl_n = 0;
    free(g_srec);
    g_srec = 0;
    g_srec_n = g_srec_closes = g_sky_named = g_sky_mat_named = 0;
    g_sky_mat = -1;
    g_skye_n = 0;
    g_sky_box_rec = g_sky_day_rec = g_sky_box_entry = -1;
    g_sky_dome_rec = -1;
    g_dyn_sky = g_dyn_domes = 0;
    g_sky_no_track_clouds = 0;
    for (i = 0; i < 4; i++) g_dome_mat[i] = -1;
    free(g_sky_list);
    g_sky_list = 0;
    g_sky_list_n = 0;
    g_sky_box_ok = 0;
    g_sky_first = 1;
    g_sky_grey = -1;
    g_sky_n_set = -1.0f;
    g_sky_t = g_sky_t_pub = g_sky_t_done = 0.0;
    g_sky_pub = g_sky_done = 0;
    g_sky_eye_set = 0;
    g_sky_uploads = g_sky_uploaded_bytes = 0;
    g_sky_said = 0;
}

/* The end of the load (sub_5C2F80 as a landmark): the PLR's keys, the clouds' four draws of the effects' table u (even
   without clouds), the records let go; a line for the log. */
static void sky_loaded(void) {
    float cs = settings_value("Cloud Scroll", 0.0f), P = settings_value("Skybox Positioning", 1.0f);
    char line[400];
    int k, live = 0, kept = 0;
    cs = cs < 0.0f ? 0.0f : cs > 0.01f ? 0.01f : cs;
    g_sky_P = P < 0.0f ? 0.0f : P > 1.0f ? 1.0f : P;
    g_sky_blend = settings_value("Cloud Blend", 0.0f) != 0.0f;
    for (k = 0; k < 2; k++) {
        g_sky_speed[k][0] = (particles_u() * 0.5f + 0.5f) * cs;
        g_sky_speed[k][1] = (particles_u() * 0.5f + 0.5f) * cs;
    }
    for (k = 0; k < g_skyl_n; k++) {
        live += g_skyl[k].cpu != 0;
        kept += g_skyl[k].cpu ? g_skyl[k].vcount * g_skyl[k].stride : 0;
    }
    snprintf(line, sizeof(line),
             "sky: SKYBOXI %s, %d batches follow the camera (farthest corner %.0f m; the game cuts the sky at 10000 m), %d entries "
             "(J and clouds %d), clouds box %s %.1f..%.1f, %d batches written again (%d KiB kept), Skybox Positioning %.2f, "
             "Cloud Scroll %.4f (speeds %.4f %.4f / %.4f %.4f), Cloud Blend %d, %s, views' Clear %d/%d",
             g_sky_box_rec >= 0 ? g_srec[g_sky_box_rec].name : "absent", g_sky_list_n, g_sky_far_seen, g_skye_n, g_skyl_n,
             g_sky_box_ok ? "" : "(none)", g_sky_xmin, g_sky_xmax, live, kept / 1024, g_sky_P, cs, g_sky_speed[0][0], g_sky_speed[0][1],
             g_sky_speed[1][0], g_sky_speed[1][1], g_sky_blend, g_sky_named && g_sky_mat_named ? "SKY images" : "domes",
             g_scn.clear[0], g_scn.clear[1]);
    glview_log(line);
    sky_dome_loaded(line, sizeof(line));
    glview_log(line);
    sky_notes_said(g_dyn_ground);
    free(g_srec);
    g_srec = 0;
    g_srec_n = 0;
}

/* The clouds' maps (4.2): the track's LOGOMAP.MAS, opened among the scene's archives (the game opens it for the swap
   alone); on a track other than the last one (its GDB's name, 11 letters, as the game keeps it), one map whose name
   begins with CLOUDS and one with CLOUDR drawn by the game's rand(), each only when the archive has some. */
static char g_cloud_track[12], g_cloud_pick[2][32];
static int g_cloud_maps_on;
/* The scene materials made from a WCCLOUD material (track_cloud_maps_set gives them another map): their index, kind,
   letter and the base stage's way of loading. */
typedef struct CloudMat {
    int mat, kind, letter, mips, keep, sflags;
    uint32_t skey;
} CloudMat;
static CloudMat g_cloud_mats[32];
static int g_cloud_mat_n;
static CloudMat g_cloud_next; /* the WCCLOUD material being resolved (mat_for), kind -1 none */

static void sky_cloud_maps(const char *gdb_path) {
    char dir[PATH_CAP], path[PATH_CAP + 16], name[64], line[200];
    const char *base = gdb_path, *p;
    int is_new, k;
    g_cloud_maps_on = 0;
    g_cloud_mat_n = 0;
    g_cloud_next.kind = -1;
    for (p = gdb_path; *p; p++)
        if (*p == '/' || *p == '\\') base = p + 1;
    str_copy(name, sizeof(name), base);
    if (strchr(name, '.')) *strchr(name, '.') = 0;
    name[11] = 0;
    is_new = strcmp(g_cloud_track, name) != 0;
    if (is_new) str_copy(g_cloud_track, sizeof(g_cloud_track), name);
    parent_of(gdb_path, dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/LOGOMAP.MAS", dir);
    if (g_files.mas_count >= MAS_SEARCH_MAS || !mas_index_open(&g_files.mas[g_files.mas_count], path)) {
        snprintf(line, sizeof(line), "sky: %s absent: the WCCLOUDS / WCCLOUDR materials keep their maps", path);
        glview_log(line);
        return;
    }
    {
        const MasIndex *m = &g_files.mas[g_files.mas_count++];
        if (is_new) {
            int list[2][256], n[2] = {0, 0}, i;
            for (i = 0; i < m->count; i++) {
                if (strncmp(m->entries[i].name, "CLOUDS", 6) == 0 && n[0] < 256) list[0][n[0]++] = i;
                if (strncmp(m->entries[i].name, "CLOUDR", 6) == 0 && n[1] < 256) list[1][n[1]++] = i;
            }
            for (k = 0; k < 2; k++)
                if (n[k] > 0) str_copy(g_cloud_pick[k], sizeof(g_cloud_pick[k]), m->entries[list[k][game_rand() % n[k]]].name);
        }
    }
    g_cloud_maps_on = 1;
    snprintf(line, sizeof(line), "sky: %s: WCCLOUDS takes \"%s\", WCCLOUDR \"%s\"", path, g_cloud_pick[0], g_cloud_pick[1]);
    glview_log(line);
}

/* A material WCCLOUDS<L> or WCCLOUDR<L> (L = A..D): its base map becomes <base><L><ext>, else <base><ext>, else the name
   drawn, the first the scene's window has (<base>: the name before its first dot, a last A..D taken off; <ext>: from
   that dot, .TGA without one). 0 when nothing changes. */
/* The map of clouds' kind (0 S, 1 R) for the letter L of its material, from the name drawn: the first of <base><L><ext>,
   <base><ext>, the name, that the scene's window has. 0 when none. */
static int sky_cloud_map(int kind, int letter, char *out, size_t cap) {
    char stem[40], ext[40], cand[3][96];
    const char *pick = g_cloud_pick[kind], *dot;
    int c, n;
    if (!pick[0]) return 0;
    str_copy(stem, sizeof(stem), pick);
    dot = strchr(pick, '.');
    str_copy(ext, sizeof(ext), dot ? dot : ".TGA");
    if (strchr(stem, '.')) *strchr(stem, '.') = 0;
    n = (int)strlen(stem);
    if (n > 0 && stem[n - 1] >= 'A' && stem[n - 1] <= 'D') stem[n - 1] = 0;
    snprintf(cand[0], sizeof(cand[0]), "%s%c%s", stem, letter, ext);
    snprintf(cand[1], sizeof(cand[1]), "%s%s", stem, ext);
    str_copy(cand[2], sizeof(cand[2]), pick);
    for (c = 0; c < 3; c++) {
        uint8_t head[4];
        size_t got = 0, full = 0;
        if (mas_search_peek(&g_files, cand[c], head, 0, &got, &full)) {
            str_copy(out, cap, cand[c]);
            return 1;
        }
    }
    return 0;
}

static int sky_cloud_material(const GmtMaterial *m, GmtMaterial *out) {
    int kind, st, letter;
    g_cloud_next.kind = -1;
    if (!g_cloud_maps_on || strlen(m->name) != 9 || strncasecmp(m->name, "WCCLOUD", 7) != 0) return 0;
    kind = toupper((unsigned char)m->name[7]) == 'S' ? 0 : toupper((unsigned char)m->name[7]) == 'R' ? 1 : -1;
    letter = toupper((unsigned char)m->name[8]);
    if (kind < 0 || letter < 'A' || letter > 'D' || !g_cloud_pick[kind][0]) return 0;
    *out = *m;
    st = out->base;
    if (st < 0 || st >= out->stage_count) return 0;
    if (!sky_cloud_map(kind, letter, out->stages[st].texture, sizeof(out->stages[st].texture))) return 0;
    g_cloud_next.kind = kind;
    g_cloud_next.letter = letter;
    g_cloud_next.mips = stage_mip_mode(&out->stages[st]);
    g_cloud_next.keep = (out->stages[st].flags & GMT_STAGE_NO_REDUCE) != 0;
    g_cloud_next.sflags = out->stages[st].flags;
    g_cloud_next.skey = image_stage_key(out->stages[st].flags, out->stages[st].type, out->stages[st].key);
    return 1;
}

static void sky_cloud_note(int mat) {
    int i;
    if (g_cloud_next.kind < 0 || mat < 0) return;
    for (i = 0; i < g_cloud_mat_n; i++) {
        if (g_cloud_mats[i].mat == mat) return;
    }
    if (g_cloud_mat_n < (int)(sizeof(g_cloud_mats) / sizeof(g_cloud_mats[0]))) {
        g_cloud_mats[g_cloud_mat_n] = g_cloud_next;
        g_cloud_mats[g_cloud_mat_n++].mat = mat;
    }
    g_cloud_next.kind = -1;
}

void track_cloud_maps(char *s, char *r, size_t cap) {
    str_copy(s, cap, g_cloud_pick[0]);
    str_copy(r, cap, g_cloud_pick[1]);
}

/* A replay's clouds' maps (class 1, sub-type 5 -> sub_5C1BB0 -> sub_5C19F0): names other than the scene's become its
   picks and the WCCLOUD materials take their maps at once. */
void track_cloud_maps_set(const char *s, const char *r) {
    int i;
    if (!s || !r || (strcmp(s, g_cloud_pick[0]) == 0 && strcmp(r, g_cloud_pick[1]) == 0)) return;
    str_copy(g_cloud_pick[0], sizeof(g_cloud_pick[0]), s);
    str_copy(g_cloud_pick[1], sizeof(g_cloud_pick[1]), r);
    for (i = 0; i < g_cloud_mat_n; i++) {
        CloudMat *c = &g_cloud_mats[i];
        char name[96];
        if (c->mat < 0 || c->mat >= g_mat_count || !sky_cloud_map(c->kind, c->letter, name, sizeof(name))) continue;
        g_tex_mips = c->mips;
        g_tex_keep = c->keep;
        g_tex_sflags = c->sflags;
        g_tex_skey = c->skey;
        g_mats[c->mat].tex[RS_T0] = texture_for(name, -1);
        g_tex_mips = 0;
        g_tex_keep = 0;
        g_tex_sflags = 0;
        g_tex_skey = 0;
    }
}

/* The pit stalls' team logos (sub_483920, sub_483640; spec_mods_seuls 9): with the track's LOGOMAP.MAS open, the global
   material PBOXnn (nn below the rFm's PitGroupOrder groups, counted from the end with ReversePitOrder; 52 at most) takes
   Logo<T><M>.bmp, else Logo<T>.bmp, else PBOXnn.bmp, the first the scene's window has: T the group's first 4 letters,
   M the rFm's Mod Name (else Game Name): 4 digits in a row when it has some (looked for from its end - 4 down to its
   second character), else its first 4 letters; nothing without either key. None found: the game's message, the map
   kept. 0 when nothing changes. */
static int logo_material(const GmtMaterial *m, GmtMaterial *out) {
    const Rfm *rfm = rfm_current();
    char team[8], mod[8] = "", cand[3][96], line[400];
    const char *src;
    int nn, st, c;
    if (!g_cloud_maps_on || !rfm || strlen(m->name) != 6 || strncasecmp(m->name, "PBOX", 4) != 0 || m->name[4] < '0' || m->name[4] > '9' ||
        m->name[5] < '0' || m->name[5] > '9')
        return 0;
    nn = (m->name[4] - '0') * 10 + (m->name[5] - '0');
    if (nn >= 52 || nn >= rfm->pit_group_count) return 0;
    snprintf(team, sizeof(team), "%.4s", rfm->pit_groups[track_reverse_pits() ? rfm->pit_group_count - 1 - nn : nn]);
    src = rfm->has_mod_name ? rfm->name : rfm->has_game_name ? rfm->game_name : 0;
    if (src) {
        size_t len = strlen(src);
        snprintf(mod, sizeof(mod), "%.4s", src);
        if (len > 4) {
            const char *p;
            for (p = src + len - 4; p > src; p--) {
                if (p[0] >= '0' && p[0] <= '9' && p[1] >= '0' && p[1] <= '9' && p[2] >= '0' && p[2] <= '9' && p[3] >= '0' && p[3] <= '9') {
                    snprintf(mod, sizeof(mod), "%.4s", p);
                    break;
                }
            }
        }
    }
    snprintf(cand[0], sizeof(cand[0]), "Logo%s%s.bmp", team, mod);
    snprintf(cand[1], sizeof(cand[1]), "Logo%s.bmp", team);
    snprintf(cand[2], sizeof(cand[2]), "%s.bmp", m->name);
    *out = *m;
    st = out->base;
    if (st < 0 || st >= out->stage_count) return 0;
    for (c = 0; c < 3; c++) {
        uint8_t head[4];
        size_t got = 0, full = 0;
        if (mas_search_peek(&g_files, cand[c], head, 0, &got, &full)) {
            str_copy(out->stages[st].texture, sizeof(out->stages[st].texture), cand[c]);
            snprintf(line, sizeof(line), "logos: %s takes %s", m->name, cand[c]);
            glview_log(line);
            return 1;
        }
    }
    snprintf(line, sizeof(line), "logos: Unable to adjust texture for material: %s, tex0=%s, tex1=%s, tex2=%s", m->name, cand[0], cand[1], cand[2]);
    glview_log(line);
    return 0;
}

/* ---- time of day (spec_shaders 5.6, 5.9; spec_meteo 2) ---- */

/* A GDB colour of a state (0..255 in the file), the game's default without the key. */
static void tod_color(const char *state, const char *what, const float def[3], float out[3]) {
    char key[48];
    float v[6];
    int k;
    snprintf(key, sizeof(key), "%s%sRGB", state, what);
    if (track_gdb_tuple(key, v, 6) >= 3) {
        for (k = 0; k < 3; k++) out[k] = v[k] / 255.0f;
    } else {
        for (k = 0; k < 3; k++) out[k] = def[k] / 255.0f;
    }
}

static void mix3(const float *a, const float *b, float t, float *out) {
    int k;
    for (k = 0; k < 3; k++) out[k] = a[k] + (b[k] - a[k]) * t;
}

static void tod_load(void) {
    /* States: night, sunrise, day, sunset; the game's defaults when the GDB has no key. */
    static const char *const k_state[4] = {"Night", "Sunrise", "Day", "Sunset"};
    static const float k_amb[4][3] = {{25.5f, 25.5f, 25.5f}, {76.5f, 51, 51}, {76.5f, 76.5f, 76.5f}, {76.5f, 51, 51}};
    static const float k_sun[4][3] = {{51, 51, 51}, {229.5f, 204, 178.5f}, {255, 255, 255}, {178.5f, 178.5f, 127.5f}};
    static const float k_fog[3] = {0, 0, 0};
    static const char *const months[12] = {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"};
    static const int first_day[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    char date[72];
    float lat;
    int s, k, m;
    if (g_tod.loaded) return;
    g_tod.loaded = 1;
    /* Without Latitude the game takes 0 and works the sun and the hour's colours out all the same (spec_ciel 1.3). */
    lat = track_gdb_value("Latitude", 0.0f);
    g_tod.ok = 1;
    g_tod.lat = lat * 0.017453293f;
    for (s = 0; s < 4; s++) {
        tod_color(k_state[s], "Ambient", k_amb[s], g_tod.amb[s]);
        tod_color(k_state[s], "Directional", k_sun[s], g_tod.sun[s]);
        tod_color(k_state[s], "Fog", k_fog, g_tod.fog[s]);
    }
    {
        /* The defaults, then SkyBlendRange, then SkyBlendSunAngles (degrees, as sines), each taken only with its four
           values read and in order (a < b, c >= b, d > c), else the one before stays (spec_ciel 1.3). */
        float v[4];
        g_tod.range[0] = -0.35f;
        g_tod.range[1] = -0.05f;
        g_tod.range[2] = 0.05f;
        g_tod.range[3] = 0.35f;
        if (track_gdb_tuple("SkyBlendRange", v, 4) == 4 && v[0] < v[1] && v[2] >= v[1] && v[3] > v[2]) memcpy(g_tod.range, v, sizeof(v));
        if (track_gdb_tuple("SkyBlendSunAngles", v, 4) == 4 && v[0] < v[1] && v[2] >= v[1] && v[3] > v[2])
            for (k = 0; k < 4; k++) g_tod.range[k] = sinf(v[k] * 0.017453293f);
    }
    g_tod.yday = 80; /* March 21 */
    /* The game's fraction of the year (spec_meteo 2.2): (day + the month's offset) / 365.25 held to [0, 1]; "March 21"
       without the key (0.2211), 0.22 for a date it cannot read. */
    g_tod.year_f = (21.0f + 59.75f) / 365.25f;
    if (track_gdb_text("RaceDate", date, sizeof(date))) {
        static const float k_off[12] = {0.5f, 31.5f, 59.75f, 89.75f, 119.75f, 150.75f, 180.75f, 211.75f, 242.75f, 272.75f, 303.75f, 333.75f};
        char *t = str_trim(date), *sp = strchr(t, ' ');
        g_tod.year_f = 0.22f;
        for (m = 0; m < 12; m++) {
            if (strncasecmp(t, months[m], 3) == 0) {
                float d = sp ? (float)atof(sp + 1) : 1.0f, f = (d + k_off[m]) / 365.25f;
                g_tod.yday = first_day[m] + (sp ? atoi(sp + 1) : 1);
                g_tod.year_f = f < 0 ? 0 : f > 1.0f ? 1.0f : f;
            }
        }
    }
    g_tod.north = track_gdb_value("NorthDirection", 0) * 0.017453293f;
    {
        char v[32];
        g_tod.head_req = track_gdb_text("HeadlightsRequired", v, sizeof(v)) && (strncasecmp(str_trim(v), "true", 4) == 0 || atoi(v) != 0);
    }
    {
        /* ShadowMinSunAngle, degrees, kept as a sine; 0.325 without the key (spec_ombres 7). */
        float a = track_gdb_value("ShadowMinSunAngle", -1000.0f);
        g_tod.shadow_min = a > -999.0f ? sinf(a * 0.017453293f) : 0.325f;
    }
}

/* ---- the weather's fog and cloud layers (spec_meteo 3.2 to 3.4), at every frame of a session ---- */
static void fog_weather(void) {
    float wbar = 0.5f * (weather_wet_on() + weather_wet_off()), n = weather_clouds_smooth();
    float x = 0.45f * wbar + 0.475f * weather_rain() + 0.075f * n, tau;
    const float *a, *b;
    int k;
    x = x < 0 ? 0 : x > 1.0f ? 1.0f : x;
    /* Dry -> intermediate under the level L, intermediate -> deluge above; the mode and the colour stay the scene's
       and the hour's. */
    if (x < g_wfog.level) {
        a = g_wfog.dry;
        b = g_wfog.inter;
        tau = x / g_wfog.level;
    } else {
        a = g_wfog.inter;
        b = g_wfog.rainy;
        tau = (x - g_wfog.level) / (1.0f - g_wfog.level);
    }
    if (g_wfog.level > 0) {
        float o[3];
        for (k = 0; k < 3; k++) o[k] = a[k] + tau * (b[k] - a[k]);
        g_fog_in = o[0];
        g_fog_out = o[1];
        g_fog_density = o[2];
        g_fog_rain_ext = 0.0f;
        if (port_on(PORT_RAIN_VISIBILITY) && g_fog_out > 0) {
            /* ~Rain Visibility (port.h): the far plane no nearer than the visibility of the rain falling, no farther
               than the dry day's; the near plane and the density in the same ratio. The visibility observed in a rain
               of R mm/h: V = 11.6 R^-0.63 km (Atlas 1953, "Optical extinction by rainfall", J. Meteor. 10: his
               empirical law, read at the contrast of 0.055 an observer loses a dark object at), its extinction
               -ln 0.055 / V = 0.25 R^0.63 per km. The drawn fog is linear: an object keeps 5.5 % of its contrast at
               94.5 % of the way to the far plane, so that the plane at V shows what an observer sees in such a rain. */
            float r = water_rain_mmh(weather_rain());
            float v = r > 0.01f ? 11600.0f * powf(r, -0.63f) : 1.0e9f;
            float far = v > g_fog_out ? v : g_fog_out;
            if (g_wfog.dry[1] > 0 && far > g_wfog.dry[1]) far = g_wfog.dry[1];
            if (far > g_fog_out) {
                float s = far / g_fog_out;
                g_fog_in *= s;
                g_fog_out = far;
                g_fog_density /= s;
                if (far == v) g_fog_rain_ext = 2.9004f / v;
            }
        }
    }
    /* The cloud layers follow n at the drawing (sky_frame_vertices, spec_ciel 4.4). */
}

float track_fog_end(void) {
    return g_fog_out;
}

void track_fog_planes(float out[3]) {
    out[0] = g_fog_in;
    out[1] = g_fog_out;
    out[2] = g_fog_density;
}

float track_brightness(void) {
    return g_bright;
}

float track_sun_sine(void) {
    return g_sun_sine;
}

void track_tod_colours(int state, float amb[3], float sun[3]) {
    int k;
    tod_load();
    if (state < 0 || state > 3) state = 2;
    for (k = 0; k < 3; k++) {
        amb[k] = g_tod.amb[state][k];
        sun[k] = g_tod.sun[state][k];
    }
}

/* A fog's extinction (1/m) from its planes and mode as the scene draws it: linear, the visibility at its end (Koschmieder:
   3.912 over the distance where 2 % of the contrast is left); EXP its density; EXP2 the same visibility as its density
   gives (exp(-(k d)^2) = 0.02 at d = 1.978 / k). */
static float fog_extinction(float in, float out, float density, int mode) {
    (void)in;
    if (mode == 2) return density > 0.0f ? density : 0.0f;
    if (mode == 3) return density > 0.0f ? 3.912f * density / 1.978f : 0.0f;
    return out > 1.0f ? 3.912f / out : 3.912f;
}

float track_fog_mist(float *now) {
    float d = g_wfog.dry[1] > 0.0f ? fog_extinction(g_wfog.dry[0], g_wfog.dry[1], g_wfog.dry[2], g_fog) : 0.0f;
    float n = g_fog ? fog_extinction(g_fog_in * g_fog_scale, g_fog_out * g_fog_scale, g_fog_density / g_fog_scale, g_fog) : 0.0f;
    /* ~Rain Visibility's linear plane is the rain's visibility at a contrast of 0.055, not 0.02: its extinction is the
       rain's own (fog_weather) */
    if (g_fog == 1 && g_fog_rain_ext > 0.0f) n = g_fog_rain_ext;
    if (now) *now = n;
    return n > d ? n - d : 0.0f;
}

void track_light(float amb[3], float sun[3], float dir[3]) {
    const float *a = g_scene.ambient, *s = g_scene.light_color, *d = g_scene.light_dir;
    int k;
    if (g_tod_due && g_tod_step.tod_ok) {
        a = g_tod_step.ambient;
        s = g_tod_step.light_color;
        d = g_tod_step.light_dir;
    }
    for (k = 0; k < 3; k++) {
        if (amb) amb[k] = a[k];
        if (sun) sun[k] = s[k];
        if (dir) dir[k] = d[k];
    }
}

int track_headlights_required(void) {
    tod_load();
    return g_tod.head_req;
}

/* KiB a map of the effects will take (never reduced), from its file's first bytes; 0 when it is not found. */
static unsigned track_texture_kib(const char *name) {
    char file[112];
    uint32_t kib[4];
    int step;
    for (step = 0; base_file(name, -1, step, file, sizeof(file)); step++) {
        if (peek_kib(file, 0, 2, 1, kib)) return kib[0];
    }
    return 0;
}

int track_terrain_block(const TrackTerrain *t) {
    return t ? t->fx_block : -1;
}

unsigned track_borrow_tex(const char *key) {
    int i;
    if (!key || !key[0] || !g_tex_name || !g_tex) return 0;
    for (i = 0; i < g_tex_count; i++) {
        unsigned t = g_tex[i];
        int b;
        if (strcmp(g_tex_name[i], key) != 0 || !t || (t & 0xFF000000u) == TEX_HOLD) continue;
        for (b = 0; b < g_borrow_n; b++) {
            if (g_borrow[b].tex == t) break;
        }
        if (b == g_borrow_n) {
            if (g_borrow_n >= g_borrow_cap) {
                int cap = g_borrow_cap ? g_borrow_cap * 2 : 32;
                Borrow *grown = realloc(g_borrow, (size_t)cap * sizeof(Borrow));
                if (!grown) return 0;
                g_borrow = grown;
                g_borrow_cap = cap;
            }
            memset(&g_borrow[b], 0, sizeof(g_borrow[b]));
            g_borrow[b].tex = t;
            g_borrow_n++;
        }
        g_borrow[b].count++;
        return t;
    }
    return 0;
}

int track_tex_known(const char *key) {
    int i;
    if (!key || !key[0] || !g_tex_name || !g_tex) return 0;
    for (i = 0; i < g_tex_count; i++) {
        if (g_tex[i] && (g_tex[i] & 0xFF000000u) != TEX_HOLD && strcmp(g_tex_name[i], key) == 0) return 1;
    }
    return 0;
}

int track_return_tex(unsigned tex) {
    int i;
    for (i = 0; i < g_borrow_n; i++) {
        if (g_borrow[i].tex != tex) continue;
        if (--g_borrow[i].count <= 0) {
            if (g_borrow[i].orphan && !rmap_tex(tex)) glview_free_tex(tex);
            g_borrow[i] = g_borrow[--g_borrow_n];
        }
        return 1;
    }
    return 0;
}

unsigned track_texture(const char *name, int keep) {
    /* An effect's map, made while the scene is loaded: Texture Detail's skip like the scene's maps, unless its Pixel
       line says NoReduceDetail (the stage flag 0x1, sub_49BD00; spec_materiaux_textures 4). Shared by name with the
       scene's maps (the first made is taken, spec_materiaux_textures 2). */
    unsigned tex;
    g_tex_keep = keep != 0;
    /* NoReduceDetail is the stage flag 0x1 (sub_49BD00): it exempts the map from Compressed Textures too. */
    g_tex_sflags = keep ? GMT_STAGE_NO_REDUCE : 0;
    tex = texture_for(name, -1);
    g_tex_keep = 0;
    g_tex_sflags = 0;
    return tex;
}

int track_weather_summary(char *out, size_t cap) {
    if (!out || !cap) return 0;
    snprintf(out, cap,
             "fog: SCN %.0f/%.0f/%.4f, AIW level %.4f intermediate %.0f/%.0f/%.5f downpour %.0f/%.0f/%.5f%s; read without effect (1.255): "
             "IntermediateFogColor %s(%.1f %.1f %.1f), RainyFogColor %s(%.1f %.1f %.1f), RainyDarkness %s(%.3f %.3f); GrooveWidthWet %.2f; %s",
             g_wfog.dry[0], g_wfog.dry[1], g_wfog.dry[2], g_wfog.level, g_wfog.inter[0], g_wfog.inter[1], g_wfog.inter[2], g_wfog.rainy[0],
             g_wfog.rainy[1], g_wfog.rainy[2], g_wfog.have_level ? "" : " (defaults)", g_wfog.have_inter_color ? "" : "missing ",
             g_wfog.inter_color[0], g_wfog.inter_color[1], g_wfog.inter_color[2], g_wfog.have_rainy_color ? "" : "missing ", g_wfog.rainy_color[0],
             g_wfog.rainy_color[1], g_wfog.rainy_color[2], g_wfog.have_darkness ? "" : "missing ", g_wfog.darkness[0], g_wfog.darkness[1],
             g_wfog.groove_wet, particles_status());
    return 1;
}

int track_day_of_year(void) {
    tod_load();
    return g_tod.yday;
}

int track_sun_frame(float *lat, float *north, float *year_f) {
    if (!g_loaded) return 0;
    tod_load();
    *lat = g_tod.lat;
    *north = g_tod.north;
    *year_f = g_tod.year_f;
    return g_tod.ok;
}

/* The frame of an animated sky stage at sequence case k: the material's playback order, else frame k. */
static unsigned sky_frame(const TMat *m, int s, int k) {
    int f = k < m->seq_n[s] ? m->seq[s][k] : k;
    if (f >= m->frame_n[s]) f = m->frame_n[s] - 1;
    return m->frames[s][f < 0 ? 0 : f];
}

void track_set_time(float hours, int yday) {
    TodOut o;
    if (!g_loaded) return;
    tod_compute(hours, yday, &o);
    tod_apply(&o);
}

/* The NIGHT_ materials (spec_eclairage 6): emissive white while the sun is under the horizon, black above; set when it
   crosses (and at a session's start). */
static void night_materials(int day) {
    int i, k;
    if (day == g_night_mat) return;
    g_night_mat = day;
    for (i = 0; i < g_mat_count; i++) {
        if (!g_mats[i].r.night) continue;
        for (k = 0; k < 3; k++) g_mats[i].r.emi[k] = day ? 0.0f : 1.0f;
    }
}

static void tod_apply(const TodOut *o) {
    int i, k;
    if (!o->tod_ok) {
        /* No Latitude: the SCN's colours and sun stay, and it is day. */
        track_set_daylight(1);
        night_materials(1);
        g_bright = o->bright;
        g_sun_sine = 1.0f;
        g_lt_tod = 0;
        for (k = 0; k < 3; k++) {
            g_lt_amb[k] = g_scene.ambient[k];
            g_lt_sun[k] = g_scene.light_color[k];
        }
        return;
    }
    g_sun_sine = o->sun_s;
    g_lt_tod = 1;
    for (k = 0; k < 3; k++) {
        g_lt_amb[k] = o->ambient[k];
        g_lt_sun[k] = o->light_color[k];
    }
    night_materials(o->day);
    for (k = 0; k < 3; k++) g_scene.light_dir[k] = o->light_dir[k];
    track_set_daylight(o->day);
    for (k = 0; k < 3; k++) {
        g_scene.ambient[k] = o->ambient[k];
        g_scene.light_color[k] = o->light_color[k];
        /* The fog's colour goes to the engine as whole numbers 0..255, rounded to the nearest (spec_ciel 5.2). */
        g_fog_color[k] = rintf(o->fog_color[k] * 255.0f) / 255.0f;
    }
    g_bright = o->bright;
    sky_set_sun(&o->sky);
    if (sky_light_on()) {
        /* ~Sky Scene Light (sky.h): the colours the drawing reads made the dynamic sky's (the brightness the steps read
           stays the game's, set above). */
        SkyLight game, day, night, out;
        for (k = 0; k < 3; k++) {
            game.ambient[k] = o->ambient[k];
            game.sun[k] = o->light_color[k];
            game.fog[k] = o->fog_color[k];
            day.ambient[k] = g_tod.amb[2][k];
            day.sun[k] = g_tod.sun[2][k];
            day.fog[k] = g_tod.fog[2][k];
            night.ambient[k] = g_tod.amb[0][k];
            night.sun[k] = g_tod.sun[0][k];
            night.fog[k] = g_tod.fog[0][k];
        }
        sky_scene_light(g_sky_eye, &game, &day, &night, &out);
        g_fog_scale = port_on(PORT_RAIN_VISIBILITY) ? 1.0f : out.fog_scale > 0.05f ? out.fog_scale : 1.0f;
        for (k = 0; k < 3; k++) {
            g_scene.ambient[k] = out.ambient[k];
            g_scene.light_color[k] = out.sun[k];
            g_fog_color[k] = rintf(out.fog[k] * 255.0f) / 255.0f;
        }
    }
    sky_domes(o);
    for (i = 0; i < g_mat_count && g_mat_frame[0]; i++) {
        TMat *m = &g_mats[i];
        /* Only with the SKY instance and on the SKY material (spec_ciel 3.3; without them, the domes). */
        if (!m->frame_n[0] || i != g_sky_mat || !g_sky_named) continue;
        g_mat_frame[0][i] = sky_frame(m, 0, o->sky_k);
        if (m->frame_n[1]) {
            g_mat_frame[1][i] = sky_frame(m, 1, o->sky_k);
            m->r.k = o->sky_f;
        }
    }
}

/* The light of an hour (the game's sun, spec_meteo 2.2 to 2.4): computed only, tod_apply sets it. */
static void tod_compute(float hours, int yday, TodOut *o) {
    float decl, e, t = 0, wh, P[3], cd, sd, cf, sf, cn, sn, U[3], E[3], N[3], fyear, sky_f = 0;
    float out_amb[3], out_sun[3], out_fog[3];
    const float *range;
    int from, to, sky_k, k, morning;
    double H;
    memset(o, 0, sizeof(*o));
    tod_load();
    if (!g_tod.ok) {
        o->bright = sqrtf(g_scene.light_color[0] * g_scene.light_color[0] + g_scene.light_color[1] * g_scene.light_color[1] +
                          g_scene.light_color[2] * g_scene.light_color[2]);
        return;
    }
    o->tod_ok = 1;
    range = g_tod.range;
    /* The game's sun (spec_meteo 2.2): declination 0.41015238 cos(2 pi (f - 0.47)) of the year's fraction f; the
       world's axis U = (-sin psi cos phi, sin phi, -cos psi cos phi) (phi Latitude, psi NorthDirection), E = (-cos psi, 0,
       sin psi), N = E x U; the sun P = sin d U + cos d (E sin wH + N cos wH): solar noon at 12:00, no time zone. */
    fyear = yday == g_tod.yday ? g_tod.year_f : ((float)yday - 0.5f) / 365.25f;
    decl = 0.41015238f * cosf(6.2831853f * (fyear - 0.47f));
    H = fmod((double)hours * 3600.0, 86400.0);
    if (H < 0) H += 86400.0;
    morning = H < 43200.0;
    wh = (float)(H * (6.283185307179586 / 86400.0));
    cd = cosf(decl);
    sd = sinf(decl);
    cf = cosf(g_tod.lat);
    sf = sinf(g_tod.lat);
    cn = cosf(g_tod.north);
    sn = sinf(g_tod.north);
    U[0] = -sn * cf;
    U[1] = sf;
    U[2] = -cn * cf;
    E[0] = -cn;
    E[1] = 0;
    E[2] = sn;
    N[0] = E[1] * U[2] - E[2] * U[1];
    N[1] = E[2] * U[0] - E[0] * U[2];
    N[2] = E[0] * U[1] - E[1] * U[0];
    for (k = 0; k < 3; k++) P[k] = sd * U[k] + cd * (E[k] * sinf(wh) + N[k] * cosf(wh));
    {
        float l = sqrtf(P[0] * P[0] + P[1] * P[1] + P[2] * P[2]);
        if (l > 1e-6f)
            for (k = 0; k < 3; k++) P[k] /= l;
    }
    e = P[1];
    /* The port's dynamic sky (sky.h): the sun's direction, the world's axis, the frame's east, the hour angle; turned
       to the game's light. The game's directional light is (P_x, -|s|, P_z) (below, spec_meteo 2.3): it comes from
       (-P_x, |s|, -P_z), the sun's azimuth turned by half a turn. The sky's sun, axis and east are turned the same way
       (half a turn about the vertical: a rotation, the sky stays a sky), so that its sun's disc, its moon and its stars
       stand where the scene's light and the port's shadows come from. */
    for (k = 0; k < 3; k++) {
        float flip = k == 1 ? 1.0f : -1.0f;
        o->sky.sun[k] = flip * P[k];
        o->sky.pole[k] = flip * U[k];
        o->sky.east[k] = flip * E[k];
    }
    o->sky.hour_angle = wh;
    o->sky.year_f = fyear;
    o->sky.day_s = (float)H;
    o->sky.ok = 1;
    /* The directional light (P_x, -|s|, P_z): it always comes from above. */
    o->light_dir[0] = P[0];
    o->light_dir[1] = -fabsf(e);
    o->light_dir[2] = P[2];
    /* Day above the horizon, night under it: VisGroups 512 / 1024 (spec_circuits 1.6, spec_meteo 2.3), with the same
       sun and date as the colours. */
    o->day = e > 0;
    /* Morning goes night -> sunrise -> day, afternoon day -> sunset -> night. */
    {
        int dusk = morning ? 1 : 3;
        if (e < range[0]) {
            from = to = 0;
        } else if (e < range[1]) {
            from = 0;
            to = dusk;
            t = (e - range[0]) / (range[1] - range[0]);
        } else if (e < range[2]) {
            from = to = dusk;
        } else if (e < range[3]) {
            from = dusk;
            to = 2;
            t = (e - range[2]) / (range[3] - range[2]);
        } else {
            from = to = 2;
        }
    }
    /* The sky's sequence case k and the weight f of its second stage (spec_meteo 2.4, the table {0, 3, 5, 6}): night 6;
       morning 6 fading to 0 between a and b, 0, 0 fading on between c and d; day 3; evening 3 fading between d and c,
       5, 5 fading between b and a. Brianza: SKY04, SKY04 -> SKY00, SKY00, SKY00 -> SKY01, SKY01, SKY01 -> SKY03, SKY03,
       SKY03 -> SKY04: SKY02 never shows. */
    if (e <= range[0]) {
        sky_k = 6;
    } else if (e >= range[3]) {
        sky_k = 3;
    } else if (morning) {
        if (e < range[1]) {
            sky_k = 6;
            sky_f = (e - range[0]) / (range[1] - range[0]);
        } else if (e <= range[2]) {
            sky_k = 0;
        } else {
            sky_k = 0;
            sky_f = (e - range[2]) / (range[3] - range[2]);
        }
    } else {
        if (e > range[2]) {
            sky_k = 3;
            sky_f = 1.0f - (e - range[2]) / (range[3] - range[2]);
        } else if (e >= range[1]) {
            sky_k = 5;
        } else {
            sky_k = 5;
            sky_f = 1.0f - (e - range[0]) / (range[1] - range[0]);
        }
    }
    mix3(g_tod.amb[from], g_tod.amb[to], t, out_amb);
    mix3(g_tod.sun[from], g_tod.sun[to], t, out_sun);
    mix3(g_tod.fog[from], g_tod.fog[to], t, out_fog);
    for (k = 0; k < 3; k++) {
        o->ambient[k] = out_amb[k];
        o->light_color[k] = out_sun[k];
        o->fog_color[k] = out_fog[k];
    }
    /* Its brightness |directional| (0..sqrt 3): the AI headlights (spec_meteo 6.4). */
    o->bright = sqrtf(out_sun[0] * out_sun[0] + out_sun[1] * out_sun[1] + out_sun[2] * out_sun[2]);
    o->sky_k = sky_k;
    o->sky_f = sky_f;
    o->sun_s = e;
    o->day_s = (float)H;
}
