/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "spin.h"
#include "soft.h"

#include "apps.h"
#include "cockpit.h"
#include "glview.h"
#include "gmt.h"
#include "gmtcrypt.h"
#include "fsutil.h"
#include "image.h"
#include "lights.h"
#include "physics.h"
#include "mas.h"
#include "occl.h"
#include "omni.h"
#include "plat.h"
#include "port.h"
#include "prof.h"
#include "race.h"
#include "rainfx.h"
#include "rearview.h"
#include "rfm.h"
#include "settings.h"
#include "shaders.h"
#include "shadows.h"
#include "simthread.h"
#include "texcache.h"
#include "texanim.h"
#include "track.h"
#include "upfile.h"
#include "matreg.h"
#include "modfs.h"
#include "wiperfile.h"


#include <ctype.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* The game reads a GEN line by line without a bound (sub_5E0AF0, sub_5DF780: search paths, MAS files, instances and
   meshes made one at a time) and makes every primitive and material of the GMTs it loads: the model's parts, materials,
   instances, texture images, occlusion boxes and impacts, the load's mesh requests, search paths and upgrade tokens are
   lists that grow (list_grow), owned by the model (given back by clear_model) or by the load. */
/* DeformableInstance lines of a damage file, as the game reads them (sub_58F0A0: an array of 128 names, the lines past it
   left out); RestrictionSphere / ForceFieldSphere have no bound there (counted, then allocated): a growing list here. */
#define SPIN_DEFORM 128
/* Draw calls of the other view before the loaded variant is swapped (both drawn together never swaps). */
#define SPIN_SWAP_TICKS 30

/* A list that grows: room for `need` items of `size` bytes, its capacity doubled (from 16) in one block, the new items
   zeroed. The list as it was when the heap has no room (*cap unchanged). */
static void *list_grow(void *items, int *cap, int need, size_t size) {
    int n = *cap > 0 ? *cap : 16;
    void *p;
    if (need <= *cap) return items;
    while (n < need) n *= 2;
    p = realloc(items, (size_t)n * size);
    if (!p) return items;
    memset((char *)p + (size_t)*cap * size, 0, (size_t)(n - *cap) * size);
    *cap = n;
    return p;
}
/* 1 when the list p (capacity cap) holds `need` items, growing it if needed; 0 when the heap has no room. */
#define LIST_ROOM(p, cap, need) ((need) <= (cap) || ((p) = list_grow((p), &(cap), (need), sizeof(*(p))), (need) <= (cap)))

/* A list cut to its n items once it is complete (the room its doubling left given back to the heap). */
static void *list_fit(void *items, int *cap, int n, size_t size) {
    void *p;
    if (!items || n <= 0 || n >= *cap) return items;
    p = realloc(items, (size_t)n * size);
    if (!p) return items;
    *cap = n;
    return p;
}
#define LIST_FIT(p, cap, n) ((p) = list_fit((p), &(cap), (n), sizeof(*(p))))

enum { LIGHT_NONE, LIGHT_HEAD, LIGHT_BRAKE, LIGHT_REVERSE, LIGHT_RAIN, LIGHT_WARN };
enum { VARIANT_SPINNER, VARIANT_RACE };
enum { INST_PENDING = -3, INST_PROJECTOR = -2 };
enum { SHOW_OUTSIDE = 1, SHOW_COCKPIT = 2 };

typedef struct SpinPart {
    float *verts;
    /* The deformation (spec_deformation; deform.h): 0 none; DENT_GAME a mesh of a DeformableInstance, which the game
       dents; DENT_FLEX / DENT_RIGID a part the port makes follow the body's dents (port.h ~Lights Follow The Body,
       ~Parts Follow The Body): vertex by vertex, or whole as one piece. Its tables in dp; verts stay the rest. */
    uint8_t dent;
    struct DentPart *dp;
    float bound[4];
    int vcount;
    uint16_t *indices;
    int icount;
    unsigned tex;
    /* Its texture images by file number, frame_count of them from entry frame_at of the model's frame_tex (part_frame). */
    int frame_at;
    int frame_count;
    uint8_t seq[16];
    int seq_count;
    /* BACKFIRE (spec_effets 7.2): the images <base>NN of its animated material, in the model's table from bf_at. */
    short bf_at, bf_n;
    int src_blend;
    int dst_blend;
    int alpha_test;
    int scene;
    int overlay; /* a showroom part of the instance purchased / locked / not_purchased (SHOWROOM_*), 0 otherwise */
    int corner; /* 1..4 tyre (LF RF LR RR), 5..8 spindle, 0 body */
    uint8_t is_wheel_mesh; /* GMT/file is an actual wheel/rim/tyre mesh (is_spinning_wheel_mesh) */
    int lay;    /* its move to where the game draws it (gen_poses: the model's lay[lay - 1]), 0 none */
    int instance;
    int steer_mesh; /* WHEEL instance mesh which is actually the steering wheel, not bodywork grouped under it */
    int light; /* LIGHT_* when the material's texture frames show the lamp state */
    int disc;  /* brake disc glow: 1..4 corner, -1 until resolved */
    int dash;  /* cockpit instrument handle (gauge, LED, mirror), 0 for none */
    /* ~Lit Instruments (port choice, lit_class): SHADE_BACKLIT an instrument's face or a display, SHADE_BACKLIT_SOFT a
       switch, lit from behind while its car's headlights are on in the dark; 0 the rest. */
    uint8_t lit;
    int generic; /* index in k_generic, or -1. Ghosts rebind this slot to their own livery. */
    float lod_in, lod_out; /* metres, from the GEN MeshFile or its GMT. The part is drawn only inside that range. */
    float lod_c[3]; /* centre of the LOD distance: its mesh's, or the mesh it continues (spec_modeles_voiture 3.5) */
    float mesh_c[3], mesh_r; /* its mesh's bounding sphere, car space: the per-mesh frustum test (spec_perf 3.2) */
    /* The scene's omni lights (spec_eclairage 2): its mesh asks for them (GMT flag 0x4000000), and the mesh's own
       sphere (the file's, car space) its instance's list is made from. */
    uint8_t omni;
    /* Reflect=True on its GEN or SCN line (spec_scene_reflets 5.1): with a plane in the scene, its reflected copy is
       drawn before it in its bucket. */
    uint8_t reflect;
    float omni_c[3], omni_r;
    unsigned vbo, ibo;
    int mat;   /* its material in the model's mats[] (states, program, stage maps), -1 */
    /* The rest of each vertex (gmt_parse_full) until the buffer is made; kept with the CPU mesh of a deformable part. */
    float *uv4;
    uint32_t *colors;
    float *bump;
    /* Occlusion (port, occl.h): occ[0] the box of the whole part, occ[1..occ_n] those of its pieces of OCCL_PIECE_IDX
       indices with their back-face cones (occ_n 0: a part of one piece). Made with the buffers (upload_parts). */
    OcclPiece *occ;
    int occ_n;
    int occ_cones;   /* pieces with a cone */
    float occ_emin;  /* the smallest half extent of the pieces' boxes */
    /* Shadows (spec_ombres 1.1, 1.3): its mesh is a ShadowCaster whose shadow is made; a ShadowReceiver; recv_mobile: a
       receiver of the scene's moving list (its top instance, or the scene's instance, Moveable=True). */
    uint8_t cast, recv, recv_mobile;
    /* spec_circuits 11: the animation of its material when its base stage plays by itself, or of WARNINGLIGHT (clock -1
       none), as the load leaves it; each car drawn with the model keeps its own copy (SpinModel.anim, anim_at the part's
       rank among the animated ones, -1 none): the game's counter belongs to each primitive of each car's own meshes. */
    TexAnim ta;
    unsigned ta_view;
    int8_t ta_applied;
    int16_t anim_at;
    /* The mesh it came from (its rank in the model's loads) and its suspension deformation (1 + its entry in the model's
       susp[], 0 none; spec_circuits 11.4). */
    int mesh_no;
    /* The wiper tool's faces (wiperfile.h WIPER_FACE): its primitive's rank among its mesh's (adopt_mesh), and 1 + the
       blade its wiper file took it out for (wiper_split), 0 none. */
    int prim_rank;
    int8_t wt_blade;
    /* The wiper file's [Glass] (wiperfile.h WiperGlass, wf_glass_mark): 1 given the rain's glass, 2 left dry, 0 as
       rain_glass_prepare finds it. */
    uint8_t wf_glass;
    /* a part cut by wiper_split: each of its triangles' number in its primitive as loaded (0: the part's own order) */
    uint32_t *wt_tri;
    int16_t susp;
    /* The port's soft pieces (port.h ~Soft Pieces): 1 + its group in the model's sg[], 0 none; each vertex's panels
       (soft_word: the panel its place lies in, the panel of its triangles, the hinges between them); psplit: its vertices
       were cut by panel at the load (a vertex on a panel's side is one per panel, so that the panels can come apart). */
    int16_t soft;
    uint8_t psplit;
    uint32_t *sw;
    /* Each vertex's group of triangles in its soft piece (SoftGroup's, 0xFF none): a group that comes off alone takes it. */
    uint8_t *scl;
    /* spec_objets_etat 2 to 4: a part of a tyre instance whose base stage has images, which follow its wheel's spin
       (sub_588A70; its wheel: corner); 2 when its material is TREAD, TREADMED or TREADLOW (then the compound's image,
       sub_588A30); 0 none. Its animation (ta) holds the counter the images set. */
    uint8_t spin_img;
    /* The port's rain on the cars (~Rain Car Wetness, rainfx.h): 1 + its first vertex in its model's exposure texture
       (SpinModel.rx_tex), 0 none (it stays as the game draws it); its surface's class (GFX_RAIN_*). */
    int rx_at;
    uint8_t rx_cls;
    /* ~Rain Windscreen (rainfx.h rainfx_glass_model): 1 + its first vertex in its model's glass unwrap's texture, 0
       none; 1 when it is blended over what is behind it (SRC_ALPHA, INV_SRC_ALPHA: the water can bend that picture). */
    int rg_at;
    uint8_t rg_over;
} SpinPart;

/* A part of a mesh the suspension pulls (spec_circuits 11.4; vehgfx.cpp, sub_58B9E0 at the load, sub_58BF10 at each
   frame): its vertices as uploaded at rest, each one's wheel (-1 none) and weight between its inner (0) and outer (1)
   points; the blocks its pulled vertices are written into, a few frames in turn (the GPU reads a block for up to three
   frames), each with the frame and car it holds. */
#define SUSP_RING 12
typedef struct SuspPart {
    int part;
    int stride, vcount;
    uint8_t *bytes;
    float *w;
    int8_t *wheel;
    /* Its blocks of pulled vertices, one per car and frame while the GPU may read it: ring of them, grown by SUSP_RING
       when every one is in use (the game pulls each car's own mesh, without a limit on the cars of a frame). */
    int ring;
    unsigned *vbo;
    void **blk;
    unsigned *frame;
    int *car;
    int next;
} SuspPart;

/* A shadow's own mesh (ShadowObject: never drawn, spec_ombres 1.1), kept apart from the parts: positions only, drawn
   into the model's shadow map. A mesh's primitives go into one buffer while their vertices fit the 16-bit indices. */
typedef struct SpinShadowMesh {
    unsigned vbo, ibo;
    int icount;
    int instance;
    float lod_in, lod_out, lod_c[3];
} SpinShadowMesh;

/* The model's shadow (spec_ombres 1.4): the caster of its top instance, whose map takes the casters of that instance
   and of its children. */
#define CAR_SLICES 80 /* the body's half width in slices of 0.1 m along the car (8 m) */
#define CAR_LAYERS 12 /* and in layers of 0.1 m up from the front tyres' tops (1.2 m) */
#define CAR_BINS 30   /* the body's top, in bins of 0.05 m across the car from its centre line (1.5 m) */

typedef struct SpinModelShadow {
    int valid;
    int inst;           /* the instance that holds it */
    ShadowSpec spec;
    char blot[64];
    float c[3], r;      /* its mesh's sphere, car space */
} SpinModelShadow;

/* A material of a model as the game draws it (spec_shaders 1.3, 6.1): its level's states and program, and the maps of
   its other stages (the base map is the part's own, which liveries and gauges replace). */
/* A stage of the level other than the base with several images (spec_objets_etat 3.1, sub_5D1350): every stage of a
   primitive's material shows the file of its own reading order at the primitive's one counter (a wheel's blur band, its
   tread's compound); tex is entry 0's file (the image at rest), img[s][k] entry k's for k < STAGE_IMAGES (0: entry 0's). */
#define STAGE_IMAGES 4
typedef struct SpinMat {
    RMat r;
    unsigned tex[RS_COUNT];
    unsigned img[RS_COUNT][STAGE_IMAGES];
} SpinMat;

typedef struct MeshReq {
    char file[64];
    char token[24];
    int inst;
    float lod_in, lod_out;
    int has_in, has_out; /* LODIn / LODOut on the GEN line; otherwise the GMT's own (spec_modeles_voiture 3.5) */
    /* The feeler generation (SpinFeelShape): CollTarget=True on the line, a ShadowObject, and a mesh the port does not
       draw (Render=False, ShadowObject) but reads for the generation only. */
    unsigned char coll, shadow, feel_only;
    /* A mesh the game loads and keeps without drawing it (Render= / Visible= other than TRUE, its instance's Render=, a
       ShadowObject it keeps, the showroom's COCKPIT and MIRROR): its GMT's materials take their place in the registry
       by name when it loads, in the GEN's order (sub_5DFD30 loads the GMT with sub_5D4E20 before it reads the line's
       keys; spec_materiaux_textures 1). reg_only: read for that alone. */
    unsigned char reg, reg_only;
    /* Shadows (spec_ombres 1.1, 1.3): 1 a ShadowCaster, 2 a ShadowObject, of a mode the game takes; ShadowReceiver=TRUE;
       the key's values and the blot's file. */
    unsigned char cast, recv;
    ShadowSpec sspec;
    char blot[64];
    unsigned char reflect; /* Reflect=True on its line: drawn again through the scene's plane (spec_scene_reflets 5) */
    unsigned char ps_lost; /* partsurvey: not found in the window, or not read as a GMT */
    int blk;               /* the instance block that holds it (GenBlock), -1 none */
    /* Filled while loading: the parts it became and the centre of its LOD distance. */
    int first_part, part_end;
    float centre[3];
} MeshReq;

/* The MeshFile lines of a load, in file order (a list that grows, given back at the end of the load). */
typedef struct MeshReqs {
    MeshReq *v;
    int n, cap;
} MeshReqs;

/* ---- Where the game draws an instance's meshes (spec_modeles_voiture 3.9; sub_5DFD30, sub_5D4A10, sub_5D2F00,
   sub_58B2B0, sub_588E20, sub_58D890) ----
   Each GMT keeps its vertices in its own frame, with a pose in its header (the place at 0x13C and three angles at
   0x148: the matrix at 0xF8 is their product). Loading a MeshFile poses its instance with that header (sub_5D4A10 ->
   sub_5D2F00), every MeshFile line of the block in turn, before the line's other keys are read: the last one of the
   block wins; a line without a MeshFile poses it with its Pos= / Orient= values (its own Orient line's angles, 0
   without; a Pos= on a MeshFile line is not read). Every mesh of an instance is drawn in that one pose, under its parent
   instance's (a child's world is its pose times its parent's, sub_5D3620 -> sub_5C7B00; not followed: the port
   draws a child in its own pose alone, as track.c does. SSTR's Ferrari 360 Modena's race GEN ends its steering
   wheel's block with a "}" and a tab, which closes it in a car's GEN (gen_closing, spec_petits_systemes 7.2): the
   instances after it are the root's, each in its own pose, as the user saw in the real game, its bumpers, bonnet and
   windows in place when it steers). Three instances have it replaced: the car's root
   (SLOT<ID>, sub_590CB0's this+4) takes the car's place and angles at each frame (sub_58D890; the showroom's sub_4CD250
   the same): its meshes are drawn in the car's frame as their files hold them; the tyres and spindles LFTIRE..RRTIRE,
   LFSPINDLE..RRSPINDLE (sub_5D3370: the first instance of that exact name) are moved at the load by their tyre's
   centring c, the same for a corner's tyre and spindle (sub_58B2B0), and placed at each frame at the wheel with its
   own turn (sub_588E20, sub_588D50): a spindle's meshes are drawn in its tyre's frame, wherever their own pivot is.
   The port lays each mesh out with its own matrix (gmt.c), and keeps that layout for everything a load reads from the
   meshes (the physics: feelers, hull, pieces, wheels, the placement's front; lamps, shadows' spheres, LODs), so that the
   simulation does not change; gen_poses gives each block the pose the game draws its meshes in, and each part carries
   the move from its own layout to that pose (gmt_layout, SpinPart.lay), applied when it is drawn. Until 28 November
   2026 a mesh
   whose pivot was not its instance's stayed where its own pivot put it: SSTR's Dodge Viper GTS ACR's rear wheels
   (DOD_SRT10_WHEEL_LR_LODA.GMT, pivot 1 m behind, in a block whose caliper ends at 0) sat 1 m behind the car, their
   red calipers turning about them; the Panoz Esperante's RFSPINDLE, which holds the left rear caliper
   (EspCoupe_Upgrades.gen: MeshFile=<LRSPINDLE>), turned with the front right wheel at the rear of the car. */
typedef struct GenBlock {
    int inst, parent;      /* the instance it opens; the block around it (-1 at the top) */
    int kind;              /* what posed it last: 0 nothing, 1 a MeshFile (file), 2 a Pos= / Orient= line (pos, ori) */
    char file[64];
    float pos[3], ori[3];  /* its Pos= and Orient= lines' values so far (0 without) */
    uint8_t dropped;       /* left out by its VisGroups (sub_5DFD30) */
    int corner;            /* the game's tyre (1..4) or spindle (5..8) by its exact name, 0 none */
    float pose[12];        /* its own pose (rows, place) */
    float world[12];       /* its pose in the car's frame (its parents' not composed: see above) */
    float target[12];      /* where its meshes are laid out in the car's frame at rest */
} GenBlock;
static GenBlock *g_blk;
static int g_blk_n, g_blk_cap;
static int g_gen_blk = -1; /* the block whose lines parse_gen reads (add_mesh_req) */
/* The layout adopt_mesh gives the parts it makes (lay_add's), 0 none; the measure's move for mark_corner. */
static int g_adopt_lay;
static float g_mark_lay[12];
/* The wiper tool (wipertool.c; PORTING "The wiper tool (the port's own)"): the player's model keeps its meshes' arrays
   (the faces picked), loads with the tool's file instead of the disk's (g_wt_live), and keeps the plain files of the
   meshes its file names, with the GEN's line of each (the export); the name of each of its meshes by its load's rank
   (SpinPart.mesh_no), the cockpit info it read. */
static int g_wt_keep;
static const WiperFile *g_wt_live;
static SpinWiperMesh *g_wt_mesh;
static int g_wt_mesh_n;
static char (*g_wt_names)[64];
static int g_wt_names_n;
static char g_wt_cockpit[PATH_CAP];
static int g_wt_marks_on;
/* The load's moves (the log, matsurvey): meshes moved, the largest move and its mesh. */
static int g_pose_moved;
static float g_pose_most;
static char g_pose_most_mesh[64];
/* (matsurvey: the first meshes moved, their instance and their move) */
#define POSE_LIST 24
static struct {
    char mesh[48], inst[24];
    float moved;
} g_pose_list[POSE_LIST];

typedef struct SpinInstance {
    char name[24];
    int light;
    int lamp_taken; /* head and brake lamps: the mesh they switch is found (the first of the glow's name, mesh_light) */
    int deform;
    int act;      /* 1 the damage file's ActivateInstance (drawn once a piece is knocked off), 2 its DeactivateInstance */
    int show;     /* SHOW_* views */
    int steering;
    int arms;     /* ARMS: shown only on the watched car */
    int driver;   /* HELMET, BODY (DRIVER without one), ARMS: off while the driver is out (spec_modeles_voiture 3.8.3) */
    int backfire; /* BACKFIRE: drawn as a mesh with the image of its animation (spec_effets 7.3) */
    unsigned vis; /* VisGroups of the instance and its parents: drawn only when all are in the run mask */
    int aux_corner; /* AUX..TIRE: the wheel (1..4 LF RF LR RR) it turns with, 0 for none */
    int gone;     /* the piece (PHYS_GONE_* bit) it goes with when knocked off: its own, else a parent's; -1 none */
    int piece;    /* the piece whose object it is (FWING, RWING, DEBRISn, LFTIRE.. RRTIRE: sub_590CB0), -1 none */
    float pivot[3], basis[9]; /* its pose: its last mesh's pivot and turn, car space (spec_scene_reflets 2) */
    int posed;
    int bounded;
    float lo[3], hi[3]; /* undamaged bounds, car space */
    int parent;   /* the instance whose block holds it, -1 at the top of the GEN */
    int moveable; /* Moveable=True in its block: a shadow object needs the moving shadows */
    /* Shadows (spec_ombres 1.4): its own meshes cast (a caster made, or a shadow object), with this line; a child's go
       into the map of the top one, and become a shadow of their own when the piece is knocked off. */
    int has_cast;
    ShadowSpec cast_spec;
} SpinInstance;

/* A piece that can come off (spec_circuits 4.9), as its object takes it (objects.h ObjPartMesh): its first mesh's
   vertices and the 8 of its largest mesh the contact points take (sub_558680's choice, geometry alone), about its
   instance's origin in its own axes (its GMTs' own vertices less the centring the game gives the instance at the car's
   load, spec_contact 18); its meshes' box and farthest vertex. inst -1: the model has no such instance. pivot0: its GMT's
   pivot (car space); centre: that centring (the instance's origin is pivot0 + centre); turned: its GMT has a turn. */
typedef struct SpinPiece {
    int inst;
    float *first;
    int nfirst;
    float pts[8][3];
    int npts, big_n;
    float lo[3], hi[3], grid_r;
    float pivot0[3], centre[3], grid_r0; /* grid_r0: the farthest vertex from pivot0 (port tool, parttest) */
    int turned;
    /* ~Part Torn Off By The Air (port.h): each half's object as its piece's (half 0 low, 1 high along its length, the
       halves of physics.c): its first mesh's vertices about the half's middle (its contact points are sampled from them),
       their box and the farthest one (piece_halves). */
    float *hfirst[2];
    int hn[2];
    float hlo[2][3], hhi[2][3], hr[2];
} SpinPiece;

/* The deformation's tables of a part (dent_prepare): each vertex's limit (squared) and the vertices each
   ForceFieldSphere can reach (deform.h); the faces each vertex's normal is made from after a dent (sub_58A010: those
   of its mesh with a vertex within 5 mm of it, facing away from its instance's origin, distinct normals, 7 at most;
   adj[adj_at[v] .. adj_at[v + 1]) = part << 20 | triangle); a follower's body vertices (FOLLOW_K per vertex, part <<
   16 | vertex, and their weights) or its rigid group; its rest sphere. */
#define FOLLOW_K 4
typedef struct DentPart {
    float *lim2;
    int *fat, *fv;
    int *adj_at, *adj;
    uint32_t *fref;
    float *fw;
    int rig;
    float c[3], r;
} DentPart;
enum { DENT_NONE, DENT_GAME, DENT_FLEX, DENT_RIGID };
typedef struct DentCar DentCar;
typedef struct DentRig DentRig;
static DentCar *dent_car_of(int car, int make);
static const float *dent_verts(const DentCar *dc, int p);

/* The GEN's HEADLIGHT projector (spec_phares 1.2): the first block of that name; its keys with the game's defaults. */
typedef struct SpinProjector {
    int valid;
    int done;        /* its block closed: a later Projector=Headlight is another projector, never switched */
    float pos[3];
    float dir[3];
    float radius;    /* 1 */
    float offset;    /* 5000 */
    float lod_out;   /* 10000 */
    int dyn;         /* Dyn=True: lights the moveable objects */
    int active;      /* Active= (True when absent): on at creation (spec_phares 1.2) */
    int paired;      /* both head lamp instances, HLIGHTDS and HLIGHTPS: the headlights switch it (lamp_pairs) */
    int src_blend;   /* (ONE, ZERO) */
    int dst_blend;
    char texmap[64];
    unsigned tex;
    int tex_w, tex_h;
    /* The port's lamps (lights.h LightsProjector.head, tail; projector_lamps), car space: each side's lamp (the same
       place twice for one lamp); the triangles they were found from (0: the nose's, or the head lamps mirrored). */
    float head[2][3], tail[2][3];
    int head_mesh, tail_mesh;
    /* ~Beam Light's stencil: the picture's smooth copy (lights.h LightsProjector.stencil; beam_stencil), 0 none. */
    unsigned stencil;
    /* ~Beam Colour From The Mod: the lamps' colour (lights.h LightsProjector.colour; beam_colour); the mean colour of
       the picture's lit texels and how many (beam_stencil). */
    float colour[3];
    float pic_mean[3];
    int pic_lit;
} SpinProjector;

typedef struct TokenDef {
    char name[24];
    char value[64];
} TokenDef;
/* The upgrade tokens of a load (a list that grows). */
typedef struct TokenDefs {
    TokenDef *v;
    int n, cap;
} TokenDefs;

/* GEN preprocessing mode: the spinner, or the detail level whose <LOW>/<MED>/<HIGH>/<MAX> lines stay. */
enum { GEN_SPIN, GEN_LOW, GEN_MED, GEN_HIGH, GEN_MAX };

typedef struct GenCtx {
    const TokenDef *defs;
    int def_count;
    int mode;
    int dash_high;
    char vehdir[96];
    char teamdir[256];
} GenCtx;

/* SearchPath ('P') and MASFile ('M') lines of a GEN or scene, in file order (a list that grows). */
typedef struct GenDir {
    char kind;
    char value[160];
} GenDir;
typedef struct GenDirs {
    GenDir *v;
    int n, cap;
} GenDirs;

/* Generic material names and the suffix appended to the livery prefix, in the order the game lists them. */
static const char *const k_generic[][2] = {
    {"wccarbody", ""},
    {"wcspinner", ""},
    {"wcwindow", "window"},
    {"wcrims", "rims"},
    {"wcdriver", "driver"},
    {"wcarms", "arms"},
    {"wcwing", "wing"},
    {"wchelmet", "helmet"},
    {"wcpitbody", "pitbody"},
    {"wcpithelmet", "pithelmet"},
    {"wclollipop", "lollipop"},
    {"wcrefueler", "refueler"},
    {"wcextra0", "extra0"},
    {"wcextra1", "extra1"},
    {"wcextra2", "extra2"},
    {"wcextra3", "extra3"},
    {"wcextra4", "extra4"},
    {"wcextra5", "extra5"},
    {"wcextra6", "extra6"},
    {"wcextra7", "extra7"},
    {"wcextra8", "extra8"},
    {"wcextra9", "extra9"},
    /* Only on request, for the pit box (spin_pitbox_tex); never matched against a car material. */
    {"pitbox", "pitbox"},
};
#define GENERIC_SLOTS ((int)(sizeof(k_generic) / sizeof(k_generic[0])))
/* The car's own generic materials: every slot but the pit box. */
#define GENERIC_CAR_SLOTS (GENERIC_SLOTS - 1)
#define SLOT_HELMET 7
#define SLOT_PIT_FIRST 8
#define SLOT_PIT_LAST 11
#define SLOT_EXTRA0 12
#define SLOT_PITBOX (GENERIC_SLOTS - 1)

/* How a texture is made, from the material stage that names it (spec_modeles_voiture 4.4, 5). */
typedef struct TexUse {
    uint32_t flags;  /* GMT_STAGE_*: no reduction, mips, colour key */
    int mip_levels;  /* -1 all */
    uint32_t key;    /* the stage's key word "w120" (with GMT_STAGE_KEY only its alpha byte counts, image_stage_key) */
    int type;        /* the stage's type (1 diffuse...): some types are never keyed */
} TexUse;

/* The livery files a car can take (spec_modeles_voiture 6.2): names from its VEH, the player's skin and helmet,
   the current event's TrackLivery. Prefixes keep their extension when the file gives one. */
typedef struct LiverySet {
    char sig[400];          /* VEH folder|DefaultLivery of an opponent's set, "" for a free entry */
    char event[72];         /* the EventName its TrackLivery was picked for */
    char dir[PATH_CAP];          /* the VEH folder */
    unsigned char has_imposed; /* the car has an imposed name (the player's, even empty); opponents offline never */
    char imposed[96];       /* the player's skin (or an online livery), relative to the VEH folder */
    char body[128];         /* the body map file the car loaded (relative to its folder), "" when none (spec 6.4.3) */
    unsigned char body_known;
    char helmet[320];       /* the driver's helmet, full path, without extension */
    char track[96];         /* TrackLivery of the current event */
    char pit[96];           /* PitcrewLivery */
    char def[96];           /* DefaultLivery */
    char extra[10][48];     /* ExtraN: replaces the "extraN" suffix */
    signed char extra_stage[10]; /* ExtraNTexStage: stage of the level that takes the map, 0 = the base stage */
    int vslot1;             /* 1 + the car's vehicle slot (0 the player, 1 + its entry an AI): the <material>_nnn.dds
                               that fill its short candidate lists (spec_materiaux_textures 3); 0 none (probes) */
    unsigned tex[GENERIC_SLOTS];  /* an opponent's paint per slot (256 px), resolved once */
    unsigned char got[GENERIC_SLOTS];
} LiverySet;

/* One loaded GEN. Slot 0 is the player. Other slots are opponent GEN files (Levin and Trueno are different
   meshes), allocated when first used: the game loads every car of the field with its own model, so there is one
   slot per opponent GEN (the game's 103 opponents and the safety car fit: spec_nombre_adversaires 1). The same GEN
   file shares a slot. */
#define BODY_MODELS (GAME_SLOTS - 1)

/* g7 (spec_retros_cockpit 3): the instances a car's display modes switch, found by name under SLOT<ID> as the game
   finds them (sub_590CB0): the root, the tyres, the spindles, the suspension instances of the damage file (FLSuspIns...),
   the wings, the debris, COCKPIT, SUSPENSION, HELMET, ARMS, BODY (else DRIVER), WHEEL, the intact and damaged variants
   (DeactivateInstance, ActivateInstance) and the wipers. */
enum {
    DR_ROOT,
    DR_TIRE0,
    DR_SPINDLE0 = DR_TIRE0 + 4,
    DR_SUSPINS0 = DR_SPINDLE0 + 4,
    DR_FWING = DR_SUSPINS0 + 4,
    DR_RWING,
    DR_DEBRIS0,
    DR_COCKPIT = DR_DEBRIS0 + 12,
    DR_SUSPENSION,
    DR_HELMET,
    DR_ARMS,
    DR_BODY,
    DR_WHEEL,
    DR_INTACT,
    DR_DAMAGED,
    DR_WIPER0,
    /* the wipers' slots (WSLOTS, below): WIPERLEFT, WIPERFIGHT, WIPERREAR, then the wiper file's blades of the port's
       only */
    DISP_ROLES = DR_WIPER0 + 3 + WIPER_BLADES
};

/* The model's wipers' slots (SpinModel.wiper): 0 WIPERLEFT and 1 WIPERFIGHT (the game's two, turned every frame), 2
   WIPERREAR (the game never turns it), 3 + k the wiper file's blade k of the port's only (its instance ORWBLADE<k+1>,
   wiperfile.h wiper_port_name; PORTING "The wiper tool (the port's own)"). */
#define WSLOTS (3 + WIPER_BLADES)

typedef struct SpinModel {
    /* Its parts: one for each primitive of the meshes it loads (part_room). */
    SpinPart *parts;
    int part_count, part_cap;
    MatRegHold matreg;  /* its references in the scene's registry of materials by name (matreg.h) */
    int car_count;
    char loaded[PATH_CAP];
    char graphics[PATH_CAP]; /* the GEN file loaded (its path): the key opponents share a model by */
    char genstring[24]; /* VEH GenString used to expand GEN tokens (e.g. <34>): same GEN can yield different meshes */
    unsigned up_key;    /* with the GEN tokens its upgrade levels define (up_tokens_key): an opponent's levels */
    int wanted;         /* an opponent model the field being planted takes (spin_bodies_begin / spin_bodies_end) */
    int twin;           /* an opponent model of the player's own GEN (loaded at Opponent Detail): drawn by the AI,
                           while the physics keeps reading the player's model (wheels, front) as before */
    float radius;
    float cx, cy, cz;
    float floor_lift;
    float front_z; /* lowest z of the outside box: the front of the body */
    /* ReflectPlane=(a, b, c, d) of its GEN (spec_scene_reflets 5.1): the normal made unit, d kept; the scene takes it
       (the showroom's, or the track's in a race: the last read wins). (0, 0, 0, 0) or none: off. */
    float rplane[4];
    int rplane_on;
    /* The model's textures and their keys: as many as its materials name (the game keeps no list per model to fill),
       grown by tex_room, given back by clear_model. */
    unsigned *textures;
    char (*tex_name)[72];
    int texture_count, texture_cap;
    /* Base stage of each generic material of the model: how a livery map put there is made. */
    TexUse generic_use[GENERIC_SLOTS];
    /* The texture the generic material itself names (the first GMT that has it, as the game's materials are global by
       name): what its parts show when no livery file loads, kept so that a new skin can be put on without a reload. */
    char generic_own[GENERIC_SLOTS][64];
    short generic_own_frame[GENERIC_SLOTS];
    /* The tyre's measure where its own file's pivot puts it (mark_corner: the centre of the box of the instance's largest
       mesh, and its radius), in the layout the load's other readers of the meshes have (the discs, the suspension's
       parts, the car's kind, the soft pieces' ground). */
    float wheel_geom[4][4];
    /* The wheel's centre (spec_placement 3.1). In a race model the tyre instance's origin once the game has centred it
       at the load (sub_58B2B0: its pose, the block's last MeshFile's, plus the centre of the box of its meshes of the
       best mark in their own frame, x moved by the cockpit info's WheelOffsets; piece_finish, wheel_centres), the
       game's W_i: the physics' wheel (spin_wheel_geom, w->visual) and the point the drawn tyre and its spindle are
       placed at and turned about (wheel_transform), one value for both as in the game. In the showroom the measure
       moved as its mesh's layout (SpinPart.lay), the point showroom_tilt turns the tyre about. Until 29 November 2026
       the physics read wheel_geom and the drawn wheel went there: the same for most cars, up to 5 cm off for 114 of the
       installed VEHs, 1 m for SSTR's Dodge Viper GTS ACR's rear wheels (their file pivoted 1 m behind), drawn behind
       the car. */
    float wheel_centre[4][3];
    /* The parts' moves to their instance's pose (gen_poses), rows: v_new = v A + t. */
    float (*lay)[12];
    int lay_n, lay_cap;
    int wheel_found[4];
    /* The port's animated pit crew (crew.h): each wheel's half width (half its x extent) and its nut, the outermost
       point of its meshes within 0.3 of its radius from its axle, from its centre outwards (model frame). */
    float wheel_hw[4], wheel_nut[4];
    /* The port's animated pit crew (~Pit Crew Car Kind, crew.h): kind 1 an open-wheeler (no body part above either front
       tyre), 0 a closed car, -1 not measured; body_hw[k] the body's half width above the front tyres' tops in the slice
       of z [body_z0 + 0.1 k, + 0.1) (model frame), -1 none there. Measured on the CPU meshes before their upload. */
    int kind;
    float body_z0, body_y0;
    float body_hw[CAR_SLICES][CAR_LAYERS];
    /* body_top[k][b]: the body's highest point in the slice k with |x| in [0.05 b, + 0.05), model frame; -1e30 none */
    float body_top[CAR_SLICES][CAR_BINS];
    /* the car's box (every part of LODIn 0 but the scene's, wheels included), model frame: its footprint for the crew */
    float box_lo[3], box_hi[3];
    /* What the physics' feeler generation reads from a race model (spin_body_feeler_shape). */
    SpinFeelShape feel;
    /* The collision hull of a race model (spin_body_hull): the triangles of the root instance's CollTarget meshes, in
       the order the game tests them, three vertex numbers each into the vertices (model frame); the end of each mesh's
       run. */
    float *hull_v;
    int hull_vn, hull_vroom;
    int *hull_i;
    int hull_n, hull_room;
    int *hull_mend;
    int hull_meshes, hull_mroom;
    /* Each tyre instance's x extent over its meshes of LODIn 0 (spec_effets 8.2: the skids' width). */
    float tyre_x[4][2];
    int tyre_ok[4];
    /* The images of the BACKFIRE instance's animated materials (spec_effets 7.2), 32 shown at most, and image 0. */
    unsigned *bf_tex;
    int bf_used, bf_cap;
    /* The images of its parts' animated, lamp and instrument materials (SpinPart.frame_at). */
    unsigned *frame_tex;
    int frame_used, frame_cap;
    SpinInstance *inst;
    int inst_count, inst_cap;
    SpinProjector proj;
    SpinShadowMesh *shobj;
    int shobj_count, shobj_cap;
    SpinModelShadow shadow;
    float glow_range[4][2];
    /* The damage file's vertex keys (deform.h) and DeformableInstance names. */
    DeformSettings dset;
    char deform_names[SPIN_DEFORM][64];
    int deform_count;
    /* The deformation of each car drawn with the model (struct DentCar, by draw id + 2): its list of operations, kept by
       clear_model and done again on the model's new meshes (dent_reload), and its parts' vertices and buffers; the
       rigid followers' groups (struct DentRig); dent_ok: the model's tables are made (dent_prepare). */
    DentCar *dcar;
    int dcar_n;
    DentRig *rig;
    int rig_n;
    int dent_ok;
    /* The port's soft pieces (~Soft Pieces): the model's groups (struct SoftGroup), each one instance. */
    struct SoftGroup *sg;
    int sg_n;
    int variant;
    float steer_axis[3];
    int front_in_cockpit;
    /* The cockpit info's BodySparks (default 0): the car rubbing another sparks when both have it (spec_contact 17.4). */
    int body_sparks;
    /* The cockpit info's WheelOffsets (wheels 0 to 3, default 0): added in x to each tyre's centring (sub_58B2B0). */
    float wheel_offsets[4];
    /* The cockpit info's FlowCenter (car space, default 0): the centre the effects' flow goes round (spec_effets_restants 5). */
    float flow_center[3];
    float steer_pivot[3];
    int steer_pivot_found;
    char activate[24], deactivate[24];
    /* The pieces that can come off, by PHYS_GONE_* bit (spin_part_model, spin_piece_shape). */
    SpinPiece piece[PHYS_GONE_N];
    /* ~Part Needs A Support (support_prepare): what each piece's halves rest on (physics.h PhysPartModel.support); per
       instance that never comes off, the pieces' halves it rests on when it touches no instance of the body (0: on the
       body). sup_ok: read. */
    unsigned sup[PHYS_PARTS][2];
    unsigned *inst_sup;
    int sup_ok;
    unsigned sup_said; /* port tool (log): the pieces whose objects were seen carrying what rested on them */
    SpinMat *mats;
    int mat_count, mat_cap;
    /* An opponent model of a field being planted: its textures wait until every model of the field has its geometry
       in the GPU heaps (struct BodyDefer; GPU memory budget, port). 0 once they are bound. */
    void *defer;
    /* Occlusion (port, occl.h): the box of the whole car in its own space (its parts' boxes, half a metre around for
       the wheels' travel and steering), made at its first draw. */
    float occ_c[3], occ_e[3];
    int occ_ok;
    /* The parts' boxes and cones, in one block of the model (SpinPart.occ points into it): blocks of their own would
       leave holes in the newlib heap (a block for each part raised its top by 2 MiB in the heaviest session). Sized at
       the upload to what its parts need (occ_room). */
    OcclPiece *occ_store;
    int occ_used, occ_cap;
    /* g7: the instances of the display modes (DR_*, -1 when absent), found at the first draw that needs them; the
       damage file's suspension instances (FL, FR, RL, RR); the wipers (spec_retros_cockpit 5): their rates and angles
       from the cockpit info, their angle now, and the pivot of their first mesh. */
    short disp_role[DISP_ROLES];
    int disp_roles_ok;
    char susp_ins[4][24];
    /* spec_circuits 11.4: the damage file's xxSuspConn (inner and outer points, fractions of the mesh's |x| span; (0, 0)
       without the key), the pulled parts, the meshes adopted so far. */
    float susp_conn[4][2];
    SuspPart *susp;
    int susp_n;
    /* The pull each car drawn with the model keeps (susp_car). */
    struct SuspCar *susp_car;
    int susp_cars;
    int mesh_serial;
    RvWiper wiper[WSLOTS];
    float wiper_pivot[WSLOTS][3];
    int wiper_pivot_ok[WSLOTS];
    /* The wiper file's: each slot's wait at the start (Delay=, s; wiper_wait the time left), its piece's placement
       (Move=, Turn=: wiper_pm, column-major, wiper_pm_on 1 when it is not the identity). */
    float wiper_delay[WSLOTS], wiper_wait[WSLOTS];
    float wiper_pm[WSLOTS][16];
    unsigned char wiper_pm_on[WSLOTS];
    /* The axis each turns about, car space (the game's: its instance's y, the car's unless the blade sits in a posed
       instance, gen_poses), and the model's wiper file (wiperfile.h; PORTING "The wiper tool (the port's own)"): wf the
       file as the load read it, 0 none; wf_on 1 applied (mesh or shader), 0 left out (the car's own files declare the
       game's wipers); wf_src 1 the player's (plat_wipers_dir), 2 the modder's beside the GEN, 3 the wiper tool's own. */
    float wiper_axis[WSLOTS][3];
    WiperFile *wf;
    int wf_on, wf_src;
    /* the car's own files turn the game's wipers: only the file's blades of the port's only are applied */
    int wf_own;
    /* spec_circuits 11: the animated parts' state of each car drawn with this model, anim[slot x anim_parts + k] (slot =
       its draw id + 2: the safety car 0, the player 2, the AI i 3 + i), made from the parts' load state at the car's
       first draw (a primitive the game never drew never stepped). */
    struct CarAnim *anim;
    int anim_slots, anim_parts;
    /* Its set of instruments (cockpit.h): 0 the player's (the player's model, a model of its GEN, or ~Shared Opponent
       Cockpits), else its own. */
    int ck_set;
    /* The port's rain on the cars: its vertices' exposure and heat (rainfx.h rainfx_expo_model), 0 none; its body's box
       and its wheels' centres (car space) for its wetness's map. */
    unsigned rx_tex;
    float rx_lo[3], rx_hi[3], rx_wheel[4][3];
    /* ~Rain Windscreen: its glass's unwrap (rainfx.h rainfx_glass_model), 0 none. ~Rain Wipers: its own wipers given to
       it (rg_own_done), rg_own_n of them, each one's index in wiper[] (rain_own_wipers). */
    RainGlassModel *rg;
    int rg_own_done, rg_own_n;
    signed char rg_own_k[RAIN_WIPERS];
    /* ~Rain Car Drips: its drops' sources (rainfx.h rainfx_drips_model), 0 none. */
    RainDripModel *rd;
} SpinModel;

static SpinModel g_player_model = {
    .radius = 2.0f,
    .steer_axis = {0.0f, 0.0f, 1.0f},
    .front_in_cockpit = 1,
    .kind = -1,
};
static SpinModel *g_models[1 + BODY_MODELS] = {&g_player_model};
static SpinModel *g_m = &g_player_model;
/* Opponent loads must not reset the player's cockpit needles. */
static int g_keep_cockpit;
static int g_body_twin; /* the opponent body being loaded is of the player's GEN (its cockpit is the player's) */

#define g_parts g_m->parts
#define g_part_count g_m->part_count
#define g_car_count g_m->car_count
#define g_loaded g_m->loaded
#define g_radius g_m->radius
#define g_cx g_m->cx
#define g_cy g_m->cy
#define g_cz g_m->cz
#define g_floor_lift g_m->floor_lift
#define g_front_z g_m->front_z
#define g_textures g_m->textures
#define g_tex_name g_m->tex_name
#define g_texture_count g_m->texture_count
#define g_wheel_geom g_m->wheel_geom
#define g_wheel_found g_m->wheel_found
#define g_inst g_m->inst
#define g_inst_count g_m->inst_count
#define g_proj g_m->proj
#define g_glow_range g_m->glow_range
/* The largest move a dent gives a vertex (DefaultLimit; at least 1 m before the damage file is read). */
#define g_max_limit (g_m->dset.lim_max > 0.0f ? g_m->dset.lim_max : 1.0f)
#define g_deform_names g_m->deform_names
#define g_deform_count g_m->deform_count
#define g_variant g_m->variant
#define g_steer_axis g_m->steer_axis
#define g_front_in_cockpit g_m->front_in_cockpit
#define g_steer_pivot g_m->steer_pivot
#define g_steer_pivot_found g_m->steer_pivot_found
#define g_activate g_m->activate
#define g_deactivate g_m->deactivate
#define g_mats g_m->mats
#define g_mat_count g_m->mat_count

static char g_status[96];
static float g_yaw;
/* The game's turn of the showroom (spin_showroom_turn): game set at its first call and kept (the yaw is then the
   game's, kept from car to car, as the game keeps it); frame: called since the last drawing; vel: the turn's speed
   (half the pointer's x speed in menu units a second, 0.01 at the start as in the game); acc: the time since the pointer
   was sampled; elev: the camera's elevation in radians (asin(-1 / 5) at the start: above the car); the pointer sampled. */
static struct {
    int game, frame;
    float vel, acc, elev;
    int last_x, last_y;
} g_turn = {0, 0, 0.01f, 0.0f, -0.20135792f, 0, 0};
/* The showroom camera's distance (flt_73C254: 5 m; with Miscellaneous the right drag moves it between 0.5 and 20 m) and
   the car's move in the room (Miscellaneous, both buttons dragged; x, -, z), and the pointer's y at the last frame. */
static float g_room_dist = 5.0f, g_room_move[3];
static int g_room_last_y;
static void room_car_offset(float off[3]);
static GlviewScene g_view;
static char g_veh_dir[PATH_CAP];
static char g_root[PATH_CAP];
static char g_vehicles_override[96];
static char g_genstring[24];
/* The livery files of the player's car, and of the opponents drawn with their own paint (one set per VEH folder
   and DefaultLivery, made when first drawn). */
static LiverySet g_player_set;
/* The opponents' livery sets, a ring: 48, grown to the field when it is bigger (spin_field_room), so that every car
   drawn in a frame keeps its set. */
#define LIVERY_SETS 48
static LiverySet g_sets0[LIVERY_SETS];
static LiverySet *g_sets = g_sets0;
static int g_sets_n = LIVERY_SETS, g_set_next;
static LiverySet *g_ghost_set;
/* The player's skin (career [VEHICLE] Skin=), set by the menu through spin_set_skin. */
static char g_skin[96];
static float g_ghost_brake;
/* An AI car's discs (its axles' temperatures, deg C; spec_objets_etat 7): their glow as the player's; in a replay the
   recorded glows (g_ghost_glow_on). */
static float g_ghost_brake_temp[4], g_ghost_glow[4];
static int g_ghost_glow_on;
static int g_ghost_on;
static int g_focus_cockpit;
static char g_ghost_sig[400];
static int g_ghost_vslot1; /* 1 + the vehicle slot of the next spin_set_ghost_livery, 0 none (spin_set_ghost_slot) */
static float g_ghost_steer;
static int g_watched;
/* The watched opponent's paint at the file's size (port addition), freed when another car is watched. */
static unsigned g_hd_tex[GENERIC_SLOTS];
static unsigned char g_hd_got[GENERIC_SLOTS];
static char g_hd_sig[400];
static unsigned g_hd_bytes;
/* Texture bytes held by all car models (registry), and the run mask of the VisGroups (spin_set_run_mask). */
static unsigned g_tex_total;
/* Parts drawn whole for want of heap for their boxes (occlusion, port; occ_room). */
static int g_occ_over;
static unsigned g_run_mask = ~0u;
static SpinCarState g_state;
static unsigned g_tick, g_tick_show, g_tick_car;
static char g_veh_path[PATH_CAP];
/* The head lamps' glows noted while a model loads (lamp_glow_note, beam_colour). */
static int g_glow_n;
/* The upgrades picked for the player's car, kept for its next loads (remember_vehicle): a list that grows. */
static char (*g_pick_type)[48];
static SpinUpgradePick *g_picks;
static int g_pick_count, g_pick_cap, g_pick_type_cap;
static int g_view_mode;
static int g_draw_ghost;
/* The pieces knocked off the car being drawn (spin_set_parts_gone), PHYS_GONE_* bits; the piece drawn alone
   (spin_draw_piece), -1 none. */
static unsigned g_gone_mask;
static int g_piece_only = -1;
/* The other car drawn has its WARNINGLIGHT on (spin_set_ghost_warning: the safety car while it leads). */
static int g_ghost_warn;
/* The ghost being drawn: its headlights, rain light and reverse (spec_phares 3, 5.2; weather_fx.c and race.c decide). */
static int g_ghost_head, g_ghost_rain, g_ghost_reverse, g_ghost_backfire;
static int g_ghost_driver = 1; /* the other car drawn has its driver (spin_set_ghost_driver) */
static float g_cam_eye[3];
static int g_cam_valid;
/* The file window of the GEN being loaded (spec_shared.md 2): its SearchPath folders and MASFiles. */
static MasSearch g_search;
/* Mips the game skips on the textures of the car being loaded (spec_cameras 5.2.4): 3 - detail. */
static int g_tex_skip;
/* Loading an opponent body: its livery maps come from the AI's own folder when drawn (livery_tex). */
static int g_body_load;
/* GPU memory budget (port, glview.h): the categories the model being loaded counts under, the opponent models the
   field still has to load, and the levels the budget added to the opponents' (their liveries follow it). */
static int g_cat_tex = GLM_SHOWROOM, g_cat_geo = GLM_SHOWROOM;
static int g_plan_models_left, g_auto_opp;

/* The game keeps one texture per name for the whole scene (spec_shared.md 3): a car whose material names a texture
   another loaded car already has reuses it. Material ("m:") and livery ("g:") textures are shared that way between the
   loaded car models; each model holds one reference per texture in its list. */
typedef struct RegTex {
    char key[72];
    unsigned tex;
    int refs;
    unsigned bytes;
    unsigned spill; /* bytes of its storage that vitaGL put in the newlib heap (port tool) */
    int track;      /* the track's map, taken under its name (spec_materiaux_textures 2): given back, not freed */
} RegTex;
/* As many as the loaded cars name (the game's texture manager has no bound): grown by reg_room. */
static RegTex *g_reg;
static int g_reg_count, g_reg_cap;

/* Room for one more entry of the registry; 0 without memory (the texture is then the model's alone). */
static int reg_room(void) {
    if (g_reg_count >= g_reg_cap) {
        int cap = g_reg_cap ? g_reg_cap * 2 : 1024;
        RegTex *n = realloc(g_reg, (size_t)cap * sizeof(RegTex));
        if (!n) return 0;
        g_reg = n;
        g_reg_cap = cap;
    }
    return 1;
}
static unsigned g_spill_total;
/* Maps the cars took from the track so far, GMT drawn with a material read before (log.txt). */
static unsigned g_track_taken, g_matreg_taken;

/* ---- port tool: what the car models hold in the newlib heap (log.txt) ----
   vitaGL puts a texture or a buffer that none of its own heaps can hold in the newlib heap (use_extra_mem): such a
   block counts in the "heap in use" of the "mem" lines. heap_block gives the bytes of a block of that heap, 0 for an
   address elsewhere (the vitaGL heaps). */
static uintptr_t g_heap_lo, g_heap_hi;

static unsigned heap_block(const void *p) {
    if (!g_heap_hi) {
        void *probe = malloc(16);
        uintptr_t lo, hi;
        if (probe && plat_block_range((uintptr_t)probe, &lo, &hi)) {
            g_heap_lo = lo;
            g_heap_hi = hi;
        }
        free(probe);
        if (!g_heap_hi) g_heap_hi = 1;
    }
    return p && (uintptr_t)p >= g_heap_lo && (uintptr_t)p < g_heap_hi ? (unsigned)plat_block_size((void *)p) : 0u;
}

/* The newlib bytes of a texture's storage (binds it) and of a buffer's (vitaGL's buffer object starts with its data
   pointer). */
static unsigned tex_heap_bytes(unsigned tex) {
    if (!tex) return 0;
    return heap_block(gfx_tex_data(tex));
}

static unsigned buf_heap_bytes(unsigned buf) {
    return buf ? heap_block(gfx_buf_storage(buf)) : 0u;
}

static size_t heap_in_use(void) {
    PlatHeap mi;
    plat_heap_info(&mi);
    return mem_heap_used();
}

/* Port tool: a file of a car whose load took the newlib heap to a new high (main.c turns trimming off: the heap's top
   is its peak), at least 1 MiB above the last one noted. */
static size_t g_peak_seen;

static void peak_watch(const char *file, size_t bytes) {
    PlatHeap mi;
    plat_heap_info(&mi);
    if ((size_t)mi.top >= g_peak_seen + (1u << 20)) {
        char line[200];
        snprintf(line, sizeof(line), "peak: heap top %u KiB (+%u) loading %s (%u KiB), in use after %u KiB", (unsigned)(mi.top / 1024),
                 (unsigned)((mi.top - g_peak_seen) / 1024), file ? file : "?", (unsigned)(bytes / 1024), (unsigned)(mem_heap_used() / 1024u));
        if (g_peak_seen) glview_log(line);
        g_peak_seen = (size_t)mi.top;
    }
}

static void peak_sync(void) {
    PlatHeap mi;
    plat_heap_info(&mi);
    if ((size_t)mi.top > g_peak_seen) g_peak_seen = (size_t)mi.top;
}

/* Material textures are bound once every mesh of the GEN is in, so that a texture the car repeats (UV span of 2 or
   more on any of its parts) is known before it is sent (see upload_tex). */
typedef struct PendTex {
    char name[64];
    int frame;
    TexUse use;
} PendTex;
static PendTex *g_pend;
/* The UV span of each part waiting for its texture, taken while the part still has its CPU mesh (pending_spans), and
   the livery slot + 1 of a part whose material is generic: its map is loaded with the other textures, once the meshes
   are in their buffers (load peak: the textures no longer wait on top of the model's CPU meshes). One entry for each
   part of the model being loaded: lists as long as the largest model's parts (part_room). */
static float *g_pend_span;
static signed char *g_pend_slot;
static int g_pend_cap, g_pend_span_cap, g_pend_slot_cap;

/* Room for n parts in the current model, and their entries in the pending lists; 0 when the heap has no room. */
static int part_room(int n) {
    return LIST_ROOM(g_m->parts, g_m->part_cap, n) && LIST_ROOM(g_pend, g_pend_cap, n) &&
           LIST_ROOM(g_pend_span, g_pend_span_cap, n) && LIST_ROOM(g_pend_slot, g_pend_slot_cap, n);
}

/* n images for a part (frame_count n): those it has when it has as many, else n new ones of the model's list, empty;
   0 (no image) when the heap has no room. */
static int frame_room(SpinPart *part, int n) {
    if (n <= part->frame_count) {
        part->frame_count = n;
        return 1;
    }
    part->frame_count = 0;
    if (n <= 0 || !LIST_ROOM(g_m->frame_tex, g_m->frame_cap, g_m->frame_used + n)) return 0;
    part->frame_at = g_m->frame_used;
    part->frame_count = n;
    g_m->frame_used += n;
    return 1;
}

/* Image f of a part of the current model (0 none). */
static unsigned *part_frame(const SpinPart *part, int f) {
    return &g_m->frame_tex[part->frame_at + f];
}

static int veh_ref(const char *name, const char *ext, char *out, size_t cap);

static void use_player(void) {
    g_m = g_models[0];
}

static const char *const k_corner_tokens[4] = {"LF", "RF", "LR", "RR"};
static const char *const k_wheel_sections[4] = {"FRONTLEFT", "FRONTRIGHT", "REARLEFT", "REARRIGHT"};

static int corner_of(const char *token) {
    int c;
    for (c = 0; c < 4; c++) {
        if (strncasecmp(token, k_corner_tokens[c], 2) == 0) {
            if (strncasecmp(token + 2, "TIRE", 4) == 0) return c + 1;
            if (strncasecmp(token + 2, "SPINDLE", 7) == 0) return c + 5;
        }
    }
    return 0;
}

static int has_word(const char *text, const char *word);

/* Up to 8 instances whose name holds AUX and TIRE turn with a wheel: RFTIRE, LRTIRE or RRTIRE in the name picks it,
   else the left front (sub_590CB0). They never give the wheel its size. */
static int aux_tyre_corner(const char *name) {
    static const char *const k_tyres[3] = {"rftire", "lrtire", "rrtire"};
    int k;
    if (!has_word(name, "aux") || !has_word(name, "tire")) {
        return 0;
    }
    for (k = 0; k < 3; k++) {
        if (has_word(name, k_tyres[k])) return k + 2;
    }
    return 1;
}

/* The tyre instances of a race car whose images follow their wheel's spin (spec_objets_etat 2, 4): LFTIRE, RFTIRE,
   LRTIRE and RRTIRE by their exact name (sub_590CB0 finds them so), and the AUX..TIRE ones. */
static int spin_tyre_instance(int inst) {
    static const char *const k_tyre[4] = {"LFTIRE", "RFTIRE", "LRTIRE", "RRTIRE"};
    int c;
    if (inst < 0 || g_variant != VARIANT_RACE) return 0;
    for (c = 0; c < 4; c++) {
        if (strcasecmp(g_inst[inst].name, k_tyre[c]) == 0) return 1;
    }
    return aux_tyre_corner(g_inst[inst].name) > 0;
}

static unsigned upload_named(const char *name, int frame, const TexUse *use, int tiled);

/* The images a tyre part can show (spec_objets_etat 2.1, 3): the entries 0 to 2 of its playback order, 0 to 3 for a
   TREAD material; the files past the table and the entry 0 (the part's own texture) are left out. */
static void spin_frames(SpinPart *part, const GmtMaterial *m, int tread, const TexUse *use) {
    int k, n = tread ? 4 : 3, top = 1;
    if (n > m->seq_count) n = m->seq_count;
    for (k = 0; k < n; k++) {
        int f = m->seq[k];
        if (f != m->seq[0] && f + 1 > top) top = f + 1;
    }
    part->frame_count = 0;
    if (!frame_room(part, top)) return;
    for (k = 0; k < n; k++) {
        int f = m->seq[k];
        if (f == m->seq[0]) continue;
        if (!*part_frame(part, f)) *part_frame(part, f) = upload_named(m->texture, f, use, 0);
    }
}

static void mark_corner(int first, int corner, int tyre_token, int geom) {
    float mn[3] = {1e9f, 1e9f, 1e9f}, mx[3] = {-1e9f, -1e9f, -1e9f};
    int p, v, k;
    for (p = first; p < g_part_count; p++) {
        g_parts[p].corner = corner;
        if (geom && corner >= 1 && corner <= 4 && g_parts[p].lod_in <= 0.0f && g_parts[p].verts) {
            /* The skids' width (spec_effets 8.2): the x extent of the tyre instance's meshes of LODIn 0, all of them. */
            float *tx = g_m->tyre_x[corner - 1];
            for (v = 0; v < g_parts[p].vcount; v++) {
                float x = g_parts[p].verts[(size_t)v * 8];
                if (!g_m->tyre_ok[corner - 1]) {
                    tx[0] = tx[1] = x;
                    g_m->tyre_ok[corner - 1] = 1;
                }
                if (x < tx[0]) tx[0] = x;
                if (x > tx[1]) tx[1] = x;
            }
        }
        if (!geom || corner == 0 || corner > 4 || g_parts[p].light || g_parts[p].disc || g_parts[p].lod_in > 0.0f) {
            continue;
        }
        for (v = 0; v < g_parts[p].vcount; v++) {
            const float *s = g_parts[p].verts + (size_t)v * 8;
            for (k = 0; k < 3; k++) {
                if (s[k] < mn[k]) mn[k] = s[k];
                if (s[k] > mx[k]) mx[k] = s[k];
            }
        }
    }
    /* A tyre instance also holds the disc and glow meshes; the tyre is the largest of them. Meshes not named
       by a <xxTIRE..> token must also be tyre-sized, so a lone brake disc never becomes the wheel. */
    if (corner >= 1 && corner <= 4 && mx[0] > mn[0]) {
        float *g = g_wheel_geom[corner - 1];
        float r = (mx[1] - mn[1]) * 0.5f;
        if ((tyre_token || r >= 0.2f) && (!g_wheel_found[corner - 1] || r > g[3])) {
            float s, nut = -1e30f, r3 = 0.3f * r;
            for (k = 0; k < 3; k++) g[k] = (mn[k] + mx[k]) * 0.5f;
            for (k = 0; k < 3; k++) {
                g_m->wheel_centre[corner - 1][k] =
                    g_adopt_lay ? g[0] * g_mark_lay[k] + g[1] * g_mark_lay[3 + k] + g[2] * g_mark_lay[6 + k] + g_mark_lay[9 + k] : g[k];
            }
            g[3] = r;
            g_wheel_found[corner - 1] = 1;
            /* The animated pit crew's measures (crew.h): the half width, and the nut where the wheel gun meets it: the
               outermost point of these meshes near the axle (within 0.3 r), outwards from the centre; none there: the
               tyre's outer face. */
            g_m->wheel_hw[corner - 1] = (mx[0] - mn[0]) * 0.5f;
            s = g[0] < 0.0f ? -1.0f : 1.0f;
            for (p = first; p < g_part_count; p++) {
                if (g_parts[p].light || g_parts[p].disc || !g_parts[p].verts) continue;
                for (v = 0; v < g_parts[p].vcount; v++) {
                    const float *q = g_parts[p].verts + (size_t)v * 8;
                    float dy = q[1] - g[1], dz = q[2] - g[2];
                    if (dy * dy + dz * dz < r3 * r3 && s * (q[0] - g[0]) > nut) nut = s * (q[0] - g[0]);
                }
            }
            g_m->wheel_nut[corner - 1] = nut > -1e29f ? nut : g_m->wheel_hw[corner - 1];
        }
    }
}

static int has_word(const char *text, const char *word) {
    char tmp[72];
    str_copy(tmp, sizeof(tmp), text ? text : "");
    str_tolower(tmp);
    return strstr(tmp, word) != 0;
}

/* The instance names the game looks up; anything else (HLIGHT_DS in spinner GENs...) is never switched. */
static int light_role(const char *instance) {
    if (strcasecmp(instance, "HLIGHTDS") == 0 || strcasecmp(instance, "HLIGHTPS") == 0) return LIGHT_HEAD;
    if (strcasecmp(instance, "BLIGHTDS") == 0 || strcasecmp(instance, "BLIGHTPS") == 0) return LIGHT_BRAKE;
    if (strcasecmp(instance, "REVERSELIGHT") == 0) return LIGHT_REVERSE;
    if (strcasecmp(instance, "RAINLIGHT") == 0) return LIGHT_RAIN;
    if (strcasecmp(instance, "WARNINGLIGHT") == 0) return LIGHT_WARN;
    return LIGHT_NONE;
}

/* Head and brake lamps switch one mesh of their instance: the first, in the order of its MeshFile lines, whose name is
   HLGLO_DS / HLGLO_PS / BLGLO_DS / BLGLO_PS exactly (sub_5D2A10, strcmp; the car keeps that one mesh per lamp,
   sub_58D890), the name being its MeshFile's in capitals, not the one inside the GMT (gmt_mesh_name; spec_phares 1.1,
   spec_modeles_voiture 4.1). The other lamp roles switch every mesh of the instance. Called once for each mesh read for
   the instance, drawn or not. */
static int mesh_light(int inst, const char *mesh_name) {
    int role = inst >= 0 ? g_inst[inst].light : LIGHT_NONE;
    if (role == LIGHT_HEAD || role == LIGHT_BRAKE) {
        char want[12];
        size_t n = strlen(g_inst[inst].name);
        /* HLIGHTDS -> HLGLO_DS, BLIGHTPS -> BLGLO_PS (the instance's name is in capitals: the GEN's line, normalize_line) */
        snprintf(want, sizeof(want), "%cLGLO_%s", g_inst[inst].name[0], n >= 2 ? g_inst[inst].name + n - 2 : "");
        if (g_inst[inst].lamp_taken || strcmp(mesh_name, want) != 0) return LIGHT_NONE;
        g_inst[inst].lamp_taken = 1;
        return role;
    }
    return role;
}

/* Head and brake glows are switched only when both instances of the pair exist (sub_58D890: HLIGHTDS and HLIGHTPS,
   BLIGHTDS and BLIGHTPS, spec_phares 5.2): with one of a pair missing, the other keeps image 0. The beam too follows
   the headlights only with both head lamp instances (sub_58D890 switches the projector in the same place, spec_phares
   6.1); without them it keeps its Active= (g_proj.paired). An instance is there when its GEN makes it, whatever its
   meshes: the game finds it by its name in the car's scene (sub_5D3370), a Render=False mesh in it (SSTR's 997s'
   HlightDS) or none read; not when a VisGroups bit outside the load mask leaves its block out (sub_5DFD30). Until 28
   November 2026 the port counted the instances that had a part drawn: the 997s' HLIGHTPS glow never lit. */
static unsigned visgroup_load_mask(void);
static void lamp_pairs(void) {
    int have[2][2] = {{0, 0}, {0, 0}}, i;
    unsigned mask = visgroup_load_mask();
    for (i = 0; i < g_inst_count; i++) {
        const char *nm = g_inst[i].name;
        if ((g_inst[i].light != LIGHT_HEAD && g_inst[i].light != LIGHT_BRAKE) || (g_inst[i].vis & ~mask)) continue;
        have[g_inst[i].light == LIGHT_BRAKE][strlen(nm) >= 2 && toupper((unsigned char)nm[strlen(nm) - 2]) == 'P'] = 1;
    }
    g_proj.paired = have[0][0] && have[0][1];
    for (i = 0; i < g_part_count; i++) {
        SpinPart *part = &g_parts[i];
        int k = part->light == LIGHT_HEAD ? 0 : part->light == LIGHT_BRAKE ? 1 : -1;
        if (k >= 0 && !(have[k][0] && have[k][1])) part->light = LIGHT_NONE;
    }
}

/* Damage and detach names match a GEN instance exactly or as a prefix not followed by a digit (DEBRIS1 is not DEBRIS10). */
static int name_match(const char *name, const char *want) {
    size_t n = strlen(want);
    if (n == 0 || strncasecmp(name, want, n) != 0) {
        return 0;
    }
    return !isdigit((unsigned char)name[n]);
}

/* The piece an instance is the object of, and the piece it goes with, by its name (sub_590CB0 looks the instances up by
   their whole name: FWING, RWING, DEBRIS0..11, LFTIRE, RFTIRE, LRTIRE, RRTIRE; the spindles LFSPINDLE.. go with their
   wheel, sub_590180); -1 none. */
static int piece_of_name(const char *name, int *gone) {
    static const char *const tyres[4] = {"LFTIRE", "RFTIRE", "LRTIRE", "RRTIRE"};
    static const char *const spindles[4] = {"LFSPINDLE", "RFSPINDLE", "LRSPINDLE", "RRSPINDLE"};
    char d[16];
    int k;
    *gone = -1;
    if (strcasecmp(name, "FWING") == 0) return *gone = 4;
    if (strcasecmp(name, "RWING") == 0) return *gone = 5;
    for (k = 0; k < 12; k++) {
        snprintf(d, sizeof(d), "DEBRIS%d", k);
        if (strcasecmp(name, d) == 0) return *gone = 6 + k;
    }
    for (k = 0; k < 4; k++) {
        if (strcasecmp(name, tyres[k]) == 0) return *gone = k;
        if (strcasecmp(name, spindles[k]) == 0) {
            *gone = k;
            return -1;
        }
    }
    return -1;
}

/* What a drawing or a load keeps for each instance of a model, as long as the largest model's instances (and one more
   for the parts outside an instance): which are drawn in the watched car's mode (g_dv_on, the walks of dv_compute), the
   omni lights' lists of the car drawn and the parts they are made from (slot inst_count: the parts outside an
   instance), the feeler generation's role of each. Grown with the instances (add_instance), never during a drawing. */
static unsigned char *g_dv_on, *g_dv_walk, *g_dv_mesh;
static OmniList *g_car_lights;
static int *g_light_pick;
static signed char *g_feel_role;
static int g_dv_on_cap, g_dv_walk_cap, g_dv_mesh_cap, g_car_lights_cap, g_light_pick_cap, g_feel_role_cap;

static int inst_scratch_room(int n) {
    return LIST_ROOM(g_dv_on, g_dv_on_cap, n) && LIST_ROOM(g_dv_walk, g_dv_walk_cap, n) && LIST_ROOM(g_dv_mesh, g_dv_mesh_cap, n) &&
           LIST_ROOM(g_car_lights, g_car_lights_cap, n + 1) && LIST_ROOM(g_light_pick, g_light_pick_cap, n + 1) &&
           LIST_ROOM(g_feel_role, g_feel_role_cap, n);
}

static int add_instance(const char *name) {
    int i;
    for (i = 0; i < g_inst_count; i++) {
        if (strcasecmp(g_inst[i].name, name) == 0) {
            return i;
        }
    }
    if (!LIST_ROOM(g_m->inst, g_m->inst_cap, g_inst_count + 1) || !inst_scratch_room(g_inst_count + 1)) {
        return -1;
    }
    memset(&g_inst[g_inst_count], 0, sizeof(g_inst[0]));
    str_copy(g_inst[g_inst_count].name, sizeof(g_inst[0].name), name);
    g_inst[g_inst_count].light = light_role(name);
    g_inst[g_inst_count].parent = -1;
    g_inst[g_inst_count].piece = piece_of_name(name, &g_inst[g_inst_count].gone);
    return g_inst_count++;
}

static void grab_token(const char *line, const char *key, char *out, size_t cap) {
    const char *p = strstr(line, key);
    size_t n = 0;
    out[0] = 0;
    if (!p) {
        return;
    }
    p += strlen(key);
    while (*p == ' ' || *p == '\t' || *p == '=') {
        p++;
    }
    if (*p == '"') {
        p++;
    }
    while (*p && *p != '"' && *p != '\r' && *p != '\n' && *p != ' ' && *p != '\t' && n + 1 < cap) {
        out[n++] = *p++;
    }
    out[n] = 0;
}

static int line_key(const char *line, const char *key, char *out, size_t cap) {
    const char *p = line;
    size_t n = strlen(key);
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (strncasecmp(p, key, n) != 0 || p[n] != '=') {
        return 0;
    }
    grab_token(p + n, "=", out, cap);
    return 1;
}

/* A key of the .veh, read as the catalogue reads it (content.c read_keys): "Key[ ]=[ ]value" at the line's start; a quoted
   value keeps everything up to its closing quote, a bare one runs to the line's end or a // comment, trailing blanks
   off. File names keep their spaces (RallyWorld's "Graphics=Dacia Logan.gen"); line_key stopped at the first one. */
static int veh_key(const char *line, const char *key, char *out, size_t cap) {
    const char *p = line;
    size_t n = strlen(key), k = 0;
    int quoted = 0;
    while (*p == ' ' || *p == '\t') p++;
    if (strncasecmp(p, key, n) != 0) return 0;
    p += n;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '=') return 0;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '"') {
        quoted = 1;
        for (p++; p[k] && p[k] != '"' && p[k] != '\r' && p[k] != '\n'; k++) {
        }
    } else {
        for (; p[k] && p[k] != '\r' && p[k] != '\n' && !(p[k] == '/' && p[k + 1] == '/'); k++) {
        }
    }
    /* Strip trailing inline // comment and whitespace (e.g. Upgrades=foo.ini //_L3.ini) */
    if (!quoted) {
        size_t j;
        for (j = 0; j + 1 < k; j++) {
            if (p[j] == '/' && p[j + 1] == '/') { k = j; break; }
        }
    }
    while (k > 0 && (p[k - 1] == ' ' || p[k - 1] == '\t')) k--;
    if (k + 1 > cap) k = cap - 1;
    memcpy(out, p, k);
    out[k] = 0;
    return 1;
}

/* Port tool ("carsurvey", spin.h spin_survey): the note told of each lookup of the load. */
static SpinSurveyNote g_survey_fn;
static void *g_survey_ctx;

void spin_survey(SpinSurveyNote fn, void *ctx) {
    g_survey_fn = fn;
    g_survey_ctx = ctx;
}

/* Where the GEN's window gives a name ("" none): a loose file's path, or a MAS's with its member. */
static int survey_where(const char *name, char *out, size_t cap) {
    MasWhere w;
    out[0] = 0;
    if (!name || !name[0] || !mas_search_where(&g_search, name, &w)) return 0;
    if (w.mas >= 0) snprintf(out, cap, "%s : %s", w.path, w.member);
    else str_copy(out, cap, w.path);
    return 1;
}

static void survey_note(int kind, const char *name, const char *where) {
    if (g_survey_fn) g_survey_fn(g_survey_ctx, kind, name ? name : "", where);
}

/* A file of the car being loaded, through its GEN's window (spec_shared.md 2.3). */
static int pull_named(const char *name, uint8_t **out, size_t *out_size) {
    if (g_survey_fn && name && name[0]) {
        char where[PATH_CAP + 140];
        survey_note(SPIN_SURVEY_FILE, name, survey_where(name, where, sizeof(where)) ? where : 0);
    }
    return name && name[0] && mas_search_read(&g_search, name, out, out_size);
}

/* ---- the port's size cap on the car textures and its cache (texcache.h; PORTING "Car texture cache") ----
   A texture's bytes as a load takes them on: the game's file, or the entry the cache keeps of it. cap is the port's
   cap for this texture (~Texture Max Size; 0 for a stage the game never reduces, flag 0x1): the game's own rules
   (detail skip, livery side) apply to the capped texture as to a file of that size. A DDS is cut at the cap here
   (its stored levels above it dropped, as the cache's entry is); a BMP / TGA is decoded at the cap's level by the
   caller (image_cap_levels more halvings), unless the cache gave its texels at the cap (w > 0). */
typedef struct TexSrc {
    uint8_t *data;
    size_t size;
    int w, h;
    int cap;
    int dxt; /* Compressed Textures: the DXT the game makes of the file (image_auto_dxt_format), DDS_NONE for none */
    int talpha; /* the texture of the file's own format has an alpha channel (image_format_alpha) */
} TexSrc;

/* The DXT format Compressed Textures gives a file whose texels the cache gave, and whether the texture of its own
   format has an alpha channel (its first bytes read again; falpha, the file's own alpha, is the cache entry's:
   texcache_get). */
static int head_dxt_path(const char *path, const char *name, int falpha, int *talpha) {
    uint8_t head[128];
    int fd = plat_open(path, PLAT_O_READ), n;
    *talpha = falpha;
    if (fd < 0) return DDS_NONE;
    n = plat_read(fd, head, sizeof(head));
    plat_close(fd);
    if (n <= 0) return DDS_NONE;
    *talpha = image_format_alpha(name, head, (size_t)n, falpha);
    return image_auto_dxt_format(name, head, (size_t)n);
}

static int tex_cap_for(unsigned stage_flags) {
    return (stage_flags & GMT_STAGE_NO_REDUCE) ? 0 : texcache_cap();
}

/* The last texture file pull_tex / pull_tex_path gave: its name, first bytes and size, for a map found and then not
   read (tex_not_loaded names its kind). got 0: the cache's texels (a kind the port reads). */
static char g_pull_file[224];
static uint8_t g_pull_head[128];
static size_t g_pull_got, g_pull_full;

static void pull_note(const char *name, const uint8_t *data, size_t size) {
    str_copy(g_pull_file, sizeof(g_pull_file), name);
    g_pull_got = data ? (size < sizeof(g_pull_head) ? size : sizeof(g_pull_head)) : 0;
    if (g_pull_got) memcpy(g_pull_head, data, g_pull_got);
    g_pull_full = data ? size : 0;
}

/* The file was read whole (no entry): a DDS is cut at the cap in its buffer, and the cache is told. */
static void tex_whole(const char *name, const char *path, const char *member, uint32_t key, TexSrc *src, uint64_t t0) {
    size_t whole = src->size;
    int capped = 0;
    if (src->cap > 0) {
        if (image_dds_format(src->data, src->size) != DDS_NONE) capped = image_dds_cut(&src->data, &src->size, 0, src->cap);
        else capped = image_cap_levels(name, src->data, src->size, src->cap, 0, 0) > 0;
    }
    texcache_note_whole(path, member, key, whole, thread_now_us() - t0, capped);
}

/* A texture file of the car being loaded, through its GEN's window (the file pull_named gives). */
static int pull_tex(const char *name, unsigned stage_flags, uint32_t key, TexSrc *src) {
    MasWhere where;
    uint64_t t0 = thread_now_us();
    int falpha = 0;
    memset(src, 0, sizeof(*src));
    src->cap = tex_cap_for(stage_flags);
    if (!name || !name[0] || !mas_search_where(&g_search, name, &where)) return 0;
    if (src->cap > 0 && texcache_get(where.path, where.member, key, &src->data, &src->size, &src->w, &src->h, &falpha)) {
        uint8_t head[128];
        size_t got = 0, full = 0;
        src->talpha = falpha;
        if (mas_search_peek(&g_search, name, head, sizeof(head), &got, &full)) {
            src->dxt = image_auto_dxt_format(name, head, got);
            src->talpha = image_format_alpha(name, head, got, falpha);
        } else {
            src->dxt = DDS_NONE;
        }
        pull_note(name, 0, 0);
        return 1;
    }
    if (!mas_search_read_where(&g_search, name, &where, &src->data, &src->size)) return 0;
    pull_note(name, src->data, src->size);
    src->dxt = image_auto_dxt_format(name, src->data, src->size);
    src->talpha = image_format_alpha(name, src->data, src->size, image_file_alpha(name, src->data, src->size));
    tex_whole(name, where.path, where.member, key, src, t0);
    return 1;
}

/* The same for a loose file (a livery in the car's folder). */
static int pull_tex_path(const char *path, const char *name, unsigned stage_flags, uint32_t key, TexSrc *src) {
    uint64_t t0 = thread_now_us();
    int falpha = 0;
    memset(src, 0, sizeof(*src));
    src->cap = tex_cap_for(stage_flags);
    if (src->cap > 0 && texcache_get(path, "", key, &src->data, &src->size, &src->w, &src->h, &falpha)) {
        src->dxt = head_dxt_path(path, name, falpha, &src->talpha);
        pull_note(name, 0, 0);
        return 1;
    }
    if (!read_file(path, &src->data, &src->size)) return 0;
    pull_note(name, src->data, src->size);
    src->dxt = image_auto_dxt_format(name, src->data, src->size);
    src->talpha = image_format_alpha(name, src->data, src->size, image_file_alpha(name, src->data, src->size));
    tex_whole(name, path, "", key, src, t0);
    return 1;
}

/* The game's colour keys of the stage's picture (image.h, spec_materiaux_textures 9). */
static uint32_t use_key(const TexUse *use) {
    return image_stage_key(use->flags, use->type, use->key);
}

static int shared_key(const char *key) {
    return (key[0] == 'm' || key[0] == 'g') && key[1] == ':';
}

/* Room for one more texture in the current model's list. */
static int tex_room(void) {
    if (g_m->texture_count >= g_m->texture_cap) {
        int cap = g_m->texture_cap ? g_m->texture_cap * 2 : 64;
        unsigned *t = realloc(g_m->textures, (size_t)cap * sizeof(*t));
        char(*n)[72];
        if (!t) return 0;
        g_m->textures = t;
        n = realloc(g_m->tex_name, (size_t)cap * sizeof(*n));
        if (!n) return 0;
        g_m->tex_name = n;
        g_m->texture_cap = cap;
    }
    return 1;
}

/* A model's own texture, else a shared one another model loaded (its reference is taken for this model), else one the
   track made under the same name (spec_materiaux_textures 2: one registry for the scene, the track loaded first;
   CAR_CUBE_DX9 of Jacksonville...): held from the track (track_borrow_tex), given back when no model holds it. */
static unsigned cached_tex(const char *key) {
    int t;
    unsigned tex;
    for (t = 0; t < g_texture_count; t++) {
        if (str_eq(g_tex_name[t], key)) {
            return g_textures[t];
        }
    }
    if (!shared_key(key) || !tex_room()) {
        return 0;
    }
    for (t = 0; t < g_reg_count; t++) {
        if (str_eq(g_reg[t].key, key)) {
            g_reg[t].refs++;
            str_copy(g_tex_name[g_texture_count], sizeof(g_tex_name[0]), key);
            g_textures[g_texture_count++] = g_reg[t].tex;
            return g_reg[t].tex;
        }
    }
    if (key[0] == 'm' && reg_room() && (tex = track_borrow_tex(key + 2)) != 0) {
        str_copy(g_tex_name[g_texture_count], sizeof(g_tex_name[0]), key);
        g_textures[g_texture_count++] = tex;
        str_copy(g_reg[g_reg_count].key, sizeof(g_reg[0].key), key);
        g_reg[g_reg_count].tex = tex;
        g_reg[g_reg_count].refs = 1;
        g_reg[g_reg_count].bytes = 0;
        g_reg[g_reg_count].spill = 0;
        g_reg[g_reg_count].track = 1;
        g_reg_count++;
        g_track_taken++;
        return tex;
    }
    return 0;
}

/* A new texture of the current model: listed for the model and, under its key, in the registry. A model whose list is
   full cannot give it back later: it is deleted at once and 0 returned (logged once). */
static unsigned keep_tex_sized(const char *key, unsigned tex, unsigned bytes) {
    static int said;
    if (!tex) {
        return 0;
    }
    if (!tex_room()) {
        glview_free_tex(tex);
        if (!said) {
            char line[160];
            snprintf(line, sizeof(line), "spin: no memory for the model's texture list (%d), %s not kept", g_texture_count, key);
            glview_log(line);
            said = 1;
        }
        return 0;
    }
    str_copy(g_tex_name[g_texture_count], sizeof(g_tex_name[0]), key);
    g_textures[g_texture_count++] = tex;
    if (reg_room()) {
        str_copy(g_reg[g_reg_count].key, sizeof(g_reg[0].key), key);
        g_reg[g_reg_count].tex = tex;
        g_reg[g_reg_count].refs = 1;
        g_reg[g_reg_count].bytes = bytes;
        g_reg[g_reg_count].track = 0;
        g_reg[g_reg_count].spill = tex_heap_bytes(tex);
        g_tex_total += bytes;
        g_spill_total += g_reg[g_reg_count].spill;
        g_reg_count++;
    }
    return tex;
}

/* GPU bytes of an uploaded texture: 4/3 of the base level with mips (a compressed DDS keeps its stored chain). */
static unsigned gl_bytes(const GlTex *t, int format, int mips) {
    unsigned bw = (unsigned)(t->w + 3) / 4, bh = (unsigned)(t->h + 3) / 4;
    if (format == DDS_DXT1) return bw * bh * 8u * (mips ? 4u : 3u) / 3u;
    if (format == DDS_DXT4 || format == DDS_DXT5) return bw * bh * 16u * (mips ? 4u : 3u) / 3u;
    return (unsigned)t->w * (unsigned)t->h * 4u * (mips ? 4u : 3u) / 3u;
}

static unsigned keep_tex(const char *key, unsigned tex) {
    return keep_tex_sized(key, tex, 0);
}

/* A model lets go of a texture; the last holder deletes it. */
static void release_tex(unsigned tex) {
    int t;
    for (t = 0; t < g_reg_count; t++) {
        if (g_reg[t].tex == tex) {
            int track = g_reg[t].track;
            if (--g_reg[t].refs > 0) {
                return;
            }
            g_tex_total -= g_reg[t].bytes;
            g_spill_total -= g_reg[t].spill;
            g_reg[t] = g_reg[--g_reg_count];
            /* The track's map goes back to it (freed there once the track has gone). */
            if (track && track_return_tex(tex)) return;
            break;
        }
    }
    glview_free_tex(tex);
}

static unsigned upload_bytes(const char *key, const char *name, uint8_t *data, size_t size, int repeat) {
    GlTex tex = glview_upload_encoded(name, data, size, repeat);
    return keep_tex(key, tex.tex);
}

/* Mips of a texture (spec_modeles_voiture 5.3): with the MIP Mapping option, for a stage flagged 0x4 or 0x8; its
   level count (-1 all) is not enforced (vitaGL has no maximum level), except that one level is no mip at all. */
static int stage_mips(const TexUse *use) {
    return settings_value("MIP Mapping", 1.0f) > 0.0f && (use->flags & GMT_STAGE_MIPS) && use->mip_levels != 1;
}

/* How the levels of a mipped compressed map are sampled (spec_shaders 6.7): Texture Filter "Bilinear" takes the
   nearest level (1), "Trilinear" blends two (2), the anisotropic ones X2..X16 blend two with that anisotropy (3..6;
   the Vita's backend has no anisotropy and samples them as 2). */
static int mip_mode(void) {
    float tf = settings_value("Texture Filter", 1.0f);
    return tf >= 1.0f ? 1 + (int)(tf < 5.0f ? tf : 5.0f) : 1;
}

static const TexUse k_use_plain = {GMT_STAGE_MIPS, -1, 0, 1};

/* A decoded texture of a car: the DXT the game's Direct3D makes of it with Compressed Textures (dxt the file's rule,
   spec_materiaux_textures 6; glview_auto_dxt_rgba), else its RGBA texels as before. *format: the stored format. */
static GlTex rgba_or_dxt(const char *file, const Image *img, int dxt, const TexUse *use, int mips, int *format) {
    size_t n = 0;
    uint8_t *dds = dxt != DDS_NONE ? glview_auto_dxt_rgba(file, img->rgba, img->width, img->height, dxt, use->flags, mips, &n) : 0;
    if (dds) {
        GlTex t = glview_upload_encoded_mips(file, dds, n, 1, mips ? mip_mode() : 0);
        free(dds);
        *format = dxt;
        return t;
    }
    *format = DDS_RAW;
    return glview_upload_rgba_mips(img->rgba, img->width, img->height, 1, mips);
}

/* A model texture from its file's bytes (spec_modeles_voiture 5.2-5.4). The detail skip (g_tex_skip) takes a DDS's
   own smaller level, or halves another image; a stage flagged 0x1 is never reduced. DXT3 / DXT2 and uncompressed
   DDS, TGA and BMP are sent as RGBA with mips; a picture takes the game's colour keys of its stage, a DDS none
   (spec_materiaux_textures 9). DXT1 / DXT5 stay compressed: vitaGL takes
   a compressed texture as its base level only, so they have no mips there. One the car repeats (UV span of 2 or more:
   tiled) would turn its fine pattern (carbon weave, grille) into a checkerboard from any distance; that one, when
   its stage wants mips, is decoded to RGBA with its mips instead (a port memory choice; the game mips them all).
   The file's bytes (malloc'd) are the function's: the levels skipped are cut in the buffer itself and the bytes are
   freed as soon as they are decoded (load peak: neither a copy of the file nor the file beside the upload). */
static GlTex make_tex(const char *file, TexSrc *src, const TexUse *use, int skip, int max_side, int tiled, int opaque,
                      unsigned *bytes) {
    GlTex tex = {0, 0, 0};
    Image img;
    uint8_t *data = src->data;
    size_t size = src->size;
    int mips = stage_mips(use);
    char fourcc[5];
    /* The texels the cache gave are a picture's (BMP / TGA), already at the port's cap. */
    int format = src->w > 0 ? DDS_NONE : image_dds_format(data, size);
    fourcc[0] = '?'; fourcc[1] = '?'; fourcc[2] = '?'; fourcc[3] = '?'; fourcc[4] = 0;
    if (format != DDS_NONE && data && size >= 88 && memcmp(data, "DDS ", 4) == 0) {
        fourcc[0] = (char)data[84];
        fourcc[1] = (char)data[85];
        fourcc[2] = (char)data[86];
        fourcc[3] = (char)data[87];
    }
    src->data = 0;
    *bytes = 0;
    glview_upload_name(file); /* named in log.txt if no GPU heap can hold it */
    if (use->flags & GMT_STAGE_NO_REDUCE) {
        skip = 0;
    }
    if (format != DDS_NONE) {
        int compressed = format == DDS_DXT1 || format == DDS_DXT4 || format == DDS_DXT5;
        if (skip > 0 || max_side > 0) image_dds_cut(&data, &size, skip, max_side);
        if (compressed && max_side > 0) {
            /* A capped map without the stored level at that size stays compressed rather than decoded at full size. */
            int w, h, levels, block;
            if (image_dds_info(data, size, &w, &h, &levels, &block) && (w > 2 * max_side || h > 2 * max_side)) {
                tiled = 0;
            }
        }
        if (compressed && mips && !opaque && (!tiled || glview_dds_has_chain(data, size))) {
            /* The file's own mip chain, kept compressed as the game samples it (spec_modeles_voiture 5.3, spec_shaders
               6.7). A repeated map that cannot have it is decoded below. */
            tex = glview_upload_encoded_mips(file, data, size, 1, mip_mode());
        }
        if (!tex.tex && (!compressed || (mips && tiled))) {
            /* Decoded on the CPU: its texels must fit the newlib heap beside the file (port; PORTING "The newlib
               heap, decoding and raising the textures"). A compressed map that would only be decoded for its mips is
               sent compressed instead; another one takes the file's next level while its texels find no room, then is
               left out; the log says so (glview_note_heap). */
            int tries, w = 0, h = 0;
            for (tries = 0; tries < 4; tries++) {
                image_dds_size(data, size, &w, &h);
                if (glview_heap_room((size_t)w * (size_t)h * 4u) && image_dds_decode(data, size, opaque, &img)) {
                    if (!compressed) {
                        /* No other way to send it: the file goes before the upload. */
                        free(data);
                        data = 0;
                    }
                    tex = rgba_or_dxt(file, &img, src->dxt, use, mips, &format);
                    image_free(&img);
                    if (tries) glview_note_heap(file, tex.w, tex.h, tex.tex != 0);
                    break;
                }
                if (compressed) break;
                if (glview_heap_room((size_t)w * (size_t)h * 4u) && !image_no_room()) break; /* not a DDS the port reads */
                if (!image_dds_cut(&data, &size, 1, 0)) {
                    glview_note_heap(file, w, h, 0);
                    break;
                }
            }
        }
        if (!tex.tex && compressed) {
            tex = glview_upload_encoded(file, data, size, 1);
        }
    } else if (src->w > 0 ? (img.width = src->w, img.height = src->h, img.rgba = data, data = 0, image_reduce(&img, skip, max_side))
                          : glview_decode_fit(file, data, size, 1, use_key(use),
                                              skip + (src->cap > 0 ? image_cap_levels(file, data, size, src->cap, 0, 0) : 0), max_side, &img)) {
        /* Decoded straight at its level (image_decode_level: the same texels as the whole picture keyed, then
           halved), or one level smaller while the heap has no room for it (noted). The port's cap comes first, then
           the detail skip: so many halvings more. The cache's texels are at the cap, keyed: halved on from there. */
        free(data);
        data = 0;
        /* A texture the game keeps in the file's format without alpha has its keyed texels opaque black. */
        if (opaque || !glview_stage_keeps_alpha(src->talpha, src->dxt, use->flags, img.width, img.height)) image_opaque(&img);
        tex = rgba_or_dxt(file, &img, src->dxt, use, mips, &format);
        image_free(&img);
    }
    free(data);
    if (tex.tex) {
        *bytes = gl_bytes(&tex, format, mips);
    }
    {
        char _ll[256];
        snprintf(_ll, sizeof(_ll), "spin: tex file=%s fourcc=%.4s w=%d h=%d side=%d tiled=%d",
                 file ? file : "?", fourcc, tex.w, tex.h, max_side, tiled);
        glview_log(_ll);
    }
    glview_upload_name(0);
    return tex;
}

/* A texture of the car being loaded, kept under its registry key. The file's bytes are make_tex's. */
static unsigned upload_tex(const char *key, const char *file, TexSrc *src, const TexUse *use, int tiled) {
    unsigned bytes;
    size_t size = src->size;
    GlTex tex = make_tex(file, src, use, g_tex_skip, 0, tiled, 0, &bytes);
    peak_watch(file, size);
    return keep_tex_sized(key, tex.tex, bytes);
}

/* The showroom pack's MASFile lines it does not hold (pack_mas_left, a port choice): the first of their archives in
   g_search, -1 none (open_window). They come last for a texture's files too (texture_files). g_late_kept: the base
   names of this load's textures read from the rest of the window though those archives hold their <name>.DDS (the
   log's line, partsurvey), g_late_kept_n of them (the list keeps the first LATE_KEPT); g_late_cube marks those a cube
   stage made its cube of (g_tex_cube while upload_cube looks the names up: that 2D .DDS was the game's filled cube,
   magenta in a DXT3 or DXT5; not upload_cube_2d's, a 2D texture sampled as Direct3D samples it), g_late_cube_n of
   them. */
#define LATE_KEPT 24
static int g_win_late = -1;
static char g_late_kept[LATE_KEPT][64];
static unsigned char g_late_cube[LATE_KEPT];
static int g_late_kept_n, g_late_cube_n, g_tex_cube;

/* Where the window gives a name: 1 from a folder or an archive before the pack's last archives (g_win_late), 2 from
   those archives only, 0 nowhere. */
static int win_where_late(const char *name) {
    MasWhere w;
    if (!mas_search_where(&g_search, name, &w)) return 0;
    return w.mas < g_win_late ? 1 : 2;
}

static void late_kept(const char *base) {
    int k;
    for (k = 0; k < g_late_kept_n && k < LATE_KEPT; k++) {
        if (strcasecmp(g_late_kept[k], base) == 0) {
            if (g_tex_cube && !g_late_cube[k]) g_late_cube[k] = 1, g_late_cube_n++;
            return;
        }
    }
    if (g_late_kept_n < LATE_KEPT) {
        str_copy(g_late_kept[g_late_kept_n], sizeof(g_late_kept[0]), base);
        g_late_cube[g_late_kept_n] = (unsigned char)(g_tex_cube != 0);
        g_late_cube_n += g_tex_cube != 0;
    }
    g_late_kept_n++;
}

/* The load's line when the window kept a texture's own file over a .DDS of the pack's last archives. */
static void late_kept_line(void) {
    char line[LATE_KEPT * 80 + 300];
    size_t n;
    int k;
    if (!g_late_kept_n || g_win_late < 0 || g_win_late >= g_search.mas_count) return;
    n = (size_t)snprintf(line, sizeof(line),
                         "showroom: %d textures read from the window's own file, not the .DDS of the same name in the pack's MAS of "
                         "another folder (%s and after, last in the window):",
                         g_late_kept_n, g_search.mas[g_win_late].path);
    for (k = 0; k < g_late_kept_n && k < LATE_KEPT && n < sizeof(line); k++)
        n += (size_t)snprintf(line + n, sizeof(line) - n, " %s%s", g_late_kept[k], g_late_cube[k] ? " (cube stage)" : "");
    glview_log(line);
}

/* A texture file the way the game looks it up (spec_modeles_voiture 5.1): <base>.DDS first, then <base> with the
   name's own extension (the bare name when it has none); nothing else. ext includes its dot. The game tries the first
   over the whole window, then the second (sub_5D1B20 -> sub_5D0FD0 -> sub_5DE270, the first found wins). With the
   showroom pack's archives of another folder in the window (g_win_late: its shared.MAS, Shift Street's), the rest of
   the window first for both names: a <base>.DDS only those archives hold does not take the place of the <base><ext>
   the car's window holds (SSTR's Mustang Gymkhana 7: its cube stage SPECULAR.TGA, in its own CMAPS MAS, would read
   shared.mas's SPECULAR.DDS, a 2D DXT5, and the game's filled cube of such a file is magenta: the whole car magenta;
   PORTING "The showroom picked (port choice)"). */
static int texture_files(const char *base, const char *ext, char files[2][224]) {
    int n = 0;
    snprintf(files[n++], sizeof(files[0]), "%s.DDS", base);
    if (!ext || strcasecmp(ext, ".dds") != 0) {
        snprintf(files[n++], sizeof(files[0]), "%s%s", base, ext ? ext : "");
    }
    if (n == 2 && g_win_late >= 0 && g_win_late < g_search.mas_count && win_where_late(files[0]) == 2 && win_where_late(files[1]) == 1) {
        char dds[224];
        memcpy(dds, files[0], sizeof(dds));
        memcpy(files[0], files[1], sizeof(dds));
        memcpy(files[1], dds, sizeof(dds));
        late_kept(base);
    }
    return n;
}

static void sv_missing(const char *name);
static void sv_unread(const char *name, const char *file, const char *kind);

/* A material's map no file gave (spec_materiaux_textures 12): not found, or found (`found`, the file pull_tex gave) and
   not read; log.txt (glview_tex_not_loaded) and the survey's lists tell which, the second with the file's kind. */
static void tex_not_loaded(const char *asked, const char *found) {
    char owner[PATH_CAP + 8], kind[160] = "";
    const char *car = strrchr(g_veh_path, '/');
    int head = found && strcmp(found, g_pull_file) == 0 && g_pull_got > 0;
    snprintf(owner, sizeof(owner), "car %s", car ? car + 1 : g_veh_path);
    glview_tex_not_loaded(owner, asked, found, head ? g_pull_head : 0, head ? g_pull_got : 0, head ? g_pull_full : 0, kind, sizeof(kind));
    if (found) sv_unread(asked, found, kind);
    else sv_missing(asked);
}

/* Material textures. The registry key is the name without its extension (STK_BODY.TGA and STK_BODY.DDS are the same
   texture), with the frame of an animated one. An animated stage loads <base>NN; a frame asked of a still texture
   (cockpit lamps) falls back on the plain name. */
static unsigned upload_named(const char *name, int frame, const TexUse *use, int tiled) {
    char key[72];
    char base[64];
    char ext[16] = "", found[224] = "";
    char *dot;
    unsigned tex;
    int t, pass;
    if (!name || !name[0]) {
        return 0;
    }
    str_copy(base, sizeof(base), name);
    dot = strrchr(base, '.');
    if (dot) {
        str_copy(ext, sizeof(ext), dot);
        *dot = 0;
    }
    if (g_survey_fn) {
        /* The survey: the first of its file names the window has (the order below), none read. */
        char where[PATH_CAP + 140], asked[96];
        for (pass = (frame >= 0 && frame < 100) ? 0 : 1; pass < 2; pass++) {
            char stem[80], files[2][224];
            int n;
            if (pass == 0) snprintf(stem, sizeof(stem), "%s%02d", base, frame);
            else str_copy(stem, sizeof(stem), base);
            n = texture_files(stem, ext, files);
            for (t = 0; t < n; t++) {
                if (survey_where(files[t], where, sizeof(where))) {
                    survey_note(SPIN_SURVEY_TEX, files[t], where);
                    return 0;
                }
            }
        }
        snprintf(asked, sizeof(asked), frame >= 0 && frame < 100 ? "%s (image %d)" : "%s", name, frame);
        survey_note(SPIN_SURVEY_TEX, asked, 0);
        return 0;
    }
    snprintf(key, sizeof(key), "m:%s#%d", base, frame);
    str_tolower(key);
    if ((tex = cached_tex(key)) != 0) {
        return tex;
    }
    for (pass = (frame >= 0 && frame < 100) ? 0 : 1; pass < 2; pass++) {
        char stem[80];
        char files[2][224];
        int n;
        if (pass == 0) {
            snprintf(stem, sizeof(stem), "%s%02d", base, frame);
        } else {
            str_copy(stem, sizeof(stem), base);
        }
        n = texture_files(stem, ext, files);
        for (t = 0; t < n; t++) {
            TexSrc src;
            if (pull_tex(files[t], use->flags, use_key(use), &src)) {
                str_copy(found, sizeof(found), files[t]);
                tex = upload_tex(key, files[t], &src, use, tiled);
                if (tex) {
                    return tex;
                }
            }
        }
    }
    tex_not_loaded(name, found[0] ? found : 0);
    return 0;
}

/* Gauge textures with their size, for the cockpit module; same name rules as material textures. */
static GlTex cockpit_load(const char *name, void *ctx) {
    char exts[4][8] = {"", ".dds", ".tga", ".bmp"};
    char base[64];
    char *dot;
    GlTex none = {0, 0, 0};
    int t;
    (void)ctx;
    if (!name || !name[0]) return none;
    str_copy(base, sizeof(base), name);
    dot = strrchr(base, '.');
    if (dot) {
        str_copy(exts[0], sizeof(exts[0]), dot);
        *dot = 0;
    }
    for (t = 0; t < 4; t++) {
        char file[112];
        uint8_t *data = 0;
        size_t size = 0;
        snprintf(file, sizeof(file), "%s%s", base, exts[t]);
        if (pull_named(file, &data, &size)) {
            GlTex tex = glview_upload_encoded(file, data, size, 0);
            free(data);
            if (tex.tex) {
                char key[72];
                snprintf(key, sizeof(key), "c:%.68s", file);
                if (!keep_tex(key, tex.tex)) return none;
                return tex;
            }
        }
    }
    return none;
}

static int cockpit_read(const char *name, uint8_t **data, size_t *size, void *ctx) {
    (void)ctx;
    return pull_named(name, data, size);
}

static const char *next_line(const char *cursor, char *line, size_t cap);
static int comment_line(const char *line);

static int ends_with(const char *text, const char *suffix) {
    size_t n = text ? strlen(text) : 0;
    size_t s = suffix ? strlen(suffix) : 0;
    return n >= s && strcasecmp(text + n - s, suffix) == 0;
}

/* The last segment of a path, '/' or '\' separated. */
static const char *base_name_of(const char *path) {
    const char *b = path;
    const char *p;
    for (p = path; *p; p++) {
        if (*p == '/' || *p == '\\') b = p + 1;
    }
    return b;
}

static int generic_slot(const char *material) {
    int i;
    for (i = 0; i < GENERIC_CAR_SLOTS; i++) {
        if (strcasecmp(material, k_generic[i][0]) == 0) {
            return i;
        }
    }
    return -1;
}

/* ---- Liveries (spec_modeles_voiture 6) ---- */

/* A VEH line "Key = value" (blanks allowed around '=', value quoted or up to a // comment), case-insensitive key. */
static int veh_value(const char *line, const char *key, char *out, size_t cap) {
    const char *p = line;
    size_t n = strlen(key), len = 0;
    while (*p == ' ' || *p == '\t') p++;
    if (strncasecmp(p, key, n) != 0) return 0;
    p += n;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '=') return 0;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '"') {
        p++;
        while (p[len] && p[len] != '"' && p[len] != '\r' && p[len] != '\n' && len + 1 < cap) {
            out[len] = p[len];
            len++;
        }
    } else {
        while (p[len] && p[len] != '\r' && p[len] != '\n' && !(p[len] == '/' && p[len + 1] == '/') && len + 1 < cap) {
            out[len] = p[len];
            len++;
        }
    }
    while (len > 0 && (out[len - 1] == ' ' || out[len - 1] == '\t' || out[len - 1] == '"')) len--;
    out[len] = 0;
    return 1;
}

/* EventName of the event about to run (the GDB the menu has selected), "" when none. */
static const char *current_event(void) {
    static char path[PATH_CAP], event[72];
    static int logged = 0;
    const char *gdb = apps_track_path();
    if (!gdb || !gdb[0]) {
        path[0] = event[0] = 0;
        logged = 0;
        return event;
    }
    if (!str_eq(path, gdb)) {
        uint8_t *text = 0;
        size_t size = 0;
        str_copy(path, sizeof(path), gdb);
        event[0] = 0;
        logged = 0;
        if (read_file(gdb, &text, &size)) {
            const char *cursor = (char *)text;
            while (*cursor && !event[0]) {
                char line[256];
                cursor = next_line(cursor, line, sizeof(line));
                if (!comment_line(line)) veh_value(line, "EventName", event, sizeof(event));
            }
            free(text);
        }
    }
    if (!logged && path[0]) {
        char _ll[256];
        snprintf(_ll, sizeof(_ll), "spin: session track=%s event=%s", base_name_of(path), event[0] ? event : "");
        glview_log(_ll);
        logged = 1;
    }
    return event;
}

/* Normalise a livery name/value: strip quotes, trim whitespace, backslash->slash,
   remove a trailing .dds/.tga/.bmp (case-insensitive). */
static void livery_name_norm(char *s, size_t cap) {
    char tmp[256];
    size_t i = 0, j = 0, len;
    if (!s || cap == 0) return;
    while (s[i] && j + 1 < sizeof(tmp)) {
        char c = s[i++];
        if (c == '"') continue;
        if (c == '\\') c = '/';
        tmp[j++] = c;
    }
    tmp[j] = 0;
    i = 0;
    len = j;
    while (tmp[i] == ' ' || tmp[i] == '\t' || tmp[i] == '\r' || tmp[i] == '\n') i++;
    while (len > i && (tmp[len - 1] == ' ' || tmp[len - 1] == '\t' || tmp[len - 1] == '\r' || tmp[len - 1] == '\n')) len--;
    if (i > 0) { memmove(tmp, tmp + i, len - i); len -= i; }
    tmp[len] = 0;
    if (len > 4 && tmp[len - 4] == '.') {
        char e1 = (char)tolower((unsigned char)tmp[len - 3]);
        char e2 = (char)tolower((unsigned char)tmp[len - 2]);
        char e3 = (char)tolower((unsigned char)tmp[len - 1]);
        if ((e1 == 'd' && e2 == 'd' && e3 == 's') ||
            (e1 == 't' && e2 == 'g' && e3 == 'a') ||
            (e1 == 'b' && e2 == 'm' && e3 == 'p')) {
            tmp[len - 4] = 0;
            len -= 4;
        }
    }
    while (len > 0 && (tmp[len - 1] == ' ' || tmp[len - 1] == '\t' || tmp[len - 1] == '\r' || tmp[len - 1] == '\n')) {
        tmp[--len] = 0;
    }
    str_copy(s, cap, tmp);
}

/* The livery lines of a VEH: DefaultLivery, PitCrewLivery, the TrackLivery whose track is the event (the first),
   ExtraN and ExtraNTexStage. */
static void veh_livery_lines(const char *text, LiverySet *ls, const char *event) {
    const char *cursor = text;
    while (cursor && *cursor) {
        char line[256];
        char value[128];
        int k;
        cursor = next_line(cursor, line, sizeof(line));
        if (comment_line(line)) continue;
        if (!ls->def[0] && veh_value(line, "DefaultLivery", value, sizeof(value))) {
            livery_name_norm(value, sizeof(value));
            str_copy(ls->def, sizeof(ls->def), value);
        } else if (!ls->pit[0] && veh_value(line, "PitCrewLivery", value, sizeof(value))) {
            livery_name_norm(value, sizeof(value));
            str_copy(ls->pit, sizeof(ls->pit), value);
        } else if (veh_value(line, "TrackLivery", value, sizeof(value))) {
            char *comma = strchr(value, ',');
            if (comma && !ls->track[0] && event && event[0]) {
                char *track, *prefix;
                *comma = 0;
                track = str_trim(value);
                prefix = str_trim(comma + 1);
                if (strcasecmp(track, event) == 0) {
                    str_copy(ls->track, sizeof(ls->track), prefix);
                    livery_name_norm(ls->track, sizeof(ls->track));
                }
            }
        } else {
            for (k = 0; k < 10; k++) {
                char key[24];
                snprintf(key, sizeof(key), "Extra%dTexStage", k);
                if (veh_value(line, key, value, sizeof(value))) {
                    ls->extra_stage[k] = (signed char)atoi(value);
                    break;
                }
                snprintf(key, sizeof(key), "Extra%d", k);
                if (veh_value(line, key, value, sizeof(value))) {
                    livery_name_norm(value, sizeof(value));
                    str_copy(ls->extra[k], sizeof(ls->extra[k]), value);
                    break;
                }
            }
        }
    }
}

/* One file a generic slot may take: a name relative to a folder, its extension apart (.dds when it gives none). */
typedef struct LiveryFile {
    const char *dir;
    char stem[200];
    char ext[16];
    const char *team; /* a <material>_nnn.dds: after the game folder (dir), looked for in this folder's TEAM.MAS */
} LiveryFile;

/* A candidate: the prefix's folder part, Misc\ when asked, its name cut at the last dot, the slot's suffix, and the
   extension from the name's first dot (.dds without one) (spec_modeles_voiture 6.4.3). An empty name is never a
   candidate, except under Misc\: the game keeps that place though it loads nothing (stem left empty). */
static int add_livery_file(LiveryFile *out, int n, const char *dir, const char *prefix, int misc, const char *suffix) {
    char folder[128], name[128], clean[256];
    const char *base;
    char *last;
    if (n >= 3 || !prefix || (!prefix[0] && !misc)) {
        return n;
    }
    str_copy(clean, sizeof(clean), prefix);
    livery_name_norm(clean, sizeof(clean));
    base = base_name_of(clean);
    snprintf(folder, sizeof(folder), "%.*s", (int)(base - clean), clean);
    str_copy(name, sizeof(name), base);
    /* livery lookups use normalised names; try .dds then .tga then .bmp */
    out[n].ext[0] = 0;
    last = strrchr(name, '.');
    if (last) *last = 0;
    out[n].dir = dir;
    out[n].team = 0;
    if (name[0]) {
        snprintf(out[n].stem, sizeof(out[n].stem), "%s%s%s%s", folder, misc ? "Misc/" : "", name, suffix);
    } else {
        out[n].stem[0] = 0;
    }
    return n + 1;
}

/* Up to three files for a generic slot, in the game's order (sub_58B0A0, sub_5898C0): with an imposed name N (the
   player's skin, even empty; for the helmet, the driver's own helmet from HelmetsDir) N, then <folder of N>\Misc\<name
   of N>; without one (opponents) Misc\<name of the DefaultLivery>; then the event's TrackLivery, the PitcrewLivery for
   the pit crew slots, the DefaultLivery. Each is the VEH folder, the prefix, the slot's suffix (ExtraN replaces
   "extraN") and the prefix's extension. Past three the rest are never tried. The game fills a short list with
   <material>_nnn.dds, which no installed folder holds; those are not tried here (the pit box's are: pitbox_tex). */
static int livery_files(const LiverySet *ls, int slot, LiveryFile out[3]) {
    const char *suffix = k_generic[slot][1];
    int n = 0;
    if (slot >= SLOT_EXTRA0 && slot < SLOT_EXTRA0 + 10 && ls->extra[slot - SLOT_EXTRA0][0]) {
        suffix = ls->extra[slot - SLOT_EXTRA0];
    }
    if (slot == SLOT_HELMET && ls->helmet[0]) {
        static char helmet_dir[PATH_CAP];
        parent_of(ls->helmet, helmet_dir, sizeof(helmet_dir));
        n = add_livery_file(out, n, helmet_dir, base_name_of(ls->helmet), 0, "");
        n = add_livery_file(out, n, helmet_dir, base_name_of(ls->helmet), 1, "");
    } else if (ls->has_imposed) {
        n = add_livery_file(out, n, ls->dir, ls->imposed, 0, suffix);
        n = add_livery_file(out, n, ls->dir, ls->imposed, 1, suffix);
    } else {
        n = add_livery_file(out, n, ls->dir, base_name_of(ls->def), 1, suffix);
    }
    n = add_livery_file(out, n, ls->dir, ls->track, 0, suffix);
    if (slot >= SLOT_PIT_FIRST && slot <= SLOT_PIT_LAST) {
        n = add_livery_file(out, n, ls->dir, ls->pit, 0, suffix);
    }
    n = add_livery_file(out, n, ls->dir, ls->def, 0, suffix);
    /* A list shorter than three is filled with <material>_nnn.dds, nnn the car's vehicle slot (sub_58B0A0, sub_5898C0;
       spec_materiaux_textures 3): looked for as any texture outside a scene's window, the name in the game folder,
       then in TEAM.MAS of the VEH's folder, which the game opens for these tries. No installed folder holds one. The
       pit box fills its own list (pitbox_tex). */
    for (; slot != SLOT_PITBOX && ls->vslot1 > 0 && g_root[0] && n < 3; n++) {
        out[n].dir = g_root;
        out[n].team = ls->dir;
        snprintf(out[n].stem, sizeof(out[n].stem), "%s_%03d", k_generic[slot][0], ls->vslot1 - 1);
        str_copy(out[n].ext, sizeof(out[n].ext), ".dds");
    }
    {
        static const void *lf_set[512];
        static int lf_slot[512];
        static int lf_idx[512];
        static int lf_n = 0;
        int li;
        for (li = 0; li < n; li++) {
            int seen = 0;
            int lk;
            for (lk = 0; lk < lf_n; lk++) {
                if (lf_set[lk] == (const void *)ls && lf_slot[lk] == slot && lf_idx[lk] == li) { seen = 1; break; }
            }
            if (!seen) {
                char _ll[384];
                snprintf(_ll, sizeof(_ll), "spin: set file slot=%d stem=%s ext=%s dir=%s",
                         slot, out[li].stem[0] ? out[li].stem : "", out[li].ext[0] ? out[li].ext : "",
                         out[li].dir ? out[li].dir : "");
                glview_log(_ll);
                if (lf_n < 512) { lf_set[lf_n] = (const void *)ls; lf_slot[lf_n] = slot; lf_idx[lf_n] = li; lf_n++; }
            }
        }
    }
    return n;
}

/* A <material>_nnn.dds of TEAM.MAS in a VEH's folder (the member by its base name, whatever its case). */
static int team_mas_read(const char *dir, const char *name, uint8_t **data, size_t *size) {
    char path[PATH_CAP];
    MasIndex idx;
    int ok;
    if (!dir || !dir[0] || !find_ci(dir, "TEAM.MAS", path, sizeof(path))) return 0;
    memset(&idx, 0, sizeof(idx));
    if (!mas_index_open(&idx, path)) return 0;
    ok = mas_index_extract(&idx, name, data, size);
    mas_index_free(&idx);
    return ok;
}

/* Registry key of a livery file: a hash of its folder and name, then the name, so two liveries with the same prefix
   in two folders stay apart, and a car of the same livery reuses it. */
static void livery_key(const LiveryFile *lf, char *key, size_t cap) {
    unsigned hash = 2166136261u;
    const char *parts[2];
    int p;
    parts[0] = lf->dir ? lf->dir : "";
    parts[1] = lf->stem;
    for (p = 0; p < 2; p++) {
        const char *s = parts[p];
        while (*s) {
            hash ^= (unsigned char)tolower((unsigned char)*s++);
            hash *= 16777619u;
        }
    }
    snprintf(key, cap, "g:%08x:%.58s", hash, base_name_of(lf->stem));
    str_tolower(key);
}

/* The file of a livery candidate, read the texture way: <stem>.DDS, then <stem><ext>. rel (may be 0) gets the name
   that loaded, relative to the candidate's folder. */
static int livery_read_rel(const LiveryFile *lf, char *file, size_t fcap, uint8_t **data, size_t *size, char *rel, size_t rcap) {
    char files[3][224];
    int n, t;
    if (!lf->stem[0]) return 0;
    if (lf->ext[0] == 0) {
        n = 0;
        snprintf(files[n++], sizeof(files[0]), "%s.DDS", lf->stem);
        snprintf(files[n++], sizeof(files[0]), "%s.tga", lf->stem);
        snprintf(files[n++], sizeof(files[0]), "%s.bmp", lf->stem);
    } else {
        n = texture_files(lf->stem, lf->ext, files);
    }
    for (t = 0; t < n; t++) {
        char path[PATH_CAP];
        if (lf->dir && lf->dir[0] && resolve_from(lf->dir, files[t], path, sizeof(path)) && read_file(path, data, size)) {
            str_copy(file, fcap, base_name_of(files[t]));
            if (rel) str_copy(rel, rcap, files[t]);
            return 1;
        }
    }
    for (t = 0; lf->team && t < n; t++) {
        if (team_mas_read(lf->team, files[t], data, size)) {
            str_copy(file, fcap, base_name_of(files[t]));
            if (rel) str_copy(rel, rcap, files[t]);
            return 1;
        }
    }
    return 0;
}

static int livery_read(const LiveryFile *lf, char *file, size_t fcap, uint8_t **data, size_t *size) {
    return livery_read_rel(lf, file, fcap, data, size, 0, 0);
}

/* The same file as a model texture's source: at the port's cap, from the cache when it has it (pull_tex_path). */
static int livery_pull(const LiveryFile *lf, char *file, size_t fcap, const TexUse *use, TexSrc *src, char *rel, size_t rcap) {
    char files[3][224];
    int n, t;
    if (!lf->stem[0]) return 0;
    if (lf->ext[0] == 0) {
        n = 0;
        snprintf(files[n++], sizeof(files[0]), "%s.DDS", lf->stem);
        snprintf(files[n++], sizeof(files[0]), "%s.tga", lf->stem);
        snprintf(files[n++], sizeof(files[0]), "%s.bmp", lf->stem);
    } else {
        n = texture_files(lf->stem, lf->ext, files);
    }
    if (g_survey_fn) {
        /* The survey: the livery's file where the load takes it (the car's folder, else its team's TEAM.MAS), none read. */
        for (t = 0; t < n; t++) {
            char path[PATH_CAP];
            if (lf->dir && lf->dir[0] && resolve_from(lf->dir, files[t], path, sizeof(path))) {
                survey_note(SPIN_SURVEY_SKIN, files[t], path);
                return 0;
            }
        }
        for (t = 0; lf->team && t < n; t++) {
            uint8_t *d = 0;
            size_t ds = 0;
            if (team_mas_read(lf->team, files[t], &d, &ds)) {
                char mas[PATH_CAP + 140];
                free(d);
                snprintf(mas, sizeof(mas), "%s/TEAM.MAS : %s", lf->team, files[t]);
                survey_note(SPIN_SURVEY_SKIN, files[t], mas);
                return 0;
            }
        }
        survey_note(SPIN_SURVEY_SKIN, n > 0 ? files[0] : lf->stem, 0);
        return 0;
    }
    for (t = 0; t < n; t++) {
        char path[PATH_CAP];
        if (lf->dir && lf->dir[0] && resolve_from(lf->dir, files[t], path, sizeof(path)) &&
            pull_tex_path(path, base_name_of(files[t]), use->flags, use_key(use), src)) {
            str_copy(file, fcap, base_name_of(files[t]));
            if (rel) str_copy(rel, rcap, files[t]);
            return 1;
        }
    }
    for (t = 0; lf->team && t < n; t++) {
        uint64_t t0 = thread_now_us();
        memset(src, 0, sizeof(*src));
        src->cap = tex_cap_for(use->flags);
        if (team_mas_read(lf->team, files[t], &src->data, &src->size)) {
            char mas[PATH_CAP];
            snprintf(mas, sizeof(mas), "%s/TEAM.MAS", lf->team);
            tex_whole(files[t], mas, files[t], use_key(use), src, t0);
            str_copy(file, fcap, base_name_of(files[t]));
            if (rel) str_copy(rel, rcap, files[t]);
            return 1;
        }
    }
    return 0;
}

/* The first candidate file of a slot that exists, relative to its folder (the name the game would load), "" if none.
   Looks the files up without reading them. */
static void livery_first_file(const LiverySet *ls, int slot, char *out, size_t cap) {
    LiveryFile files[3];
    int n = livery_files(ls, slot, files), i, t;
    out[0] = 0;
    for (i = 0; i < n; i++) {
        char names[3][224];
        int k;
        if (!files[i].stem[0] || !files[i].dir || !files[i].dir[0]) continue;
        if (files[i].ext[0] == 0) {
            k = 0;
            snprintf(names[k++], sizeof(names[0]), "%s.DDS", files[i].stem);
            snprintf(names[k++], sizeof(names[0]), "%s.tga", files[i].stem);
            snprintf(names[k++], sizeof(names[0]), "%s.bmp", files[i].stem);
        } else {
            k = texture_files(files[i].stem, files[i].ext, names);
        }
        for (t = 0; t < k; t++) {
            char path[PATH_CAP];
            if (resolve_from(files[i].dir, names[t], path, sizeof(path))) {
                str_copy(out, cap, names[t]);
                return;
            }
        }
    }
}

/* A livery map of the car being loaded (the player's), at the file's size less the detail skip. The first candidate
   that loads wins; with none the material keeps its own texture. */
static unsigned upload_generic(int slot) {
    LiveryFile files[3];
    int n = livery_files(&g_player_set, slot, files), i;
    for (i = 0; i < n; i++) {
        char key[72];
        char file[112];
        char rel[224];
        TexSrc src;
        unsigned tex;
        livery_key(&files[i], key, sizeof(key));
        if ((tex = cached_tex(key)) != 0) {
            /* Already in the registry: the name that loaded it is this candidate's. */
            if (slot == 0) livery_first_file(&g_player_set, 0, g_player_set.body, sizeof(g_player_set.body));
            return tex;
        }
        if (livery_pull(&files[i], file, sizeof(file), &g_m->generic_use[slot], &src, rel, sizeof(rel))) {
            tex = upload_tex(key, file, &src, &g_m->generic_use[slot], 0);
            if (tex) {
                /* The car keeps the body file it loaded (spec_modeles_voiture 6.4.3): its pit box map's prefix. */
                if (slot == 0) str_copy(g_player_set.body, sizeof(g_player_set.body), rel);
                return tex;
            }
        }
    }
    return 0;
}

/* Same maps for an opponent drawn with its own livery, cut to 256 px (a port memory cap: a livery DDS is 2048 DXT5,
   about 4 MB, and twelve of those do not fit; the game takes 3 - Opponent Detail mips off). A DDS gives its stored mip
   at that size, decoded to RGBA with its mips; another image is halved down to it. The body map's alpha is near 0
   while its material is opaque, so it is made opaque. */
static unsigned livery_tex(const LiverySet *ls, int slot) {
    LiveryFile files[3];
    int n, i;
    if (!ls || slot < 0) {
        return 0;
    }
    n = livery_files(ls, slot, files);
    for (i = 0; i < n; i++) {
        char key[72];
        char k2[72];
        char file[112];
        TexSrc src;
        unsigned tex, bytes;
        int cap;
        int side;
        /* 256 px, halved for each level the GPU budget added to the opponent models of this field (port; the port's
           choice PORT_OPPONENT_LIVERY_SIZE, port.h: 0, the file's size). */
        cap = (int)port_value(PORT_OPPONENT_LIVERY_SIZE);
        side = cap > 0 ? cap >> (g_auto_opp > 2 ? 2 : g_auto_opp) : 0;
        livery_key(&files[i], key, sizeof(key));
        snprintf(k2, sizeof(k2), "%s|%s|%d", key, files[i].ext, side);
        str_copy(key, sizeof(key), k2);
        if ((tex = cached_tex(key)) != 0) {
            char _ll[160];
            snprintf(_ll, sizeof(_ll), "spin: livery cache hit slot=%d key=%s", slot, key);
            glview_log(_ll);
            return tex;
        }
        if (livery_pull(&files[i], file, sizeof(file), &g_m->generic_use[slot], &src, 0, 0)) {
            int was;
            size_t size;
            GlTex got;
            was = glview_mem_category(GLM_OPP_LIVERY);
            size = src.size;
            {
                char _l4[5];
                unsigned _lsz = (unsigned)src.size;
                char _ll[512];
                _l4[0] = '?'; _l4[1] = '?'; _l4[2] = '?'; _l4[3] = '?'; _l4[4] = 0;
                if (src.data && src.size >= 88 && memcmp(src.data, "DDS ", 4) == 0) {
                    _l4[0] = (char)src.data[84];
                    _l4[1] = (char)src.data[85];
                    _l4[2] = (char)src.data[86];
                    _l4[3] = (char)src.data[87];
                }
                snprintf(_ll, sizeof(_ll), "spin: ai livery slot=%d file=%s dir=%s team_mas=%d fourcc=%.4s bytes=%u",
                         slot, file[0] ? file : "?", files[i].dir ? files[i].dir : "?", files[i].team ? 1 : 0, _l4, _lsz);
                glview_log(_ll);
            }
            got = make_tex(file, &src, &g_m->generic_use[slot], 1, 0, 0, k_generic[slot][1][0] == 0, &bytes);
            glview_mem_category(was);
            peak_watch(file, size);
            if (got.tex) return keep_tex_sized(key, got.tex, bytes);
        }
    }
    return 0;
}

static void hd_free(void) {
    size_t k;
    for (k = 0; k < sizeof(g_hd_tex) / sizeof(g_hd_tex[0]); k++) {
        if (g_hd_tex[k]) glview_free_tex(g_hd_tex[k]);
    }
    memset(g_hd_tex, 0, sizeof(g_hd_tex));
    memset(g_hd_got, 0, sizeof(g_hd_got));
    if (g_hd_bytes) snprintf(g_status, sizeof(g_status), "hd paint freed: %u KiB", g_hd_bytes / 1024u);
    g_hd_sig[0] = 0;
    g_hd_bytes = 0;
}

/* The watched opponent's generic maps at the file's size, made the way the player's are (a DXT1 / DXT5 DDS keeps its
   compressed base level, the others are RGBA with their mips). The game itself keeps the opponent textures of the
   load (spec_vue 5.2); this is the port's addition. Another car's maps replace these. */
static unsigned hd_livery_tex(int slot) {
    LiveryFile files[3];
    int n, i;
    if (slot < 0 || !g_ghost_on || !g_ghost_set) return 0;
    if (!str_eq(g_hd_sig, g_ghost_sig)) {
        hd_free();
        str_copy(g_hd_sig, sizeof(g_hd_sig), g_ghost_sig);
    }
    if (g_hd_got[slot]) return g_hd_tex[slot];
    g_hd_got[slot] = 1;
    n = livery_files(g_ghost_set, slot, files);
    for (i = 0; i < n; i++) {
        char file[112];
        TexSrc src;
        if (livery_pull(&files[i], file, sizeof(file), &g_m->generic_use[slot], &src, 0, 0)) {
            unsigned bytes;
            int was = glview_mem_category(GLM_OPP_LIVERY);
            GlTex got;
            {
                char _l4[5];
                unsigned _lsz = (unsigned)src.size;
                char _ll[512];
                _l4[0] = '?'; _l4[1] = '?'; _l4[2] = '?'; _l4[3] = '?'; _l4[4] = 0;
                if (src.data && src.size >= 88 && memcmp(src.data, "DDS ", 4) == 0) {
                    _l4[0] = (char)src.data[84];
                    _l4[1] = (char)src.data[85];
                    _l4[2] = (char)src.data[86];
                    _l4[3] = (char)src.data[87];
                }
                snprintf(_ll, sizeof(_ll), "spin: hd livery slot=%d file=%s dir=%s team_mas=%d fourcc=%.4s bytes=%u",
                         slot, file[0] ? file : "?", files[i].dir ? files[i].dir : "?", files[i].team ? 1 : 0, _l4, _lsz);
                glview_log(_ll);
            }
            got = make_tex(file, &src, &g_m->generic_use[slot], 0, 0, 0, 0, &bytes);
            glview_mem_category(was);
            if (got.tex) {
                g_hd_tex[slot] = got.tex;
                g_hd_bytes += bytes;
                snprintf(g_status, sizeof(g_status), "hd paint: %.40s %dx%d, %u KiB", file, got.w, got.h, g_hd_bytes / 1024u);
                return got.tex;
            }
        }
    }
    return 0;
}

static void livery_stem_copy(const char *s, char *out, size_t cap) {
    size_t n, end;
    const char *dot;
    if (!s) s = "";
    /* strip leading whitespace and quote chars */
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n' || *s == '"') s++;
    n = strlen(s);
    if (cap == 0) return;
    if (n >= cap) n = cap - 1;
    memcpy(out, s, n);
    out[n] = 0;
    /* strip trailing whitespace and quote chars */
    end = strlen(out);
    while (end > 0 && (out[end - 1] == ' ' || out[end - 1] == '\t' || out[end - 1] == '\r' || out[end - 1] == '\n' || out[end - 1] == '"')) {
        out[--end] = 0;
    }
    /* strip a known image extension (case-insensitive) */
    dot = strrchr(out, '.');
    if (dot && (strcasecmp(dot, ".dds") == 0 || strcasecmp(dot, ".tga") == 0 || strcasecmp(dot, ".bmp") == 0)) {
        ((char *)dot)[0] = 0;
    }
}

static int livery_stem_eq(const char *a, const char *b) {
    char sa[128], sb[128];
    livery_stem_copy(a, sa, sizeof(sa));
    livery_stem_copy(b, sb, sizeof(sb));
    return strcasecmp(sa, sb) == 0;
}

/* The set of an opponent drawn with its own paint: its DefaultLivery and the livery lines of the VEH in that folder
   that names it (TrackLivery for the current event, PitCrewLivery, ExtraN). Made once per folder, livery and event. */
static LiverySet *ghost_set(const char *dir, const char *livery, int vslot1) {
    char sig[400];
    char def_clean[256];
    const char *event = current_event();
    LiverySet *ls;
    char *names = 0;
    int i, count;
    int have_fallback = 0;
    LiverySet fallback;
    if (!dir) dir = "";
    if (!livery) livery = "";
    /* A set per car: its <material>_nnn.dds candidates carry its vehicle slot. */
    snprintf(sig, sizeof(sig), "%.300s|%.88s|%d", dir, livery, vslot1);
    for (i = 0; i < g_sets_n; i++) {
        if (g_sets[i].sig[0] && str_eq(g_sets[i].sig, sig) && str_eq(g_sets[i].event, event)) {
            return &g_sets[i];
        }
    }
    ls = &g_sets[g_set_next];
    g_set_next = (g_set_next + 1) % g_sets_n;
    memset(ls, 0, sizeof(*ls));
    memset(&fallback, 0, sizeof(fallback));
    str_copy(ls->sig, sizeof(ls->sig), sig);
    str_copy(ls->event, sizeof(ls->event), event);
    str_copy(ls->dir, sizeof(ls->dir), dir);
    count = dir_list(dir, &names);
    if (count > 0) {
        const char *name = names;
        for (i = 0; i < count; i++, name += strlen(name) + 1) {
            char path[PATH_CAP];
            uint8_t *text = 0;
            size_t size = 0;
            LiverySet probe;
            if (!ends_with(name, ".veh") || !find_ci(dir, name, path, sizeof(path)) || !read_file(path, &text, &size)) {
                continue;
            }
            memset(&probe, 0, sizeof(probe));
            veh_livery_lines((char *)text, &probe, event);
            free(text);
            if (!have_fallback) {
                fallback = probe;
                have_fallback = 1;
            }
            if (livery_stem_eq(probe.def, livery)) {
                str_copy(ls->track, sizeof(ls->track), probe.track);
                str_copy(ls->pit, sizeof(ls->pit), probe.pit);
                memcpy(ls->extra, probe.extra, sizeof(ls->extra));
                memcpy(ls->extra_stage, probe.extra_stage, sizeof(ls->extra_stage));
                {
                    char _ll[512];
                    snprintf(_ll, sizeof(_ll), "spin: ghost_set dir=%s livery=%s matched_veh=%s extra0=%s extra1=%s",
                             dir ? dir : "?", livery ? livery : "?", name,
                             ls->extra[0][0] ? ls->extra[0] : "", ls->extra[1][0] ? ls->extra[1] : "");
                    glview_log(_ll);
                }
                have_fallback = 0; /* matched: no fallback needed */
                break;
            }
        }
    }
    free(names);
    if (have_fallback) {
        /* No exact stem match: team cars share Extra0..Extra9 slot layout; copy from first .veh in folder. */
        memcpy(ls->extra, fallback.extra, sizeof(ls->extra));
        memcpy(ls->extra_stage, fallback.extra_stage, sizeof(ls->extra_stage));
        {
            char _ll[512];
            snprintf(_ll, sizeof(_ll), "spin: ghost_set dir=%s livery=%s matched_veh=%s extra0=%s extra1=%s (fallback first .veh)",
                     dir ? dir : "?", livery ? livery : "?", "(none)", ls->extra[0][0] ? ls->extra[0] : "", ls->extra[1][0] ? ls->extra[1] : "");
            glview_log(_ll);
        }
    }
    str_copy(def_clean, sizeof(def_clean), livery ? livery : "");
    livery_name_norm(def_clean, sizeof(def_clean));
    str_copy(ls->def, sizeof(ls->def), def_clean);
    ls->vslot1 = vslot1;
    {
        char _ll[512];
        snprintf(_ll, sizeof(_ll), "spin: set final sig=%s dir=%s event=%s def=%s track=%s pit=%s extra0=%s extra1=%s extra2=%s extra3=%s",
                 ls->sig[0] ? ls->sig : "", ls->dir[0] ? ls->dir : "", ls->event[0] ? ls->event : "",
                 ls->def[0] ? ls->def : "", ls->track[0] ? ls->track : "", ls->pit[0] ? ls->pit : "",
                 ls->extra[0][0] ? ls->extra[0] : "", ls->extra[1][0] ? ls->extra[1] : "",
                 ls->extra[2][0] ? ls->extra[2] : "", ls->extra[3][0] ? ls->extra[3] : "");
        glview_log(_ll);
    }
    return ls;
}

/* A slot of a set whose map goes to another stage than the base one (ExtraNTexStage): the drawn texture stays. */
static int livery_on_base(const LiverySet *ls, int slot) {
    return !(ls && slot >= SLOT_EXTRA0 && slot < SLOT_EXTRA0 + 10 && ls->extra_stage[slot - SLOT_EXTRA0] != 0);
}

/* The opponent paint caches hold textures of the models they were drawn with: dropped with those models. */
static void forget_ghost_textures(void) {
    int i;
    for (i = 0; i < g_sets_n; i++) {
        memset(g_sets[i].tex, 0, sizeof(g_sets[i].tex));
        memset(g_sets[i].got, 0, sizeof(g_sets[i].got));
    }
}

/* A MeshFile line to load. The game loads a GMT once per line that cites it (the cockpit copy and the exterior part
   of the AE86 hood, a mesh cited twice in one instance), so does the port. LODOut <= LODIn is kept as written: such a
   mesh is never in range (spec_modeles_voiture 3.5). */
static void add_mesh_req(MeshReqs *reqs, const char *file, const char *token, int inst, const float lod[2], const int has[2]) {
    MeshReq *r;
    if (!file || !file[0] || strchr(file, '<') || !LIST_ROOM(reqs->v, reqs->cap, reqs->n + 1)) {
        return;
    }
    r = &reqs->v[reqs->n];
    memset(r, 0, sizeof(*r));
    str_copy(r->file, sizeof(r->file), file);
    str_copy(r->token, sizeof(r->token), token ? token : "");
    r->inst = inst;
    r->lod_in = lod[0];
    r->lod_out = lod[1];
    r->has_in = has[0];
    r->has_out = has[1];
    r->blk = g_gen_blk;
    reqs->n++;
}

/* The load mask of the VisGroups (spec_perf 3.4): Track Detail 0..3 picks which of the low five bits load; the bits
   from 32 up always do. The same mask serves the car scenes. */
static unsigned visgroup_load_mask(void) {
    static const unsigned k_detail[4] = {16, 4 | 8, 2 | 4 | 8, 1 | 2 | 4 | 8};
    int d = (int)settings_value("Track Detail", 1.0f);
    if (d < 0) d = 0;
    if (d > 3) d = 3;
    return ~31u | k_detail[d];
}

/* Visible= / Render= on a MeshFile line: only TRUE draws that mesh (spec_modeles_voiture 3.3, 3.4; sub_5DFD30). */
static int render_off(const char *line) {
    static const char *const k_keys[] = {"RENDER=", "VISIBLE="};
    int k;
    for (k = 0; k < 2; k++) {
        const char *p = strstr(line, k_keys[k]);
        if (p && strncmp(p + strlen(k_keys[k]), "TRUE", 4) != 0) {
            return 1;
        }
    }
    return 0;
}

static int find_def(const TokenDef *defs, int count, const char *name) {
    int i;
    for (i = 0; i < count; i++) {
        if (strcasecmp(defs[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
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
    return cursor + n;
}

static int comment_line(const char *line) {
    while (*line == ' ' || *line == '\t') {
        line++;
    }
    return line[0] == '/' && line[1] == '/';
}

/* The game's line rules for GEN and SCN files: leading blanks dropped, // starts a comment outside quotes,
   blanks inside parentheses removed, everything outside quotes upper-cased. Returns 0 when nothing is left. */
static size_t normalize_line(const char *in, char *out, size_t cap) {
    size_t n = 0;
    int quoted = 0, depth = 0;
    while (*in == ' ' || *in == '\t') {
        in++;
    }
    for (; *in && *in != '\n' && n + 1 < cap; in++) {
        char c = *in;
        if (c == '\r') {
            continue;
        }
        if (c == '"') {
            quoted = !quoted;
        }
        if (!quoted) {
            if (c == '/' && in[1] == '/') {
                break;
            }
            if (c == '(') {
                depth++;
            } else if (c == ')') {
                depth--;
            } else if (depth > 0 && isspace((unsigned char)c)) {
                continue;
            }
            c = (char)toupper((unsigned char)c);
        }
        out[n++] = c;
    }
    while (n > 0 && isspace((unsigned char)out[n - 1])) {
        n--;
    }
    out[n] = 0;
    return n;
}

static int detail_token(const char *name) {
    static const char *const k_levels[] = {"LOW", "MED", "HIGH", "MAX"};
    int i;
    for (i = 0; i < 4; i++) {
        if (strcasecmp(name, k_levels[i]) == 0) return GEN_LOW + i;
    }
    return 0;
}

/* Unknown tokens made of characters '1'.. pick those characters of the VEH GenString: <135> is its 1st, 3rd
   and 5th. Any character outside the GenString makes the whole token unknown. */
static int genstring_chars(const char *name, char *out, size_t cap) {
    size_t len = strlen(g_genstring), n = 0;
    if (!name[0]) {
        return 0;
    }
    for (; *name; name++) {
        int at = (unsigned char)*name - '1';
        if (at < 0 || (size_t)at >= len || n + 1 >= cap) {
            return 0;
        }
        out[n++] = g_genstring[at];
    }
    out[n] = 0;
    return 1;
}

/* Token substitution as the game does it on a normalized GEN line (sub_58C300). A token that does not apply here writes
   "//" in its place, and the scene reader that reads the game's copy cuts the line from its first "//", in quotes or
   not (sub_5DD7A0): the rest of the line is a comment, whether the "//" came from the token, from an upgrade's value
   (GEN=<RCAGEEXISTS>="//": the quotes keep it in the upgrade file, sub_586E20) or from the GEN's own quotes. */
static void expand_gen_line(const char *line, const GenCtx *ctx, char *out, size_t cap) {
    size_t n = 0;
    const char *p = line;
    while (*p) {
        char name[32];
        char text[64];
        const char *value = "";
        const char *close = *p == '<' ? strchr(p + 1, '>') : 0;
        size_t len;
        int cut = 0, level, slot;
        if (!close) {
            if (n + 1 < cap) out[n++] = *p;
            p++;
            continue;
        }
        len = (size_t)(close - (p + 1));
        if (len >= sizeof(name)) len = sizeof(name) - 1;
        memcpy(name, p + 1, len);
        name[len] = 0;
        p = close + 1;
        level = detail_token(name);
        if (strcasecmp(name, "ID") == 0) {
            value = "000";
        } else if (strcasecmp(name, "VEHDIR") == 0) {
            value = ctx->vehdir;
        } else if (strcasecmp(name, "TEAMDIR") == 0) {
            value = ctx->teamdir;
        } else if (strcasecmp(name, "NOTSPIN") == 0) {
            cut = ctx->mode == GEN_SPIN;
        } else if (strcasecmp(name, "SPIN") == 0) {
            cut = ctx->mode != GEN_SPIN;
        } else if (level) {
            cut = ctx->mode != level;
        } else if (strcasecmp(name, "DASHLOW") == 0) {
            cut = ctx->dash_high;
        } else if (strcasecmp(name, "DASHHIGH") == 0) {
            cut = !ctx->dash_high;
        } else if (strcasecmp(name, "STARTUPGRADES") == 0 || strcasecmp(name, "STOPUPGRADES") == 0) {
            /* A race model's upgrades block is read once, as any other line: its two marks write "//" (sub_58C300), the
               rest of their line a comment. The showroom's copy repeats the block per level (spec_modeles_voiture 3.1;
               the port reads the chosen level once). */
            cut = ctx->mode != GEN_SPIN;
        } else if (strcasecmp(name, "UPNUMBER") == 0) {
            /* Nothing in a race model (INSTANCE=WHEEL<UPNUMBER> is WHEEL); the showroom's repetition writes "_<n>". */
            value = "";
        } else if ((slot = find_def(ctx->defs, ctx->def_count, name)) >= 0) {
            value = ctx->defs[slot].value;
        } else if (genstring_chars(name, text, sizeof(text))) {
            value = text;
        } else {
            snprintf(text, sizeof(text), "unknown_token_%s", name);
            value = text;
        }
        if (cut) {
            break;
        }
        while (*value && n + 1 < cap) out[n++] = *value++;
    }
    out[n] = 0;
    {
        char *cm = strstr(out, "//");
        if (cm) *cm = 0;
    }
}

static int parse_floats(const char *line, const char *key, float *out, int n);

static int d3d_blend_name(const char *name, int fallback) {
    static const struct { const char *name; int d3d; } k_names[] = {
        {"zero", 1}, {"one", 2}, {"srccolor", 3}, {"invsrccolor", 4}, {"srcalpha", 5}, {"invsrcalpha", 6},
        {"dstalpha", 7}, {"destalpha", 7}, {"invdstalpha", 8}, {"invdestalpha", 8},
        {"dstcolor", 9}, {"destcolor", 9}, {"invdstcolor", 10}, {"invdestcolor", 10},
    };
    size_t i;
    for (i = 0; i < sizeof(k_names) / sizeof(k_names[0]); i++) {
        if (strcasecmp(name, k_names[i].name) == 0) {
            return k_names[i].d3d;
        }
    }
    return fallback;
}

static void blend_word(const char **p, char *out, size_t cap) {
    size_t n = 0;
    while (**p == ' ' || **p == '\t' || **p == ',' || **p == '(') {
        (*p)++;
    }
    while (**p && **p != ',' && **p != ')' && **p != ' ' && n + 1 < cap) {
        out[n++] = *(*p)++;
    }
    out[n] = 0;
}

/* Projector=Headlight { Pos=(x,y,z) Dir=(x,y,z) Radius=(r) Offset=(d) LODOut=(d) Blend=(src, dst) Texmap=name Dyn=...
   Moveable=... Active=... } in car space (spec_phares 1.2: sub_5DF080's keys and defaults; Filter, Frames, AnimRate and
   AnimType are on no car). */
static void parse_projector(const char *line) {
    const char *b = strstr(line, "BLEND=(");
    const char *dyn = strstr(line, "DYN=");
    const char *active = strstr(line, "ACTIVE=");
    float v[3];
    if (!g_proj.valid) {
        g_proj.valid = 1;
        g_proj.active = 1;
        g_proj.radius = 1.0f;
        g_proj.offset = 5000.0f;
        g_proj.lod_out = 10000.0f;
        g_proj.src_blend = GFX_ONE;
        g_proj.dst_blend = GFX_ZERO;
    }
    if (parse_floats(line, "POS=", v, 3)) {
        memcpy(g_proj.pos, v, sizeof(g_proj.pos));
    }
    if (parse_floats(line, "DIR=", v, 3)) {
        memcpy(g_proj.dir, v, sizeof(g_proj.dir));
    }
    if (parse_floats(line, "RADIUS=", v, 1)) {
        g_proj.radius = v[0];
    }
    if (parse_floats(line, "OFFSET=", v, 1)) {
        g_proj.offset = v[0];
    }
    if (parse_floats(line, "LODOUT=", v, 1)) {
        g_proj.lod_out = v[0];
    }
    if (dyn) {
        g_proj.dyn = strncasecmp(dyn + 4, "TRUE", 4) == 0;
    }
    if (active) {
        g_proj.active = strncasecmp(active + 7, "TRUE", 4) == 0;
    }
    if (strstr(line, "TEXMAP=")) {
        grab_token(strstr(line, "TEXMAP="), "TEXMAP=", g_proj.texmap, sizeof(g_proj.texmap));
    }
    if (b) {
        char word[24];
        b += 6;
        blend_word(&b, word, sizeof(word));
        g_proj.src_blend = d3d_blend_name(word, GFX_ONE);
        blend_word(&b, word, sizeof(word));
        g_proj.dst_blend = d3d_blend_name(word, GFX_ZERO);
    }
}

/* The value of a SearchPath line: the rest of the line, quotes dropped (spec_shared.md 2.1). */
static void rest_value(const char *p, char *out, size_t cap) {
    size_t n = 0;
    while (*p == ' ' || *p == '\t' || *p == '=') p++;
    for (; *p && *p != '\r' && *p != '\n' && n + 1 < cap; p++) {
        if (*p != '"') out[n++] = *p;
    }
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\t')) n--;
    out[n] = 0;
}

/* SearchPath= and MASFile= of an expanded, normalized line, kept in order. */
static void gen_dir_line(const char *line, GenDirs *list) {
    const char *k;
    GenDir *dirs;
    int *dir_count = &list->n;
    if (!LIST_ROOM(list->v, list->cap, list->n + 1)) {
        return;
    }
    dirs = list->v;
    if (strncmp(line, "SEARCHPATH=", 11) == 0) {
        rest_value(line + 11, dirs[*dir_count].value, sizeof(dirs[0].value));
        dirs[*dir_count].kind = 'P';
        (*dir_count)++;
    } else if ((k = strstr(line, "MASFILE=")) != 0) {
        /* A line holding this key alone takes the rest of the line (folder names with spaces, RallyWorld's
           "Hillclimb\Ferrari 575\575.MAS"), its first comma-separated value, up to a ')'; a line of several keys the
           word after it (sub_5DDD60, sub_5DD9F0, sub_5DDB10). */
        const char *e;
        int eq = 0;
        for (e = line; *e; e++) eq += *e == '=';
        if (eq == 1 && k == line) {
            char *out = dirs[*dir_count].value;
            size_t n = 0;
            for (e = k + 8; *e == '(' || *e == ','; e++) {
            }
            for (; *e && *e != '(' && *e != ',' && *e != ')' && n + 1 < sizeof(dirs[0].value); e++) out[n++] = *e;
            out[n] = 0;
        } else {
            grab_token(k, "MASFILE=", dirs[*dir_count].value, sizeof(dirs[0].value));
        }
        if (dirs[*dir_count].value[0]) {
            dirs[*dir_count].kind = 'M';
            (*dir_count)++;
        }
    }
}

/* The instances the feeler generation reads (SpinFeelShape): the root SLOT<ID>, then LFTIRE, RFTIRE, LRTIRE, RRTIRE,
   FWING and RWING by their exact names under it (sub_5D3370, from sub_590CB0). -1 for any other. */
enum { FEEL_ROOT, FEEL_TYRE0, FEEL_FWING = 5, FEEL_RWING, FEEL_ROLES };

static int feel_role(int inst) {
    static const char *const k_names[FEEL_ROLES] = {"SLOT", "LFTIRE", "RFTIRE", "LRTIRE", "RRTIRE", "FWING", "RWING"};
    int r, up, guard;
    if (inst < 0 || inst >= g_inst_count) return -1;
    for (r = 0; r < FEEL_ROLES; r++) {
        if (strcasecmp(g_inst[inst].name, k_names[r]) == 0) break;
    }
    if (r == FEEL_ROLES || r == FEEL_ROOT) return r == FEEL_ROOT ? r : -1;
    for (up = g_inst[inst].parent, guard = 0; up >= 0 && guard < g_inst_count; up = g_inst[up].parent, guard++) {
        if (strcasecmp(g_inst[up].name, k_names[FEEL_ROOT]) == 0) return r;
    }
    return -1;
}

/* A shadow key of a GEN line (spec_ombres 1.1), the line in capitals without blanks: KEY=(mode, kind, w, h[, blot]),
   mode TRUE, STATIC or DYNAMIC (any other: not taken), kind SOLID or TEXTURE. */
static int gen_shadow(const char *line, const char *key, ShadowSpec *s, char *blot, size_t cap) {
    const char *p = strstr(line, key);
    char v[160], *part[5], *q;
    int n = 0;
    size_t len;
    if (!p) return 0;
    p += strlen(key);
    len = strcspn(p, ")");
    if (len >= sizeof(v)) len = sizeof(v) - 1;
    memcpy(v, p, len);
    v[len] = 0;
    q = v;
    while (n < 5) {
        char *e = strchr(q, ',');
        part[n++] = q;
        if (!e) break;
        *e = 0;
        q = e + 1;
    }
    if (strcmp(part[0], "TRUE") != 0 && strcmp(part[0], "STATIC") != 0 && strcmp(part[0], "DYNAMIC") != 0) return 0;
    memset(s, 0, sizeof(*s));
    s->dynamic_mode = strcmp(part[0], "DYNAMIC") == 0;
    s->texture = n > 1 && strcmp(part[1], "TEXTURE") == 0;
    s->w = n > 2 ? atoi(part[2]) : 0;
    s->h = n > 3 ? atoi(part[3]) : 0;
    if (!s->w) s->w = 64;
    if (!s->h) s->h = 64;
    blot[0] = 0;
    if (n > 4) str_copy(blot, cap, part[4]);
    return 1;
}

/* Whether the shadows of an instance's casters are made (spec_ombres 1.2): the PLR's Shadows allows the moving ones for
   a Moveable instance, the fixed ones otherwise. */
static int shadow_made(int inst) {
    int s = (int)settings_value("Shadows", 1.0f);
    return inst >= 0 && g_inst[inst].moveable ? s >= 2 : (s == 1 || s >= 3);
}

/* A MeshFile line's request: the file, a lone <token> (corner detection), LODIn / LODOut, CollTarget, ShadowObject. */
static MeshReq *gen_mesh_req(MeshReqs *reqs, const char *mesh, const char *norm, const char *line, int top) {
    char name[64];
    char rawfile[64];
    char token[24] = "";
    const char *li = strstr(line, "LODIN=(");
    const char *lo = strstr(line, "LODOUT=(");
    float lod[2];
    int has[2], before = reqs->n;
    size_t n;
    MeshReq *r;
    grab_token(mesh, "MESHFILE=", name, sizeof(name));
    grab_token(strstr(norm, "MESHFILE="), "MESHFILE=", rawfile, sizeof(rawfile));
    n = strlen(rawfile);
    if (n > 2 && n - 2 < sizeof(token) && rawfile[0] == '<' && rawfile[n - 1] == '>' && !strchr(rawfile + 1, '<')) {
        memcpy(token, rawfile + 1, n - 2);
        token[n - 2] = 0;
    }
    has[0] = li != 0;
    has[1] = lo != 0;
    lod[0] = li ? (float)atof(li + 7) : 0.0f;
    lod[1] = lo ? (float)atof(lo + 8) : 0.0f;
    add_mesh_req(reqs, name, token, top, lod, has);
    if (reqs->n == before) return 0;
    r = &reqs->v[before];
    r->coll = strstr(line, "COLLTARGET=TRUE") != 0;
    r->shadow = strstr(line, "SHADOWOBJECT=") != 0;
    r->cast = gen_shadow(line, "SHADOWOBJECT=(", &r->sspec, r->blot, sizeof(r->blot)) ? 2
              : gen_shadow(line, "SHADOWCASTER=(", &r->sspec, r->blot, sizeof(r->blot)) ? 1 : 0;
    r->recv = strstr(line, "SHADOWRECEIVER=TRUE") != 0 || strstr(line, "SHADOWRECEIVER=(TRUE") != 0;
    r->reflect = strstr(line, "REFLECT=TRUE") != 0;
    /* Hide commented-out debries*.gmt scraps (floating debris meshes) */
    {
        const char *bn = r->file;
        const char *sl = strrchr(bn, '/');
        const char *bs = strrchr(bn, '\\');
        if (sl) bn = sl + 1;
        if (bs && bs > bn) bn = bs + 1;
        if ((bn[0]=='d'||bn[0]=='D') && (bn[1]=='e'||bn[1]=='E') && (bn[2]=='b'||bn[2]=='B') &&
            (bn[3]=='r'||bn[3]=='R') && (bn[4]=='i'||bn[4]=='I') && (bn[5]=='e'||bn[5]=='E') &&
            (bn[6]=='s'||bn[6]=='S')) {
            r->reg = r->reg_only = 1;
        }
    }
    return r;
}

/* Instances nest ({ } blocks, everything sits inside SLOT<ID> in the game's GENs); meshes belong to the innermost one.
   A MeshFile that is a single token keeps it for corner detection. An instance whose VisGroups hold a bit outside the
   load mask, or that says Render=False, is not loaded with its whole block (sub_5DFD30); its VisGroups, with its
   parents', stay for the run mask (spec_modeles_voiture 3.3). */
/* ReflectPlane=(a, b, c, d) read in the model's GEN (spec_scene_reflets 5.1): the normal made unit and d kept; a zero
   normal takes the plane off. */
static void gen_reflect_plane(const float pl[4]) {
    float n = sqrtf(pl[0] * pl[0] + pl[1] * pl[1] + pl[2] * pl[2]);
    if (n < 1e-6f) {
        g_m->rplane_on = 0;
        return;
    }
    g_m->rplane[0] = pl[0] / n;
    g_m->rplane[1] = pl[1] / n;
    g_m->rplane[2] = pl[2] / n;
    g_m->rplane[3] = pl[3];
    g_m->rplane_on = 1;
}

/* The game's closing line of a car's GEN (spec_petits_systemes 7.2). The game never gives a car's GEN itself to its scene
   reader: sub_58C300 (vehgfx.cpp) first writes it again, each line normalized by sub_60AE60 (normalize_line: its
   leading and trailing blanks, tabs included, and its comment outside quotes taken off) and its tokens replaced
   (expand_gen_line), and the scene reader reads that copy (sub_5E0AF0 -> sub_5DE5A0 -> sub_5DD7A0: the comment from the
   first "//", in quotes or not, and the trailing spaces taken off). A line whose last character is then '}' closes the
   innermost open block and is read for nothing else: a "}" followed by a tab closes a car's block as any "}" does (a
   track's scene, read as its file holds it, keeps the tab: track.c scn_closing). Until 2 December 2026 the port took
   the scenes' rule there, and a "}" with a tab after it closed nothing: SSTR's Nissan 370Z (370z_z34_upgrades*.gen)
   kept its rear wing, exhaust, seat and steering wheel under its head lamp HlightDS, whose block ends so, and the
   cockpit's view, which draws the steering wheel only under the car's root (dv_compute, sub_58D060), had none. line:
   the line as the game's copy holds it (normalize_line, then expand_gen_line). */
static int gen_closing(const char *line) {
    size_t n = strlen(line);
    while (n > 0 && line[n - 1] == ' ') n--;
    return n > 0 && line[n - 1] == '}';
}

/* The GEN read as the game reads a scene file (sub_5E0AF0, sub_5DFD30; spec_petits_systemes 7.2): an Instance= line
   opens its block at once, as do Light= and Projector= inside an instance; a '{' line is a line without a key; a
   closing line (gen_closing) closes the innermost open block. Braces are not counted: R4\leona7's Instance=LFTIRE
   without its '{' is a wheel of SLOT like the others. An instance skipped by its VisGroups is read up to its first
   closing line, its own Instance= lines included. */
/* A key's floats when the key starts the line or follows a blank (POS=( not inside another key's name); out is left as
   it was when they are not all there. */
static int line_key_floats(const char *line, const char *key, float *out, int n) {
    const char *p = line;
    float v[3];
    size_t kl = strlen(key);
    while ((p = strstr(p, key)) != 0 && p != line && p[-1] != ' ' && p[-1] != '	') p += kl;
    if (!p || n > 3 || !parse_floats(p, key, v, n)) return 0;
    memcpy(out, v, (size_t)n * sizeof(float));
    return 1;
}

static void parse_gen(const char *text, const GenCtx *ctx, MeshReqs *list, GenDirs *dirs) {
    const char *cursor = text;
    int stack[16];
    int blks[16]; /* the GenBlock each open block is, -1 for a projector's or a light's */
    int skip[16];
    int unrend[16]; /* Render= other than TRUE on the instance's own line (the game's instance flag 0x40000) */
    unsigned vis[16];
    int depth = 0, over = 0;
    unsigned load_mask = visgroup_load_mask();
    g_m->rplane_on = 0;
    g_blk_n = 0;
    g_gen_blk = -1;
    while (cursor && *cursor) {
        char raw[256];
        char norm[256];
        char line[320];
        const char *mesh;
        int top, closes, opens = INST_PENDING;
        cursor = next_line(cursor, raw, sizeof(raw));
        if (!normalize_line(raw, norm, sizeof(norm))) {
            continue;
        }
        expand_gen_line(norm, ctx, line, sizeof(line));
        closes = gen_closing(line);
        if (closes || (depth > 0 && skip[depth - 1])) {
            if (closes && over > 0) {
                over--;
            } else if (closes && depth > 0) {
                depth--;
                if (stack[depth] == INST_PROJECTOR && g_proj.valid) g_proj.done = 1;
            }
            continue;
        }
        gen_dir_line(line, dirs);
        {
            float pl[4];
            if (parse_floats(line, "REFLECTPLANE=", pl, 4)) gen_reflect_plane(pl);
        }
        if (strstr(line, "INSTANCE=")) {
            char name[24];
            char *lt;
            grab_token(strstr(norm, "INSTANCE="), "INSTANCE=", name, sizeof(name));
            lt = strchr(name, '<');
            if (lt) {
                *lt = 0;
            }
            opens = name[0] ? add_instance(name) : -1;
        } else if (strstr(line, "PROJECTOR=") && depth > 0) {
            char kind[24];
            grab_token(strstr(line, "PROJECTOR="), "PROJECTOR=", kind, sizeof(kind));
            /* The car switches the first projector named HEADLIGHT (sub_5E77B0); another one keeps its Active state. */
            opens = strcasecmp(kind, "HEADLIGHT") == 0 && !g_proj.done ? INST_PROJECTOR : -1;
        } else if (strncmp(line, "LIGHT=", 6) == 0 || strstr(line, " LIGHT=")) {
            opens = -1;
        }
        if (opens != INST_PENDING) {
            if (depth >= 16) {
                over++;
                continue;
            }
            /* The new block's parent instance is the nearest instance around it (the feeler generation looks for its
               instances under SLOT<ID>, as the game does). */
            /* Wheel/spindle ancestry check: prevent wheel transforms from inheriting into body/window/wing parts */
            if (opens >= 0) {
                const char *open_name = g_inst[opens].name;
                int is_top_level_non_wheel = 0;
                int tk;
                static const char *const top_level_keys[] = {
                    "WINDOW", "FWING", "RWING", "BODY", "COCKPIT", "HELMET", "DRIVER",
                    "ARMS", "WHEEL", "MIRROR", "SPOILER", "HALO"
                };
                for (tk = 0; tk < 12; tk++) {
                    if (strcasecmp(open_name, top_level_keys[tk]) == 0) {
                        is_top_level_non_wheel = 1;
                        break;
                    }
                }
                if (!is_top_level_non_wheel) {
                    if (strncasecmp(open_name, "DEBRIS", 6) == 0 ||
                        strncasecmp(open_name, "FDEBRIS", 7) == 0 ||
                        strncasecmp(open_name, "RDEBRIS", 7) == 0) {
                        is_top_level_non_wheel = 1;
                    }
                }
                if (is_top_level_non_wheel) {
                    int ancestor_is_wheel = 0;
                    int aw;
                    int anc = -1;
                    for (aw = 0; aw < depth; aw++) {
                        anc = stack[aw];
                        if (anc >= 0 && anc < g_inst_count) {
                            const char *anc_name = g_inst[anc].name;
                            if (strcasecmp(anc_name, "LFTIRE") == 0 ||
                                strcasecmp(anc_name, "RFTIRE") == 0 ||
                                strcasecmp(anc_name, "LRTIRE") == 0 ||
                                strcasecmp(anc_name, "RRTIRE") == 0 ||
                                strcasecmp(anc_name, "LFSPINDLE") == 0 ||
                                strcasecmp(anc_name, "RFSPINDLE") == 0 ||
                                strcasecmp(anc_name, "LRSPINDLE") == 0 ||
                                strcasecmp(anc_name, "RRSPINDLE") == 0 ||
                                strcasecmp(anc_name, "WHEEL") == 0 ||
                                aux_tyre_corner(anc_name) > 0) {
                                ancestor_is_wheel = 1;
                                break;
                            }
                        }
                    }
                    if (ancestor_is_wheel && anc >= 0) {
                        /* Unwind depth back to the wheel/spindle level so this attaches above the wheel */
                        while (depth > 0 && stack[depth - 1] != anc) {
                            depth--;
                        }
                        if (depth > 0) depth--;
                    }
                }
            }
            blks[depth] = -1;
            if (opens >= 0) {
                int up = depth - 1;
                while (up >= 0 && stack[up] < 0) up--;
                g_inst[opens].parent = up >= 0 ? stack[up] : -1;
                if (LIST_ROOM(g_blk, g_blk_cap, g_blk_n + 1)) {
                    GenBlock *b = &g_blk[g_blk_n];
                    memset(b, 0, sizeof(*b));
                    b->inst = opens;
                    b->parent = up >= 0 ? blks[up] : -1;
                    blks[depth] = g_blk_n++;
                }
            }
            stack[depth] = opens;
            skip[depth] = 0;
            unrend[depth] = 0;
            /* Hide intact-car body_damage overlay (pre-deformed damage shells) */
            if (opens >= 0) {
                const char *dn = g_inst[opens].name;
                const char *q;
                for (q = dn; *q; q++) {
                    char c0 = q[0], c1 = q[1], c2 = q[2], c3 = q[3], c4 = q[4], c5 = q[5];
                    if ((c0=='d'||c0=='D') && (c1=='a'||c1=='A') && (c2=='m'||c2=='M') &&
                        (c3=='a'||c3=='A') && (c4=='g'||c4=='G') && (c5=='e'||c5=='E')) {
                        unrend[depth] = 1;
                        break;
                    }
                    if (!q[1]) break;
                }
            }
            vis[depth] = depth ? vis[depth - 1] : 0;
            if (opens >= 0) g_inst[opens].vis |= vis[depth];
            depth++;
            continue;
        }
        if (over > 0) continue;
        top = depth > 0 ? stack[depth - 1] : -1;
        g_gen_blk = depth > 0 && top >= 0 ? blks[depth - 1] : -1;
        if (top == INST_PROJECTOR) {
            parse_projector(line);
            continue;
        }
        mesh = strstr(line, "MESHFILE=");
        if (depth > 0 && top >= 0) {
            const char *vg = strstr(line, "VISGROUPS=(");
            if (vg) {
                unsigned v = (unsigned)strtoul(vg + 11, 0, 10);
                int i;
                vis[depth - 1] |= v;
                g_inst[top].vis |= v;
                if (v & ~load_mask) {
                    skip[depth - 1] = 1;
                    if (g_gen_blk >= 0) g_blk[g_gen_blk].dropped = 1;
                    for (i = 0; i < list->n; i++) {
                        if (list->v[i].inst == top) list->v[i].file[0] = 0;
                    }
                }
            }
            /* Render= on the instance's own line (sub_5DFD30, its branch of the lines without MeshFile): other than TRUE,
               the instance's flag 0x40000, its meshes not drawn wherever the line stands (the view's test reads it at
               each frame, sub_5E6F00), its children drawn; TRUE clears it. Visible= is a MeshFile line's only. No
               installed vehicle GEN has it on an instance line (2 642 files; the scenes do: track.c). Until 18 November
               2026 the port passed it over there (before 5cb5d21 it hid the children too). */
            if (!mesh) {
                const char *rk = strstr(line, "RENDER=");
                if (rk) {
                    int i;
                    unrend[depth - 1] = strncmp(rk + 7, "TRUE", 4) != 0;
                    for (i = 0; unrend[depth - 1] && i < list->n; i++) {
                        /* Its meshes met before the line: kept for the feelers only, as a hidden mesh is below. */
                        if (list->v[i].inst != top || list->v[i].feel_only || list->v[i].reg_only) continue;
                        /* (the game keeps them undrawn: their materials stay registered) */
                        list->v[i].reg = 1;
                        if (g_variant == VARIANT_RACE && feel_role(top) >= 0) list->v[i].feel_only = 1;
                        else list->v[i].reg_only = 1;
                    }
                }
            }
            if (strstr(line, "MOVEABLE=TRUE")) {
                g_inst[top].moveable = 1;
            }
            /* A line without a MeshFile poses the instance with its Pos= / Orient= (sub_5DFD30's branch of such lines). */
            if (!mesh && g_gen_blk >= 0 && !skip[depth - 1]) {
                GenBlock *b = &g_blk[g_gen_blk];
                int got = line_key_floats(line, "POS=(", b->pos, 3);
                got |= line_key_floats(line, "ORIENT=(", b->ori, 3);
                if (got) b->kind = 2;
            }
        }
        if (!mesh || (depth > 0 && skip[depth - 1])) {
            continue;
        }
        /* Every MeshFile line of a block the game keeps is loaded, and poses its instance, before its keys are read. */
        if (g_gen_blk >= 0) {
            g_blk[g_gen_blk].kind = 1;
            grab_token(mesh, "MESHFILE=", g_blk[g_gen_blk].file, sizeof(g_blk[0].file));
        }
        /* The showroom switches off the instances named COCKPIT and MIRROR, with what they hold (sub_4CD6F0,
           spec_objets_etat 5): neither drawn nor casting (a shadow of an inactive instance is not drawn, spec_ombres
           3.3). */
        if (g_variant == VARIANT_SPINNER && top >= 0) {
            int up = top, off = 0, guard = 0;
            for (; up >= 0 && guard < g_inst_count; up = g_inst[up].parent, guard++) {
                if (strcasecmp(g_inst[up].name, "COCKPIT") == 0 || strcasecmp(g_inst[up].name, "MIRROR") == 0) off = 1;
            }
            if (off) {
                /* Loaded and switched off: its materials are registered all the same. */
                MeshReq *r = gen_mesh_req(list, mesh, norm, line, top);
                if (r) r->reg = r->reg_only = 1;
                continue;
            }
        }
        /* ShadowObject meshes, whatever their mode (True, Static, Dynamic), are the shadow's: kept as the shadow when
           those shadows are on, else not drawn (kept for collision with CollTarget).
           Visible= / Render= other than TRUE: not drawn (the port has no use for its collision either). The game keeps
           both in their instance, where the feeler generation of a race model sees them: read for that only. */
        if (strstr(line, "SHADOWOBJECT=") || render_off(line) || (depth > 0 && unrend[depth - 1])) {
            /* A model's shadow mesh is read when its shadow is made (spec_ombres 1.2; the showroom's scene has every
               shadow, 2.4): kept apart from the parts (shadow_mesh_add), never drawn. A mesh not drawn casts all the
               same (spec_ombres 1.1, read again on 27 November 2026): the reader makes the projector of a ShadowCaster
               or a ShadowObject without looking at the mesh's Render= / Visible= flag (0x1000000, sub_5DFD30), nor at
               its instance's (0x40000), and the map is drawn from the projector's mesh without testing them
               (sub_5D5400, sub_6021B0). 618 spinner GENs (RallyWorld's, the Touareg RAID's TOUAREG_SHADOW.gmt, the
               Mazda 2's; the NSC's) write their car's shadow as a Render=False ShadowCaster (one as a ShadowObject),
               640 race GENs (RallyWorld's, the rF3's) as a Render=False ShadowObject (620) or ShadowCaster (30): until
               27 November 2026 the port kept only a race model's ShadowObject (its feelers' path), the showroom and
               those 30 cars had no body shadow. */
            ShadowSpec sp;
            char blot[64];
            int made = top >= 0 &&
                       (gen_shadow(line, "SHADOWOBJECT=(", &sp, blot, sizeof(blot)) || gen_shadow(line, "SHADOWCASTER=(", &sp, blot, sizeof(blot))) &&
                       (g_variant != VARIANT_RACE || shadow_made(top));
            /* Kept by the game, so registered: a mesh not drawn (Render=, Visible=, its instance's Render=); a
               ShadowObject when its shadow is made or it is CollTarget (else thrown away, its materials with it:
               spec_modeles_voiture 3.4). */
            int keep = render_off(line) || (depth > 0 && unrend[depth - 1]) || made || strstr(line, "COLLTARGET=TRUE") != 0;
            if (made || (g_variant == VARIANT_RACE && top >= 0 && feel_role(top) >= 0)) {
                MeshReq *r = gen_mesh_req(list, mesh, norm, line, top);
                if (r) {
                    r->feel_only = 1;
                    r->reg = (unsigned char)keep;
                }
            } else if (keep) {
                MeshReq *r = gen_mesh_req(list, mesh, norm, line, top);
                if (r) r->reg = r->reg_only = 1;
            }
            continue;
        }
        {
            MeshReq *r = gen_mesh_req(list, mesh, norm, line, top);
            if (r) {
                /* Skip impossible LOD ranges (LODIn >= LODOut hides unused meshes in RFE mods) */
                if (r->lod_in > 0.0f && r->lod_out > 0.0f && r->lod_in >= r->lod_out) {
                    r->reg = r->reg_only = 1;
                }
                /* Hide commented-out debries*.gmt scraps (floating debris meshes) */
                {
                    const char *bn = r->file;
                    const char *sl = strrchr(bn, '/');
                    const char *bs = strrchr(bn, '\\');
                    if (sl) bn = sl + 1;
                    if (bs && bs > bn) bn = bs + 1;
                    if ((bn[0]=='d'||bn[0]=='D') && (bn[1]=='e'||bn[1]=='E') && (bn[2]=='b'||bn[2]=='B') &&
                        (bn[3]=='r'||bn[3]=='R') && (bn[4]=='i'||bn[4]=='I') && (bn[5]=='e'||bn[5]=='E') &&
                        (bn[6]=='s'||bn[6]=='S')) {
                        r->reg = r->reg_only = 1;
                    }
                }
            }
        }
    }
}

static int picked_level(const SpinUpgradePick *picks, int pick_count, const char *type) {
    int i;
    for (i = 0; i < pick_count; i++) {
        if (picks[i].type && strcasecmp(picks[i].type, type) == 0) {
            return picks[i].level;
        }
    }
    return 0;
}

/* Only the installed UpgradeLevel of each UpgradeType defines its tokens (level 0, the stock part, unless picked): the
   GEN= lines of that level as the game's reader keeps them (upfile_load, sub_586E20: no brace counted; the token between
   '<' and '>', its value up to a quote: GEN=<X>="//" is "//", GEN=<X>="" and GEN=<X>= are empty), the types in the
   file's order; a token no installed level defines stays undefined, as in the game. A token defined more than once
   takes every value, one after the other: sub_58C300 writes the value of each definition it meets, the types in their
   order, a level's lines in theirs (SSTR's BMW M1 Turbo defines <B_MED> twice in its Rim's level 0, "10.00" then
   "8.00": a LOD distance of 10.008 m; until 2 December 2026 the port kept the first). */
static void parse_upgrade_defs(const char *path, TokenDefs *list, const SpinUpgradePick *picks, int pick_count) {
    UpFile *u = calloc(1, sizeof(UpFile));
    int t;
    if (!u) return;
    upfile_load(u, path);
    for (t = 0; t < u->types; t++) {
        int level = picked_level(picks, pick_count, u->type[t]), lv;
        const char *p, *end;
        char token[64], value[64];
        if (level < 0 || level >= u->type_levels[t]) continue;
        lv = u->type_first[t] + level;
        p = u->gtext ? u->gtext + u->gn_off[lv] : 0;
        end = p ? p + u->gn_len[lv] : 0;
        while ((p = upfile_gen_next(p, end, token, sizeof(token), value, sizeof(value))) != 0) {
            int k;
            if (!token[0] || strlen(token) >= sizeof(list->v[0].name)) continue;
            if ((k = find_def(list->v, list->n, token)) >= 0) {
                size_t have = strlen(list->v[k].value);
                str_copy(list->v[k].value + have, sizeof(list->v[0].value) - have, value);
                continue;
            }
            if (!LIST_ROOM(list->v, list->cap, list->n + 1)) continue;
            str_copy(list->v[list->n].name, sizeof(list->v[0].name), token);
            str_copy(list->v[list->n].value, sizeof(list->v[0].value), value);
            list->n++;
        }
    }
    upfile_free(u);
    free(u);
}

static void defer_free(SpinModel *m);

static void susp_free(SpinModel *m) {
    int i, k;
    for (i = 0; i < m->susp_n; i++) {
        SuspPart *s = &m->susp[i];
        for (k = 0; k < s->ring; k++) {
            gfx_buf_free(&s->vbo[k]);
            if (s->blk[k]) gfx_block_free(s->blk[k]);
        }
        free(s->vbo);
        free(s->blk);
        free(s->frame);
        free(s->car);
        free(s->bytes);
        free(s->w);
        free(s->wheel);
    }
    free(m->susp);
    m->susp = 0;
    m->susp_n = 0;
    free(m->susp_car);
    m->susp_car = 0;
    m->susp_cars = 0;
}

static void dent_model_free(SpinModel *m, int lists);
static void clear_model(void) {
    int i;
    defer_free(g_m);
    susp_free(g_m);
    /* The cars' copies of the parts go with the parts; their lists stay (dent_reload). */
    dent_model_free(g_m, 0);
    free(g_m->anim);
    g_m->anim = 0;
    g_m->anim_slots = g_m->anim_parts = 0;
    free(g_m->lay);
    g_m->lay = 0;
    g_m->lay_n = g_m->lay_cap = 0;
    if (g_m->ck_set > 0) {
        cockpit_set_free(g_m->ck_set);
        g_m->ck_set = 0;
    }
    matreg_release(&g_m->matreg);
    for (i = 0; i < g_part_count; i++) {
        /* The arrays taken from the meshes may lie in the track's block for big files (gmt_set_allocator). */
        track_scratch_free(g_parts[i].verts);
        track_scratch_free(g_parts[i].indices);
        track_scratch_free(g_parts[i].uv4);
        track_scratch_free(g_parts[i].colors);
        track_scratch_free(g_parts[i].bump);
        free(g_parts[i].wt_tri);
        gfx_buf_free(&g_parts[i].vbo);
        gfx_buf_free(&g_parts[i].ibo);
    }
    if (g_m->rx_tex) {
        gfx_tex_free(g_m->rx_tex);
        g_m->rx_tex = 0;
    }
    if (g_m->rg) {
        rainfx_glass_free(g_m->rg);
        g_m->rg = 0;
    }
    rainfx_drips_model_free(g_m->rd);
    g_m->rd = 0;
    g_m->rg_own_done = g_m->rg_own_n = 0;
    for (i = 0; i < g_m->shobj_count; i++) {
        gfx_buf_free(&g_m->shobj[i].vbo);
        gfx_buf_free(&g_m->shobj[i].ibo);
    }
    free(g_m->shobj);
    g_m->shobj = 0;
    g_m->shobj_count = g_m->shobj_cap = 0;
    memset(&g_m->shadow, 0, sizeof(g_m->shadow));
    for (i = 0; i < g_texture_count; i++) {
        release_tex(g_textures[i]);
    }
    free(g_m->textures);
    free(g_m->tex_name);
    g_m->textures = 0;
    g_m->tex_name = 0;
    g_m->texture_cap = 0;
    g_m->occ_ok = 0;
    free(g_m->occ_store);
    g_m->occ_store = 0;
    g_m->occ_used = g_m->occ_cap = 0;
    free(g_m->parts);
    g_m->parts = 0;
    g_part_count = g_m->part_cap = 0;
    free(g_m->inst_sup);
    g_m->inst_sup = 0;
    g_m->sup_ok = 0;
    g_m->sup_said = 0;
    memset(g_m->sup, 0, sizeof(g_m->sup));
    free(g_m->frame_tex);
    g_m->frame_tex = 0;
    g_m->frame_used = g_m->frame_cap = 0;
    free(g_m->mats);
    g_m->mats = 0;
    g_mat_count = g_m->mat_cap = 0;
    g_car_count = 0;
    g_texture_count = 0;
    g_ghost_sig[0] = 0;
    forget_ghost_textures();
    memset(g_m->generic_use, 0, sizeof(g_m->generic_use));
    memset(g_m->generic_own, 0, sizeof(g_m->generic_own));
    memset(g_m->generic_own_frame, 0, sizeof(g_m->generic_own_frame));
    memset(g_wheel_found, 0, sizeof(g_wheel_found));
    g_m->kind = -1; /* ~Pit Crew Car Kind: measured by a race load only */
    memset(&g_m->feel, 0, sizeof(g_m->feel));
    free(g_m->hull_v);
    free(g_m->hull_i);
    free(g_m->hull_mend);
    g_m->hull_v = 0;
    g_m->hull_i = 0;
    g_m->hull_mend = 0;
    g_m->hull_vn = g_m->hull_vroom = g_m->hull_n = g_m->hull_room = g_m->hull_meshes = g_m->hull_mroom = 0;
    memset(g_m->tyre_ok, 0, sizeof(g_m->tyre_ok));
    free(g_m->bf_tex);
    g_m->bf_tex = 0;
    g_m->bf_used = g_m->bf_cap = 0;
    free(g_m->inst);
    g_m->inst = 0;
    g_inst_count = g_m->inst_cap = 0;
    memset(&g_proj, 0, sizeof(g_proj));
    deform_settings_free(&g_m->dset);
    g_deform_count = 0;
    for (i = 0; i < PHYS_GONE_N; i++) {
        free(g_m->piece[i].first);
        free(g_m->piece[i].hfirst[0]);
        free(g_m->piece[i].hfirst[1]);
        memset(&g_m->piece[i], 0, sizeof(g_m->piece[i]));
        g_m->piece[i].inst = -1;
    }
    g_steer_pivot_found = 0;
    g_activate[0] = g_deactivate[0] = 0;
    /* g7: display modes and wipers (spec_retros_cockpit 3, 5). */
    g_m->disp_roles_ok = 0;
    memset(g_m->susp_ins, 0, sizeof(g_m->susp_ins));
    memset(g_m->susp_conn, 0, sizeof(g_m->susp_conn));
    g_m->mesh_serial = 0;
    g_glow_n = 0;
    memset(g_m->wiper, 0, sizeof(g_m->wiper));
    memset(g_m->wiper_pivot_ok, 0, sizeof(g_m->wiper_pivot_ok));
    memset(g_m->wiper_axis, 0, sizeof(g_m->wiper_axis));
    memset(g_m->wiper_delay, 0, sizeof(g_m->wiper_delay));
    memset(g_m->wiper_wait, 0, sizeof(g_m->wiper_wait));
    memset(g_m->wiper_pm_on, 0, sizeof(g_m->wiper_pm_on));
    for (i = 0; i < WSLOTS; i++) g_m->wiper_axis[i][1] = 1.0f;
    free(g_m->wf);
    g_m->wf = 0;
    g_m->wf_on = g_m->wf_src = g_m->wf_own = 0;
}

/* ~Beam Colour From The Mod (beam_colour): the head lamps' glows of the model being loaded, each material the game
   switches with the headlights (its texture, the file of its image 1, the "on" one: entry 1 of its reading order,
   spec_phares 5.2) with its emissive colour; at most eight, the first ones. */
typedef struct LampGlow {
    char tex[64];
    int file;
    float emis[3];
} LampGlow;
static LampGlow g_glow[8];

static void lamp_glow_note(const GmtMaterial *m) {
    int i, f = m->seq_count > 1 ? m->seq[1] : 1;
    for (i = 0; i < g_glow_n; i++) {
        if (g_glow[i].file == f && strcasecmp(g_glow[i].tex, m->texture) == 0) return;
    }
    if (g_glow_n >= (int)(sizeof(g_glow) / sizeof(g_glow[0]))) return;
    str_copy(g_glow[g_glow_n].tex, sizeof(g_glow[0].tex), m->texture);
    g_glow[g_glow_n].file = f;
    for (i = 0; i < 3; i++) g_glow[g_glow_n].emis[i] = m->emissive[i];
    g_glow_n++;
}

static int disc_glow_material(const GmtMaterial *m) {
    return has_word(m->name, "discglow") || has_word(m->texture, "discglow");
}

/* How the texture of a material's base stage (level 0's first, the one drawn) is made. */
static TexUse material_use(const GmtMaterial *m) {
    TexUse use = k_use_plain;
    if (m->base >= 0 && m->base < m->stage_count) {
        const GmtStage *st = &m->stages[m->base];
        use.flags = st->flags;
        use.mip_levels = st->mip_levels;
        use.key = st->key;
        use.type = st->type;
    }
    return use;
}

/* A stage's cube map, kept under its registry key like the other maps. */
static void sv_flat(const char *name);
static void sv_flat_dds(const char *name);
static void sv_c2d(const char *name, int cube_on_2d);

/* ---- One registry of textures by name for every stage type (spec_materiaux_textures 2.1; sub_5D1B20, sub_5D8930) ----
   The game looks a stage's texture up by its base name (without the extension, in capitals, 00 added for an animated
   one) whatever the stage's type, and creates it only when no texture of that name exists: the first stage of the
   scene that names it (each GMT in the load's order, its primitives in turn, each one's material at its drawn level,
   sub_5DB570 -> sub_5D86F0, its stages in order) makes it a cube (stage type 11, CubeMap: flags 0x14) or a 2D texture
   (any other type), and every later stage of that name takes that texture as it is. A cube stage whose name a 2D stage
   created first (a material's stage 0 BLACK.BMP and stage 1 BLACK.BMP, 1.DDS twice: SSTR's Nissan Silvia S13 InitialD
   and Laurel C33) samples that 2D texture; a 2D stage whose name a cube stage created first, the cube. The port keeps
   the cube maps apart under their own key (#cube, its backends make them differently) and made such a stage the
   game's filled cube of a 2D file (glview_upload_cube_stage: magenta of alpha 0, the pink of those cars' trims) until
   28 November 2026. This list: the kind of each name this load creates first, in the game's order (tex_kind_mesh). */
typedef struct TexKind {
    char key[68];
    uint8_t cube;
} TexKind;
static TexKind *g_tk;
static int g_tk_n, g_tk_cap;

/* A stage the registry holds: not the engine's generated maps (SpecularPowerMap 9, CubeNormalizer 14, types 15 and
   99: sub_5D1B20's own branches) nor MATH. */
static int tex_kind_stage(const GmtStage *st) {
    return st->texture[0] && strcasecmp(st->texture, "MATH") != 0 && st->type != 9 && st->type != 14 && st->type != 15 &&
           st->type != 99;
}

static void tex_kind_key(const GmtStage *st, char *key, size_t cap) {
    char base[64];
    char *dot;
    str_copy(base, sizeof(base), st->texture);
    dot = strrchr(base, '.');
    if (dot) *dot = 0;
    snprintf(key, cap, "%s%s", base, st->frames > 1 ? "00" : "");
    str_tolower(key);
}

/* What the scene holds already under a name (an earlier load: the track or the showroom's scene, a model before this
   one): 1 a cube, 0 a 2D texture, -1 none. */
static int known_tex(const char *key);
static int tex_kind_scene(const char *key) {
    static const char *const k2d[3] = {"s", "-1", "0"};
    char k[96];
    int i;
    snprintf(k, sizeof(k), "m:%s#cube", key);
    if (known_tex(k) || track_tex_known(k + 2)) return 1;
    for (i = 0; i < 3; i++) {
        snprintf(k, sizeof(k), "m:%s#%s", key, k2d[i]);
        if (known_tex(k) || track_tex_known(k + 2)) return 0;
    }
    return -1;
}

/* The kind of the texture a stage gets: 1 a cube, 0 a 2D texture (this load's first creation, else the scene's, else
   the stage's own). */
static int tex_kind_of(const GmtStage *st) {
    char key[68];
    int i, k;
    tex_kind_key(st, key, sizeof(key));
    for (i = 0; i < g_tk_n; i++) {
        if (strcmp(g_tk[i].key, key) == 0) return g_tk[i].cube;
    }
    k = tex_kind_scene(key);
    return k >= 0 ? k : st->type == 11;
}

/* The stages of a material's drawn level, in order: each name this load meets first, with the kind its creation gives. */
static void tex_kind_material(const GmtMaterial *m, int level) {
    int first, count, s, i;
    if (level < 0 || level > 2) return;
    first = m->levels[level].first;
    count = m->levels[level].count;
    for (s = first; s >= 0 && s < first + count && s < m->stage_count; s++) {
        const GmtStage *st = &m->stages[s];
        char key[68];
        int known = 0;
        if (!tex_kind_stage(st)) continue;
        tex_kind_key(st, key, sizeof(key));
        for (i = 0; i < g_tk_n && !known; i++) known = strcmp(g_tk[i].key, key) == 0;
        if (known || tex_kind_scene(key) >= 0) continue;
        if (!LIST_ROOM(g_tk, g_tk_cap, g_tk_n + 1)) return;
        str_copy(g_tk[g_tk_n].key, sizeof(g_tk[0].key), key);
        g_tk[g_tk_n++].cube = st->type == 11;
    }
}

/* A loaded GMT's textures as the game creates them: its primitives in order, each material once, at its drawn level
   (shader_resolve's; a mesh the port does not draw: the level its names give). */
static void tex_kind_mesh(const GmtMesh *mesh, int drawn) {
    int p, q;
    for (p = 0; p < mesh->prim_count; p++) {
        int mt = mesh->prims[p].material, seen = 0;
        if (mt < 0 || mt >= mesh->material_count) continue;
        for (q = 0; q < p && !seen; q++) seen = mesh->prims[q].material == mt;
        if (seen) continue;
        if (drawn) {
            RMat r;
            shader_resolve(&mesh->materials[mt], &r);
            tex_kind_material(&mesh->materials[mt], r.level);
        } else {
            tex_kind_material(&mesh->materials[mt], mesh->materials[mt].level);
        }
    }
}

/* A cube stage that samples a 2D texture (tex_kind_of 0): Direct3D samples the texture bound with the coordinates the
   program gives (its texCUBE's direction, the reflection, a unit vector), a 2D texture at that direction's x and y, in
   the stage's addressing (Wrap for the game's own blocks, a block's SamplerState Clamp: spec_shaders 1.3, point 5). The
   port's programs read a cube: one is made whose texel at each direction d is the 2D picture at (d.x, d.y), the faces
   in Direct3D's order and orientation (as a DDS cube stores them), RGBA8 with its levels; a picture of one colour gives
   that colour everywhere (BLACK.DDS). The file is the name's (its .DDS first, as any texture). */
static void c2d_sample(const Image *im, float u, float v, int clamp, uint8_t out[4]) {
    float x, y, fx, fy;
    int x0, y0, x1, y1, c;
    if (clamp) {
        u = u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
        v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
    } else {
        u -= floorf(u);
        v -= floorf(v);
    }
    x = u * (float)im->width - 0.5f;
    y = v * (float)im->height - 0.5f;
    x0 = (int)floorf(x);
    y0 = (int)floorf(y);
    fx = x - (float)x0;
    fy = y - (float)y0;
    x1 = x0 + 1;
    y1 = y0 + 1;
    if (clamp) {
        x0 = x0 < 0 ? 0 : x0 >= im->width ? im->width - 1 : x0;
        x1 = x1 < 0 ? 0 : x1 >= im->width ? im->width - 1 : x1;
        y0 = y0 < 0 ? 0 : y0 >= im->height ? im->height - 1 : y0;
        y1 = y1 < 0 ? 0 : y1 >= im->height ? im->height - 1 : y1;
    } else {
        x0 = ((x0 % im->width) + im->width) % im->width;
        x1 = ((x1 % im->width) + im->width) % im->width;
        y0 = ((y0 % im->height) + im->height) % im->height;
        y1 = ((y1 % im->height) + im->height) % im->height;
    }
    for (c = 0; c < 4; c++) {
        const uint8_t *r0 = im->rgba + (size_t)y0 * (size_t)im->width * 4, *r1 = im->rgba + (size_t)y1 * (size_t)im->width * 4;
        float a = r0[x0 * 4 + c] * (1.0f - fx) + r0[x1 * 4 + c] * fx, b = r1[x0 * 4 + c] * (1.0f - fx) + r1[x1 * 4 + c] * fx;
        float t = a * (1.0f - fy) + b * fy;
        out[c] = (uint8_t)(t < 0.0f ? 0 : t > 255.0f ? 255 : (int)(t + 0.5f));
    }
}

static unsigned upload_cube_2d(const char *name, int clamp) {
    char key[80], base[64], files[2][224];
    char *dot;
    uint8_t *data = 0, *dds;
    size_t size = 0, bytes;
    Image im;
    unsigned tex = 0;
    int n, levels, f, l, i, j, same = 1, side;
    if (!name || !name[0] || strcasecmp(name, "MATH") == 0) return 0;
    str_copy(base, sizeof(base), name);
    dot = strrchr(base, '.');
    if (dot) *dot = 0;
    snprintf(key, sizeof(key), "m:%s#c2d%c", base, clamp ? 'c' : 'w');
    str_tolower(key);
    if ((tex = cached_tex(key)) != 0) return tex;
    n = texture_files(base, dot ? name + (dot - base) : "", files);
    if (!pull_named(files[0], &data, &size) && (n < 2 || !pull_named(files[1], &data, &size))) {
        tex_not_loaded(name, 0);
        return 0;
    }
    memset(&im, 0, sizeof(im));
    if (size >= 128 && memcmp(data, "DDS ", 4) == 0) {
        if (data[113] & 0x02) {
            /* A cube DDS that a 2D stage created: the game fills that 2D texture with its constant (sec. 9.2: 0x00FF00FF,
               transparent black in a DXT1, alpha 1 in a format without alpha), one colour. */
            unsigned pf = (unsigned)data[80] | (unsigned)data[81] << 8;
            int fourcc = (pf & 0x4u) != 0, dxt1 = fourcc && memcmp(data + 84, "DXT1", 4) == 0, alpha = fourcc || (pf & 0x1u);
            im.width = im.height = 1;
            im.rgba = malloc(4);
            if (im.rgba) {
                im.rgba[0] = im.rgba[2] = dxt1 ? 0 : 255;
                im.rgba[1] = 0;
                im.rgba[3] = alpha ? 0 : 255;
            }
        } else if (!image_dds_decode(data, size, 0, &im)) {
            im.rgba = 0;
        }
    } else if (image_decode_plain(name, data, size, &im)) {
        image_stage_keys(&im, glview_file_key(name, data, size, 0, 0, 0), image_file_alpha(name, data, size));
    }
    free(data);
    if (!im.rgba || im.width <= 0 || im.height <= 0) {
        image_free(&im);
        return 0;
    }
    for (i = 1; i < im.width * im.height && same; i++) same = memcmp(im.rgba, im.rgba + (size_t)i * 4, 4) == 0;
    side = im.width > im.height ? im.width : im.height;
    for (n = 1; n < side && n < 128; n *= 2) {
    }
    if (same) n = 1;
    for (levels = 1; (n >> (levels - 1)) > 1; levels++) {
    }
    for (bytes = 0, l = 0; l < levels; l++) bytes += (size_t)(n >> l) * (size_t)(n >> l) * 4;
    dds = calloc(1, 128 + 6 * bytes);
    if (dds) {
        uint8_t *px = dds + 128;
        memcpy(dds, "DDS ", 4);
        dds[4] = 124;
        dds[8] = 0x07, dds[9] = 0x10, dds[10] = 0x02; /* caps, height, width, pixel format, level count */
        dds[12] = (uint8_t)n, dds[13] = (uint8_t)(n >> 8);
        dds[16] = (uint8_t)n, dds[17] = (uint8_t)(n >> 8);
        dds[28] = (uint8_t)levels;
        dds[76] = 32;
        dds[80] = 0x41;
        dds[88] = 32;
        dds[92 + 2] = 0xFF;
        dds[96 + 1] = 0xFF;
        dds[100] = 0xFF;
        dds[104 + 3] = 0xFF;
        dds[108] = 0x08, dds[109] = 0x10, dds[110] = 0x40; /* complex, texture, mipmap */
        dds[113] = 0xFE;                                   /* a cube with its six faces */
        for (f = 0; f < 6; f++) {
            uint8_t *face = px;
            for (j = 0; j < n; j++) {
                for (i = 0; i < n; i++) {
                    float sc = ((float)i + 0.5f) / (float)n * 2.0f - 1.0f, tc = ((float)j + 0.5f) / (float)n * 2.0f - 1.0f;
                    float d[3], len;
                    uint8_t c[4], *o = face + ((size_t)j * (size_t)n + (size_t)i) * 4;
                    /* Direct3D's faces: +x, -x, +y, -y, +z, -z; s across, t down */
                    switch (f) {
                    case 0: d[0] = 1.0f, d[1] = -tc, d[2] = -sc; break;
                    case 1: d[0] = -1.0f, d[1] = -tc, d[2] = sc; break;
                    case 2: d[0] = sc, d[1] = 1.0f, d[2] = tc; break;
                    case 3: d[0] = sc, d[1] = -1.0f, d[2] = -tc; break;
                    case 4: d[0] = sc, d[1] = -tc, d[2] = 1.0f; break;
                    default: d[0] = -sc, d[1] = -tc, d[2] = -1.0f; break;
                    }
                    len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    c2d_sample(&im, d[0] / len, d[1] / len, clamp, c);
                    o[0] = c[2], o[1] = c[1], o[2] = c[0], o[3] = c[3]; /* b g r a */
                }
            }
            /* its levels: a 2 x 2 box of the level above */
            for (l = 1; l < levels; l++) {
                int pn = n >> (l - 1), ln = n >> l, k;
                uint8_t *src = face, *dst;
                for (k = 1; k < l; k++) src += (size_t)(n >> (k - 1)) * (size_t)(n >> (k - 1)) * 4;
                dst = src + (size_t)pn * (size_t)pn * 4;
                for (j = 0; j < ln; j++) {
                    for (i = 0; i < ln; i++) {
                        for (k = 0; k < 4; k++) {
                            unsigned sum = src[((size_t)(2 * j) * pn + 2 * i) * 4 + k] + src[((size_t)(2 * j) * pn + 2 * i + 1) * 4 + k] +
                                           src[((size_t)(2 * j + 1) * pn + 2 * i) * 4 + k] + src[((size_t)(2 * j + 1) * pn + 2 * i + 1) * 4 + k];
                            dst[((size_t)j * ln + i) * 4 + k] = (uint8_t)((sum + 2) / 4);
                        }
                    }
                }
            }
            px += bytes;
        }
        tex = gfx_tex_cube(dds, 128 + 6 * bytes);
        free(dds);
    }
    image_free(&im);
    sv_c2d(name, 1);
    return keep_tex_sized(key, tex, tex ? (unsigned)(6 * bytes) : 0u);
}


static unsigned upload_cube(const char *name) {
    char key[72], base[64], files[2][224];
    char *dot;
    uint8_t *data = 0;
    size_t size = 0;
    unsigned tex;
    int n;
    if (!name || !name[0] || strcasecmp(name, "MATH") == 0) return 0;
    str_copy(base, sizeof(base), name);
    dot = strrchr(base, '.');
    if (dot) *dot = 0;
    snprintf(key, sizeof(key), "m:%s#cube", base);
    str_tolower(key);
    if ((tex = cached_tex(key)) != 0) return tex;
    g_tex_cube = 1;
    n = texture_files(base, dot ? name + (dot - base) : "", files);
    g_tex_cube = 0;
    if (!pull_named(files[0], &data, &size) && (n < 2 || !pull_named(files[1], &data, &size))) {
        tex_not_loaded(name, 0);
        return 0;
    }
    {
        /* A DDS that is not a cube map: the game's cube filled with its constant (glview_upload_cube_stage); a picture: none. */
        int flat = 0;
        tex = glview_upload_cube_stage(data, size, &flat);
        if (flat) sv_flat_dds(name);
    }
    free(data);
    if (!tex) sv_flat(name);
    return keep_tex_sized(key, tex, tex ? 131072u : 0u);
}

/* A map of another stage (specular, bump, detail): compressed, as the game keeps them (glview_upload_stage), with the
   detail skip unless the stage is flagged 0x1. Shared by name like the other material maps. A picture takes the game's
   colour keys of its stage (spec_materiaux_textures 9). */
static unsigned upload_stage(const GmtStage *st, int file) {
    char key[72], base[64], ext[16] = "", files[2][224], found[224] = "";
    char *dot;
    unsigned tex;
    int n, t;
    if (!st->texture[0] || strcasecmp(st->texture, "MATH") == 0) return 0;
    str_copy(base, sizeof(base), st->texture);
    dot = strrchr(base, '.');
    if (dot) {
        str_copy(ext, sizeof(ext), dot);
        *dot = 0;
    }
    if (file >= 0 && file < 100) {
        /* a stage with several images: its files <name>NN (sub_5D1B20, spec_objets_etat 3.1) */
        char stem[80];
        snprintf(stem, sizeof(stem), "%s%02d", base, file);
        str_copy(base, sizeof(base), stem);
    }
    snprintf(key, sizeof(key), "m:%s#s", base);
    str_tolower(key);
    if ((tex = cached_tex(key)) != 0) return tex;
    n = texture_files(base, ext, files);
    for (t = 0; t < n; t++) {
        TexSrc src;
        uint32_t ckey = image_stage_key(st->flags, st->type, st->key);
        if (pull_tex(files[t], st->flags, ckey, &src)) {
            str_copy(found, sizeof(found), files[t]);
            int mips = settings_value("MIP Mapping", 1.0f) > 0.0f && (st->flags & GMT_STAGE_MIPS) && st->mip_levels != 1;
            int skip = (st->flags & GMT_STAGE_NO_REDUCE) ? 0 : g_tex_skip;
            size_t size = src.size;
            GlTex g;
            if (src.w > 0) {
                /* A picture's texels at the port's cap, from the cache: halved on by the detail skip. With Compressed
                   Textures, the DXT the game makes of them (spec_materiaux_textures 6). */
                Image img;
                size_t n = 0;
                uint8_t *dds = 0;
                img.width = src.w;
                img.height = src.h;
                img.rgba = src.data;
                if (src.dxt != DDS_NONE && image_reduce(&img, skip, 0)) {
                    src.data = img.rgba;
                    src.w = img.width;
                    src.h = img.height;
                    skip = 0;
                    dds = glview_auto_dxt_rgba(files[t], src.data, src.w, src.h, src.dxt, st->flags, mips, &n);
                } else if (src.dxt != DDS_NONE) {
                    src.data = 0; /* freed by image_reduce */
                }
                if (dds) {
                    g = glview_upload_stage(files[t], dds, n, 0, mips ? mip_mode() : 0, 0);
                    free(dds);
                } else if (src.data) {
                    if (!glview_stage_keeps_alpha(src.talpha, src.dxt, st->flags, src.w, src.h)) {
                        img.width = src.w;
                        img.height = src.h;
                        img.rgba = src.data;
                        image_opaque(&img);
                    }
                    g = glview_upload_stage_rgba(files[t], &src.data, src.w, src.h, skip);
                } else {
                    g.tex = 0;
                }
            } else {
                if (image_dds_format(src.data, src.size) != DDS_NONE) {
                    /* A DDS's skipped levels are cut in its own buffer (the same DDS glview_upload_stage would copy
                       out); the port's cap was cut before them (pull_tex). */
                    if (skip > 0 && image_dds_cut(&src.data, &src.size, skip, 0)) skip = 0;
                } else if (src.cap > 0) {
                    /* A picture: the cap's halvings, then the skip's. */
                    skip += image_cap_levels(files[t], src.data, src.size, src.cap, 0, 0);
                }
                {
                    /* Compressed Textures (spec_materiaux_textures 6), with the stage's colour keys. */
                    size_t n = 0;
                    uint8_t *dds = glview_auto_dxt(files[t], src.data, src.size, st->flags, 1, ckey, 0, skip, 0, mips, &n);
                    if (dds) {
                        free(src.data);
                        src.data = dds;
                        src.size = n;
                        skip = 0;
                    } else {
                        ckey = glview_file_key(files[t], src.data, src.size, st->flags, ckey, skip);
                    }
                }
                g = glview_upload_stage(files[t], src.data, src.size, skip, mips ? mip_mode() : 0, ckey);
            }
            free(src.data);
            peak_watch(files[t], size);
            if (g.tex) return keep_tex_sized(key, g.tex, (unsigned)g.w * (unsigned)g.h);
        }
    }
    tex_not_loaded(st->texture, found[0] ? found : 0);
    return 0;
}

/* The maps of the other stages are only listed while the meshes are read (port, GPU memory budget): the model's
   geometry goes to the GPU first, then every texture of the model is loaded at the level the budget gives for the
   whole model (plan_textures). A listed map stands in the materials as SPIN_HOLD + its index until then. */
#define SPIN_HOLD 0x7F000000u
typedef struct StageWant {
    char key[72];
    GmtStage st;
    int cube;
    int file; /* the file of a stage with several images, -1 */
} StageWant;
static StageWant *g_want; /* as many as the model's stages name (grown; the game has no such list) */
static int g_want_n, g_want_cap;
static unsigned *g_want_got;
static int g_want_got_cap;

static void stage_key(const char *texture, int cube, char *key, size_t cap, char *base, size_t bcap, char *ext, size_t ecap) {
    char *dot;
    str_copy(base, bcap, texture);
    dot = strrchr(base, '.');
    if (ext) ext[0] = 0;
    if (dot) {
        if (ext) str_copy(ext, ecap, dot);
        *dot = 0;
    }
    if (cube >= 2) snprintf(key, cap, "m:%s#c2d%c", base, cube == 3 ? 'c' : 'w');
    else snprintf(key, cap, cube ? "m:%s#cube" : "m:%s#s", base);
    str_tolower(key);
}

static unsigned want_stage(const GmtStage *st, int cube, int file) {
    char key[72], base[64];
    unsigned tex;
    int i;
    if (!st->texture[0] || strcasecmp(st->texture, "MATH") == 0) return 0;
    stage_key(st->texture, cube, key, sizeof(key), base, sizeof(base), 0, 0);
    if (!cube && file >= 0 && file < 100) {
        snprintf(key, sizeof(key), "m:%s%02d#s", base, file);
        str_tolower(key);
    }
    if ((tex = cached_tex(key)) != 0) return tex;
    for (i = 0; i < g_want_n; i++) {
        if (str_eq(g_want[i].key, key)) return SPIN_HOLD + (unsigned)i;
    }
    if (g_want_n >= g_want_cap) {
        int cap = g_want_cap ? g_want_cap * 2 : 256;
        StageWant *n = realloc(g_want, (size_t)cap * sizeof(StageWant));
        /* without memory for the list: loaded now, as before the plan */
        if (!n) return cube >= 2 ? upload_cube_2d(st->texture, cube == 3) : cube ? upload_cube(st->texture) : upload_stage(st, file);
        g_want = n;
        g_want_cap = cap;
    }
    str_copy(g_want[g_want_n].key, sizeof(g_want[0].key), key);
    g_want[g_want_n].st = *st;
    g_want[g_want_n].cube = cube;
    g_want[g_want_n].file = cube ? -1 : file;
    return SPIN_HOLD + (unsigned)g_want_n++;
}

/* The listed maps loaded and put in the model's materials. */
static void bind_wants(void) {
    unsigned *got;
    int i, s;
    if (g_want_n > g_want_got_cap) {
        unsigned *n = realloc(g_want_got, (size_t)g_want_n * sizeof(unsigned));
        if (n) {
            g_want_got = n;
            g_want_got_cap = g_want_n;
        }
    }
    got = g_want_got;
    if (g_want_n > g_want_got_cap) {
        /* without memory for the answers: the maps are not bound (their materials draw without them) */
        for (i = 0; i < g_mat_count; i++) {
            for (s = 0; s < RS_COUNT; s++) {
                int k;
                if ((g_mats[i].tex[s] & 0xFF000000u) == SPIN_HOLD) g_mats[i].tex[s] = 0;
                for (k = 0; k < STAGE_IMAGES; k++)
                    if ((g_mats[i].img[s][k] & 0xFF000000u) == SPIN_HOLD) g_mats[i].img[s][k] = 0;
            }
        }
        g_want_n = 0;
        return;
    }
    for (i = 0; i < g_want_n; i++) {
        got[i] = g_want[i].cube >= 2   ? upload_cube_2d(g_want[i].st.texture, g_want[i].cube == 3)
                 : g_want[i].cube ? upload_cube(g_want[i].st.texture)
                                  : upload_stage(&g_want[i].st, g_want[i].file);
    }
    for (i = 0; i < g_mat_count; i++) {
        for (s = 0; s < RS_COUNT; s++) {
            unsigned t = g_mats[i].tex[s];
            int k;
            if ((t & 0xFF000000u) == SPIN_HOLD) g_mats[i].tex[s] = t - SPIN_HOLD < (unsigned)g_want_n ? got[t - SPIN_HOLD] : 0;
            for (k = 0; k < STAGE_IMAGES; k++) {
                t = g_mats[i].img[s][k];
                if ((t & 0xFF000000u) == SPIN_HOLD) g_mats[i].img[s][k] = t - SPIN_HOLD < (unsigned)g_want_n ? got[t - SPIN_HOLD] : 0;
            }
        }
    }
    g_want_n = 0;
}

/* 1 when the model or the registry already holds the texture of that key (no reference taken). */
static int known_tex(const char *key) {
    int t;
    for (t = 0; t < g_texture_count; t++) {
        if (str_eq(g_tex_name[t], key)) return 1;
    }
    if (!shared_key(key)) return 0;
    for (t = 0; t < g_reg_count; t++) {
        if (str_eq(g_reg[t].key, key)) return 1;
    }
    return 0;
}

/* What a texture file of the GEN's window will take at 0..3 levels more than the load's skip, added to kib (bytes
   here); 0 when the window has no such file. */
static int add_estimate(const char *file, int stage, int mips, int keep, uint64_t sum[4]) {
    uint8_t head[128];
    size_t got = 0, full = 0;
    int k;
    if (!mas_search_peek(&g_search, file, head, sizeof(head), &got, &full)) return 0;
    for (k = 0; k < 4; k++)
        sum[k] += glview_tex_estimate(file, head, got, full, stage, mips, keep ? 0 : g_tex_skip + k, keep ? 0 : texcache_cap());
    return 1;
}

/* The same for a loose file (a livery in the car's folder). */
static int add_estimate_path(const char *path, const char *name, int mips, int keep, uint64_t sum[4]) {
    uint8_t head[128];
    PlatStat st;
    int fd = plat_open(path, PLAT_O_READ);
    int n, k;
    if (fd < 0) return 0;
    n = plat_read(fd, head, sizeof(head));
    plat_close(fd);
    if (n < 0 || plat_stat(path, &st) < 0) return 0;
    for (k = 0; k < 4; k++)
        sum[k] += glview_tex_estimate(name, head, (size_t)n, (size_t)st.size, 0, mips, keep ? 0 : g_tex_skip + k, keep ? 0 : texcache_cap());
    return 1;
}

/* GPU memory budget (port): every texture the model still has to load (the listed stage maps, the player's livery
   maps, the base maps of its parts), sized from the first bytes of its file at the load's own detail skip and at one,
   two and three levels more; glview_budget_level then gives the levels to add for the whole model (0 with room). The
   textures other loaded models already hold are not counted: they are shared (spec_shared 3). */
/* Keys already counted by an estimate over several models (two models of a field that share a map count it once). */
static unsigned g_est_seen[2048];
static int g_est_seen_n, g_est_seen_on;

static int est_seen(const char *key) {
    unsigned h = 2166136261u;
    int i;
    if (!g_est_seen_on) return 0;
    for (; *key; key++) {
        h ^= (unsigned char)*key;
        h *= 16777619u;
    }
    for (i = 0; i < g_est_seen_n; i++) {
        if (g_est_seen[i] == h) return 1;
    }
    if (g_est_seen_n < (int)(sizeof(g_est_seen) / sizeof(g_est_seen[0]))) g_est_seen[g_est_seen_n++] = h;
    return 0;
}

static int estimate_textures(int first, uint64_t sum[4]) {
    unsigned char slot_seen[GENERIC_SLOTS];
    int i, p, q, k, n = 0;
    memset(slot_seen, 0, sizeof(slot_seen));
    for (i = 0; i < g_want_n; i++) {
        const GmtStage *st = &g_want[i].st;
        char key[72], base[64], ext[16], files[2][224];
        int t, m;
        if (est_seen(g_want[i].key)) continue;
        if (g_want[i].cube) {
            for (k = 0; k < 4; k++) sum[k] += 128u * 1024u;
            n++;
            continue;
        }
        stage_key(st->texture, 0, key, sizeof(key), base, sizeof(base), ext, sizeof(ext));
        m = texture_files(base, ext, files);
        for (t = 0; t < m; t++) {
            int mips = settings_value("MIP Mapping", 1.0f) > 0.0f && (st->flags & GMT_STAGE_MIPS) && st->mip_levels != 1;
            if (add_estimate(files[t], 1, mips ? 1 : 0, (st->flags & GMT_STAGE_NO_REDUCE) != 0, sum)) {
                n++;
                break;
            }
        }
    }
    for (p = first; p < g_part_count; p++) {
        int s = g_pend_slot[p] - 1;
        LiveryFile lf[3];
        int c, found = 0;
        if (s < 0 || s >= GENERIC_SLOTS || slot_seen[s]) continue;
        slot_seen[s] = 1;
        c = livery_files(&g_player_set, s, lf);
        for (i = 0; i < c && !found; i++) {
            char key[72], files[3][224];
            int t, m;
            livery_key(&lf[i], key, sizeof(key));
            if (known_tex(key)) break;
            if (!lf[i].stem[0] || !lf[i].dir || !lf[i].dir[0]) continue;
            if (lf[i].ext[0] == 0) {
                m = 0;
                snprintf(files[m++], sizeof(files[0]), "%s.DDS", lf[i].stem);
                snprintf(files[m++], sizeof(files[0]), "%s.tga", lf[i].stem);
                snprintf(files[m++], sizeof(files[0]), "%s.bmp", lf[i].stem);
            } else {
                m = texture_files(lf[i].stem, lf[i].ext, files);
            }
            for (t = 0; t < m && !found; t++) {
                char path[PATH_CAP];
                const TexUse *use = &g_m->generic_use[s];
                if (resolve_from(lf[i].dir, files[t], path, sizeof(path)) &&
                    add_estimate_path(path, files[t], stage_mips(use) ? 3 : 0, (use->flags & GMT_STAGE_NO_REDUCE) != 0, sum)) {
                    found = 1;
                    n++;
                }
            }
        }
    }
    for (p = first; p < g_part_count; p++) {
        char key[72], base[64], ext[16] = "";
        char *dot;
        int pass, found = 0, dup = 0;
        if (!g_pend[p].name[0]) continue;
        for (q = first; q < p && !dup; q++) dup = g_pend[q].frame == g_pend[p].frame && strcasecmp(g_pend[q].name, g_pend[p].name) == 0;
        if (dup) continue;
        str_copy(base, sizeof(base), g_pend[p].name);
        dot = strrchr(base, '.');
        if (dot) {
            str_copy(ext, sizeof(ext), dot);
            *dot = 0;
        }
        snprintf(key, sizeof(key), "m:%s#%d", base, g_pend[p].frame);
        str_tolower(key);
        if (known_tex(key) || est_seen(key)) continue;
        for (pass = (g_pend[p].frame >= 0 && g_pend[p].frame < 100) ? 0 : 1; pass < 2 && !found; pass++) {
            char stem[80], files[2][224];
            int t, m;
            if (pass == 0) snprintf(stem, sizeof(stem), "%s%02d", base, g_pend[p].frame);
            else str_copy(stem, sizeof(stem), base);
            m = texture_files(stem, ext, files);
            for (t = 0; t < m && !found; t++) {
                const TexUse *use = &g_pend[p].use;
                if (add_estimate(files[t], 0, stage_mips(use) ? 3 : 0, (use->flags & GMT_STAGE_NO_REDUCE) != 0, sum)) {
                    found = 1;
                    n++;
                }
            }
        }
    }
    return n;
}

static int plan_textures(int first, const char *what) {
    uint64_t sum[4] = {0, 0, 0, 0};
    unsigned kib[4];
    char label[96];
    int k, n = estimate_textures(first, sum);
    for (k = 0; k < 4; k++) kib[k] = (unsigned)((sum[k] + 1023u) / 1024u);
    if (!n) return 0;
    snprintf(label, sizeof(label), "%.40s, %d maps, the game skips %d", what ? what : "", n, g_tex_skip);
    return glview_budget_level(g_cat_tex, label, kib, 1);
}

/* ---- the opponent models of a field: geometry first, then one plan for all their textures (port) ----
   A field is planted one model after the other (ai_start). Planned one at a time, the first models took the room and
   the last one found none: its geometry was heavier than what was held for it (2.0 to 7.4 MiB a model with
   RallyWorld). Between spin_bodies_begin and spin_bodies_end a model's load therefore stops once its geometry is in
   the GPU heaps: what its textures need to be loaded later is put aside (the GEN's window with its archives open, the
   listed stage maps, the base maps its parts wait for). spin_bodies_end then sizes the textures of all the new models
   together and loads them at one level. The same files, read later. */
static void bind_pending(int first);

typedef struct BodyDefer {
    MasSearch search;
    StageWant *want;
    int want_n;
    PendTex *pend;
    float *span;
    signed char *slot;
    int parts;
    int tex_skip;
    char name[48];
} BodyDefer;
static int g_defer_on;

static void defer_free(SpinModel *m) {
    BodyDefer *d = m ? m->defer : 0;
    if (!d) return;
    mas_search_free(&d->search);
    free(d->want);
    free(d->pend);
    free(d->span);
    free(d->slot);
    free(d);
    m->defer = 0;
}

static void defer_save(const char *name) {
    BodyDefer *d = calloc(1, sizeof(*d));
    size_t n = (size_t)(g_part_count > 0 ? g_part_count : 1), w = (size_t)(g_want_n > 0 ? g_want_n : 1);
    if (d) {
        d->want = malloc(w * sizeof(StageWant));
        d->pend = malloc(n * sizeof(PendTex));
        d->span = malloc(n * sizeof(float));
        d->slot = malloc(n);
    }
    if (!d || !d->want || !d->pend || !d->span || !d->slot) {
        /* No memory to put them aside: bound now, as a model loaded alone. */
        if (d) {
            free(d->want);
            free(d->pend);
            free(d->span);
            free(d->slot);
            free(d);
        }
        g_tex_skip += plan_textures(0, name);
        bind_wants();
        bind_pending(0);
        mas_search_free(&g_search);
        return;
    }
    d->search = g_search;
    memset(&g_search, 0, sizeof(g_search));
    d->want_n = g_want_n;
    memcpy(d->want, g_want, (size_t)g_want_n * sizeof(StageWant));
    d->parts = g_part_count;
    if (g_part_count > 0) {
        memcpy(d->pend, g_pend, (size_t)g_part_count * sizeof(PendTex));
        memcpy(d->span, g_pend_span, (size_t)g_part_count * sizeof(float));
        memcpy(d->slot, g_pend_slot, (size_t)g_part_count);
    }
    d->tex_skip = g_tex_skip;
    str_copy(d->name, sizeof(d->name), name ? name : "");
    g_want_n = 0;
    g_m->defer = d;
}

/* The model's waiting textures back in the loader's own tables; the window goes back with defer_park. */
static BodyDefer *defer_load(SpinModel *m) {
    BodyDefer *d = m->defer;
    g_m = m;
    mas_search_free(&g_search);
    g_search = d->search;
    memset(&d->search, 0, sizeof(d->search));
    g_want_n = d->want_n;
    memcpy(g_want, d->want, (size_t)d->want_n * sizeof(StageWant));
    if (d->parts > 0) {
        memcpy(g_pend, d->pend, (size_t)d->parts * sizeof(PendTex));
        memcpy(g_pend_span, d->span, (size_t)d->parts * sizeof(float));
        memcpy(g_pend_slot, d->slot, (size_t)d->parts);
    }
    g_tex_skip = d->tex_skip;
    return d;
}

static void defer_park(BodyDefer *d) {
    d->search = g_search;
    memset(&g_search, 0, sizeof(g_search));
    g_want_n = 0;
}

static unsigned model_tex_bytes(void);

static void bodies_finish(void) {
    uint64_t sum[4] = {0, 0, 0, 0};
    unsigned kib[4];
    char label[96];
    int i, k, maps = 0, models = 0, level = 0, was, skip = 0;
    for (i = 1; i <= BODY_MODELS; i++) models += g_models[i] && g_models[i]->defer;
    if (!models) return;
    was = glview_mem_category(GLM_OPP_TEX);
    glview_budget_done(GLM_OPP_GEO);
    g_est_seen_n = 0;
    g_est_seen_on = 1;
    for (i = 1; i <= BODY_MODELS; i++) {
        BodyDefer *d;
        if (!g_models[i] || !g_models[i]->defer) continue;
        d = defer_load(g_models[i]);
        maps += estimate_textures(0, sum);
        skip = d->tex_skip;
        defer_park(d);
    }
    g_est_seen_on = 0;
    for (k = 0; k < 4; k++) kib[k] = (unsigned)((sum[k] + 1023u) / 1024u);
    snprintf(label, sizeof(label), "%d models, %d maps, the game skips %d", models, maps, skip);
    if (maps) level = glview_budget_level(GLM_OPP_TEX, label, kib, 1);
    if (level > g_auto_opp) g_auto_opp = level;
    g_body_load = 1;
    for (i = 1; i <= BODY_MODELS; i++) {
        BodyDefer *d;
        char line[200];
        if (!g_models[i] || !g_models[i]->defer) continue;
        d = defer_load(g_models[i]);
        g_tex_skip = d->tex_skip + level;
        bind_wants();
        bind_pending(0);
        mas_search_free(&g_search);
        snprintf(line, sizeof(line), "body %d (%s): %d textures, %u KiB (%u KiB in the registry)", i, d->name, g_texture_count,
                 model_tex_bytes() / 1024u, g_tex_total / 1024u);
        glview_log(line);
        defer_free(g_models[i]);
    }
    g_body_load = 0;
    g_tex_skip = 0;
    glview_budget_done(GLM_OPP_TEX);
    glview_mem_category(was);
    use_player();
}



/* ---- test word "matsurvey" (port tool, apps_material_survey) ----
   While a car loads: each material once (by name) with how its shader came to its program and its drawn level's stages,
   the texture files not found, the materials that took an earlier GMT's definition. */
typedef struct SvMat {
    char name[64];
    char line[480];
    int mask, mod, count;
    char tex[8][64];
    int8_t bound[8];
    int8_t cube[8];  /* the stage the program reads as its cube map */
    int8_t index[8]; /* each stage's own number in the file (spec_shaders_restes 3, point 4: its rank is the uv pair read) */
    int8_t kind[8];  /* 1: the cube stage takes its name's 2D texture; 2: a 2D stage takes its name's cube (tex_kind_of) */
} SvMat;
static int g_sv_on;
static SvMat *g_sv;
static int g_sv_n, g_sv_cap;
static char (*g_sv_miss)[64];
static int g_sv_miss_n, g_sv_miss_cap;
/* The maps found and not read: the name asked, the file found and its kind (image_describe). */
typedef struct SvUnread {
    char name[64], file[64], kind[160];
} SvUnread;
static SvUnread *g_sv_unr;
static int g_sv_unr_n, g_sv_unr_cap;
static char (*g_sv_reg)[64];
static int g_sv_reg_n, g_sv_reg_cap;
/* A cube stage's file found but not a cube map: a picture (the port draws the stage without it); a DDS (the game's
   filled cube). Both lists are the current car's (its maps are loaded again for it: the previous car's are given back). */
static char (*g_sv_flat)[64];
static int g_sv_flat_n, g_sv_flat_cap;
static char (*g_sv_dds)[64];
static int g_sv_dds_n, g_sv_dds_cap;

/* "NAME.EXT" and "name" alike: the base name without its extension, without case. */
static int sv_same(const char *a, const char *b) {
    size_t la = strcspn(a, "."), lb = strcspn(b, ".");
    return la == lb && strncasecmp(a, b, la) == 0;
}

static void sv_name_add(char (**list)[64], int *n, int *cap, const char *name) {
    int i;
    if (!name || !name[0]) return;
    for (i = 0; i < *n; i++) {
        if (sv_same((*list)[i], name)) return;
    }
    if (*n >= *cap) {
        int c = *cap ? *cap * 2 : 64;
        char(*grown)[64] = realloc(*list, (size_t)c * 64);
        if (!grown) return;
        *list = grown;
        *cap = c;
    }
    str_copy((*list)[(*n)++], 64, name);
}

static void sv_missing(const char *name) {
    if (g_sv_on) sv_name_add(&g_sv_miss, &g_sv_miss_n, &g_sv_miss_cap, name);
}

static void sv_unread(const char *name, const char *file, const char *kind) {
    int i;
    if (!g_sv_on || !name || !name[0]) return;
    for (i = 0; i < g_sv_unr_n; i++) {
        if (sv_same(g_sv_unr[i].name, name)) return;
    }
    if (g_sv_unr_n == g_sv_unr_cap) {
        int c = g_sv_unr_cap ? g_sv_unr_cap * 2 : 16;
        SvUnread *grown = realloc(g_sv_unr, (size_t)c * sizeof(*grown));
        if (!grown) return;
        g_sv_unr = grown;
        g_sv_unr_cap = c;
    }
    str_copy(g_sv_unr[g_sv_unr_n].name, sizeof(g_sv_unr[0].name), name);
    str_copy(g_sv_unr[g_sv_unr_n].file, sizeof(g_sv_unr[0].file), file);
    str_copy(g_sv_unr[g_sv_unr_n].kind, sizeof(g_sv_unr[0].kind), kind);
    g_sv_unr_n++;
}

static void sv_flat(const char *name) {
    if (g_sv_on) sv_name_add(&g_sv_flat, &g_sv_flat_n, &g_sv_flat_cap, name);
}

static void sv_flat_dds(const char *name) {
    if (g_sv_on) sv_name_add(&g_sv_dds, &g_sv_dds_n, &g_sv_dds_cap, name);
}

/* (sv_material reads the kinds itself: tex_kind_of) */
static void sv_c2d(const char *name, int cube_on_2d) {
    (void)name;
    (void)cube_on_2d;
}

/* The base maps of a material that took an earlier definition: its own and the one drawn, by its rank in g_sv_reg. */
static char (*g_sv_regd)[136];
static int g_sv_regd_cap;

static void sv_registry(const char *name, const char *own, const char *drawn) {
    int was = g_sv_reg_n;
    if (!g_sv_on) return;
    sv_name_add(&g_sv_reg, &g_sv_reg_n, &g_sv_reg_cap, name);
    if (g_sv_reg_n == was) return;
    if (g_sv_reg_n > g_sv_regd_cap) {
        int c = g_sv_reg_cap;
        char(*grown)[136] = realloc(g_sv_regd, (size_t)c * 136);
        if (!grown) return;
        g_sv_regd = grown;
        g_sv_regd_cap = c;
    }
    if (sv_same(own, drawn)) snprintf(g_sv_regd[was], 136, "the same base map %s", drawn);
    else snprintf(g_sv_regd[was], 136, "its own base map %s, drawn with %s", own[0] ? own : "-", drawn[0] ? drawn : "-");
}

static void sv_material(const GmtMaterial *m, const RMat *r) {
    SvMat *e;
    int i, first, k, t;
    if (!g_sv_on) return;
    for (i = 0; i < g_sv_n; i++) {
        if (strcmp(g_sv[i].name, m->name) == 0) return;
    }
    if (g_sv_n >= g_sv_cap) {
        int c = g_sv_cap ? g_sv_cap * 2 : 64;
        SvMat *grown = realloc(g_sv, (size_t)c * sizeof(SvMat));
        if (!grown) return;
        g_sv = grown;
        g_sv_cap = c;
    }
    e = &g_sv[g_sv_n++];
    memset(e, 0, sizeof(*e));
    str_copy(e->name, sizeof(e->name), m->name);
    e->mask = shader_survey(m, r, e->line, sizeof(e->line));
    e->mod = shader_survey_mod(r);
    first = m->levels[r->level].first;
    e->count = m->levels[r->level].count;
    if (first < 0 || first >= m->stage_count) e->count = 0;
    else if (first + e->count > m->stage_count) e->count = m->stage_count - first;
    if (e->count > 8) e->count = 8;
    for (k = 0; k < e->count; k++) {
        str_copy(e->tex[k], sizeof(e->tex[k]), m->stages[first + k].texture);
        e->index[k] = (int8_t)m->stages[first + k].index;
        for (t = 0; t < RS_COUNT; t++) e->bound[k] |= r->stage[t] == first + k;
        e->cube[k] = r->stage[RS_CUBE] == first + k;
        if (tex_kind_stage(&m->stages[first + k])) {
            int kind = tex_kind_of(&m->stages[first + k]);
            e->kind[k] = (int8_t)(e->cube[k] && !kind ? 1 : !e->cube[k] && kind ? 2 : 0);
        }
    }
}

int spin_pose_report(void (*log)(const char *line), const char *car, int *most_mm) {
    char line[1400];
    size_t n;
    int i;
    *most_mm = (int)(g_pose_most * 1000.0f + 0.5f);
    if (!g_pose_moved) return 0;
    n = (size_t)snprintf(line, sizeof(line), "matsurvey   %s: %d meshes laid out in their instance's pose (mesh, instance, move):", car, g_pose_moved);
    for (i = 0; i < g_pose_moved && i < POSE_LIST && n + 100 < sizeof(line); i++)
        n += (size_t)snprintf(line + n, sizeof(line) - n, " %s %s %.3f m;", g_pose_list[i].mesh, g_pose_list[i].inst, g_pose_list[i].moved);
    log(line);
    return g_pose_moved;
}

void spin_survey_begin(void) {
    g_sv_on = 1;
    g_sv_n = g_sv_miss_n = g_sv_unr_n = g_sv_reg_n = g_sv_flat_n = g_sv_dds_n = 0;
    matreg_note(sv_registry);
}

void spin_survey_end(void (*log)(const char *line), const char *car, SpinSurvey *out) {
    char line[1400];
    int i, k, b;
    memset(out, 0, sizeof(*out));
    g_sv_on = 0;
    matreg_note(0);
    out->materials = g_sv_n;
    for (i = 0; i < g_sv_n; i++) {
        const SvMat *e = &g_sv[i];
        size_t n;
        int reg = 0;
        for (k = 0; k < g_sv_reg_n; k++) {
            if (strcmp(g_sv_reg[k], e->name) == 0) reg = k + 1;
        }
        out->below += (e->mask & ~SV_BASIC) != 0;
        out->basic += (e->mask & SV_BASIC) != 0;
        out->mask |= e->mask;
        out->registry += reg != 0;
        for (b = 0; b < 8; b++) out->reason_mats[b] += (e->mask >> b) & 1;
        n = (size_t)snprintf(line, sizeof(line), "matsurvey   %s: %s; stages", e->name, e->line);
        for (k = 0; k < e->count; k++) {
            const char *why = "";
            int j, miss = 0, flat = 0;
            for (j = 0; e->cube[k] && !e->kind[k] && j < g_sv_flat_n; j++) flat |= sv_same(g_sv_flat[j], e->tex[k]);
            for (j = 0; e->cube[k] && !e->kind[k] && !flat && j < g_sv_dds_n; j++) flat |= sv_same(g_sv_dds[j], e->tex[k]) ? 2 : 0;
            if (e->kind[k] == 1) {
                why = " (its name's texture is 2D, made first by a 2D stage: sampled as Direct3D samples it)";
                out->cubes_2d++;
            } else if (e->kind[k] == 2) {
                why = " (its name's texture is a cube, made first by a cube stage)";
                out->flats_cube++;
            } else if (flat == 2 && e->tex[k][0]) {
                why = " (a DDS that is not a cube map: the game's filled cube)";
                out->cubes_dds++;
            } else if (flat && e->tex[k][0]) {
                why = " (not a cube map: a picture)";
                out->cubes_flat++;
            } else if (!e->tex[k][0]) {
                why = " (no texture named)";
                out->stages_empty++;
            } else if (strcasecmp(e->tex[k], "MATH") != 0) {
                int unread = 0;
                for (j = 0; j < g_sv_miss_n; j++) miss |= sv_same(g_sv_miss[j], e->tex[k]);
                for (j = 0; !miss && j < g_sv_unr_n; j++) unread |= sv_same(g_sv_unr[j].name, e->tex[k]);
                if (miss) {
                    why = " (not found)";
                    out->stages_empty++;
                } else if (unread) {
                    why = " (found, not read)";
                    out->stages_empty++;
                } else if (e->mod && !e->bound[k]) {
                    why = " (no sampler of the port reads it)";
                    out->stages_unbound++;
                }
            }
            if (e->index[k] != k)
                n += (size_t)snprintf(line + n, n < sizeof(line) ? sizeof(line) - n : 0, " [%d, its number %d] %s%s", k, e->index[k],
                                      e->tex[k][0] ? e->tex[k] : "-", why);
            else
                n += (size_t)snprintf(line + n, n < sizeof(line) ? sizeof(line) - n : 0, " [%d] %s%s", k, e->tex[k][0] ? e->tex[k] : "-", why);
        }
        if (!e->count) n += (size_t)snprintf(line + n, n < sizeof(line) ? sizeof(line) - n : 0, " none");
        if (reg)
            snprintf(line + n, n < sizeof(line) ? sizeof(line) - n : 0, "; drawn with an earlier GMT's definition (the registry by name: %s)",
                     reg <= g_sv_regd_cap ? g_sv_regd[reg - 1] : "");
        log(line);
    }
    {
        /* The files not found that the car's materials name (the showroom scene's left out). */
        size_t n = 0;
        int j, named;
        for (k = 0; k < g_sv_miss_n; k++) {
            for (named = 0, i = 0; i < g_sv_n && !named; i++) {
                for (j = 0; j < g_sv[i].count; j++) named |= sv_same(g_sv[i].tex[j], g_sv_miss[k]);
            }
            if (!named) continue;
            if (!out->maps_missing) n = (size_t)snprintf(line, sizeof(line), "matsurvey   %s: texture files not found:", car);
            out->maps_missing++;
            if (n + 70 < sizeof(line)) n += (size_t)snprintf(line + n, sizeof(line) - n, " %s", g_sv_miss[k]);
        }
        if (out->maps_missing) log(line);
        /* The files found and not read, with their kind. */
        n = 0;
        for (k = 0; k < g_sv_unr_n; k++) {
            for (named = 0, i = 0; i < g_sv_n && !named; i++) {
                for (j = 0; j < g_sv[i].count; j++) named |= sv_same(g_sv[i].tex[j], g_sv_unr[k].name);
            }
            if (!named) continue;
            if (!out->maps_unread) n = (size_t)snprintf(line, sizeof(line), "matsurvey   %s: texture files found, not read:", car);
            out->maps_unread++;
            if (n + 240 < sizeof(line)) n += (size_t)snprintf(line + n, sizeof(line) - n, " %s (%s);", g_sv_unr[k].file, g_sv_unr[k].kind);
        }
        if (out->maps_unread) log(line);
    }
    out->pose_moved = spin_pose_report(log, car, &out->pose_most_mm);
    {
        /* The showroom car's shadow (spec_ombres 2.4, 6.2): its word, and its own receiving parts of the scene's moving
           list, which take its map only when it is written DYNAMIC. */
        const SpinModelShadow *sh = g_m ? &g_m->shadow : 0;
        int p;
        if (sh && sh->valid) {
            out->room_word = sh->spec.dynamic_mode ? 1 : 2;
            for (p = 0; p < g_part_count; p++) out->room_self += g_parts[p].recv && g_parts[p].recv_mobile && !g_parts[p].scene;
            snprintf(line, sizeof(line), "matsurvey   %s: showroom shadow written %s: %s; %d own receiving parts%s", car,
                     out->room_word == 1 ? "DYNAMIC" : "TRUE / STATIC", out->room_word == 1 ? "the floor takes it" : "no moving receiver takes it (not the floor)",
                     out->room_self, out->room_self ? (out->room_word == 1 ? " take it" : " do not take it") : "");
            log(line);
        }
    }
}

/* ---- the rain on the cars' survey (port tool: matsurvey with "matrain", spin_rain_report) ----
   Each material of the model being loaded named (its GMT name, its level's shader, how its draws take the rain:
   shaders.c shader_rain_kind), then the race model's parts as rain_expo_prepare finds them (rain_survey_parts). */
static int g_rsv_on;
typedef struct RsvMat {
    char name[48], drawn[40];
    int8_t kind; /* shader_rain_kind */
    uint8_t mod; /* a mod's program */
} RsvMat;
static RsvMat *g_rsv_mat;
static int g_rsv_mat_cap;

void spin_rain_survey(int on) {
    g_rsv_on = on != 0;
}

static void rsv_name(int i, const GmtMaterial *m, const RMat *r) {
    if (!g_rsv_on || i < 0) return;
    if (i >= g_rsv_mat_cap) {
        int c = i + 64;
        RsvMat *grown = realloc(g_rsv_mat, (size_t)c * sizeof(RsvMat));
        if (!grown) return;
        memset(grown + g_rsv_mat_cap, 0, (size_t)(c - g_rsv_mat_cap) * sizeof(RsvMat));
        g_rsv_mat = grown;
        g_rsv_mat_cap = c;
    }
    /* a material new to the model (its rank the count so far): the first GMT material of it keeps its name */
    if (i >= g_mat_count) {
        str_copy(g_rsv_mat[i].name, sizeof(g_rsv_mat[i].name), m->name);
        str_copy(g_rsv_mat[i].drawn, sizeof(g_rsv_mat[i].drawn), shader_drawn_name(m, r));
        g_rsv_mat[i].kind = (int8_t)shader_rain_kind(r);
        g_rsv_mat[i].mod = (uint8_t)shader_survey_mod(r);
    }
}

/* The model's material for a GMT material: states and program at its level, the maps of its stages but the base. */
static int spin_mat_for(const GmtMaterial *m) {
    SpinMat sm;
    int s, i;
    memset(&sm, 0, sizeof(sm));
    shader_resolve(m, &sm.r);
    sv_material(m, &sm.r);
    if (sm.r.prog >= 0) {
        for (s = RS_T1; s < RS_COUNT; s++) {
            int st = sm.r.stage[s], k;
            const GmtStage *gs;
            if (st < 0 || st >= m->stage_count) continue;
            gs = &m->stages[st];
            if (s != RS_CUBE && gs->frames > 1 && gs->seq_count > 0) {
                /* a stage with several images: the file of each entry of its order (spec_objets_etat 3.1) */
                sm.tex[s] = want_stage(gs, 0, gs->seq[0]);
                for (k = 1; k < STAGE_IMAGES && k < gs->seq_count; k++)
                    sm.img[s][k] = gs->seq[k] == gs->seq[0] ? sm.tex[s] : want_stage(gs, 0, gs->seq[k]);
                continue;
            }
            if (s == RS_CUBE && !tex_kind_of(gs)) {
                /* its name's texture is 2D (tex_kind_of): sampled as Direct3D samples it, in the stage's addressing */
                int rank = st - sm.r.first, a = rank >= 0 && rank < 8 ? sm.r.addr[rank] : 0;
                int clamp = (a & GFX_ADDR_SET) && (GFX_ADDR_U(a) == GFX_ADDR_CLAMP || GFX_ADDR_V(a) == GFX_ADDR_CLAMP);
                sm.tex[s] = want_stage(gs, clamp ? 3 : 2, -1);
                continue;
            }
            sm.tex[s] = want_stage(gs, s == RS_CUBE, -1);
        }
    }
    for (i = 0; i < g_mat_count; i++) {
        if (memcmp(&g_mats[i], &sm, sizeof(sm)) == 0) {
            rsv_name(i, m, &sm.r);
            return i;
        }
    }
    if (!LIST_ROOM(g_m->mats, g_m->mat_cap, g_mat_count + 1)) return -1;
    g_mats[g_mat_count] = sm;
    rsv_name(g_mat_count, m, &sm.r);
    return g_mat_count++;
}

/* An instance whose own meshes cast: the line of its caster (the last one read). */
static void inst_cast(const MeshReq *r) {
    if (r->inst < 0) return;
    g_inst[r->inst].has_cast = 1;
    g_inst[r->inst].cast_spec = r->sspec;
    g_inst[r->inst].cast_spec.lod_out = r->lod_out;
    g_inst[r->inst].cast_spec.blot = 0;
}

/* The model's shadow is the caster of its top instance (spec_ombres 1.4): the last one read keeps it. c, r: its mesh's
   sphere (the box's centre, half its diagonal). */
/* The receivers of the shadows as the game lists them (spec_ombres 1.3, read again on 26 November 2026 in sub_5D66C0,
   sub_5D6610 and sub_5E7A60 / sub_5E7BD0): a ShadowReceiver mesh is listed with its own instance when that instance is a
   top instance of the scene (no parent: the GEN's SLOT<ID>), and the scene's lists of receivers hold those instances
   only; a ShadowReceiver mesh of a child instance joins its parent's own list, which a shadow reaches only when that
   parent is itself listed (a top instance with a receiving mesh of its own); a mesh deeper down is in a list no shadow
   reads. So a car whose body (its top instance's meshes) does not receive receives on none of its parts, whatever their
   lines say (the showroom's spinner GENs: the Panoz Esperante GT's bumpers, skirts and mirrors, never darkened by the
   car's own shadow in the game, the user's captures of 26 November 2026). */
static void receivers_by_top(void) {
    unsigned char *own;
    int p;
    if (g_inst_count <= 0) return;
    own = calloc((size_t)g_inst_count, 1);
    if (!own) return;
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        if (part->recv && !part->scene && part->instance >= 0 && part->instance < g_inst_count) own[part->instance] = 1;
    }
    for (p = 0; p < g_part_count; p++) {
        SpinPart *part = &g_parts[p];
        int in = part->instance, up;
        if (!part->recv || part->scene || in < 0 || in >= g_inst_count) continue;
        up = g_inst[in].parent;
        /* a top instance's own mesh; a child's, its parent a listed top instance */
        if (up < 0 || up >= g_inst_count) continue;
        if (g_inst[up].parent < 0 && own[up]) continue;
        part->recv = 0;
    }
    free(own);
}

static void model_shadow(const MeshReq *r, const float c[3], float radius) {
    SpinModelShadow *s = &g_m->shadow;
    inst_cast(r);
    if (r->inst < 0 || g_inst[r->inst].parent >= 0 || !(radius > 0.0f)) return;
    memset(s, 0, sizeof(*s));
    s->valid = 1;
    s->inst = r->inst;
    s->spec = r->sspec;
    s->spec.lod_out = r->lod_out;
    str_copy(s->blot, sizeof(s->blot), r->blot);
    memcpy(s->c, c, sizeof(s->c));
    s->r = radius;
}

/* A ShadowObject's mesh, kept for the shadow map alone: its positions in a buffer of its own. */
static void shadow_mesh_add(const MeshReq *r, const GmtMesh *mesh) {
    float mn[3] = {1e9f, 1e9f, 1e9f}, mx[3] = {-1e9f, -1e9f, -1e9f}, c[3];
    int i, v, k, first = g_m->shobj_count;
    inst_cast(r);
    for (i = 0; i < mesh->prim_count; i++) {
        for (v = 0; v < mesh->prims[i].vcount; v++) {
            for (k = 0; k < 3; k++) {
                float s = mesh->prims[i].verts[(size_t)v * 8 + k];
                if (s < mn[k]) mn[k] = s;
                if (s > mx[k]) mx[k] = s;
            }
        }
    }
    if (mx[0] < mn[0]) return;
    for (k = 0; k < 3; k++) c[k] = 0.5f * (mn[k] + mx[k]);
    i = 0;
    while (i < mesh->prim_count) {
        SpinShadowMesh *s;
        float *buf;
        uint16_t *idx;
        int j, vn = 0, in = 0, vb = 0, ib = 0;
        for (j = i; j < mesh->prim_count; j++) {
            const GmtPrim *prim = &mesh->prims[j];
            if (!prim->verts || !prim->indices || prim->vcount <= 0 || prim->icount < 3) continue;
            if (vn && vn + prim->vcount > 65536) break;
            vn += prim->vcount;
            in += prim->icount;
        }
        if (!vn) break;
        if (g_m->shobj_count >= g_m->shobj_cap) {
            int cap = g_m->shobj_cap ? g_m->shobj_cap * 2 : 4;
            SpinShadowMesh *grown = realloc(g_m->shobj, (size_t)cap * sizeof(SpinShadowMesh));
            if (!grown) break;
            g_m->shobj = grown;
            g_m->shobj_cap = cap;
        }
        buf = malloc(sizeof(float) * 3u * (size_t)vn);
        idx = malloc(sizeof(uint16_t) * (size_t)in);
        if (!buf || !idx) {
            free(buf);
            free(idx);
            break;
        }
        for (; i < j; i++) {
            const GmtPrim *prim = &mesh->prims[i];
            if (!prim->verts || !prim->indices || prim->vcount <= 0 || prim->icount < 3) continue;
            for (v = 0; v < prim->vcount; v++) memcpy(buf + (size_t)(vb + v) * 3, prim->verts + (size_t)v * 8, 3 * sizeof(float));
            for (v = 0; v < prim->icount; v++) idx[ib + v] = (uint16_t)(prim->indices[v] + vb);
            vb += prim->vcount;
            ib += prim->icount;
        }
        s = &g_m->shobj[g_m->shobj_count];
        memset(s, 0, sizeof(*s));
        s->vbo = gfx_buf_new();
        s->ibo = gfx_buf_new();
        if (!gfx_buf_data(s->vbo, GFX_VERTICES, sizeof(float) * 3u * (size_t)vn, buf, 0, "car shadow mesh") ||
            !gfx_buf_data(s->ibo, GFX_INDICES, sizeof(uint16_t) * (size_t)in, idx, 0, "car shadow mesh")) {
            gfx_buf_free(&s->vbo);
            gfx_buf_free(&s->ibo);
            free(buf);
            free(idx);
            continue;
        }
        free(buf);
        free(idx);
        s->icount = in;
        s->instance = r->inst;
        s->lod_in = r->lod_in;
        s->lod_out = r->lod_out;
        memcpy(s->lod_c, c, sizeof(c));
        g_m->shobj_count++;
    }
    if (g_m->shobj_count > first) {
        model_shadow(r, c, 0.5f * sqrtf((mx[0] - mn[0]) * (mx[0] - mn[0]) + (mx[1] - mn[1]) * (mx[1] - mn[1]) + (mx[2] - mn[2]) * (mx[2] - mn[2])));
    }
}

/* ---- ~Lit Instruments (port choice; PORTING "Lit instruments with the headlights (port choice)") ----
   What a race car's part is lit as while its car's headlights are on in the dark (shaders.c shader_backlight): the
   instruments the port knows, by one rule for every car and mod:
   - the cockpit info's: a gauge's face, a readout or the LCD the port draws into (their needles and glyphs are in the
     face), and a material the cockpit info names though the game does not draw into it (a gauge's Background, given or
     the game's default and fallbacks, or a readout's Background material: a dial left as its file's picture);
   - the model's own displays the cockpit info does not name: a material whose name or base map's name holds a word of
     k_lit_face (a screen, a dial, a cluster, a needle of its own mesh); a word of k_lit_soft: a switch, a button
     (softer). No file says it otherwise: the words were taken from the installed cars' materials (PORTING);
   - never for the model's own: a material whose name or map's name holds a word of k_lit_not (glass, a reflection layer,
     what frames a face, a lamp, a word that only holds one of k_lit_face: ATTACH), an LED (a map with images: its state
     is its picture; a name starting with LED, or ending with two digits: one slot of a row, as the game's RPM LEDs
     <prefix>00..31, spec_aiguilles 5), a glow (added: ONE as the destination's factor).
   A map the model marks a render target (stage flag 0x2) is not a sign by itself: the game draws only into the faces the
   cockpit info names, and the installed models mark a glove box, pedals or a whole cabin's map so. The LEDs the cockpit
   drives and the mirror are already drawn unlit when on (SHADE_UNLIT); the rest of the cabin is the game's. */
static const char *const k_lit_face[] = {"LCD", "SCREEN", "DISP", "MFD", "MOTEC", "GPS", "NAVI", "DIGI", "GAUGE", "DIAL", "SPEEDO", "TACH"};
static const char *const k_lit_soft[] = {"BUTTON", "SWITCH", "BTN"};
static const char *const k_lit_not[] = {"WIND",     "GLASS", "DIRT", "LENS",  "VISOR", "BANNER", "SURROUND",
                                        "RING",     "BEZEL", "REFL", "_REF",  "LIGHT", "ATTACH", "NAVIGAT"};
/* The log's list of what a model's load lit (lit_report): by the cockpit info, by the model, its switches. */
static char g_lit_names[3][480];

static int name_has(const char *s, const char *word) {
    size_t n = strlen(word);
    for (; s && *s; s++) {
        if (strncasecmp(s, word, n) == 0) return 1;
    }
    return 0;
}

static int names_have(const GmtMaterial *m, const char *const *words, size_t count) {
    size_t i;
    for (i = 0; i < count; i++) {
        if (name_has(m->name, words[i]) || name_has(m->texture, words[i])) return 1;
    }
    return 0;
}

static void lit_note(int list, const char *name) {
    char *l = g_lit_names[list];
    size_t n = strlen(l), k = strlen(name);
    const char *p;
    for (p = l; (p = strstr(p, name)) != 0; p += k) {
        if ((p == l || p[-1] == ' ') && (p[k] == ' ' || !p[k])) return;
    }
    if (n + k + 2 < sizeof(g_lit_names[0])) snprintf(l + n, sizeof(g_lit_names[0]) - n, " %s", name);
}

/* named: the current set's cockpit info names this material (cockpit_names), 0 when its instruments are not bound. */
static uint8_t lit_class(const SpinPart *part, const GmtMaterial *m, int named) {
    size_t n = strlen(m->name);
    if (part->dash > 0 || named) {
        if (named || cockpit_is_face(part->dash)) {
            lit_note(0, m->name);
            return SHADE_BACKLIT;
        }
        return 0;
    }
    if (m->frames > 1 || part->dst_blend == 2 || strncasecmp(m->name, "LED", 3) == 0 ||
        (n >= 2 && isdigit((unsigned char)m->name[n - 1]) && isdigit((unsigned char)m->name[n - 2])) ||
        names_have(m, k_lit_not, sizeof(k_lit_not) / sizeof(k_lit_not[0]))) {
        return 0;
    }
    if (names_have(m, k_lit_face, sizeof(k_lit_face) / sizeof(k_lit_face[0]))) {
        lit_note(1, m->name);
        return SHADE_BACKLIT;
    }
    if (names_have(m, k_lit_soft, sizeof(k_lit_soft) / sizeof(k_lit_soft[0]))) {
        lit_note(2, m->name);
        return SHADE_BACKLIT_SOFT;
    }
    return 0;
}

/* The log's line of the model just loaded (and its list emptied for the next one). */
static void lit_report(const char *who) {
    char line[1700];
    snprintf(line, sizeof(line), "lit instruments%s (~Lit Instruments %g): by the cockpit info%s; by the model%s; switches%s", who,
             (double)port_value(PORT_LIT_INSTRUMENTS), g_lit_names[0][0] ? g_lit_names[0] : " none", g_lit_names[1][0] ? g_lit_names[1] : " none",
             g_lit_names[2][0] ? g_lit_names[2] : " none");
    glview_log(line);
    memset(g_lit_names, 0, sizeof(g_lit_names));
}

static int is_spinning_wheel_mesh(const char *file);
static void adopt_mesh(GmtMesh *mesh, int inst, int light, float lod_in, float lod_out, const char *file) {
    /* One entry per material of the mesh (as many as its file has, gmt.h). */
    size_t nm = (size_t)(mesh->material_count > 0 ? mesh->material_count : 1);
    signed char *livery_for = malloc(nm * sizeof(*livery_for));
    int *mat_for = malloc(nm * sizeof(*mat_for));
    TexUse *use_for = malloc(nm * sizeof(*use_for));
    float mn[3] = {1e9f, 1e9f, 1e9f}, mx[3] = {-1e9f, -1e9f, -1e9f};
    int i, k, v;
    if (!livery_for || !mat_for || !use_for) {
        free(livery_for);
        free(mat_for);
        free(use_for);
        return;
    }
    g_m->mesh_serial++;
    /* The livery maps of the car (generic materials), on the base stage unless ExtraNTexStage names another. An
       opponent body leaves them to the AI drawn with it (livery_tex); its part then keeps the material's own texture
       as the fallback. Other textures are bound by bind_pending once every mesh is in. */
    for (i = 0; i < mesh->material_count; i++) {
        int slot = generic_slot(mesh->materials[i].name);
        use_for[i] = material_use(&mesh->materials[i]);
        if (slot >= 0 && !g_m->generic_use[slot].flags) {
            g_m->generic_use[slot] = use_for[i];
        }
        if (slot >= 0 && !g_m->generic_own[slot][0]) {
            str_copy(g_m->generic_own[slot], sizeof(g_m->generic_own[0]), mesh->materials[i].texture);
            g_m->generic_own_frame[slot] = (short)mesh->materials[i].frame;
        }
        livery_for[i] = (signed char)(slot >= 0 && !g_body_load && livery_on_base(&g_player_set, slot) ? slot + 1 : 0);
        mat_for[i] = spin_mat_for(&mesh->materials[i]);
    }
    if (g_variant == VARIANT_RACE) {
        /* The scene's texture MIRROR is made by the first drawn stage that names it: at the end of each GMT's load,
           primitive by primitive in the file's order, each one's material (spec_retros_cockpit 1.8). */
        CockpitIo io = {cockpit_load, cockpit_read, 0};
        for (i = 0; i < mesh->prim_count; i++) {
            int mt = mesh->prims[i].material;
            if (mt >= 0 && mt < mesh->material_count) cockpit_mirror_note(&mesh->materials[mt], &io);
        }
    }
    /* The LOD distance is measured from the centre of the whole mesh (spec_perf 3.2). */
    for (i = 0; i < mesh->prim_count; i++) {
        for (v = 0; v < mesh->prims[i].vcount; v++) {
            for (k = 0; k < 3; k++) {
                float s = mesh->prims[i].verts[(size_t)v * 8 + k];
                if (s < mn[k]) mn[k] = s;
                if (s > mx[k]) mx[k] = s;
            }
        }
    }
    /* A part for each primitive (the game draws every one); a primitive past the heap's room is left out. */
    part_room(g_part_count + mesh->prim_count);
    for (i = 0; i < mesh->prim_count && part_room(g_part_count + 1); i++) {
        GmtPrim *prim = &mesh->prims[i];
        SpinPart *part = &g_parts[g_part_count];
        int mat = prim->material;
        part->lay = g_adopt_lay;
        for (k = 0; k < 3; k++) part->lod_c[k] = mx[0] >= mn[0] ? (mn[k] + mx[k]) * 0.5f : 0.0f;
        memcpy(part->mesh_c, part->lod_c, sizeof(part->mesh_c));
        part->omni = (mesh->flags & 0x4000000u) != 0;
        memcpy(part->omni_c, mesh->sphere, sizeof(part->omni_c));
        part->omni_r = mesh->sphere[3];
        part->mesh_r = mx[0] >= mn[0] ? 0.5f * sqrtf((mx[0] - mn[0]) * (mx[0] - mn[0]) + (mx[1] - mn[1]) * (mx[1] - mn[1]) +
                                                     (mx[2] - mn[2]) * (mx[2] - mn[2]))
                                      : -1.0f;
        part->verts = prim->verts;
        part->indices = prim->indices;
        part->vcount = prim->vcount;
        part->icount = prim->icount;
        part->uv4 = prim->uv4;
        part->colors = prim->colors;
        part->bump = prim->bump;
        prim->verts = 0;
        prim->indices = 0;
        prim->uv4 = 0;
        prim->colors = 0;
        prim->bump = 0;
        part->mat = mat >= 0 && mat < mesh->material_count ? mat_for[mat] : -1;
        part->tex = 0;
        part->src_blend = 2;
        part->dst_blend = 1;
        part->scene = 0;
        part->overlay = 0;
        part->corner = 0;
        part->is_wheel_mesh = (uint8_t)(is_spinning_wheel_mesh(file) ? 1 : 0);
        part->alpha_test = 0;
        part->dent = DENT_NONE;
        part->dp = 0;
        part->instance = inst;
        part->steer_mesh = inst >= 0 && inst < g_inst_count && g_inst[inst].steering &&
                           lod_in == 0.0f &&
                           (has_word(mesh->name, "wheel") || has_word(mesh->name, "steer"));
        if (part->steer_mesh) {
            char sl[160];
            snprintf(sl, sizeof(sl), "steer: mesh %s instance %s lodIn %.1f lodOut %.1f steered",
                     mesh->name, g_inst[inst].name, (double)lod_in, (double)lod_out);
            glview_log(sl);
        }
        part->light = LIGHT_NONE;
        part->disc = 0;
        part->dash = 0;
        part->lit = 0;
        part->generic = -1;
        part->lod_in = lod_in;
        part->lod_out = lod_out;
        part->frame_count = 0;
        part->seq_count = 0;
        part->bf_at = part->bf_n = 0;
        part->vbo = part->ibo = 0;
        memset(&part->ta, 0, sizeof(part->ta));
        part->ta.clock = -1;
        part->ta_view = 0;
        part->ta_applied = -1;
        part->anim_at = -1;
        part->mesh_no = g_m->mesh_serial;
        part->prim_rank = i;
        part->wt_blade = 0;
        part->susp = 0;
        part->spin_img = 0;
        g_pend[g_part_count].name[0] = 0;
        g_pend_slot[g_part_count] = 0;
        if (mat >= 0 && mat < mesh->material_count) {
            const GmtMaterial *m = &mesh->materials[mat];
            /* The livery map (bind_pending), else the material's own texture. */
            g_pend_slot[g_part_count] = livery_for[mat];
            str_copy(g_pend[g_part_count].name, sizeof(g_pend[0].name), m->texture);
            g_pend[g_part_count].frame = m->frame;
            g_pend[g_part_count].use = use_for[mat];
            part->generic = generic_slot(m->name);
            /* Blending only with the material's 0x20 / 0x40000; the test only with a chroma stage of its level (0x800 is
               the double-sided bit, spec_shaders 6.1). */
            if (part->mat >= 0) {
                part->src_blend = g_mats[part->mat].r.src;
                part->dst_blend = g_mats[part->mat].r.dst;
                part->alpha_test = g_mats[part->mat].r.test;
            } else {
                part->src_blend = 2;
                part->dst_blend = 1;
                part->alpha_test = 0;
            }
            /* Lamps switch by texture frame: 00 off, 01 lit (tail light when 3 frames), last = brake. */
            if (light != LIGHT_NONE && m->frames > 1) {
                int f;
                part->light = light;
                frame_room(part, m->frames);
                for (f = 0; f < part->frame_count; f++) {
                    *part_frame(part, f) = upload_named(m->texture, f, &use_for[mat], 0);
                }
                memcpy(part->seq, m->seq, sizeof(part->seq));
                part->seq_count = m->seq_count;
                if (light == LIGHT_HEAD) lamp_glow_note(m);
            }
            {
                /* spec_circuits 11: WARNINGLIGHT's animated maps, and any material whose base stage plays by itself (modes
                   1 to 4), keep the game's animation; its files are loaded as a lamp's. */
                const GmtStage *st = m->base >= 0 && m->base < m->stage_count ? &m->stages[m->base] : 0;
                int moves = st && texanim_moves(st->anim_type);
                /* spec_objets_etat 2: a race car's tyre instance whose base stage has images shows the one of its wheel's
                   spin; a TREAD material that of the compound (3). */
                int spin = light == LIGHT_NONE && m->frames > 1 && m->seq_count > 0 && spin_tyre_instance(inst);
                int tread = spin && (strcasecmp(m->name, "TREAD") == 0 || strcasecmp(m->name, "TREADMED") == 0 ||
                                     strcasecmp(m->name, "TREADLOW") == 0);
                /* A lamp too (spec_objets_etat 6): the image it shows is the entry of the playback order at the counter
                   its state sets, each car with its own. */
                if (m->frames > 1 && m->seq_count > 0 && (light != LIGHT_NONE || moves || spin)) {
                    int f;
                    if (!part->frame_count && spin && !moves) {
                        spin_frames(part, m, tread, &use_for[mat]);
                        memcpy(part->seq, m->seq, sizeof(part->seq));
                        part->seq_count = m->seq_count;
                    } else if (!part->frame_count) {
                        frame_room(part, m->frames);
                        for (f = 0; f < part->frame_count; f++) *part_frame(part, f) = upload_named(m->texture, f, &use_for[mat], 0);
                        memcpy(part->seq, m->seq, sizeof(part->seq));
                        part->seq_count = m->seq_count;
                    }
                    part->spin_img = (uint8_t)(spin ? (tread ? 2 : 1) : 0);
                    texanim_init(&part->ta, texanim_clock(m->name, st ? st->anim_rate : 0.0f), st ? st->anim_type : 0, m->seq,
                                 m->seq_count);
                    if (part->ta.clock >= 0) {
                        /* Its rank among the model's animated parts; the cars' copies are made again with the new count. */
                        part->anim_at = (int16_t)g_m->anim_parts++;
                        free(g_m->anim);
                        g_m->anim = 0;
                        g_m->anim_slots = 0;
                    }
                }
            }
            if (disc_glow_material(m)) {
                part->disc = -1;
            }
            /* BACKFIRE's animated material (spec_effets 7.2): its images <base>00.. are loaded with the mesh, as the lamps'
               (33 at most: image 0 and the 32 an animation can show). */
            if (inst >= 0 && strcasecmp(g_inst[inst].name, "BACKFIRE") == 0 && m->frames > 1) {
                int f, n = m->frames < 33 ? m->frames : 33;
                if (g_m->bf_used + n <= 32767 && LIST_ROOM(g_m->bf_tex, g_m->bf_cap, g_m->bf_used + n)) {
                    part->bf_at = (short)g_m->bf_used;
                    for (f = 0; f < n; f++) g_m->bf_tex[g_m->bf_used + f] = upload_named(m->texture, f, &use_for[mat], 0);
                    g_m->bf_used += n;
                    part->bf_n = (short)n;
                }
            }
            /* The scene's texture MIRROR (spec_retros_cockpit 1.8): every car's part that draws it shows the rear view's
               map, a cockpit's mirror or an opponent body's outside mirror, whatever Load Opponent Cockpits. The
               instruments are bound for the player's car, and for an opponent only with Load Opponent Cockpits
               (spec_aiguilles 4.1, spec_lcd_tableau 2: unbound, its dials keep the file's picture). */
            if (g_variant == VARIANT_RACE && m->base >= 0 && m->base < m->stage_count && cockpit_mirror_stage(&m->stages[m->base])) {
                part->dash = cockpit_bind_mirror();
            } else if (g_variant == VARIANT_RACE && (!g_keep_cockpit || settings_value("Load Opponent Cockpits", 1) >= 0.5f)) {
                CockpitIo io = {cockpit_load, cockpit_read, 0};
                /* The render-target bit of the first stage of the level drawn (gmt.c keeps the stage flags). */
                int target = m->base >= 0 && m->base < m->stage_count && (m->stages[m->base].flags & GMT_STAGE_TARGET) != 0;
                {
                    /* The gauges' maps and the faces they are drawn on belong to the essentials (GPU budget). */
                    int was = glview_mem_category(GLM_ESSENTIAL);
                    part->dash = cockpit_bind(m->name, m->texture, target, &io);
                    glview_mem_category(was);
                }
                if (cockpit_frame(part->dash) >= 0 && part->light == LIGHT_NONE && frame_room(part, 2)) {
                    *part_frame(part, 0) = upload_named(m->texture, 0, &use_for[mat], 0);
                    *part_frame(part, 1) = upload_named(m->texture, 1, &use_for[mat], 0);
                }
                part->lit = lit_class(part, m, cockpit_names(m->name, m->texture));
            } else if (g_variant == VARIANT_RACE) {
                part->lit = lit_class(part, m, 0);
            }
        }
        g_part_count++;
    }
    free(livery_for);
    free(mat_for);
    free(use_for);
}

/* The UV span of the parts adopted since `first` that wait for a texture (bind_pending), from their CPU meshes. */
static void pending_spans(int first) {
    int p, v;
    for (p = first; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        float u0 = 1e9f, u1 = -1e9f, v0 = 1e9f, v1 = -1e9f;
        g_pend_span[p] = 0;
        if (!g_pend[p].name[0] || !part->verts) continue;
        for (v = 0; v < part->vcount; v++) {
            const float *s = part->verts + (size_t)v * 8;
            if (s[6] < u0) u0 = s[6];
            if (s[6] > u1) u1 = s[6];
            if (s[7] < v0) v0 = s[7];
            if (s[7] > v1) v1 = s[7];
        }
        if (part->vcount > 0) g_pend_span[p] = (u1 - u0) > (v1 - v0) ? (u1 - u0) : (v1 - v0);
    }
}

/* Textures of the parts adopted since `first`: the player's livery maps of the generic materials (upload_generic, in
   part order; a slot with no file leaves the part its material's texture), then the material textures. A texture is
   "repeated" when any of its parts spans 2 or more in u or v (pending_spans); a compressed one is then sent with mips
   when its stage wants them (make_tex). */
static void bind_pending(int first) {
    unsigned slot_tex[GENERIC_SLOTS];
    unsigned char slot_done[GENERIC_SLOTS];
    int p, q;
    memset(slot_done, 0, sizeof(slot_done));
    for (p = first; p < g_part_count; p++) {
        int s = g_pend_slot[p] - 1;
        g_pend_slot[p] = 0;
        if (s < 0 || s >= GENERIC_SLOTS) continue;
        if (!slot_done[s]) {
            slot_tex[s] = upload_generic(s);
            slot_done[s] = 1;
        }
        if (slot_tex[s]) {
            g_parts[p].tex = slot_tex[s];
            g_pend[p].name[0] = 0;
        }
    }
    for (p = first; p < g_part_count; p++) {
        PendTex want;
        float most = 0;
        unsigned tex;
        if (!g_pend[p].name[0]) continue;
        want = g_pend[p];
        for (q = p; q < g_part_count; q++) {
            if (g_pend[q].frame == want.frame && strcasecmp(g_pend[q].name, want.name) == 0 && g_pend_span[q] > most) {
                most = g_pend_span[q];
            }
        }
        tex = upload_named(want.name, want.frame, &want.use, most >= 2.0f);
        for (q = p; q < g_part_count; q++) {
            if (g_pend[q].frame == want.frame && strcasecmp(g_pend[q].name, want.name) == 0) {
                g_parts[q].tex = tex;
                g_pend[q].name[0] = 0;
            }
        }
    }
}

static int tyre_pivot(float *px, float *pz) {
    static const char *const k_tyres[] = {"LFTIRE", "RFTIRE", "LRTIRE", "RRTIRE"};
    float sx = 0.0f, sz = 0.0f;
    int found = 0, i, k, p, v;
    for (i = 0; i < g_inst_count; i++) {
        float minx = 1e9f, minz = 1e9f, maxx = -1e9f, maxz = -1e9f;
        int named = 0;
        for (k = 0; k < 4; k++) {
            named |= strcasecmp(g_inst[i].name, k_tyres[k]) == 0;
        }
        if (!named) {
            continue;
        }
        for (p = 0; p < g_part_count; p++) {
            if (g_parts[p].instance != i || g_parts[p].scene) {
                continue;
            }
            for (v = 0; v < g_parts[p].vcount; v++) {
                const float *s = g_parts[p].verts + (size_t)v * 8;
                if (s[0] < minx) minx = s[0];
                if (s[2] < minz) minz = s[2];
                if (s[0] > maxx) maxx = s[0];
                if (s[2] > maxz) maxz = s[2];
            }
        }
        if (minx <= maxx) {
            sx += (minx + maxx) * 0.5f;
            sz += (minz + maxz) * 0.5f;
            found++;
        }
    }
    if (found) {
        *px = sx / (float)found;
        *pz = sz / (float)found;
    }
    return found;
}

static void measure(void) {
    int i, v;
    float minx = 1e9f, miny = 1e9f, minz = 1e9f;
    float maxx = -1e9f, maxy = -1e9f, maxz = -1e9f;
    float dx, dy, dz;
    for (i = 0; i < g_part_count; i++) {
        /* Glow quads reach out past the body. */
        if (g_parts[i].scene || g_parts[i].light || g_parts[i].disc ||
            (g_parts[i].instance >= 0 && !(g_inst[g_parts[i].instance].show & SHOW_OUTSIDE))) {
            continue;
        }
        for (v = 0; v < g_parts[i].vcount; v++) {
            const float *s = g_parts[i].verts + (size_t)v * 8;
            if (s[0] < minx) minx = s[0];
            if (s[1] < miny) miny = s[1];
            if (s[2] < minz) minz = s[2];
            if (s[0] > maxx) maxx = s[0];
            if (s[1] > maxy) maxy = s[1];
            if (s[2] > maxz) maxz = s[2];
        }
    }
    g_cx = (minx + maxx) * 0.5f;
    g_cy = (miny + maxy) * 0.5f;
    g_cz = (minz + maxz) * 0.5f;
    dx = maxx - minx;
    dy = maxy - miny;
    dz = maxz - minz;
    g_radius = sqrtf(dx * dx + dy * dy + dz * dz) * 0.5f;
    if (g_radius < 0.5f) {
        g_radius = 0.5f;
    }
    g_floor_lift = -miny;
    g_front_z = minz < 1e8f ? minz : -2.0f;
    if (g_variant == VARIANT_RACE && g_m->feel.ok) {
        /* The placement's front (spec_placement 3.3; sub_590CB0, sub_5893A0, sub_589540): the smallest z of the box of the
           root's meshes of the best mark (sub_589310: LODIn 0, then not a shadow object made, then not CollTarget: the
           feelers' box), of the four tyres, the four spindles, FWING and RWING (their meshes where the instance puts
           them). */
        static const char *const k_place[10] = {"LFTIRE", "RFTIRE", "LRTIRE", "RRTIRE", "LFSPINDLE", "RFSPINDLE", "LRSPINDLE", "RRSPINDLE", "FWING", "RWING"};
        float z = g_m->feel.lo[2];
        for (i = 0; i < g_part_count; i++) {
            int inst = g_parts[i].instance, k;
            if (inst < 0 || g_parts[i].scene) continue;
            for (k = 0; k < 10 && strcasecmp(g_inst[inst].name, k_place[k]) != 0; k++) {
            }
            if (k == 10) continue;
            for (v = 0; v < g_parts[i].vcount; v++) {
                const float *s = g_parts[i].verts + (size_t)v * 8;
                if (s[2] < z) z = s[2];
            }
        }
        if (z < 1e8f) g_front_z = z;
    }
    /* The showroom turns the car about the mean x/z of its tyre instances, or about its origin with fewer than two. */
    if (g_variant == VARIANT_SPINNER) {
        float px = 0.0f, pz = 0.0f, ox, oz;
        if (tyre_pivot(&px, &pz) < 2) {
            px = pz = 0.0f;
        }
        ox = g_cx - px;
        oz = g_cz - pz;
        g_radius += sqrtf(ox * ox + oz * oz);
        g_cx = px;
        g_cz = pz;
    }
}

/* The lamps of one role (LIGHT_HEAD, LIGHT_BRAKE), car space: the faces that light up, those of the parts the game
   switches with the lamps (the materials with images of HLGLO_DS / HLGLO_PS, BLGLO_DS / BLGLO_PS: the parts of the pair,
   lamp_pairs), of the nearest level of detail that has them (the smallest LODIn: a far level may merge both lamps into
   one quad); split by the side of the body's centre plane (x against measure's centre) each triangle's centre lies on,
   whatever mesh holds it (one mesh may carry both lamps, a side several lamps); each side's lamp the centre of its
   faces weighted by their area. Both sides: out[0], out[1] and 2. One side only (a mod whose two instances carry the
   same mesh, or one of whose meshes never switches): the other side's lamp its mirror image across the centre plane,
   as head lamps and rear lamps come in pairs symmetric about the vehicle's median plane (ECE R48, their places in
   width), and 1. None: 0. *tris: the triangles read; meshes (port tool, the log): the meshes whose faces lie mostly on the first side,
   mostly on the second, and those carrying both lamps (a quarter of their area or more on each side). */
static int lamp_faces(int role, float out[2][3], int *tris, int meshes[3]) {
    double sum[2][4];
    float lod = 1e30f, want;
    int i, pass, s, k, half;
    int mesh_no[64], nm = 0;
    double mesh_area[64][2];
    *tris = 0;
    meshes[0] = meshes[1] = meshes[2] = 0;
    for (i = 0; i < g_part_count; i++) {
        if (g_parts[i].light == role && g_parts[i].verts && g_parts[i].icount >= 3 && g_parts[i].lod_in < lod) lod = g_parts[i].lod_in;
    }
    if (lod >= 1e30f) return 0;
    /* The head lamps' faces in the body's front half, the brake lamps' in its rear half (the nose against the centre
       gives the front's sign): a glow mesh may hold lamps of the other end too (the 997 GT3 RS's HLGLO_DS its tail
       lamps, lit with the headlights: faces from -1.65 to +2.13 m along, the head lamps then measured 1.09 m behind the
       centre). None in its half: a brake lamp all its faces (half 0), a head lamp none (below). */
    want = (g_front_z < g_cz ? -1.0f : 1.0f) * (role == LIGHT_HEAD ? 1.0f : -1.0f);
    half = 1;
again:
    /* pass 0: the nearest level; pass 1, when it shows one side only: every level */
    for (pass = 0; pass < 2; pass++) {
        memset(sum, 0, sizeof(sum));
        *tris = 0;
        nm = 0;
        for (i = 0; i < g_part_count; i++) {
            const SpinPart *part = &g_parts[i];
            int t, m;
            if (part->light != role || !part->verts || (pass == 0 && part->lod_in > lod)) continue;
            for (m = 0; m < nm && mesh_no[m] != part->mesh_no; m++) {
            }
            if (m == nm && nm < 64) {
                mesh_no[nm] = part->mesh_no;
                mesh_area[nm][0] = mesh_area[nm][1] = 0.0;
                nm++;
            }
            for (t = 0; t + 2 < part->icount; t += 3) {
                const float *a = part->verts + (size_t)part->indices[t] * 8;
                const float *b = part->verts + (size_t)part->indices[t + 1] * 8;
                const float *c = part->verts + (size_t)part->indices[t + 2] * 8;
                float e1[3], e2[3], n[3], area, ctr[3];
                if (part->indices[t] >= part->vcount || part->indices[t + 1] >= part->vcount || part->indices[t + 2] >= part->vcount) continue;
                for (k = 0; k < 3; k++) {
                    e1[k] = b[k] - a[k];
                    e2[k] = c[k] - a[k];
                    ctr[k] = (a[k] + b[k] + c[k]) / 3.0f;
                }
                if (half && (ctr[2] - g_cz) * want <= 0.0f) continue;
                n[0] = e1[1] * e2[2] - e1[2] * e2[1];
                n[1] = e1[2] * e2[0] - e1[0] * e2[2];
                n[2] = e1[0] * e2[1] - e1[1] * e2[0];
                area = 0.5f * sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (!(area > 0.0f)) continue;
                s = ctr[0] >= g_cx;
                for (k = 0; k < 3; k++) sum[s][k] += (double)area * ctr[k];
                sum[s][3] += area;
                if (m < nm) mesh_area[m][s] += area;
                (*tris)++;
            }
        }
        if (sum[0][3] > 0.0 && sum[1][3] > 0.0) break;
    }
    if (half && !(sum[0][3] > 0.0 || sum[1][3] > 0.0)) {
        /* Head lamps with no face in the front half light nothing ahead: the game's beam is its projector's, ahead of
           the car whatever glows (the Dodge_ChargerDAY's closed lights: its two head lamp instances take HLGLO_PS.GMT,
           the tail lamps alone, lit with the headlights; the beams came out of its tail). As without faces: the nose. */
        if (role == LIGHT_HEAD) {
            *tris = 0;
            return 0;
        }
        half = 0;
        goto again;
    }
    meshes[0] = meshes[1] = meshes[2] = 0;
    for (i = 0; i < nm; i++) {
        /* a mesh carries both lamps with a quarter of its area or more on each side (a stray face of a marker on the
           other side does not count) */
        double all = mesh_area[i][0] + mesh_area[i][1];
        if (!(all > 0.0)) continue;
        if (mesh_area[i][0] >= 0.25 * all && mesh_area[i][1] >= 0.25 * all) meshes[2]++;
        else meshes[mesh_area[i][1] > mesh_area[i][0]]++;
    }
    for (s = 0; s < 2; s++) {
        int from = sum[s][3] > 0.0 ? s : 1 - s;
        if (!(sum[from][3] > 0.0)) return 0;
        for (k = 0; k < 3; k++) out[s][k] = (float)(sum[from][k] / sum[from][3]);
        if (from != s) out[s][0] = 2.0f * g_cx - out[s][0];
    }
    return sum[0][3] > 0.0 && sum[1][3] > 0.0 ? 2 : 1;
}

/* The port's lamps of a car (lights.h LightsProjector.head, tail): each side's head lamp and brake lamp at the centre of
   the faces that light up (lamp_faces), car space. Without head lamp faces in the body's front half: its nose (measure: its front)
   at 0.65 m above its floor (ECE R48 puts dipped headlamps 0.5 to 1.2 m high), on its axis, both lamps there; without
   the brake lamps', each head lamp mirrored through the body's centre. */
static void projector_lamps(void) {
    int nh, nt, th = 0, tt = 0, s, mh[3], mt[3];
    char line[400];
    nh = lamp_faces(LIGHT_HEAD, g_proj.head, &th, mh);
    nt = lamp_faces(LIGHT_BRAKE, g_proj.tail, &tt, mt);
    g_proj.head_mesh = nh ? th : 0;
    g_proj.tail_mesh = nt ? tt : 0;
    if (!nh) {
        for (s = 0; s < 2; s++) {
            g_proj.head[s][0] = g_cx;
            g_proj.head[s][1] = -g_floor_lift + 0.65f;
            g_proj.head[s][2] = g_front_z;
        }
    }
    if (!nt) {
        for (s = 0; s < 2; s++) {
            g_proj.tail[s][0] = g_proj.head[s][0];
            g_proj.tail[s][1] = g_proj.head[s][1];
            g_proj.tail[s][2] = 2.0f * g_cz - g_proj.head[s][2];
        }
    }
    if (g_proj.valid) {
        /* the GEN's folder and name */
        const char *gen = g_m->graphics, *c;
        int seps = 0;
        for (c = g_m->graphics + strlen(g_m->graphics); c > g_m->graphics; c--) {
            if ((c[-1] == '/' || c[-1] == '\\') && ++seps == 2) {
                gen = c;
                break;
            }
        }
        snprintf(line, sizeof(line),
                 "lamps: %s: head %s (%d triangles; meshes %d | %d, across %d) %.2f %.2f %.2f | %.2f %.2f %.2f; tail %s (%d triangles; "
                 "meshes %d | %d, across %d) %.2f %.2f %.2f | %.2f %.2f %.2f",
                 gen, nh == 2 ? "two sides" : nh ? "one side, mirrored" : "the nose", th, mh[0], mh[1], mh[2], (double)g_proj.head[0][0],
                 (double)g_proj.head[0][1], (double)g_proj.head[0][2], (double)g_proj.head[1][0], (double)g_proj.head[1][1],
                 (double)g_proj.head[1][2], nt == 2 ? "two sides" : nt ? "one side, mirrored" : "the head lamps mirrored", tt, mt[0], mt[1], mt[2], (double)g_proj.tail[0][0],
                 (double)g_proj.tail[0][1], (double)g_proj.tail[0][2], (double)g_proj.tail[1][0], (double)g_proj.tail[1][1],
                 (double)g_proj.tail[1][2]);
        glview_log(line);
    }
}

static int parse_floats(const char *line, const char *key, float *out, int n) {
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
            return 0;
        }
        p = end;
        while (*p == ' ' || *p == ',' || *p == '\t') {
            p++;
        }
    }
    return 1;
}

static void default_view(void) {
    g_view.fov_y = 52.5f;
    g_view.near_plane = 0.05f;
    g_view.far_plane = 150.0f;
    g_view.ambient[0] = 60.0f / 255.0f;
    g_view.ambient[1] = 60.0f / 255.0f;
    g_view.ambient[2] = 70.0f / 255.0f;
    g_view.light_dir[0] = 0.586f;
    g_view.light_dir[1] = -0.586f;
    g_view.light_dir[2] = 0.586f;
    g_view.light_color[0] = g_view.light_color[1] = g_view.light_color[2] = 1.0f;
}

/* The game folder is the nearest ancestor of the VEH holding Config.ini. */
static void find_root(void) {
    char dir[PATH_CAP];
    char probe[PATH_CAP];
    int i;
    g_root[0] = 0;
    /* The game's folder the port runs on, when the car is below it: a folder above it may hold another installation's
       Config.ini (a test folder made of junctions inside an installation), which the walk below would take. */
    for (i = 0; plat_game_root(i); i++) {
        const char *gr = plat_game_root(i);
        size_t n = strlen(gr), k;
        while (n > 1 && (gr[n - 1] == '/' || gr[n - 1] == '\\')) n--;
        for (k = 0; k < n && g_veh_dir[k]; k++) {
            char a = g_veh_dir[k] == '\\' ? '/' : (char)tolower((unsigned char)g_veh_dir[k]);
            char b = gr[k] == '\\' ? '/' : (char)tolower((unsigned char)gr[k]);
            if (a != b) break;
        }
        if (n > 0 && k == n && (g_veh_dir[n] == '/' || g_veh_dir[n] == '\\')) {
            snprintf(g_root, sizeof(g_root), "%.*s", (int)n, gr);
            return;
        }
    }
    str_copy(dir, sizeof(dir), g_veh_dir);
    for (i = 0; i < 10 && dir[0]; i++) {
        if (find_ci(dir, "Config.ini", probe, sizeof(probe))) {
            str_copy(g_root, sizeof(g_root), dir);
            return;
        }
        parent_of(dir, dir, sizeof(dir));
    }
    /* A copy without Config.ini (ux0:data/rfvita need not hold it): the folder holding GameData. */
    str_copy(dir, sizeof(dir), g_veh_dir);
    for (i = 0; i < 10 && dir[0]; i++) {
        if (find_ci(dir, "GameData", probe, sizeof(probe))) {
            str_copy(g_root, sizeof(g_root), dir);
            return;
        }
        parent_of(dir, dir, sizeof(dir));
    }
}

/* VehiclesDir as the game picks it: the .rfm override when one is set, else Config.ini, root-relative with a
   trailing backslash. */
static void vehicles_dir(char *out, size_t cap) {
    char path[PATH_CAP];
    uint8_t *text = 0;
    size_t size = 0;
    str_copy(out, cap, "GAMEDATA\\VEHICLES\\");
    if (g_vehicles_override[0]) {
        str_copy(out, cap, g_vehicles_override);
    } else if (g_root[0] && find_ci(g_root, "Config.ini", path, sizeof(path)) && read_file(path, &text, &size)) {
        const char *cursor = (char *)text;
        while (*cursor) {
            char line[256];
            char value[96];
            cursor = next_line(cursor, line, sizeof(line));
            if (!comment_line(line) && line_key(line, "VehiclesDir", value, sizeof(value)) && value[0]) {
                str_copy(out, cap, value);
                break;
            }
        }
        free(text);
    }
    if (out[0] && out[strlen(out) - 1] != '\\' && out[strlen(out) - 1] != '/' && strlen(out) + 1 < cap) {
        strcat(out, "\\");
    }
}

/* <TEAMDIR>: the VEH's folder relative to the game folder, backslashed, with a trailing backslash. */
static void team_dir(char *out, size_t cap) {
    size_t root = strlen(g_root);
    const char *rel = g_veh_dir;
    size_t n = 0;
    if (root && strncasecmp(g_veh_dir, g_root, root) == 0) {
        rel += root;
    }
    while (*rel == '/' || *rel == '\\') {
        rel++;
    }
    for (; *rel && n + 2 < cap; rel++) {
        out[n++] = *rel == '/' ? '\\' : *rel;
    }
    if (n && out[n - 1] != '\\') {
        out[n++] = '\\';
    }
    out[n] = 0;
}

void spin_set_vehicles_dir(const char *rel) {
    str_copy(g_vehicles_override, sizeof(g_vehicles_override), rel ? rel : "");
}

static int has_text_ci(const char *text, const char *needle) {
    size_t n = strlen(needle);
    for (; *text; text++) {
        if (strncasecmp(text, needle, n) == 0) {
            return 1;
        }
    }
    return 0;
}

/* The showroom picked (port choice ~Showroom: a profile's rfvita_options.ini first, else the machine's, plat_showroom;
   docs/MODS.md, "Showrooms"; PORTING "The showroom picked (port choice)"): the Vview.scn of a pack of the game's
   Mods/Showrooms (modfs.h modfs_showroom) staged in place of <VehiclesDir>vview.scn whatever the series, its folder the
   showroom's base (its SearchPath=.). "" (the default), or a pack not found or not read: 0, the series' own, the
   game's; the log says it once for each name and outcome. */
static int pack_scene(char *vdir, size_t cap, uint8_t **text, size_t *size) {
    static char said[320];
    const char *name = settings_string("~Showroom", plat_showroom());
    char scn[PATH_CAP], line[PATH_CAP + 320], key[320];
    int ok = 0;
    vdir[0] = 0;
    *text = 0;
    if (!name || !name[0]) {
        said[0] = 0;
        return 0;
    }
    if (!modfs_showroom(name, vdir, cap)) {
        snprintf(line, sizeof(line),
                 "showroom: ~Showroom \"%s\": no showroom of that name in Mods/Showrooms (the start's \"mods:\" lines say what was "
                 "read there): each series' own showroom",
                 name);
    } else if (!find_ci(vdir, "vview.scn", scn, sizeof(scn)) || !read_file(scn, text, size)) {
        snprintf(line, sizeof(line), "showroom: ~Showroom \"%s\": its Vview.scn could not be read in %s: each series' own showroom", name, vdir);
        free(*text);
        *text = 0;
    } else {
        ok = 1;
        snprintf(line, sizeof(line),
                 "showroom: ~Showroom \"%s\": %s staged in place of each series' vview.scn; its folder, then the series' window as the "
                 "game's (its SearchPath and MASFile lines), serve the showroom and the car; the MAS it names and does not hold come "
                 "after the car's own lines",
                 name, scn);
    }
    snprintf(key, sizeof(key), "%.300s|%d", name, ok);
    if (strcmp(key, said) != 0) {
        glview_log(line);
        str_copy(said, sizeof(said), key);
    }
    if (!ok) vdir[0] = 0;
    return ok;
}

/* <VehiclesDir>vview.scn, the series' showroom scene, and its folder. */
static int series_scene(char *vdir, size_t cap, uint8_t **text, size_t *size) {
    char vrel[96];
    char scn[PATH_CAP];
    vehicles_dir(vrel, sizeof(vrel));
    vdir[0] = 0;
    *text = 0;
    if (g_root[0] && resolve_from(g_root, vrel, vdir, cap) && find_ci(vdir, "vview.scn", scn, sizeof(scn))) {
        return read_file(scn, text, size);
    }
    if (walk_find(g_veh_dir, "Vview.scn", scn, sizeof(scn))) {
        parent_of(scn, vdir, cap);
        return read_file(scn, text, size);
    }
    return 0;
}

/* The showroom scene staged in front of the car: the pack picked (pack_scene), else the series' (the game's). */
static int showroom_scene(char *vdir, size_t cap, uint8_t **text, size_t *size) {
    return pack_scene(vdir, cap, text, size) || series_scene(vdir, cap, text, size);
}

/* The game always stages <VehiclesDir>vview.scn in front of the car's spinner GEN (sub_58C300), in one scene file:
   its SearchPath=. (VehiclesDir, the showroom's base folder) and MASFile=Showroom.MAS come first in the window, and
   every MAS of the scene and the car serves every mesh (load_vehicle builds that window). The car is SLOT000. */
/* The career overlay an instance name stands for (sought without case, M: the game asks for them in capitals, the
   scene writes them in small letters). */
static int overlay_of(const char *instance) {
    if (strcasecmp(instance, "purchased") == 0) return SHOWROOM_PURCHASED;
    if (strcasecmp(instance, "locked") == 0) return SHOWROOM_LOCKED;
    if (strcasecmp(instance, "not_purchased") == 0) return SHOWROOM_NOT_PURCHASED;
    return 0;
}

static int g_showroom_state = SHOWROOM_PURCHASED;

void spin_set_showroom_state(int state) {
    g_showroom_state = state;
}

static void load_showroom(void) {
    char vdir[PATH_CAP];
    /* Its MeshFile lines (a list that grows: the game reads the scene line by line). */
    struct ShowMesh {
        char file[64];
        int overlay, reflect, recv, mobile;
    } *meshes = 0;
    int mesh_cap = 0;
    char instance[64] = "";
    /* Moveable=True of each open instance block: a receiving mesh of a Moveable instance is in the scene's moving list
       (spec_ombres 1.3; every installed showroom's floor). */
    int moveable[16] = {0}, depth = 0;
    static GmtMesh mesh;
    uint8_t *text = 0;
    size_t size = 0;
    int mesh_count = 0;
    int in_light = 0, views = 0;
    int i;
    if (!showroom_scene(vdir, sizeof(vdir), &text, &size)) {
        return;
    }
    {
        const char *cursor = (char *)text;
        while (*cursor) {
            char raw[256];
            char line[256];
            float v[3];
            cursor = next_line(cursor, raw, sizeof(raw));
            if (!normalize_line(raw, line, sizeof(line))) {
                continue;
            }
            if (strstr(line, "LIGHT=")) {
                in_light = 1;
            } else if (strstr(line, "INSTANCE=") || strstr(line, "VIEW=")) {
                in_light = 0;
                if (strstr(line, "INSTANCE=")) grab_token(line, "INSTANCE=", instance, sizeof(instance));
                if (strncmp(line, "VIEW=", 5) == 0) views++;
            }
            if (strstr(line, "MASFILE=") || strncmp(line, "SEARCHPATH=", 11) == 0) {
                continue;
            }
            {
                const char *c;
                for (c = line; *c; c++) {
                    if (*c == '{' && depth < 15) moveable[++depth] = 0;
                    else if (*c == '}' && depth > 0) depth--;
                }
                if (strstr(line, "MOVEABLE=TRUE") && !strstr(line, "MESHFILE=")) moveable[depth] = 1;
            }
            /* The camera takes the scene's first view (sub_500C90: SPINNERVIEW only without one). */
            if (views == 1 && parse_floats(line, "FOV=", v, 2)) {
                g_view.fov_y = v[1];
            }
            if (views == 1 && parse_floats(line, "CLIPPLANES=", v, 2)) {
                g_view.near_plane = v[0];
                g_view.far_plane = v[1];
            }
            if (parse_floats(line, "AMBIENTCOLOR=", v, 3)) {
                for (i = 0; i < 3; i++) g_view.ambient[i] = v[i] / 255.0f;
                continue;
            }
            if (in_light) {
                if (parse_floats(line, "DIR=", v, 3)) {
                    for (i = 0; i < 3; i++) g_view.light_dir[i] = v[i];
                }
                if (parse_floats(line, "COLOR=", v, 3)) {
                    for (i = 0; i < 3; i++) g_view.light_color[i] = v[i] / 255.0f;
                }
            }
            if (strstr(line, "MESHFILE=") && LIST_ROOM(meshes, mesh_cap, mesh_count + 1)) {
                grab_token(line, "MESHFILE=", meshes[mesh_count].file, sizeof(meshes[0].file));
                /* purchased / locked / not_purchased are the career overlays: all three are kept, the car's state
                   picks the one drawn (spin_set_showroom_state). */
                meshes[mesh_count].overlay = overlay_of(instance);
                meshes[mesh_count].recv = strstr(line, "SHADOWRECEIVER=TRUE") != 0;
                meshes[mesh_count].mobile = depth > 0 && moveable[depth];
                meshes[mesh_count].reflect = strstr(line, "REFLECT=TRUE") != 0;
                if (meshes[mesh_count].file[0]) {
                    mesh_count++;
                }
            }
        }
    }
    free(text);
    for (i = 0; i < mesh_count; i++) {
        uint8_t *owned = 0;
        size_t owned_size = 0;
        int first = g_part_count;
        int p;
        if (!pull_named(meshes[i].file, &owned, &owned_size)) {
            continue;
        }
        if (gmt_parse(owned, owned_size, &mesh)) {
            matreg_mesh(&mesh, &g_m->matreg);
            adopt_mesh(&mesh, -1, LIGHT_NONE, 0.0f, 1.0e6f, meshes[i].file);
        }
        gmt_free(&mesh);
        free(owned);
        for (p = first; p < g_part_count; p++) {
            g_parts[p].scene = 1;
            g_parts[p].overlay = meshes[i].overlay;
            g_parts[p].recv = (uint8_t)meshes[i].recv;
            g_parts[p].recv_mobile = (uint8_t)meshes[i].mobile;
            g_parts[p].reflect = (uint8_t)meshes[i].reflect;
        }
    }
    free(meshes);
}

/* The player's livery files: the VEH's livery lines, the skin picked for this car, and the profile's helmet
   (PLR Helmet=, a file of HelmetsDir, the rFm's ConfigOverrides first). */
static void player_livery(const char *veh_text) {
    char rel[128];
    char dir[PATH_CAP];
    const char *helmet = settings_string("Helmet", "");
    size_t n;
    memset(&g_player_set, 0, sizeof(g_player_set));
    str_copy(g_player_set.dir, sizeof(g_player_set.dir), g_veh_dir);
    veh_livery_lines(veh_text, &g_player_set, current_event());
    /* The local player's car always has an imposed name: the menu's current skin, empty without one. Its vehicle slot
       is 0. */
    g_player_set.has_imposed = 1;
    g_player_set.vslot1 = 1;
    str_copy(g_player_set.imposed, sizeof(g_player_set.imposed), g_skin);
    livery_name_norm(g_player_set.imposed, sizeof(g_player_set.imposed));
    {
        char _ll[256];
        snprintf(_ll, sizeof(_ll), "spin: player livery file=%s dir=%s", g_skin[0] ? g_skin : "?", g_player_set.dir[0] ? g_player_set.dir : "?");
        glview_log(_ll);
    }
    if (helmet && helmet[0] && g_root[0]) {
        rfm_config_value(g_root, "HelmetsDir", "GameData\\Helmets\\", rel, sizeof(rel));
        n = strlen(rel);
        while (n > 0 && (rel[n - 1] == '\\' || rel[n - 1] == '/')) rel[--n] = 0;
        if (rel[0] && resolve_from(g_root, rel, dir, sizeof(dir))) {
            /* The profile's helmet only when its file is there; else the helmet slot takes the skin (6.4.2). */
            LiverySet probe;
            char found[224];
            memset(&probe, 0, sizeof(probe));
            snprintf(probe.helmet, sizeof(probe.helmet), "%.250s/%.64s", dir, helmet);
            livery_first_file(&probe, SLOT_HELMET, found, sizeof(found));
            if (found[0] && strncasecmp(found, "Misc\\", 5) != 0) str_copy(g_player_set.helmet, sizeof(g_player_set.helmet), probe.helmet);
        }
    }
}

static const char *skip_blank(const char *p) {
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    return p;
}

/* damage.ini [PHYSICAL]: what the drawing takes (the pieces' values are the physics', physics.c load_damage). */
static void parse_physical(const char *p) {
    char value[24];
    if (line_key(p, "ActivateInstance", value, sizeof(value))) {
        str_copy(g_activate, sizeof(g_activate), value);
        return;
    }
    if (line_key(p, "DeactivateInstance", value, sizeof(value))) {
        str_copy(g_deactivate, sizeof(g_deactivate), value);
        return;
    }
    {
        /* g7: the instance that moves with each wheel's suspension (sub_58F0A0); the display modes switch it
           (spec_retros_cockpit 3.2). */
        static const char *const k_susp[4] = {"FLSuspIns", "FRSuspIns", "RLSuspIns", "RRSuspIns"};
        static const char *const k_conn[4] = {"FLSuspConn", "FRSuspConn", "RLSuspConn", "RRSuspConn"};
        int k;
        for (k = 0; k < 4; k++) {
            if (line_key(p, k_susp[k], value, sizeof(value))) {
                str_copy(g_m->susp_ins[k], sizeof(g_m->susp_ins[k]), value);
                return;
            }
            /* spec_circuits 11.4: its inner and outer points, fractions of the pulled mesh's span in |x|. */
            if (parse_floats(p, k_conn[k], g_m->susp_conn[k], 2)) return;
        }
    }
}

/* The damage file as the drawing reads it: [PHYSICAL]'s keys (parse_physical); DeformableInstance on any line of the
   file, as the game's first pass reads it (sub_58F0A0: 128 names at most); the vertex keys (deform.h). */
static void parse_damage(const char *text) {
    const char *cursor = text;
    int in_physical = 0;
    deform_settings_free(&g_m->dset);
    deform_settings_read(&g_m->dset, text);
    while (*cursor) {
        char line[256];
        const char *p;
        cursor = next_line(cursor, line, sizeof(line));
        p = skip_blank(line);
        if (*p == '[') {
            in_physical = strncasecmp(p, "[PHYSICAL]", 10) == 0;
            continue;
        }
        if (comment_line(p)) {
            continue;
        }
        if (in_physical) {
            parse_physical(p);
        }
        if (g_deform_count < SPIN_DEFORM && line_key(p, "DeformableInstance", g_deform_names[g_deform_count], sizeof(g_deform_names[0]))) {
            if (g_deform_names[g_deform_count][0]) {
                g_deform_count++;
            }
        }
    }
}

/* HDV [GENERAL] DamageFile names an .ini searched from the HDV's folder up; wheel sections give BrakeGlow=(start, full) in Celsius. */
static void load_hdv(const char *hdv) {
    char path[PATH_CAP];
    char damage[64] = "";
    uint8_t *text = 0;
    size_t size = 0;
    int general = 0;
    int wheel = -1;
    int c;
    for (c = 0; c < 4; c++) {
        g_glow_range[c][0] = 750.0f;
        g_glow_range[c][1] = 1000.0f;
    }
    /* Without a damage file the game's defaults: no sphere, every vertex within 1 m. */
    deform_settings_free(&g_m->dset);
    deform_settings_read(&g_m->dset, 0);
    if (!veh_ref(hdv, ".hdv", path, sizeof(path)) || !read_file(path, &text, &size)) {
        return;
    }
    {
        const char *cursor = (char *)text;
        while (*cursor) {
            char line[256];
            const char *p;
            float v[2];
            cursor = next_line(cursor, line, sizeof(line));
            p = skip_blank(line);
            if (*p == '[') {
                general = strncasecmp(p, "[GENERAL]", 9) == 0;
                wheel = -1;
                for (c = 0; c < 4; c++) {
                    size_t n = strlen(k_wheel_sections[c]);
                    if (strncasecmp(p + 1, k_wheel_sections[c], n) == 0 && p[1 + n] == ']') {
                        wheel = c;
                    }
                }
                continue;
            }
            if (comment_line(p)) {
                continue;
            }
            if (general) {
                line_key(p, "DamageFile", damage, sizeof(damage));
            }
            if (wheel >= 0 && strncasecmp(p, "BrakeGlow", 9) == 0 && parse_floats(p, "BrakeGlow", v, 2) && v[1] > v[0]) {
                g_glow_range[wheel][0] = v[0];
                g_glow_range[wheel][1] = v[1];
            }
        }
    }
    free(text);
    text = 0;
    if (damage[0]) {
        /* A file the HDV names (spec_shared 1.1.2): from the HDV's folder up to VehiclesDir, ".INI" added without a
           dot; not from the VEH's folder. */
        char vrel[96], vabs[PATH_CAP], hdv_dir[PATH_CAP];
        parent_of(path, hdv_dir, sizeof(hdv_dir));
        vehicles_dir(vrel, sizeof(vrel));
        if (g_root[0] && resolve_from(g_root, vrel, vabs, sizeof(vabs)) && veh_ref_find(hdv_dir, vabs, damage, ".INI", path, sizeof(path)) &&
            read_file(path, &text, &size)) {
            parse_damage((char *)text);
            free(text);
        }
    }
}

/* Disc glow meshes sit in the tyre or spindle instance; otherwise the nearest wheel owns them. */
static void resolve_discs(void) {
    int p, v, c;
    for (p = 0; p < g_part_count; p++) {
        SpinPart *part = &g_parts[p];
        float at[3] = {0, 0, 0}, best = 1e18f;
        if (part->disc != -1) {
            continue;
        }
        if (part->corner >= 1 && part->corner <= 8) {
            part->disc = (part->corner - 1) % 4 + 1;
            continue;
        }
        for (v = 0; v < part->vcount; v++) {
            at[0] += part->verts[v * 8];
            at[1] += part->verts[v * 8 + 1];
            at[2] += part->verts[v * 8 + 2];
        }
        part->disc = 0;
        for (c = 0; c < 4 && part->vcount > 0; c++) {
            float dx, dy, dz, d;
            if (!g_wheel_found[c]) continue;
            dx = at[0] / (float)part->vcount - g_wheel_geom[c][0];
            dy = at[1] / (float)part->vcount - g_wheel_geom[c][1];
            dz = at[2] / (float)part->vcount - g_wheel_geom[c][2];
            d = dx * dx + dy * dy + dz * dz;
            if (d < best) {
                best = d;
                part->disc = c + 1;
            }
        }
    }
}

/* ~Beam Light's stencil (port choice; PORTING "Headlight beams as light (port choice)"): the beam as a light takes the
   projected picture's shape, its brightness held to 1 from 0.3 up (smoothstep 0 .. 0.3). Steepened three times after
   the GPU's filtering, the picture's own steps came out: the 5- and 6-bit end points of a DXT block (a brightness of
   0 .. 0.3 has 10 levels of red and blue, 19 of green, each a step of up to 0.15 of the stencil) and the 4 x 4 blocks,
   a staircase along the beam's edge, and the straight segments of the texels' bilinear filtering. So the stencil is
   made once at the load, from the picture as the file stores it (its first level decoded): the brightness max(r, g, b)
   low-passed by a box of the compression's block (4 texels) applied twice (a tent of 7 texels; the block's period and
   its harmonics removed, the edge widened by about a texel), then held to 1 from 0.3 up, in 8 bits, with its mips
   (read trilinear: the far beam no longer flickers at a grazing angle). The same rule for every picture, compressed or
   not. */
static unsigned beam_stencil(const char *file, const uint8_t *data, size_t size, const char *key) {
    Image img;
    float *m, *t, *u;
    uint8_t *rgba;
    int w, h, x, y, k, ok;
    double dev2 = 0.0;
    float dev_max = 0.0f;
    int band = 0;
    GlTex tex;
    char line[200];
    memset(&img, 0, sizeof(img));
    ok = size >= 4 && memcmp(data, "DDS ", 4) == 0 ? image_dds_decode(data, size, 0, &img) : image_decode_plain(file, data, size, &img);
    if (!ok || !img.rgba || img.width <= 0 || img.height <= 0) {
        image_free(&img);
        return 0;
    }
    w = img.width;
    h = img.height;
    m = malloc((size_t)w * (size_t)h * sizeof(float));
    t = malloc((size_t)w * (size_t)h * sizeof(float));
    u = malloc((size_t)w * (size_t)h * sizeof(float));
    rgba = malloc((size_t)w * (size_t)h * 4);
    if (!m || !t || !u || !rgba) {
        free(m);
        free(t);
        free(u);
        free(rgba);
        image_free(&img);
        return 0;
    }
    {
        /* the picture's brightness; and the mean colour of its lit texels (where the stencil is 1: 0.3 up), for
           ~Beam Colour From The Mod (beam_colour) */
        double sum[3] = {0.0, 0.0, 0.0};
        int lit = 0;
        for (k = 0; k < w * h; k++) {
            const uint8_t *p = img.rgba + (size_t)k * 4;
            int v = p[0] > p[1] ? p[0] : p[1];
            m[k] = (float)(v > p[2] ? v : p[2]) / 255.0f;
            if (m[k] >= 0.3f) {
                sum[0] += p[0];
                sum[1] += p[1];
                sum[2] += p[2];
                lit++;
            }
        }
        for (k = 0; k < 3; k++) g_proj.pic_mean[k] = lit ? (float)(sum[k] / (255.0 * lit)) : 0.0f;
        g_proj.pic_lit = lit;
    }
    image_free(&img);
    /* the tent (1 2 3 4 3 2 1) / 16 across, then down, the picture's edges clamped */
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            float s = 0.0f;
            int d;
            for (d = -3; d <= 3; d++) {
                int xx = x + d < 0 ? 0 : x + d >= w ? w - 1 : x + d;
                s += (float)(4 - (d < 0 ? -d : d)) * m[(size_t)y * (size_t)w + (size_t)xx];
            }
            t[(size_t)y * (size_t)w + (size_t)x] = s / 16.0f;
        }
    }
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            float s = 0.0f;
            int d;
            for (d = -3; d <= 3; d++) {
                int yy = y + d < 0 ? 0 : y + d >= h ? h - 1 : y + d;
                s += (float)(4 - (d < 0 ? -d : d)) * t[(size_t)yy * (size_t)w + (size_t)x];
            }
            u[(size_t)y * (size_t)w + (size_t)x] = s / 16.0f;
        }
    }
    for (k = 0; k < w * h; k++) {
        /* the stencil before (the picture's own brightness) and after, held to 1 from 0.3 up */
        float a = m[k] / 0.3f, b = u[k] / 0.3f;
        int v;
        a = a > 1.0f ? 1.0f : a;
        b = b > 1.0f ? 1.0f : b;
        m[k] = a * a * (3.0f - 2.0f * a);
        u[k] = b * b * (3.0f - 2.0f * b);
        v = (int)(u[k] * 255.0f + 0.5f);
        rgba[(size_t)k * 4] = rgba[(size_t)k * 4 + 1] = rgba[(size_t)k * 4 + 2] = (uint8_t)v;
        rgba[(size_t)k * 4 + 3] = 255;
    }
    /* Port tool: what the copy takes away along the beam's edge (where it rises, 0.02 to 0.98): the stencil the picture
       gave minus the copy, its root mean square and its largest (the staircase's steps). */
    for (k = 0; k < w * h; k++) {
        float d;
        if (!(u[k] > 0.02f && u[k] < 0.98f)) continue;
        d = fabsf(m[k] - u[k]);
        dev2 += (double)d * (double)d;
        if (d > dev_max) dev_max = d;
        band++;
    }
    free(m);
    free(t);
    free(u);
    tex = glview_upload_rgba_mips(rgba, w, h, 0, 1);
    free(rgba);
    snprintf(line, sizeof(line), "lamps: ~Beam Light's stencil of %s (%d x %d, %s): along its edge (%d texels) the picture's own differs from the copy by %.3f rms, %.3f at most",
             file, w, h, size >= 4 && memcmp(data, "DDS ", 4) == 0 ? "DDS" : "picture", band, band ? sqrt(dev2 / band) : 0.0, (double)dev_max);
    glview_log(line);
    return keep_tex(key, tex.tex);
}

/* How far a colour (read as sRGB) is from a grey, in the CIE 1976 u'v' chromaticity diagram: a white light's tolerance
   is about 0.006 (ANSI C78.377's Duv, about a 7-step MacAdam ellipse). */
static float tint_uv(const float c[3]) {
    float lin[3], X, Y, Z, d, u, v;
    int k;
    for (k = 0; k < 3; k++) lin[k] = c[k] <= 0.04045f ? c[k] / 12.92f : powf((c[k] + 0.055f) / 1.055f, 2.4f);
    X = 0.4124f * lin[0] + 0.3576f * lin[1] + 0.1805f * lin[2];
    Y = 0.2126f * lin[0] + 0.7152f * lin[1] + 0.0722f * lin[2];
    Z = 0.0193f * lin[0] + 0.1192f * lin[1] + 0.9505f * lin[2];
    d = X + 15.0f * Y + 3.0f * Z;
    if (!(d > 0.0f)) return 0.0f;
    u = 4.0f * X / d - 0.19784f;
    v = 9.0f * Y / d - 0.46832f;
    return sqrtf(u * u + v * v);
}

/* The mean colour of a glow's "on" file (beam_colour): its lit texels' (0.3 up), weighted by their alpha, x its
   material's emissive colour; the weight summed in *w. */
static void glow_mean(const LampGlow *g, double sum[3], double *w) {
    char base[64], stem[80], files[2][224], ext[16] = "";
    char *dot;
    int n, t;
    str_copy(base, sizeof(base), g->tex);
    dot = strrchr(base, '.');
    if (dot) {
        str_copy(ext, sizeof(ext), dot);
        *dot = 0;
    }
    snprintf(stem, sizeof(stem), "%s%02d", base, g->file);
    n = texture_files(stem, ext, files);
    for (t = 0; t < n; t++) {
        uint8_t *data = 0;
        size_t size = 0;
        Image img;
        int ok, k;
        if (!pull_named(files[t], &data, &size)) continue;
        memset(&img, 0, sizeof(img));
        ok = size >= 4 && memcmp(data, "DDS ", 4) == 0 ? image_dds_decode(data, size, 0, &img) : image_decode_plain(files[t], data, size, &img);
        free(data);
        if (!ok || !img.rgba) {
            image_free(&img);
            continue;
        }
        for (k = 0; k < img.width * img.height; k++) {
            const uint8_t *p = img.rgba + (size_t)k * 4;
            int v = p[0] > p[1] ? p[0] : p[1];
            if ((v > p[2] ? v : p[2]) >= 77) {
                double a = p[3] / 255.0;
                int c;
                for (c = 0; c < 3; c++) sum[c] += a * p[c] / 255.0 * (g->emis[c] > 0.0f ? g->emis[c] : 1.0f);
                *w += a;
            }
        }
        image_free(&img);
        return;
    }
}

/* ~Beam Colour From The Mod (port choice; PORTING "Headlight beams as light (port choice)"): the colour of the car's
   beam light, read once at the load. The game's beam is its projector picture's colour laid on what it reaches (spec_phares
   6.5): the mod paints its lamps' colour there against the stock white HEADLIGHT1.DDS (HEADLIGHT3.DDS pale yellow,
   HEADLIGHT2.DDS a xenon's blue). The mean colour of the picture's lit texels (where its brightness is 0.3 or more, the
   stencil's lit area; beam_stencil) is a white when it lies within 0.006 of the grey in u'v' (tint_uv: HEADLIGHT1.DDS
   0.003): the lamps keep the warm white. Otherwise its tint (the mean over its own luminance: a grey 1, 1, 1) colours the
   warm white, as the picture's tint stands against the stock white picture in the game, and the result is brought back
   to the warm white's luminance (the lamps' intensity kept). The head lamps' glows (the materials switched with them,
   their "on" image x their emissive colour) are measured too, for the log only: their textures are the lamp's face as
   seen (a lens, a flare's halo), not the light on the road. */
static void beam_colour(void) {
    static const float k_warm[3] = {1.0f, 0.93f, 0.80f};
    double gs[3] = {0.0, 0.0, 0.0}, gw = 0.0;
    float glow[3] = {0.0f, 0.0f, 0.0f}, dp = 0.0f, dg = 0.0f, lw, lp;
    char line[320];
    int i, tinted;
    for (i = 0; i < 3; i++) g_proj.colour[i] = k_warm[i];
    for (i = 0; i < g_glow_n; i++) glow_mean(&g_glow[i], gs, &gw);
    if (gw > 0.0) {
        for (i = 0; i < 3; i++) glow[i] = (float)(gs[i] / gw);
        dg = tint_uv(glow);
    }
    if (g_proj.pic_lit > 0) dp = tint_uv(g_proj.pic_mean);
    lw = 0.2126f * k_warm[0] + 0.7152f * k_warm[1] + 0.0722f * k_warm[2];
    lp = 0.2126f * g_proj.pic_mean[0] + 0.7152f * g_proj.pic_mean[1] + 0.0722f * g_proj.pic_mean[2];
    tinted = port_on(PORT_BEAM_COLOUR) && g_proj.pic_lit > 0 && dp > 0.006f && lp > 0.0f;
    if (tinted) {
        float c[3], lc;
        for (i = 0; i < 3; i++) c[i] = k_warm[i] * g_proj.pic_mean[i] / lp;
        lc = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
        for (i = 0; i < 3; i++) g_proj.colour[i] = lc > 0.0f ? c[i] * lw / lc : k_warm[i];
    }
    snprintf(line, sizeof(line),
             "lamps: colour %.3f %.3f %.3f (%s): the picture's lit texels %.3f %.3f %.3f (%d texels, %.4f from the grey in u'v'), the "
             "glows' %.3f %.3f %.3f (%d files, %.4f)",
             (double)g_proj.colour[0], (double)g_proj.colour[1], (double)g_proj.colour[2], tinted ? "the warm white tinted as the picture" : "the warm white",
             (double)g_proj.pic_mean[0], (double)g_proj.pic_mean[1], (double)g_proj.pic_mean[2], g_proj.pic_lit, (double)dp,
             (double)glow[0], (double)glow[1], (double)glow[2], g_glow_n, (double)dg);
    glview_log(line);
}

/* The projector's picture as the game makes it (spec_phares 14, read to its end on 27 November 2026; sub_5E7FD0,
   sub_5D1B20, sub_5D0FD0, sub_5D0A40): a stage of one level, keyed (flag 0x80: its magenta and opaque black texels made
   transparent black, a picture only), its key word 0, type 1. One level: the detail's reduction never runs on it (its
   loop needs two levels or more), whatever Texture Detail or the car's detail. With Compressed Textures, a picture that
   is not DXT already (a 32-bit TGA) is made DXT5 (a 24-bit one DXT1) at its whole size, one level; without, the file's
   format. A DDS keeps its format, its first level (the pass samples without mips, 6.5). Clamped (repeat 0): its black
   edges end the beam (spec_phares 6.5). */
#define PROJ_STAGE_FLAGS 0x80u
static GlTex projector_texture(const char *file, const uint8_t *data, size_t size) {
    uint32_t key = image_stage_key(PROJ_STAGE_FLAGS, 1, 0);
    size_t n = 0;
    uint8_t *dds = glview_auto_dxt(file, data, size, PROJ_STAGE_FLAGS, 1, key, 0, 0, 0, 0, &n);
    GlTex tex;
    if (dds) {
        tex = glview_upload_encoded(file, dds, n, 0);
        free(dds);
        return tex;
    }
    return gfx_tex_file(file, data, size, 0, 0, 0, 1, glview_file_key(file, data, size, PROJ_STAGE_FLAGS, key, 0));
}

/* The scene's projector pictures by name (spec_materiaux_textures 2: one registry of textures by base name, the first
   creation serving every later stage that names it): the picture's size (the projection's half-texel, spec_phares 6.2)
   and, for ~Beam Light, what its stencil's copy read of it (beam_stencil: the lit texels' mean and count), kept beside
   the registry's entries "m:<name>#p" (the game's texture) and "m:<name>#ps" (the stencil) while a model holds them. */
typedef struct ProjPic {
    char name[80];
    int w, h;
    float mean[3];
    int lit;
} ProjPic;
static ProjPic g_projpic[128];
static int g_projpic_n;

static ProjPic *projpic_of(const char *name, int make) {
    int i;
    for (i = 0; i < g_projpic_n; i++) {
        if (strcasecmp(g_projpic[i].name, name) == 0) return &g_projpic[i];
    }
    if (!make) return 0;
    i = g_projpic_n < (int)(sizeof(g_projpic) / sizeof(g_projpic[0])) ? g_projpic_n++ : (int)(sizeof(g_projpic) / sizeof(g_projpic[0])) - 1;
    memset(&g_projpic[i], 0, sizeof(g_projpic[i]));
    str_copy(g_projpic[i].name, sizeof(g_projpic[i].name), name);
    return &g_projpic[i];
}

static void upload_projector(void) {
    char base[64], ext[16] = "", files[2][224], key[96], skey[96], id[80];
    char *dot;
    int t, n, light = port_value(PORT_BEAM_LIGHT) > 0.0f;
    ProjPic *pic;
    if (!g_proj.valid || !g_proj.texmap[0]) {
        return;
    }
    str_copy(base, sizeof(base), g_proj.texmap);
    dot = strrchr(base, '.');
    if (dot) {
        str_copy(ext, sizeof(ext), dot);
        *dot = 0;
    }
    /* A name already made by a model of the scene: its texture, never read again (spec_materiaux_textures 2.1). With
       ~Projector Per Car the picture's name is the file this car's window finds (the first candidate it holds: its
       archive and member, or its loose path), so a car whose picture differs keeps its own, and its colour. */
    n = texture_files(base, ext[0] ? ext : ".BMP", files);
    str_copy(id, sizeof(id), base);
    if (port_on(PORT_PROJECTOR_PER_CAR)) {
        for (t = 0; t < n; t++) {
            MasWhere where;
            if (mas_search_where(&g_search, files[t], &where)) {
                uint32_t hsh = 2166136261u;
                const char *s;
                for (s = where.path; *s; s++) hsh = (hsh ^ (uint8_t)tolower((unsigned char)*s)) * 16777619u;
                hsh = (hsh ^ (uint8_t)'|') * 16777619u;
                for (s = where.member; *s; s++) hsh = (hsh ^ (uint8_t)tolower((unsigned char)*s)) * 16777619u;
                snprintf(id, sizeof(id), "%.50s@%08x", base, (unsigned)hsh); /* the registry's keys hold 71 */
                break;
            }
        }
    }
    snprintf(key, sizeof(key), "m:%s#p", id);
    snprintf(skey, sizeof(skey), "m:%s#ps", id);
    str_tolower(key);
    str_tolower(skey);
    pic = projpic_of(id, 0);
    if (pic && (g_proj.tex = cached_tex(key)) != 0) {
        g_proj.tex_w = pic->w;
        g_proj.tex_h = pic->h;
        if (light && (g_proj.stencil = cached_tex(skey)) != 0) {
            memcpy(g_proj.pic_mean, pic->mean, sizeof(g_proj.pic_mean));
            g_proj.pic_lit = pic->lit;
        }
    }
    /* Else the file, looked for as any stage's texture (spec_modeles_voiture 5.1): <name>.DDS first, then the name with
       its own extension (.BMP when it has none: sub_5D77C0), nothing else. The ten GENs that name headlight1.tga with a
       HEADLIGHT1.TGA in their own MAS all find HEADLIGHT1.DDS first (their STEX.MAS); until 27 November 2026 the port
       read the name as written first, then .dds, .tga and .bmp, and showed their TGA. The candidates: files[], above. */
    for (t = 0; t < n && (!g_proj.tex || (light && !g_proj.stencil)); t++) {
        uint8_t *data = 0;
        size_t size = 0;
        if (pull_named(files[t], &data, &size)) {
            int had = g_proj.tex != 0;
            if (!had) {
                GlTex tex;
                /* The picture's size as stored (the projection's half-texel offset, spec_phares 6.2): DDS, TGA or BMP. */
                if (size >= 20 && memcmp(data, "DDS ", 4) == 0) {
                    g_proj.tex_h = (int)(data[12] | data[13] << 8 | data[14] << 16 | (uint32_t)data[15] << 24);
                    g_proj.tex_w = (int)(data[16] | data[17] << 8 | data[18] << 16 | (uint32_t)data[19] << 24);
                } else if (size >= 26 && data[0] == 'B' && data[1] == 'M') {
                    g_proj.tex_w = (int)(data[18] | data[19] << 8);
                    g_proj.tex_h = (int)(data[22] | data[23] << 8);
                } else if (size >= 18) {
                    g_proj.tex_w = (int)(data[12] | data[13] << 8);
                    g_proj.tex_h = (int)(data[14] | data[15] << 8);
                }
                tex = projector_texture(files[t], data, size);
                g_proj.tex = keep_tex(key, tex.tex);
                {
                    char line[200];
                    int dxt = image_auto_dxt_format(files[t], data, size);
                    snprintf(line, sizeof(line), "lamps: the projector's picture %s (%d x %d), as the game makes it: one level, keyed, %s", files[t],
                             g_proj.tex_w, g_proj.tex_h,
                             dxt == DDS_NONE ? "in its file's DXT format"
                             : settings_value("Compressed Textures", 1.0f) < 0.5f ? "its file's texels (Compressed Textures 0)"
                             : dxt == DDS_DXT5 ? "made DXT5 (Compressed Textures)"
                                               : "made DXT1 (Compressed Textures)");
                    glview_log(line);
                }
            }
            /* ~Beam Light's stencil, from the same bytes (beam_stencil). */
            if (light && !g_proj.stencil) {
                g_proj.stencil = beam_stencil(files[t], data, size, skey);
            }
            free(data);
            if (g_proj.tex && (pic = projpic_of(id, 1)) != 0 && !had) {
                pic->w = g_proj.tex_w;
                pic->h = g_proj.tex_h;
            }
            if (g_proj.stencil && pic) {
                memcpy(pic->mean, g_proj.pic_mean, sizeof(pic->mean));
                pic->lit = g_proj.pic_lit;
            }
        }
    }
    if (light) beam_colour();
}

/* The fixed blot of the model's shadow (spec_ombres 6.5): its file, clamped (its clear edges end it). */
static void upload_blot(void) {
    static const char *const exts[] = {"", ".dds", ".tga", ".bmp"};
    SpinModelShadow *s = &g_m->shadow;
    char base[64];
    char *dot;
    int t;
    if (!s->valid || !s->blot[0] || s->spec.blot) return;
    str_copy(base, sizeof(base), s->blot);
    dot = strrchr(base, '.');
    if (dot) *dot = 0;
    for (t = 0; t < 4 && !s->spec.blot; t++) {
        char file[72];
        uint8_t *data = 0;
        size_t size = 0;
        snprintf(file, sizeof(file), "%s%s", t ? base : s->blot, exts[t]);
        if (pull_named(file, &data, &size)) {
            s->spec.blot = upload_bytes("p:blot", file, data, size, 0);
            free(data);
        }
    }
}

static void rot_apply(const float rot[9], const float v[3], float out[3]) {
    int k;
    for (k = 0; k < 3; k++) out[k] = rot[k] * v[0] + rot[3 + k] * v[1] + rot[6 + k] * v[2];
}

/* Same side and far planes as the track batches of this track_draw. Not an occlusion test. */
static int sphere_visible(const float c[3], float r) {
    return track_sphere_visible(c, r);
}

static const RMat k_plain_mat = {.prog = -1, .bucket = 3, .cull = 1, .src = 2, .dst = 1, .uv_sets = 1};

/* The states of a part: its material's, or opaque single-sided without one. */
static const RMat *part_rmat(const SpinPart *part) {
    return part->mat >= 0 ? &g_mats[part->mat].r : &k_plain_mat;
}

/* Occlusion (port, occl.h): the part's box and its pieces' boxes and cones, from the vertices still at hand. A
   deformable part (the player's panels) may move each vertex by the damage file's largest limit: its boxes are grown
   by it and it has no cones. */
static int part_box_count(const SpinPart *part) {
    int n = (part->icount + OCCL_PIECE_IDX - 1) / OCCL_PIECE_IDX;
    if (part->occ || part->vbo || !part->verts || !part->indices || part->vcount <= 0 || part->icount < 3) return 0;
    return 1 + (n < 2 ? 0 : n);
}

/* Room for n boxes in the model's block, made in one step for all the parts of an upload (upload_parts); the parts that
   have their boxes already follow the block when it moves. 0 when the heap has no room. */
static int occ_room(int n) {
    OcclPiece *was = g_m->occ_store, *now;
    int p;
    if (n <= g_m->occ_cap) return 1;
    now = malloc((size_t)n * sizeof(OcclPiece));
    if (!now) return 0;
    if (g_m->occ_used > 0) memcpy(now, was, (size_t)g_m->occ_used * sizeof(OcclPiece));
    memset(now + g_m->occ_used, 0, (size_t)(n - g_m->occ_used) * sizeof(OcclPiece));
    for (p = 0; p < g_part_count; p++) {
        if (g_parts[p].occ) g_parts[p].occ = now + (g_parts[p].occ - was);
    }
    free(was);
    g_m->occ_store = now;
    g_m->occ_cap = n;
    return 1;
}

/* How far a part's vertices can move from their rest places with the deformation (spec_deformation): a mesh the game
   dents or a follower vertex by vertex, the largest limit; a rigid follower, the limit and its turn about the body's
   points (twice its size). 0 for a part that does not move. */
static float part_dent_grow(const SpinPart *part) {
    if (!part->dent) return 0.0f;
    if (part->dent == DENT_RIGID && part->dp) return g_max_limit + 2.0f * part->dp->r;
    return g_max_limit;
}

static void part_boxes(SpinPart *part) {
    int count = part_box_count(part), n = count - 1, p;
    float grow = part_dent_grow(part);
    int cone = !part->dent && part_rmat(part)->cull;
    if (!count) return;
    if (!occ_room(g_m->occ_used + count)) {
        g_occ_over++;
        return;
    }
    part->occ = g_m->occ_store + g_m->occ_used;
    g_m->occ_used += count;
    part->occ_n = n;
    part->occ_cones = 0;
    part->occ_emin = 1e30f;
    occl_piece_make(&part->occ[0], part->verts, 8 * sizeof(float), part->indices, part->icount, grow, 0);
    if (part->dash && cockpit_is_mirror(part->dash)) {
        /* Port tool (log.txt): the part of the rear view's picture this mirror shows. */
        float u0 = 1e30f, u1 = -1e30f, v0 = 1e30f, v1 = -1e30f;
        char line[160];
        int v;
        for (v = 0; v < part->vcount; v++) {
            const float *q = part->verts + (size_t)v * 8;
            if (q[6] < u0) u0 = q[6];
            if (q[6] > u1) u1 = q[6];
            if (q[7] < v0) v0 = q[7];
            if (q[7] > v1) v1 = q[7];
        }
        snprintf(line, sizeof(line), "rear view: a mirror of %d triangles shows u %.3f..%.3f, v %.3f..%.3f of its picture", part->icount / 3, u0, u1, v0,
                 v1);
        glview_log(line);
    }
    for (p = 0; p < n; p++) {
        int i0 = p * OCCL_PIECE_IDX, c = i0 + OCCL_PIECE_IDX < part->icount ? OCCL_PIECE_IDX : part->icount - i0;
        const OcclPiece *pc = &part->occ[1 + p];
        int k;
        occl_piece_make(&part->occ[1 + p], part->verts, 8 * sizeof(float), part->indices + i0, c, grow, cone);
        if (pc->cone.cut != 255) part->occ_cones++;
        for (k = 0; k < 3; k++) {
            if (pc->e[k] < part->occ_emin) part->occ_emin = pc->e[k];
        }
    }
}

/* The part's vertices in its material's layout (shaders.c rvert_write): position, normal, colour, uv pairs, tangents. */
static uint8_t *part_vertices(const SpinPart *part, size_t *bytes) {
    const RMat *r = part_rmat(part);
    GmtPrim prim;
    uint8_t *out;
    memset(&prim, 0, sizeof(prim));
    prim.verts = part->verts;
    prim.vcount = part->vcount;
    prim.uv4 = part->uv4;
    prim.colors = part->colors;
    prim.bump = part->bump;
    *bytes = (size_t)part->vcount * (size_t)rvert_stride(r);
    out = xmalloc(*bytes);
    rvert_write(&prim, r, 0, out);
    return out;
}

/* ---- The suspension pulled with the wheels (spec_circuits 11.4; vehgfx.cpp: sub_58F0A0 reads the damage file's
   xxSuspIns and xxSuspConn, sub_58B9E0 prepares at the load, sub_58BF10 pulls at each frame) ----
   For each wheel, the instance its SuspIns names, else SUSPENSION (then only the vertices nearest that wheel, of the
   four tyres' places): of its meshes the last one of LODIn 0 (none: "Disabling suspension deformation"). Each vertex
   takes a weight from its |x| in car space: 0 at the inner point, 1 at the outer one, the points SuspConn's fractions
   of the span of |x| over the wheel's vertices (both 0 without the key: no pull). At each frame the vertex goes to its
   rigid copy carried by the wheel (sub_58BF10: its offset from the wheel's place at the load, turned about z by the
   carrier's camber, then put at the wheel's place of now in x and y, z kept), by its weight: v + w (d + (R - I) q),
   d the wheel's move, q the offset, R the turn that takes the up axis to the carrier's up in the x-y plane (the game's
   matrix of the record's +260 / +272, the spindle's orientation). On the AI's model the spindle only steers (sub_588D50):
   no turn. */
static short dv_find(const char *name);
static int g_dv_mode;
static int g_draw_id;
static float g_susp_d[4][2];
static float g_susp_u[4][2]; /* the carrier's up in the x-y plane, unit: (0, 1) without a turn */
static float g_susp_h[4][3]; /* ~Hub Damage: the moved hub's shift along the car, toe, camber (0: the game's pull) */
static unsigned g_susp_mask;
static int g_susp_live, g_susp_replay, g_susp_cockpit_cam;
static unsigned g_susp_pulls;

static int susp_nearest(const float *p) {
    int k, best = 0;
    float bd = 3.4e38f;
    for (k = 0; k < 4; k++) {
        float dx, dy, dz, d;
        if (!g_wheel_found[k]) continue;
        dx = p[0] - g_wheel_geom[k][0];
        dy = p[1] - g_wheel_geom[k][1];
        dz = p[2] - g_wheel_geom[k][2];
        d = dx * dx + dy * dy + dz * dz;
        if (d < bd) {
            bd = d;
            best = k;
        }
    }
    return best;
}

static SuspPart *susp_entry(int p) {
    SpinPart *part = &g_parts[p];
    SuspPart *s;
    size_t bytes;
    int v;
    if (part->susp) return &g_m->susp[part->susp - 1];
    s = realloc(g_m->susp, (size_t)(g_m->susp_n + 1) * sizeof(SuspPart));
    if (!s) return 0;
    g_m->susp = s;
    s = &g_m->susp[g_m->susp_n];
    memset(s, 0, sizeof(*s));
    s->part = p;
    s->vcount = part->vcount;
    s->stride = rvert_stride(part_rmat(part));
    s->bytes = part_vertices(part, &bytes);
    s->w = malloc((size_t)part->vcount * sizeof(float));
    s->wheel = malloc((size_t)part->vcount);
    if (!s->bytes || !s->w || !s->wheel) {
        free(s->bytes);
        free(s->w);
        free(s->wheel);
        return 0;
    }
    for (v = 0; v < part->vcount; v++) {
        s->w[v] = 0.0f;
        s->wheel[v] = -1;
    }
    part->susp = (int16_t)(++g_m->susp_n);
    return s;
}

/* The port's animated pit crew (~Pit Crew Car Kind; not the game's: rFactor 1 has no key telling an open-wheeler from a
   closed car, PORTING "The animated crew's props, carried wheels, departure and filler"): a vertical ray from 2 cm above
   each front tyre's top (its centre and radius, the wheel's measure) up 0.8 m, against the triangles of the body's parts
   (every part but the wheels and spindles, the scene's and the far LODs): a hit is a body over the wheel. No hit over
   either front tyre: an open-wheeler. Also the body's half width, slice by slice along the car, above the front tyres'
   tops (where an open-wheeler's sidepods are not): the side of the chassis by the driver, for the fuel man. */
static void car_kind_keep(void);
static void car_kind_measure(const char *veh_path) {
    int c, p, t, k, hit[2] = {0, 0};
    float top = -1e30f, zlo = 1e30f, zhi = -1e30f;
    char who[160] = "";
    char line[PATH_CAP + 160];
    const char *name = strrchr(veh_path ? veh_path : "", '/');
    g_m->kind = -1;
    for (k = 0; k < CAR_SLICES; k++) {
        for (t = 0; t < CAR_LAYERS; t++) g_m->body_hw[k][t] = -1.0f;
        for (t = 0; t < CAR_BINS; t++) g_m->body_top[k][t] = -1e30f;
    }
    if (!g_wheel_found[0] || !g_wheel_found[1]) {
        snprintf(line, sizeof(line), "spin: car kind (pit crew): %s: front tyres not found, not measured", name ? name + 1 : veh_path);
        glview_log(line);
        car_kind_keep();
        return;
    }
    for (c = 0; c < 2; c++) {
        float t2 = g_wheel_geom[c][1] + g_wheel_geom[c][3];
        if (t2 > top) top = t2;
    }
    for (k = 0; k < 3; k++) {
        g_m->box_lo[k] = 1e30f;
        g_m->box_hi[k] = -1e30f;
    }
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        int v;
        if (part->scene || !part->verts || part->vcount <= 0 || part->lod_in > 0.0f) continue;
        for (v = 0; v < part->vcount; v++) {
            const float *q = part->verts + (size_t)v * 8;
            for (k = 0; k < 3; k++) {
                if (q[k] < g_m->box_lo[k]) g_m->box_lo[k] = q[k];
                if (q[k] > g_m->box_hi[k]) g_m->box_hi[k] = q[k];
            }
        }
        if (part->corner) continue;
        for (v = 0; v < part->vcount; v++) {
            float z = part->verts[(size_t)v * 8 + 2];
            if (z < zlo) zlo = z;
            if (z > zhi) zhi = z;
        }
    }
    g_m->body_z0 = zlo;
    g_m->body_y0 = top;
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        int v;
        if (part->corner || part->scene || !part->verts || part->vcount <= 0 || part->lod_in > 0.0f) continue;
        for (v = 0; v < part->vcount; v++) {
            const float *q = part->verts + (size_t)v * 8;
            int h = (int)((q[1] - top) / 0.1f), b = (int)(fabsf(q[0]) / 0.05f);
            k = (int)((q[2] - zlo) / 0.1f);
            if (k >= 0 && k < CAR_SLICES && b < CAR_BINS && q[1] > g_m->body_top[k][b]) g_m->body_top[k][b] = q[1];
            if (q[1] < top || h >= CAR_LAYERS) continue;
            if (k >= 0 && k < CAR_SLICES && fabsf(q[0]) > g_m->body_hw[k][h]) g_m->body_hw[k][h] = fabsf(q[0]);
        }
        if (!part->indices) continue;
        for (c = 0; c < 2; c++) {
            const float *g = g_wheel_geom[c];
            float x = g[0], z = g[2], y0 = g[1] + g[3] + 0.02f, y1 = y0 + 0.8f;
            if (hit[c]) continue;
            for (t = 0; t + 2 < part->icount && !hit[c]; t += 3) {
                const float *a = part->verts + (size_t)part->indices[t] * 8, *b = part->verts + (size_t)part->indices[t + 1] * 8,
                            *d = part->verts + (size_t)part->indices[t + 2] * 8;
                float e1x = b[0] - a[0], e1z = b[2] - a[2], e2x = d[0] - a[0], e2z = d[2] - a[2], den = e1x * e2z - e2x * e1z, u, w, y;
                if (fabsf(den) < 1e-9f) continue;
                u = ((x - a[0]) * e2z - e2x * (z - a[2])) / den;
                w = (e1x * (z - a[2]) - (x - a[0]) * e1z) / den;
                if (u < 0 || w < 0 || u + w > 1) continue;
                y = a[1] + u * (b[1] - a[1]) + w * (d[1] - a[1]);
                if (y >= y0 && y <= y1) {
                    hit[c] = 1;
                    if (!who[0] && part->instance >= 0 && part->instance < g_inst_count)
                        snprintf(who, sizeof(who), "%s at %.2f m (mesh %d, sphere %.2f %.2f %.2f r %.2f, %d triangles)", g_inst[part->instance].name, y,
                                 part->mesh_no, part->mesh_c[0], part->mesh_c[1], part->mesh_c[2], part->mesh_r, part->icount / 3);
                }
            }
        }
    }
    g_m->kind = !hit[0] && !hit[1];
    snprintf(line, sizeof(line), "spin: car kind (pit crew): %s: body over the front tyres LF %s RF %s%s%s: %s (tyre tops %.2f m, LF tyre at %.2f %.2f %.2f r %.2f, body %.2f to %.2f m along)",
             name ? name + 1 : veh_path, hit[0] ? "yes" : "no", hit[1] ? "yes" : "no", who[0] ? ", first " : "", who,
             g_m->kind ? "open wheels" : "closed wheels", top, g_wheel_geom[0][0], g_wheel_geom[0][1], g_wheel_geom[0][2], g_wheel_geom[0][3], zlo, zhi);
    glview_log(line);
    car_kind_keep();
}

/* The player's car's measure, kept apart from its model (the model swaps its race and showroom variants). */
static struct {
    int kind;
    float z0, y0, hw[CAR_SLICES][CAR_LAYERS];
    float top[CAR_SLICES][CAR_BINS];
    float lo[3], hi[3];
} g_player_kind = {-1, 0, 0, {{0}}, {{0}}, {0, 0, 0}, {0, 0, 0}};

static void car_kind_keep(void) {
    if (g_body_load) return;
    g_player_kind.kind = g_m->kind;
    g_player_kind.z0 = g_m->body_z0;
    g_player_kind.y0 = g_m->body_y0;
    memcpy(g_player_kind.hw, g_m->body_hw, sizeof(g_player_kind.hw));
    memcpy(g_player_kind.top, g_m->body_top, sizeof(g_player_kind.top));
    memcpy(g_player_kind.lo, g_m->box_lo, sizeof(g_player_kind.lo));
    memcpy(g_player_kind.hi, g_m->box_hi, sizeof(g_player_kind.hi));
}

/* A car's measure for the crew: the player's (kept apart, above), or an opponent model's own (its race model stays
   loaded through the session; an opponent model of the player's GEN reads the player's, as the wheels do). */
typedef struct KindView {
    int kind;
    float z0, y0;
    const float (*hw)[CAR_LAYERS];
    const float (*top)[CAR_BINS];
    const float *lo, *hi;
} KindView;

static const SpinModel *body_model(int id);
static int physics_body(int body);

static void kind_view(int body, KindView *v) {
    const SpinModel *m = body ? body_model(physics_body(body)) : 0;
    if (!m || m == g_models[0]) {
        v->kind = g_player_kind.kind;
        v->z0 = g_player_kind.z0;
        v->y0 = g_player_kind.y0;
        v->hw = (const float (*)[CAR_LAYERS])g_player_kind.hw;
        v->top = (const float (*)[CAR_BINS])g_player_kind.top;
        v->lo = g_player_kind.lo;
        v->hi = g_player_kind.hi;
        return;
    }
    v->kind = m->kind;
    v->z0 = m->body_z0;
    v->y0 = m->body_y0;
    v->hw = (const float (*)[CAR_LAYERS])m->body_hw;
    v->top = (const float (*)[CAR_BINS])m->body_top;
    v->lo = m->box_lo;
    v->hi = m->box_hi;
}

int spin_body_car_box(int body, float lo[3], float hi[3]) {
    KindView v;
    kind_view(body, &v);
    if (v.kind < 0 || v.hi[0] < v.lo[0]) return 0;
    memcpy(lo, v.lo, 3 * sizeof(float));
    memcpy(hi, v.hi, 3 * sizeof(float));
    return 1;
}

int spin_car_box(float lo[3], float hi[3]) {
    return spin_body_car_box(0, lo, hi);
}

float spin_body_top_of(int body, float z, float x0, float x1) {
    KindView v;
    int k, b, b0 = (int)(x0 / 0.05f), b1 = (int)(x1 / 0.05f);
    float y = -1e30f;
    kind_view(body, &v);
    k = (int)((z - v.z0) / 0.1f);
    if (v.kind < 0 || k < 0 || k >= CAR_SLICES) return y;
    if (b0 < 0) b0 = 0;
    for (b = b0; b <= b1 && b < CAR_BINS; b++) {
        if (v.top[k][b] > y) y = v.top[k][b];
    }
    return y;
}

float spin_body_top(float z, float x0, float x1) {
    return spin_body_top_of(0, z, x0, x1);
}

float spin_body_side_of(int body, float z) {
    KindView v;
    int k, h;
    float w = -1.0f;
    kind_view(body, &v);
    k = (int)((z - v.z0) / 0.1f);
    if (v.kind < 0 || k < 0 || k >= CAR_SLICES) return w;
    for (h = 0; h < CAR_LAYERS; h++) {
        if (v.hw[k][h] > w) w = v.hw[k][h];
    }
    return w;
}

float spin_body_side(float z) {
    return spin_body_side_of(0, z);
}

int spin_body_car_kind(int body) {
    KindView v;
    kind_view(body, &v);
    return v.kind;
}

int spin_car_kind(void) {
    return g_player_kind.kind;
}

float spin_body_half_width_of(int body, float z, float y, char *profile, size_t cap) {
    KindView v;
    int k, h;
    float w = -1.0f;
    if (profile && cap) profile[0] = 0;
    kind_view(body, &v);
    if (v.kind < 0) return -1.0f;
    k = (int)((z - v.z0) / 0.1f);
    if (k < 0 || k >= CAR_SLICES) return -1.0f;
    for (h = 0; h < CAR_LAYERS; h++) {
        float yh = v.y0 + 0.1f * (float)h;
        if (profile && cap) {
            size_t n = strlen(profile);
            snprintf(profile + n, cap - n, "%s%.1f:%.2f", h ? " " : "", yh, v.hw[k][h]);
        }
        if (yh + 0.1f > y && v.hw[k][h] > w) w = v.hw[k][h];
    }
    return w;
}

float spin_body_half_width(float z, float y, char *profile, size_t cap) {
    return spin_body_half_width_of(0, z, y, profile, cap);
}

static void susp_prepare(void) {
    char line[160];
    short all = dv_find("SUSPENSION");
    int k, p, v;
    susp_free(g_m);
    /* Disabled: suspension vertex pulling causes stretched/rotated arms on some mods. */
    g_m->susp_n = 0;
    return;
    for (k = 0; k < 4; k++) {
        short inst = dv_find(g_m->susp_ins[k]);
        int whole = inst >= 0, mesh = -1;
        float lo = 3.4e38f, hi = -3.4e38f, a, b;
        if (!whole) {
            if (all < 0) continue;
            inst = all;
        }
        for (p = 0; p < g_part_count; p++) {
            const SpinPart *part = &g_parts[p];
            if (part->instance == inst && !part->scene && part->lod_in == 0.0f) mesh = part->mesh_no;
        }
        if (mesh < 0) {
            snprintf(line, sizeof(line), "spin: %s: Disabling suspension deformation because instance has no mesh with an LOD switch in of 0.0",
                     g_inst[inst].name);
            glview_log(line);
            if (!whole) all = -1;
            continue;
        }
        for (p = 0; p < g_part_count; p++) {
            const SpinPart *part = &g_parts[p];
            if (part->instance != inst || part->mesh_no != mesh || part->scene || !part->verts) continue;
            for (v = 0; v < part->vcount; v++) {
                const float *s = part->verts + (size_t)v * 8;
                float ax = fabsf(s[0]);
                if (!whole && susp_nearest(s) != k) continue;
                if (ax < lo) lo = ax;
                if (ax > hi) hi = ax;
            }
        }
        if (!(hi >= lo)) continue;
        a = lo + g_m->susp_conn[k][0] * (hi - lo);
        b = lo + g_m->susp_conn[k][1] * (hi - lo);
        for (p = 0; p < g_part_count; p++) {
            const SpinPart *part = &g_parts[p];
            SuspPart *s;
            if (part->instance != inst || part->mesh_no != mesh || part->scene || !part->verts || part->vcount <= 0) continue;
            s = susp_entry(p);
            if (!s) continue;
            for (v = 0; v < part->vcount; v++) {
                const float *q = part->verts + (size_t)v * 8;
                float w;
                if (!whole && susp_nearest(q) != k) continue;
                w = b <= a ? 0.0f : (fabsf(q[0]) - a) / (b - a);
                s->w[v] = w < 0.0f ? 0.0f : w > 1.0f ? 1.0f : w;
                s->wheel[v] = (int8_t)k;
            }
        }
    }
    if (g_m->susp_n) {
        int n = 0;
        for (k = 0; k < g_m->susp_n; k++) n += g_m->susp[k].vcount;
        snprintf(line, sizeof(line), "spin: suspension pulled with the wheels: %d parts, %d vertices (FL %s, FR %s, RL %s, RR %s)", g_m->susp_n, n,
                 g_m->susp_ins[0][0] ? g_m->susp_ins[0] : "SUSPENSION", g_m->susp_ins[1][0] ? g_m->susp_ins[1] : "SUSPENSION",
                 g_m->susp_ins[2][0] ? g_m->susp_ins[2] : "SUSPENSION", g_m->susp_ins[3][0] ? g_m->susp_ins[3] : "SUSPENSION");
        glview_log(line);
    }
}

/* At the start of a car's draw (sub_58D890's conditions): the watched car with Player Detail 1 or more, or any car
   during a replay, within 50 m of the camera on the ground (and 400 m: the frame's animated parts), not when the view is a
   cockpit and the car's front wheels are not drawn there; the wheels its display mode animates (outside the four, cockpit
   the front two, TV cockpit the four with Shadows In TV Cockpit, else the front two), each while its tyre is on. */
/* The pull a car's suspension keeps (sub_58BF10 writes the vertices of the car's own mesh only while sub_58D890's
   conditions hold, for the wheels its display mode pulls whose tyre is there; the mesh keeps its last shape otherwise):
   per wheel, the wheel's place and the carrier's turn it was last pulled with, and the wheels ever pulled (a wheel never
   pulled stays at rest). One per car drawn with the model (its draw id + 2), made at its first draw. */
typedef struct SuspCar {
    float d[4][2], u[4][2];
    float h[4][3]; /* ~Hub Damage: the hub's shift along the car, its toe and camber it was last pulled with */
    unsigned have;
} SuspCar;

static SuspCar *susp_car(void) {
    SpinModel *m = g_m;
    int slot = g_draw_id + 2, s;
    if (slot < 0) slot = 0;
    if (slot >= m->susp_cars) {
        int n = slot + 1 > 2 * m->susp_cars ? slot + 1 : 2 * m->susp_cars;
        SuspCar *c = realloc(m->susp_car, (size_t)n * sizeof(SuspCar));
        if (!c) return 0;
        for (s = m->susp_cars; s < n; s++) memset(&c[s], 0, sizeof(SuspCar));
        m->susp_car = c;
        m->susp_cars = n;
    }
    return &m->susp_car[slot];
}

static void susp_begin(const float pos[3], const SpinWheels *wheels) {
    float d2 = 0.0f;
    int mode, k;
    SuspCar *c;
    g_susp_live = 0;
    if (!g_m->susp_n || g_piece_only >= 0 || !wheels || !(c = susp_car())) return;
    if (g_cam_valid) {
        float dx = g_cam_eye[0] - pos[0], dz = g_cam_eye[2] - pos[2];
        d2 = dx * dx + dz * dz;
    }
    if (d2 < 160000.0f && !(g_susp_cockpit_cam && !(settings_value("Wheels Visible In Cockpit", 1.0f) != 0.0f && g_front_in_cockpit)) &&
        ((g_watched && settings_value("Player Detail", 3.0f) >= 1.0f) || g_susp_replay) && d2 < 2500.0f) {
        unsigned mask;
        mode = g_dv_mode >= 0 ? g_dv_mode : 0;
        mask = mode == 0 ? 15u : mode == 1 ? 3u : mode == 2 ? (settings_value("Shadows In TV Cockpit", 0.0f) != 0.0f ? 15u : 3u) : 0u;
        for (k = 0; k < 4; k++) {
            float ux = 0.0f, uy = 1.0f, n;
            if (!(mask & (1u << k)) || (g_gone_mask & (1u << k))) continue;
            c->d[k][0] = wheels->offset[k][0];
            c->d[k][1] = wheels->offset[k][1];
            /* The game builds the turn from the spindle's matrix (its up axis in the x-y plane, the identity when both
               are 0); on the full physics the carrier's up of now (static camber included). */
            if (wheels->full && (n = sqrtf(wheels->up[k][0] * wheels->up[k][0] + wheels->up[k][1] * wheels->up[k][1])) > 0.0f) {
                ux = wheels->up[k][0] / n;
                uy = wheels->up[k][1] / n;
            }
            c->u[k][0] = ux;
            c->u[k][1] = uy;
            c->h[k][0] = wheels->hub_z[k];
            c->h[k][1] = wheels->hub_toe[k];
            c->h[k][2] = wheels->hub_cam[k];
            c->have |= 1u << k;
        }
    }
    memcpy(g_susp_d, c->d, sizeof(g_susp_d));
    memcpy(g_susp_u, c->u, sizeof(g_susp_u));
    memcpy(g_susp_h, c->h, sizeof(g_susp_h));
    g_susp_mask = c->have;
    g_susp_live = c->have != 0;
}

/* The buffer the part is drawn from in this car's draw: a block of its pulled vertices (made at the car's first draw of
   the frame, kept for its other views), 0 when there is none. */
static unsigned susp_vbo(SpinPart *part) {
    SuspPart *s = &g_m->susp[part->susp - 1];
    unsigned frame = glview_frame_number();
    int k, slot = -1, v;
    size_t size = (size_t)s->vcount * (size_t)s->stride;
    uint8_t *dst;
    for (k = 0; k < s->ring; k++) {
        if (s->vbo[k] && s->frame[k] == frame && s->car[k] == g_draw_id) return s->vbo[k];
    }
    for (k = 0; k < s->ring && slot < 0; k++) {
        int at = (s->next + k) % s->ring;
        if (!s->vbo[at] || frame - s->frame[at] >= 3u) slot = at;
    }
    if (slot < 0) {
        /* Every block is the GPU's: the ring grows (no cap on the cars pulled in one frame, as the game). */
        int grown = s->ring + SUSP_RING;
        unsigned *vbo = realloc(s->vbo, (size_t)grown * sizeof(unsigned));
        void **blk = vbo ? realloc(s->blk, (size_t)grown * sizeof(void *)) : 0;
        unsigned *fr = blk ? realloc(s->frame, (size_t)grown * sizeof(unsigned)) : 0;
        int *car = fr ? realloc(s->car, (size_t)grown * sizeof(int)) : 0;
        if (vbo) s->vbo = vbo;
        if (blk) s->blk = blk;
        if (fr) s->frame = fr;
        if (!car) return 0;
        s->car = car;
        for (k = s->ring; k < grown; k++) {
            s->vbo[k] = 0;
            s->blk[k] = 0;
            s->frame[k] = 0;
            s->car[k] = -1;
        }
        slot = s->ring;
        s->ring = grown;
    }
    if (!s->blk[slot]) {
        s->blk[slot] = gfx_block_alloc(size, "pulled suspension");
        if (!s->blk[slot]) return 0;
        s->vbo[slot] = gfx_buf_new();
        gfx_buf_block(GFX_VERTICES, s->vbo[slot], s->blk[slot]);
    }
    s->next = (slot + 1) % s->ring;
    dst = s->blk[slot];
    if (part->verts && part->vcount == s->vcount) {
        /* A part the deformation moves keeps its CPU mesh: the car's shape of now (its copy, else the rest). */
        GmtPrim prim;
        memset(&prim, 0, sizeof(prim));
        prim.verts = (float *)dent_verts(dent_car_of(g_draw_id, 0), (int)(part - g_parts));
        prim.vcount = part->vcount;
        prim.uv4 = part->uv4;
        prim.colors = part->colors;
        prim.bump = part->bump;
        rvert_write(&prim, part_rmat(part), 0, dst);
    } else {
        memcpy(dst, s->bytes, size);
    }
    for (v = 0; v < s->vcount; v++) {
        int k2 = s->wheel[v];
        float *f;
        float qx, qy, ux, uy;
        if (k2 < 0 || !(g_susp_mask & (1u << k2)) || s->w[v] == 0.0f) continue;
        f = (float *)(dst + (size_t)v * (size_t)s->stride);
        /* q: its offset from the wheel's place at the load; R q - q: the camber's turn about z (R takes (0, 1) to u). */
        qx = f[0] - g_wheel_geom[k2][0];
        qy = f[1] - g_wheel_geom[k2][1];
        ux = g_susp_u[k2][0];
        uy = g_susp_u[k2][1];
        if (g_susp_h[k2][0] != 0.0f || g_susp_h[k2][1] != 0.0f || g_susp_h[k2][2] != 0.0f) {
            /* ~Hub Damage (port choice): the pulled part follows the moved hub, its turn (camber about z, then toe about y)
               before the carrier's, and its shift along the car; across and up the wheel's offset holds it already. */
            const float *hh = g_susp_h[k2];
            float qz = f[2] - g_wheel_geom[k2][2], cc = cosf(hh[2]), sc = sinf(hh[2]), ct = cosf(hh[1]), st = sinf(hh[1]);
            float ax = cc * qx - sc * qy, ay = sc * qx + cc * qy, bx = ct * ax + st * qz, bz = -st * ax + ct * qz;
            {
                float dx = s->w[v] * (g_susp_d[k2][0] + (uy * bx + ux * ay - qx));
                float dy = s->w[v] * (g_susp_d[k2][1] + (-ux * bx + uy * ay - qy));
                if (dx > 0.35f) dx = 0.35f; else if (dx < -0.35f) dx = -0.35f;
                if (dy > 0.35f) dy = 0.35f; else if (dy < -0.35f) dy = -0.35f;
                f[0] += dx;
                f[1] += dy;
            }
            f[2] += s->w[v] * (hh[0] + bz - qz);
            continue;
        }
        {
            float dx = s->w[v] * (g_susp_d[k2][0] + (uy * qx + ux * qy - qx));
            float dy = s->w[v] * (g_susp_d[k2][1] + (-ux * qx + uy * qy - qy));
            if (dx > 0.35f) dx = 0.35f; else if (dx < -0.35f) dx = -0.35f;
            if (dy > 0.35f) dy = 0.35f; else if (dy < -0.35f) dy = -0.35f;
            f[0] += dx;
            f[1] += dy;
        }
    }
    s->frame[slot] = frame;
    s->car[slot] = g_draw_id;
    g_susp_pulls++;
    return s->vbo[slot];
}

void spin_set_susp_frame(int replay, int cockpit_cam) {
    g_susp_replay = replay != 0;
    g_susp_cockpit_cam = cockpit_cam != 0;
}

unsigned spin_susp_pulls(void) {
    unsigned n = g_susp_pulls;
    g_susp_pulls = 0;
    return n;
}

/* ---- The deformation of the cars (spec_deformation; deform.h) ----
   The game dents the meshes of every DeformableInstance of every car (sub_58F0A0, sub_58A010, sub_58CF10, sub_58CD40,
   sub_58A830): each car's own scene, every LOD. The port's models are shared by the cars drawn with them: the model
   keeps each deformable part's rest (its CPU mesh: verts), each vertex's limit, the ForceFieldSpheres' vertices and the
   faces its normal is made from (DentPart); each car drawn with the model keeps its list of operations and, for each
   part a dent moved, its vertices and its own buffer (DentCar). An opponent model has its tables with ~Deform AI Cars
   only (their CPU meshes and their copies: a port choice of memory). */
struct DentCar {
    DeformList list;
    int parts;      /* the length of v and vbo: the model's parts when they were made */
    float **v;      /* each part's vertices as this car has them (8 floats: place, normal, map), 0 at rest */
    unsigned *vbo;  /* the buffer they are drawn from */
    struct SoftCar *soft; /* the port's soft pieces of this car (~Soft Pieces), 0 none */
};
static void soft_car_free(struct SoftCar *sc);
static void soft_model_free(SpinModel *m);

/* The face normal of the game's dent (sub_587C20 on the triangle's vertices in their order, as the hull's,
   spec_contact 16.2.1): (v2 - v0) x (v1 - v0) made unit, 0 when the triangle has no area. */
static void dent_face_normal(const float *a, const float *b, const float *c, float n[3]) {
    float e1[3], e2[3], len;
    int k;
    for (k = 0; k < 3; k++) {
        e1[k] = c[k] - a[k];
        e2[k] = b[k] - a[k];
    }
    n[0] = e1[1] * e2[2] - e1[2] * e2[1];
    n[1] = e1[2] * e2[0] - e1[0] * e2[2];
    n[2] = e1[0] * e2[1] - e1[1] * e2[0];
    len = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
    if (!(len > 0.0f)) {
        n[0] = n[1] = n[2] = 0.0f;
        return;
    }
    len = 1.0f / sqrtf(len);
    for (k = 0; k < 3; k++) n[k] *= len;
}

static void dent_part_free(DentPart *dp) {
    if (!dp) return;
    free(dp->lim2);
    free(dp->fat);
    free(dp->fv);
    free(dp->adj_at);
    free(dp->adj);
    free(dp->fref);
    free(dp->fw);
    free(dp);
}

/* Port tool (the log): the operations done, the buffers written, their time. */
static unsigned g_dent_ops, g_dent_uploads;
static uint64_t g_dent_us;

static void dent_car_drop(DentCar *dc) {
    int p;
    soft_car_free(dc->soft);
    dc->soft = 0;
    for (p = 0; p < dc->parts; p++) {
        if (dc->v) free(dc->v[p]);
        if (dc->vbo) gfx_buf_free(&dc->vbo[p]);
    }
    free(dc->v);
    free(dc->vbo);
    dc->v = 0;
    dc->vbo = 0;
    dc->parts = 0;
}

/* The model's deformation given back: the cars' copies and buffers, the parts' tables; lists: the cars' lists too. */
static void dent_model_free(SpinModel *m, int lists) {
    int c, p;
    for (c = 0; c < m->dcar_n; c++) dent_car_drop(&m->dcar[c]);
    if (lists) {
        free(m->dcar);
        m->dcar = 0;
        m->dcar_n = 0;
    }
    for (p = 0; p < m->part_count; p++) {
        dent_part_free(m->parts[p].dp);
        m->parts[p].dp = 0;
        m->parts[p].dent = DENT_NONE;
    }
    free(m->rig);
    m->rig = 0;
    m->rig_n = 0;
    m->dent_ok = 0;
    soft_model_free(m);
}

/* A deformable instance's origin, the one its faces are told outward from (sub_58A010 tests a face against the vertex's
   place in its instance's frame): the root's is the model's; a wing's or a DEBRIS's its centring (spec_contact 18.2,
   piece_finish); another's the same centring (sub_587D00 type 9: 0.3 the mean of its first mesh, 0.7 the centre of the
   box of its meshes of LODIn 0). */
static void dent_origin(int inst, short root, float o[3]) {
    float sum[3] = {0, 0, 0}, lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    int p, v, k, first = -1, n = 0, b;
    o[0] = o[1] = o[2] = 0.0f;
    if (inst == root) return;
    for (b = 4; b < PHYS_GONE_N; b++) {
        if (g_m->piece[b].inst == inst) {
            memcpy(o, g_inst[inst].pivot, 3 * sizeof(float));
            return;
        }
    }
    for (p = 0; p < g_part_count; p++) {
        if (g_parts[p].instance == inst && !g_parts[p].scene && (first < 0 || g_parts[p].mesh_no < first)) first = g_parts[p].mesh_no;
    }
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        if (part->instance != inst || part->scene || !part->verts) continue;
        for (v = 0; v < part->vcount; v++) {
            const float *q = part->verts + (size_t)v * 8;
            if (part->mesh_no == first) {
                for (k = 0; k < 3; k++) sum[k] += q[k];
                n++;
            }
            if (part->lod_in == 0.0f) {
                for (k = 0; k < 3; k++) {
                    if (q[k] < lo[k]) lo[k] = q[k];
                    if (q[k] > hi[k]) hi[k] = q[k];
                }
            }
        }
    }
    for (k = 0; k < 3; k++) {
        float box = hi[k] >= lo[k] ? 0.5f * (lo[k] + hi[k]) : 0.0f;
        o[k] = 0.3f * (n ? sum[k] / (float)n : 0.0f) + 0.7f * box;
    }
}

/* A vertex of a mesh in the grid of centimetre cells the faces look their corners up in (dent_faces). */
typedef struct DentRec {
    int64_t key;
    int part, v;
} DentRec;

static int64_t dent_cell_key(const float *q, int dx, int dy, int dz) {
    int64_t x = (int64_t)floorf(q[0] * 100.0f) + dx, y = (int64_t)floorf(q[1] * 100.0f) + dy, z = (int64_t)floorf(q[2] * 100.0f) + dz;
    return ((x & 0x1FFFFF) << 42) | ((y & 0x1FFFFF) << 21) | (z & 0x1FFFFF);
}

static int dent_rec_cmp(const void *a, const void *b) {
    const DentRec *x = a, *y = b;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    if (x->part != y->part) return x->part - y->part;
    return x->v - y->v;
}

/* Whether the part belongs to the mesh of the part g (same instance, same mesh) and takes normals' faces. */
static int dent_same_mesh(const SpinPart *part, const SpinPart *g) {
    return part->dent && part->dent != DENT_RIGID && part->instance == g->instance && part->mesh_no == g->mesh_no;
}

/* The faces each vertex's normal is made from after a dent (sub_58A010): for each face of its mesh (the parts g0 to g1
   of one instance's mesh), each vertex of the mesh within 5 mm of one of the face's corners takes the face when the
   face looks away from its instance's origin, unless a face of the same normal is already its, 7 faces at most. */
static void dent_faces(int g0, int g1, const float org[3]) {
    DentRec *rec;
    int nrec = 0, p, v, t, j;
    int *cnt, *base;
    int (*code)[7];
    float (*nrm)[7][3];
    const SpinPart *g = &g_parts[g0];
    for (p = g0; p < g1; p++) {
        if (dent_same_mesh(&g_parts[p], g)) nrec += g_parts[p].vcount;
    }
    if (nrec <= 0 || g1 > 4095) return;
    rec = malloc((size_t)nrec * sizeof(DentRec));
    base = malloc((size_t)(g1 - g0 + 1) * sizeof(int));
    cnt = calloc((size_t)nrec, sizeof(int));
    code = malloc((size_t)nrec * sizeof(*code));
    nrm = malloc((size_t)nrec * sizeof(*nrm));
    if (!rec || !base || !cnt || !code || !nrm) goto out;
    nrec = 0;
    for (p = g0; p < g1; p++) {
        const SpinPart *part = &g_parts[p];
        base[p - g0] = nrec;
        if (!dent_same_mesh(part, g)) continue;
        for (v = 0; v < part->vcount; v++) {
            rec[nrec].key = dent_cell_key(part->verts + (size_t)v * 8, 0, 0, 0);
            rec[nrec].part = p;
            rec[nrec].v = v;
            nrec++;
        }
    }
    base[g1 - g0] = nrec;
    qsort(rec, (size_t)nrec, sizeof(DentRec), dent_rec_cmp);
    for (p = g0; p < g1; p++) {
        const SpinPart *part = &g_parts[p];
        if (!dent_same_mesh(part, g) || !part->indices) continue;
        for (t = 0; t + 2 < part->icount; t += 3) {
            const float *c3[3];
            float n[3];
            for (j = 0; j < 3; j++) c3[j] = part->verts + (size_t)part->indices[t + j] * 8;
            dent_face_normal(c3[0], c3[1], c3[2], n);
            if (n[0] == 0.0f && n[1] == 0.0f && n[2] == 0.0f) continue;
            for (j = 0; j < 3; j++) {
                int dx, dy, dz;
                for (dx = -1; dx <= 1; dx++) {
                    for (dy = -1; dy <= 1; dy++) {
                        for (dz = -1; dz <= 1; dz++) {
                            int64_t key = dent_cell_key(c3[j], dx, dy, dz);
                            int lo = 0, hi = nrec, at;
                            while (lo < hi) {
                                int mid = (lo + hi) / 2;
                                if (rec[mid].key < key) lo = mid + 1;
                                else hi = mid;
                            }
                            for (at = lo; at < nrec && rec[at].key == key; at++) {
                                const float *q = g_parts[rec[at].part].verts + (size_t)rec[at].v * 8;
                                float e0 = q[0] - c3[j][0], e1 = q[1] - c3[j][1], e2 = q[2] - c3[j][2];
                                int r, k, same = 0;
                                if (!(e0 * e0 + e1 * e1 + e2 * e2 < 0.000025f)) continue;
                                if (!((q[0] - org[0]) * n[0] + (q[1] - org[1]) * n[1] + (q[2] - org[2]) * n[2] > 0.0f)) continue;
                                r = base[rec[at].part - g0] + rec[at].v;
                                if (cnt[r] >= 7) continue;
                                for (k = 0; k < cnt[r] && !same; k++) same = nrm[r][k][0] == n[0] && nrm[r][k][1] == n[1] && nrm[r][k][2] == n[2];
                                if (same) continue;
                                code[r][cnt[r]] = p << 20 | (t / 3);
                                memcpy(nrm[r][cnt[r]], n, sizeof(n));
                                cnt[r]++;
                            }
                        }
                    }
                }
            }
        }
    }
    for (p = g0; p < g1; p++) {
        SpinPart *part = &g_parts[p];
        DentPart *dp = part->dp;
        int n = 0, r0 = base[p - g0];
        if (!dp || !dent_same_mesh(part, g)) continue;
        for (v = 0; v < part->vcount; v++) n += cnt[r0 + v];
        dp->adj_at = malloc((size_t)(part->vcount + 1) * sizeof(int));
        dp->adj = malloc((size_t)(n > 0 ? n : 1) * sizeof(int));
        if (!dp->adj_at || !dp->adj) {
            free(dp->adj_at);
            free(dp->adj);
            dp->adj_at = dp->adj = 0;
            continue;
        }
        n = 0;
        for (v = 0; v < part->vcount; v++) {
            dp->adj_at[v] = n;
            for (j = 0; j < cnt[r0 + v]; j++) dp->adj[n++] = code[r0 + v][j];
        }
        dp->adj_at[part->vcount] = n;
    }
out:
    free(rec);
    free(base);
    free(cnt);
    free(code);
    free(nrm);
}

/* The part's rest sphere (the test of whether a dent can reach it). */
static void dent_bound(const SpinPart *part, DentPart *dp) {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    int v, k;
    for (v = 0; v < part->vcount; v++) {
        const float *q = part->verts + (size_t)v * 8;
        for (k = 0; k < 3; k++) {
            if (q[k] < lo[k]) lo[k] = q[k];
            if (q[k] > hi[k]) hi[k] = q[k];
        }
    }
    for (k = 0; k < 3; k++) dp->c[k] = 0.5f * (lo[k] + hi[k]);
    dp->r = 0.5f * sqrtf((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) + (hi[2] - lo[2]) * (hi[2] - lo[2]));
}

static void dent_follow_prepare(void);
static void dent_census_line(void);

/* The model's tables of the deformation (sub_58F0A0, sub_58A010): the instances the damage file's DeformableInstance
   names (SLOT: the root; another name: the instance of that whole name under the root), their parts' limits, force
   fields' vertices and normals' faces. */
static void dent_prepare(void) {
    char line[260];
    short root = dv_find("SLOT");
    int i, n, p, v, parts = 0, verts = 0, adj = 0, follow = 0, fverts = 0;
    unsigned bytes = 0;
    dent_model_free(g_m, 0);
    for (i = 0; i < g_inst_count; i++) g_inst[i].deform = 0;
    for (n = 0; n < g_deform_count; n++) {
        short in = dv_find(g_deform_names[n]);
        if (in >= 0) g_inst[in].deform = 1;
    }
    for (p = 0; p < g_part_count; p++) {
        SpinPart *part = &g_parts[p];
        DentPart *dp;
        if (part->scene || part->instance < 0 || !g_inst[part->instance].deform || part->vcount <= 0 || !part->verts) continue;
        dp = calloc(1, sizeof(DentPart));
        if (!dp) continue;
        dp->rig = -1;
        dp->lim2 = malloc((size_t)part->vcount * sizeof(float));
        if (!dp->lim2) {
            free(dp);
            continue;
        }
        for (v = 0; v < part->vcount; v++) dp->lim2[v] = deform_limit2(&g_m->dset, part->verts + (size_t)v * 8);
        if (deform_field_lists(&g_m->dset, part->verts, 8, dp->lim2, part->vcount, &dp->fat, &dp->fv) < 0) {
            dent_part_free(dp);
            continue;
        }
        dent_bound(part, dp);
        part->dp = dp;
        part->dent = DENT_GAME;
    }
    /* The port's followers of the body (port.h ~Lights Follow The Body, ~Parts Follow The Body). */
    dent_follow_prepare();
    /* The normals' faces, mesh by mesh (the parts of one instance's mesh follow each other in the load). */
    for (p = 0; p < g_part_count;) {
        int q = p + 1, any = 0, j;
        float org[3];
        while (q < g_part_count && g_parts[q].instance == g_parts[p].instance && g_parts[q].mesh_no == g_parts[p].mesh_no) q++;
        for (j = p; j < q; j++) any |= g_parts[j].dent == DENT_GAME || g_parts[j].dent == DENT_FLEX;
        if (any && g_parts[p].instance >= 0) {
            dent_origin(g_parts[p].instance, root, org);
            dent_faces(p, q, org);
        }
        p = q;
    }
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        const DentPart *dp = part->dp;
        if (!dp) continue;
        if (part->dent == DENT_GAME) {
            parts++;
            verts += part->vcount;
        } else {
            follow++;
            fverts += part->vcount;
        }
        if (dp->lim2) bytes += (unsigned)part->vcount * 4u;
        if (dp->fat) bytes += (unsigned)(g_m->dset.nfield + 1) * 4u + (unsigned)dp->fat[g_m->dset.nfield] * 4u;
        if (dp->fref) bytes += (unsigned)part->vcount * FOLLOW_K * 8u;
        if (dp->adj_at) {
            adj += dp->adj_at[part->vcount];
            bytes += (unsigned)(part->vcount + 1 + dp->adj_at[part->vcount]) * 4u;
        }
    }
    g_m->dent_ok = parts > 0;
    {
        /* Port tool: the faces' normals summed at rest against the file's vertex normals (the winding's check). */
        int agree = 0, tried = 0, j;
        for (p = 0; p < g_part_count; p++) {
            const SpinPart *part = &g_parts[p];
            const DentPart *dp = part->dp;
            if (!dp || !dp->adj_at) continue;
            for (v = 0; v < part->vcount; v++) {
                float sum[3] = {0, 0, 0};
                const float *r = part->verts + (size_t)v * 8;
                if (dp->adj_at[v] == dp->adj_at[v + 1]) continue;
                for (j = dp->adj_at[v]; j < dp->adj_at[v + 1]; j++) {
                    const SpinPart *fp = &g_parts[dp->adj[j] >> 20];
                    int t = dp->adj[j] & 0xFFFFF, k;
                    float fn[3];
                    dent_face_normal(fp->verts + (size_t)fp->indices[t * 3] * 8, fp->verts + (size_t)fp->indices[t * 3 + 1] * 8,
                                     fp->verts + (size_t)fp->indices[t * 3 + 2] * 8, fn);
                    for (k = 0; k < 3; k++) sum[k] += fn[k];
                }
                tried++;
                agree += sum[0] * r[3] + sum[1] * r[4] + sum[2] * r[5] > 0.0f;
            }
        }
        snprintf(line, sizeof(line),
                 "spin: deformation: %d instance names, %d parts of %d vertices (%d faces for their normals, %d%% of %d along the file's), DefaultLimit "
                 "%.2f m, %d restriction and %d force field spheres; followers %d parts of %d vertices (%d rigid groups); tables %u KiB",
                 g_deform_count, parts, verts, adj, tried ? agree * 100 / tried : 0, tried, (double)g_m->dset.lim_max, g_m->dset.nrestrict,
                 g_m->dset.nfield, follow, fverts, g_m->rig_n, (bytes + 1023u) / 1024u);
    }
    glview_log(line);
    dent_census_line();
}

static DentCar *dent_car_of(int car, int make) {
    int slot = car + 2;
    if (slot < 0) return 0;
    if (slot >= g_m->dcar_n) {
        int n = slot + 1 > 2 * g_m->dcar_n ? slot + 1 : 2 * g_m->dcar_n;
        DentCar *grown;
        if (!make) return 0;
        grown = realloc(g_m->dcar, (size_t)n * sizeof(DentCar));
        if (!grown) return 0;
        memset(grown + g_m->dcar_n, 0, (size_t)(n - g_m->dcar_n) * sizeof(DentCar));
        g_m->dcar = grown;
        g_m->dcar_n = n;
    }
    return &g_m->dcar[slot];
}

/* The part's vertices as the car has them: its copy (made from the rest with make), else 0. */
static float *dent_copy(DentCar *dc, int p, int make) {
    SpinPart *part = &g_parts[p];
    if (!dc->v || dc->parts != g_part_count) {
        struct SoftCar *keep = dc->soft;
        if (!make) return 0;
        /* The car's soft pieces stay (their own buffers). */
        dc->soft = 0;
        dent_car_drop(dc);
        dc->soft = keep;
        dc->v = calloc((size_t)g_part_count, sizeof(float *));
        dc->vbo = calloc((size_t)g_part_count, sizeof(unsigned));
        if (!dc->v || !dc->vbo) {
            free(dc->v);
            free(dc->vbo);
            dc->v = 0;
            dc->vbo = 0;
            return 0;
        }
        dc->parts = g_part_count;
    }
    if (!dc->v[p] && make) {
        dc->v[p] = malloc((size_t)part->vcount * 8 * sizeof(float));
        if (!dc->v[p]) return 0;
        memcpy(dc->v[p], part->verts, (size_t)part->vcount * 8 * sizeof(float));
    }
    return dc->v[p];
}

/* The part's vertices the car is drawn with: its copy, else the rest. */
static const float *dent_verts(const DentCar *dc, int p) {
    if (dc && dc->v && dc->parts == g_part_count && p < dc->parts && dc->v[p]) return dc->v[p];
    return g_parts[p].verts;
}

/* The normals of a moved part (sub_58A830's end): a vertex at its rest place takes its rest normal; a moved one the sum
   of its faces' normals as they are now, made unit (none, or a sum of length 0: its normal as it was). */
static void dent_normals(DentCar *dc, int p) {
    SpinPart *part = &g_parts[p];
    const DentPart *dp = part->dp;
    float *q = dc->v[p];
    int v, k, j;
    for (v = 0; v < part->vcount; v++) {
        float *x = q + (size_t)v * 8, s[3] = {0, 0, 0}, len;
        const float *r = part->verts + (size_t)v * 8;
        if (x[0] == r[0] && x[1] == r[1] && x[2] == r[2]) {
            x[3] = r[3];
            x[4] = r[4];
            x[5] = r[5];
            continue;
        }
        if (!dp || !dp->adj_at) continue;
        for (j = dp->adj_at[v]; j < dp->adj_at[v + 1]; j++) {
            int fp = dp->adj[j] >> 20, t = dp->adj[j] & 0xFFFFF;
            const SpinPart *fpart = &g_parts[fp];
            const float *fv = dent_verts(dc, fp);
            float n[3];
            dent_face_normal(fv + (size_t)fpart->indices[t * 3] * 8, fv + (size_t)fpart->indices[t * 3 + 1] * 8, fv + (size_t)fpart->indices[t * 3 + 2] * 8, n);
            for (k = 0; k < 3; k++) s[k] += n[k];
        }
        len = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
        if (!(len > 0.0f)) continue;
        for (k = 0; k < 3; k++) x[3 + k] = s[k] / len;
    }
}

/* The car's copy of a part into its buffer, in its material's layout; back at rest, the copy and the buffer are
   given back (the car is drawn from the model's own). */
static void dent_upload(DentCar *dc, int p) {
    SpinPart *part = &g_parts[p];
    const RMat *r = part_rmat(part);
    GmtPrim prim;
    size_t bytes;
    uint8_t *out;
    if (memcmp(dc->v[p], part->verts, (size_t)part->vcount * 8 * sizeof(float)) == 0) {
        free(dc->v[p]);
        dc->v[p] = 0;
        gfx_buf_free(&dc->vbo[p]);
        return;
    }
    memset(&prim, 0, sizeof(prim));
    prim.verts = dc->v[p];
    prim.vcount = part->vcount;
    prim.uv4 = part->uv4;
    prim.colors = part->colors;
    prim.bump = part->bump;
    bytes = (size_t)part->vcount * (size_t)rvert_stride(r);
    out = malloc(bytes);
    if (!out) return;
    rvert_write(&prim, r, 0, out);
    if (!dc->vbo[p]) dc->vbo[p] = gfx_buf_new();
    /* Without room in the GPU the car is drawn from the model's buffer (at rest). */
    if (!gfx_buf_data(dc->vbo[p], GFX_VERTICES, bytes, out, 1, "dented car part")) gfx_buf_free(&dc->vbo[p]);
    free(out);
    g_dent_uploads++;
}

/* The port's rules of the dent of the drawn meshes (deform.h DeformRule; port.h ~Dent Falloff, ~Dent Crush Along The
   Hit, ~Dent Folds, ~Dent Fold Length, ~Dent Yield Memory): all off, the game's. */
static void dent_rule(DeformRule *rule) {
    memset(rule, 0, sizeof(*rule));
    rule->bell = port_on(PORT_DENT_FALLOFF);
    rule->crush = port_value(PORT_DENT_CRUSH);
    if (!(rule->crush > 1.0f)) rule->crush = 1.0f;
    rule->folds = port_value(PORT_DENT_FOLDS);
    rule->fold_len = port_value(PORT_DENT_FOLD_LENGTH);
    rule->yield = port_on(PORT_DENT_YIELD);
}

static void dent_follow(DentCar *dc, uint8_t *touch);

/* The plan of a car's list done on its parts (sub_58A830): from the rest places when it goes back, then each operation
   on the parts it reaches; then the normals and the buffers of the meshes it moved. */
static void dent_run(DentCar *dc, const DeformPlan *plan) {
    DeformRule rule;
    uint8_t *touch;
    uint64_t t0 = prof_now();
    int k, p, q;
    if (!g_m->dent_ok || !deform_plan_any(&dc->list, plan)) return;
    touch = calloc((size_t)g_part_count, 1);
    if (!touch) return;
    dent_rule(&rule);
    for (p = 0; p < g_part_count; p++) {
        SpinPart *part = &g_parts[p];
        const DentPart *dp = part->dp;
        DeformSet set;
        float *v;
        if (part->dent != DENT_GAME || !dp) continue;
        v = dent_copy(dc, p, 0);
        if (plan->reset && v) {
            memcpy(v, part->verts, (size_t)part->vcount * 8 * sizeof(float));
            touch[p] = 1;
        }
        for (k = plan->from; k < dc->list.n; k++) {
            const DeformOp *op = &dc->list.op[k];
            if (!(plan->t >= op->time)) continue;
            if (op->type == DEFORM_DENT) {
                float dx = dp->c[0] - op->p[0], dy = dp->c[1] - op->p[1], dz = dp->c[2] - op->p[2];
                float reach = deform_reach(&rule, op) + g_max_limit + dp->r;
                if (dx * dx + dy * dy + dz * dz > reach * reach) continue;
                if (!v && !(v = dent_copy(dc, p, 1))) continue;
            } else if (!v) {
                continue;
            }
            set.n = part->vcount;
            set.pos = v;
            set.stride = 8;
            set.rest = part->verts;
            set.rest_stride = 8;
            set.lim2 = dp->lim2;
            set.field_at = dp->fat;
            set.field_v = dp->fv;
            if (deform_apply(&g_m->dset, &rule, &set, op) > 0 || op->type != DEFORM_DENT) touch[p] = 1;
            g_dent_ops++;
        }
    }
    /* The port's followers take the body's moves (point 2 and 3 of the port's choices). */
    dent_follow(dc, touch);
    /* The meshes moved: every part of them the car has a copy of takes its normals again and goes to its buffer (the
       game makes every vertex's normal again once an operation was done). */
    for (p = 0; p < g_part_count; p++) {
        if (touch[p] != 1 || !dc->v) continue;
        for (q = 0; q < g_part_count; q++) {
            if (dc->v[q] && touch[q] != 2 && g_parts[q].instance == g_parts[p].instance && g_parts[q].mesh_no == g_parts[p].mesh_no) {
                if (g_parts[q].dent != DENT_RIGID) dent_normals(dc, q);
                touch[q] = 2;
            }
        }
    }
    for (p = 0; dc->v && p < g_part_count; p++) {
        if (!dc->v[p]) continue;
        if (touch[p] == 2) {
            dent_upload(dc, p);
        } else if (!dc->vbo[p] && memcmp(dc->v[p], g_parts[p].verts, (size_t)g_parts[p].vcount * 8 * sizeof(float)) == 0) {
            /* A copy a dent's reach made for nothing. */
            free(dc->v[p]);
            dc->v[p] = 0;
        }
    }
    free(touch);
    g_dent_us += prof_now() - t0;
}

/* The model loaded again (a race model after its showroom one, the same model reloaded): each car's list done again on
   its new meshes from their rest (as the game redoes a body's list from its start). */
static void dent_reload(void) {
    int c;
    for (c = 0; c < g_m->dcar_n; c++) {
        DentCar *dc = &g_m->dcar[c];
        DeformPlan plan;
        if (dc->list.n <= 0) continue;
        plan.reset = 1;
        plan.from = 0;
        plan.t = dc->list.time;
        dent_run(dc, &plan);
    }
}

/* The buffer the car being drawn (g_draw_id) has for the part p, 0 when its dents never moved it. */
static unsigned dent_vbo(int p) {
    const DentCar *dc = dent_car_of(g_draw_id, 0);
    if (!dc || !dc->vbo || dc->parts != g_part_count || p >= dc->parts) return 0;
    return dc->vbo[p];
}

/* ---- The port's soft pieces (port.h ~Soft Pieces, ~Soft Hinge Frequency, ~Soft Hinge Damping, ~Soft Hinge Yield,
   ~Soft Hinge Break, ~Part Torn Off By The Air; soft.h; PORTING "Pieces half torn off and soft bodies (port choice)") ----
   Not the game's: its pieces are rigid (their dents aside). The port's, the drawing only: each wing, DEBRIS and large
   follower of the body (a group: one instance) is cut at the model's load into a few rigid panels (soft.h: 4 columns
   along its length, 1 or 2 rows across its plate), its meshes' vertices on a panel's side made one per panel (so that
   the panels can come apart; welded while their hinge holds). Once a dent reaches the piece, it hangs (~Part Half Torn
   Off, the simulation's state the frame gives) or it is knocked off, its panels move: each vertex is its dented place
   carried by the panel its place lies in (by the panel of its own triangles once a hinge between the two broke), its
   normal turned with it, written into the car's own buffers each frame it moves (soft_vbo). A panel only turns and moves
   as a whole: no face is ever stretched or shrunk; an edge across a fold is its chord. The panels live in the car's
   axes, held at their mounts (a wing's middle columns, any other piece's every panel; a hanging piece's kept half only,
   its loose crease weak; a knocked off piece weakly to its whole rest, in its object's axes), loaded by the frame's
   gravity less its acceleration, the air past each panel by its turn in the flow, a wing's downforce, a damaged loose
   panel's flutter, the ground at rest under the car; a dent kicks the panels it reaches and softens the piece. A half
   the simulation tore off (~Part Torn Off By The Air) leaves the car's panels and becomes its own object, drawn with its
   own panels (soft_object_frame). Without ~Soft Pieces the panels stand still: only a half torn off is cut away. It
   sleeps after a second without motion. */
#define SOFT_CLUSTERS 32
#define SOFT_LINKS 64
#define SOFT_LINK_SPANS 4
/* A join between two groups of triangles (a, b) of the two panels of hinge h, where they touch at its side: the heights
   along the plate's normal of their points of touch, in spans (SOFT_SIDE_SPLIT apart: another element), each its count
   of them. */
typedef struct SoftLink {
    unsigned char h, a, b, ns;
    float lo[SOFT_LINK_SPANS], hi[SOFT_LINK_SPANS];
    int n[SOFT_LINK_SPANS];
} SoftLink;

typedef struct SoftGroup {
    int inst, bit;           /* the instance; the piece's PHYS_GONE bit (4..17), -1 a follower of the body */
    float lo[3], hi[3];      /* its meshes' box, car space (every LOD) */
    int wing;
    SoftLayout L;            /* its panels */
    /* Its groups of triangles (soft_group_geometry; PORTING "Nothing hangs on nothing: pieces and panels without a
       support (port choice)"): each panel's triangles of the closest level that touch, one group each (nclu, 0: none
       read, the panels alone), the group's panel and box at rest; the joins between two groups of neighbouring panels
       across their hinge (nlink). */
    int nclu, nlink;
    unsigned char clu_pan[SOFT_CLUSTERS];
    float clu_lo[SOFT_CLUSTERS][3], clu_hi[SOFT_CLUSTERS][3];
    SoftLink link[SOFT_LINKS];
    /* ~Part Needs A Support (support_panels): what each group's triangles touch (PHYS_SUP_BODY, the pieces' halves:
       physics.h PhysPartModel.support), the groups that touch nothing and that no group touching something reaches
       (they rest on themselves, as the model has them); pan_sup: each panel's groups'; pan_ok: read, and some group
       touches something. */
    unsigned clu_sup[SOFT_CLUSTERS], clu_self;
    unsigned pan_sup[SOFT_PANELS];
    int pan_ok;
} SoftGroup;

typedef struct SoftState {
    SoftBody b;
    int on, mode;            /* mode: 0 on its mounts, 1 / 2 hanging from its high / low half, 3 knocked off, 4 a half's object */
    unsigned frame;          /* the frame it was stepped at */
    float pv[3], pp[3], acc[3], pt;
    int seen;
    int cut;                 /* the simulation's half torn off it applies (1 low, 2 high), 0 none */
    unsigned ver;            /* its panels' version: each part's buffer is made again at its next draw when older */
    /* Its frame now (the car's or its object's pose: a point x of the frame is fp + x[j] fr[3 j..]) and the frame's
       velocity; the panels come off (SoftBody.loose) live in the world: their clock, their steps without motion, the
       ground's height last found under each one. */
    float fp[3], fr[9], fv[3];
    int fon;
    float lt, lgy[SOFT_BODIES];
    int lquiet;
    /* The body that carries each of its groups of triangles (SoftGroup's): CLU_OWN its panel; a body of its own once it
       came off alone (soft_settle); CLU_AWAY none here (a half's object: it came off the car before the tear). */
    unsigned char clu_body[SOFT_CLUSTERS];
    /* In a replay drawn from the records (spin_car_soft_play): the records it was made from and the share between them. */
    const unsigned char *rec_a, *rec_b;
    float rec_f;
} SoftState;
#define CLU_OWN 0xFF
#define CLU_AWAY 0xFE

/* The three states a group can have on a car: the piece on its car, its half the air tore off (that half's object), the
   piece knocked off (its object, a state of its own: after a repair the piece is drawn on its car again while its old
   object still lies on the track). */
#define SOFT_CAR 0
#define SOFT_HALF 1
#define SOFT_OBJECT 2
#define SOFT_KINDS 3
struct SnapLast;
typedef struct SoftCar {
    int groups, parts;
    SoftState **st[SOFT_KINDS]; /* per group, made at its first move */
    float **v[SOFT_KINDS];      /* per part, the drawn vertices (8 floats) */
    unsigned *vbo[SOFT_KINDS];
    unsigned *wv[SOFT_KINDS];   /* per part, the version of the panels its buffer was made from (0 none) */
    float t, pos[3], vel[3], acc[3];
    int seen;
    unsigned semi, gone, cut;
    /* What the replay's records last took of each group's state of each kind (spin_car_soft_capture), made at its first
       record. */
    struct SnapLast **last[SOFT_KINDS];
} SoftCar;

static SoftRule g_soft_rule;
static int g_soft_moves;     /* ~Soft Pieces: the panels move (else they stand, a half torn off cut away) */
static unsigned g_soft_steps, g_soft_uploads, g_soft_us;
static float g_soft_clock;   /* the time drawn (spin_soft_clock) */
static int g_soft_which;     /* the state drawn: SOFT_CAR, SOFT_HALF (spin_draw_chunk), SOFT_OBJECT (spin_draw_piece) */
static int g_soft_play;      /* a replay drawn from the records of the soft pieces (spin_soft_play): nothing steps */
static unsigned g_soft_loose; /* port tool (the report): panels that came off since the last report */
/* Port tool (spin_soft_measure, test word "piecelog"): every edge of each buffer written against its dented rest at the
   write, the most stretched within a panel and across a hinge, the most shortened, since the last report. */
static int g_soft_measure;
static struct {
    unsigned n;
    float up_in, upm_in, up_x, upm_x, down;
} g_soft_edges;

static float dot3f(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* A vertex's panels: the panel its place lies in, the panel of its triangles, the hinges between them, its distance to
   their sides (the hinges' axes; mm, the largest). */
static uint32_t soft_word(int at, int tri, unsigned need, float d) {
    int mm = (int)(d * 1000.0f + 0.5f);
    if (mm > 16383) mm = 16383;
    return (uint32_t)at | (uint32_t)tri << 4 | (uint32_t)need << 8 | (uint32_t)mm << 18;
}

/* The weld of a vertex on a panel's side to the panel its place lies in holds while its distance to the hinge's axis
   times the fold is under SOFT_WELD (a fold of a thick piece stretches its outer skin by as much); past it, over as
   much again, the vertex goes to the panel of its own triangles: the seam opens there (a crease's outer skin torn). */
#define SOFT_WELD 0.003f

void spin_soft_clock(float t) {
    g_soft_clock = t;
}

/* The panels whose poses carry vertex word w (b's hinges and panels as they are now): at, by 1 - *s, and tri, by *s.
   The panel carrying it alone, -1 a blend. */
static int soft_carrier(const SoftBody *b, uint32_t w, int *at, int *tri, float *s) {
    unsigned need = w >> 8 & 0x3FFu;
    float d = (float)(w >> 18) * 0.001f, fold = 0;
    int h;
    *at = (int)(w & 15u);
    *tri = (int)(w >> 4 & 15u);
    *s = 0;
    if (*at == *tri) return *at;
    if ((b->broken & need) || (b->gone >> *at & 1u) || ((b->loose >> *at & 1u) && !(b->loose >> *tri & 1u))) {
        *s = 1;
        return *tri;
    }
    for (h = 0; h < b->nh; h++) {
        if (need >> h & 1u) fold += fabsf(b->fold[h]);
    }
    *s = (fold * d - SOFT_WELD) / SOFT_WELD;
    if (*s <= 0.0f) {
        *s = 0;
        return *at;
    }
    if (*s >= 1.0f) {
        *s = 1;
        return *tri;
    }
    return -1;
}

/* Port tool (log): the soft pieces' work since the last call: steps, buffers written, microseconds; and, for the
   selected model, its groups and the cars' pieces made and moving (the largest panel's move from its rest, m); every
   edge of the drawn panels against its dented rest: within a panel, across a hinge (the most stretched, the most
   shortened). */
void spin_soft_report(char *out, size_t cap) {
    int c, g, n, k, kd, made = 0, moving = 0;
    float most = 0, gap = 0;
    unsigned broken = 0, loose = 0, objbroken = 0;
    size_t len;
    for (c = 0; c < g_m->dcar_n; c++) {
        const SoftCar *sc = g_m->dcar[c].soft;
        if (!sc) continue;
        for (g = 0; g < sc->groups; g++) {
            const SoftState *s = sc->st[SOFT_CAR][g];
            for (kd = 0; kd < SOFT_KINDS; kd++) {
                const SoftState *o = sc->st[kd][g];
                for (n = 0; o && n < o->b.np; n++) loose += (o->b.loose & ~o->b.gone) >> n & 1u;
                for (n = 0; o && kd != SOFT_CAR && n < o->b.nh; n++) objbroken += (o->b.broken & ~o->b.L.apart) >> n & 1u;
            }
            if (!s || !s->on) continue;
            made++;
            if (s->b.quiet < 60) moving++;
            for (n = 0; n < s->b.np; n++) {
                if ((s->b.gone >> n & 1u) || (s->b.loose >> n & 1u)) continue;
                for (k = 0; k < 3; k++) {
                    float d = fabsf(s->b.x[n][k] - s->b.c0[n][k]);
                    if (d > most) most = d;
                }
            }
            for (n = 0; n < s->b.nh; n++) broken += (s->b.broken & ~s->b.L.apart) >> n & 1u;
            if (soft_hinge_gap(&s->b) > gap) gap = soft_hinge_gap(&s->b);
        }
    }
    snprintf(out, cap,
             "soft pieces: %d groups of the model, %d pieces on, %d moving, largest move %.3f m, widest hinge gap %.3f m, %u hinges broken "
             "(objects %u), %u panels off (%u came off); %u steps, %u buffers written, %.2f ms",
             g_m->sg_n, made, moving, (double)most, (double)gap, broken, objbroken, loose, g_soft_loose, g_soft_steps, g_soft_uploads,
             (double)g_soft_us / 1000.0);
    g_soft_steps = g_soft_uploads = g_soft_us = g_soft_loose = 0;
    len = strlen(out);
    if (g_soft_edges.n && len < cap)
        snprintf(out + len, cap - len, "; edges %u: most stretched within a panel %+.4f %% (%.4f mm), across a hinge %+.3f %% (%.2f mm), most shortened %+.2f %%",
                 g_soft_edges.n, (double)(100.0f * g_soft_edges.up_in), (double)(1000.0f * g_soft_edges.upm_in), (double)(100.0f * g_soft_edges.up_x),
                 (double)(1000.0f * g_soft_edges.upm_x), (double)(100.0f * g_soft_edges.down));
    memset(&g_soft_edges, 0, sizeof(g_soft_edges));
}

void spin_soft_measure(int on) {
    g_soft_measure = on;
}

static void soft_car_free(SoftCar *sc) {
    int i, k;
    if (!sc) return;
    for (k = 0; k < SOFT_KINDS; k++) {
        for (i = 0; i < sc->groups; i++) free(sc->st[k] ? sc->st[k][i] : 0);
        for (i = 0; i < sc->parts; i++) {
            if (sc->v[k]) free(sc->v[k][i]);
            if (sc->vbo[k]) gfx_buf_free(&sc->vbo[k][i]);
        }
        free(sc->st[k]);
        free(sc->v[k]);
        free(sc->vbo[k]);
        free(sc->wv[k]);
        for (i = 0; sc->last[k] && i < sc->groups; i++) free(sc->last[k][i]);
        free(sc->last[k]);
    }
    free(sc);
}

static void soft_model_free(SpinModel *m) {
    int p;
    for (p = 0; p < m->part_count; p++) {
        free(m->parts[p].sw);
        m->parts[p].sw = 0;
        free(m->parts[p].scl);
        m->parts[p].scl = 0;
        m->parts[p].soft = 0;
    }
    free(m->sg);
    m->sg = 0;
    m->sg_n = 0;
}

/* A part's triangles cut along its panels' sides (the planes between its columns and rows): each piece of a triangle
   lies in one panel, and a vertex on a side lies on that side's plane (its weld then holds across a fold: soft_carrier).
   The pieces keep the triangle's turn (its winding); a new vertex is the edge's own blend (place, normal made unit,
   maps, colours, bump vectors), one for both triangles of an edge. 1 when the part was cut (its arrays replaced). */
typedef struct SoftClip {
    float *verts, *uv4, *bump;
    uint32_t *colors;
    int n, cap;
    int64_t *key; /* the edge and plane each new vertex was made for: (low << 24 | high) << 8 | plane, 0 an old vertex */
} SoftClip;

static int soft_clip_vertex(SoftClip *c, const SpinPart *part, int a, int b, int plane, float t) {
    int64_t key = (((int64_t)(a < b ? a : b) << 24 | (int64_t)(a < b ? b : a)) << 8) | (int64_t)(plane + 1);
    int i, k;
    if (a > b) {
        int s = a;
        a = b;
        b = s;
        t = 1.0f - t;
    }
    for (i = part->vcount; i < c->n; i++) {
        if (c->key[i] == key) return i;
    }
    if (c->n >= c->cap) {
        int cap = c->cap * 2;
        float *v = realloc(c->verts, (size_t)cap * 8 * sizeof(float));
        int64_t *kk;
        if (v) c->verts = v;
        kk = realloc(c->key, (size_t)cap * sizeof(int64_t));
        if (kk) c->key = kk;
        if (c->uv4) {
            float *u = realloc(c->uv4, (size_t)cap * 8 * sizeof(float));
            if (u) c->uv4 = u;
            else v = 0;
        }
        if (c->colors) {
            uint32_t *u = realloc(c->colors, (size_t)cap * 2 * sizeof(uint32_t));
            if (u) c->colors = u;
            else v = 0;
        }
        if (c->bump) {
            float *u = realloc(c->bump, (size_t)cap * 6 * sizeof(float));
            if (u) c->bump = u;
            else v = 0;
        }
        if (!v || !kk) return -1;
        c->cap = cap;
    }
    i = c->n++;
    c->key[i] = key;
    for (k = 0; k < 8; k++) c->verts[(size_t)i * 8 + k] = c->verts[(size_t)a * 8 + k] + t * (c->verts[(size_t)b * 8 + k] - c->verts[(size_t)a * 8 + k]);
    {
        float *nm = c->verts + (size_t)i * 8 + 3, l = sqrtf(nm[0] * nm[0] + nm[1] * nm[1] + nm[2] * nm[2]);
        if (l > 1.0e-6f)
            for (k = 0; k < 3; k++) nm[k] /= l;
    }
    if (c->uv4)
        for (k = 0; k < 8; k++) c->uv4[(size_t)i * 8 + k] = c->uv4[(size_t)a * 8 + k] + t * (c->uv4[(size_t)b * 8 + k] - c->uv4[(size_t)a * 8 + k]);
    if (c->bump)
        for (k = 0; k < 6; k++) c->bump[(size_t)i * 6 + k] = c->bump[(size_t)a * 6 + k] + t * (c->bump[(size_t)b * 6 + k] - c->bump[(size_t)a * 6 + k]);
    if (c->colors) {
        for (k = 0; k < 2; k++) {
            uint32_t ca = c->colors[(size_t)a * 2 + k], cb = c->colors[(size_t)b * 2 + k], out = 0;
            int ch;
            for (ch = 0; ch < 32; ch += 8) {
                float x = (float)(ca >> ch & 255u), y = (float)(cb >> ch & 255u);
                out |= (uint32_t)(int)(x + t * (y - x) + 0.5f) << ch;
            }
            c->colors[(size_t)i * 2 + k] = out;
        }
    }
    return i;
}

#define SOFT_CLIP_MAX 16
static int soft_clip_part(SpinPart *part, const SoftLayout *L) {
    float plane[SOFT_COLS + SOFT_ROWS];
    int axis[SOFT_COLS + SOFT_ROWS], np = 0, k, t, any = 0;
    SoftClip c;
    uint16_t *idx = 0;
    int ni = 0, icap;
    if (!part->indices || part->icount < 3 || part->vcount <= 0) return 0;
    for (k = 1; k < L->nu; k++) {
        plane[np] = L->lo[L->a] + (float)k * (L->hi[L->a] - L->lo[L->a]) / (float)L->nu;
        axis[np++] = L->a;
    }
    for (k = 1; k < L->nv; k++) {
        plane[np] = L->lo[L->b] + (float)k * (L->hi[L->b] - L->lo[L->b]) / (float)L->nv;
        axis[np++] = L->b;
    }
    /* Any triangle across a side? */
    for (t = 0; t + 2 < part->icount && !any; t += 3) {
        int p;
        for (p = 0; p < np && !any; p++) {
            int lo = 0, hi = 0, j;
            for (j = 0; j < 3; j++) {
                float d = part->verts[(size_t)part->indices[t + j] * 8 + axis[p]] - plane[p];
                if (d < -1.0e-5f) lo = 1;
                if (d > 1.0e-5f) hi = 1;
            }
            any = lo && hi;
        }
    }
    if (!any) return 0;
    memset(&c, 0, sizeof(c));
    c.n = part->vcount;
    c.cap = part->vcount + part->vcount / 2 + 64;
    c.verts = malloc((size_t)c.cap * 8 * sizeof(float));
    c.key = calloc((size_t)c.cap, sizeof(int64_t));
    if (part->uv4) c.uv4 = malloc((size_t)c.cap * 8 * sizeof(float));
    if (part->colors) c.colors = malloc((size_t)c.cap * 2 * sizeof(uint32_t));
    if (part->bump) c.bump = malloc((size_t)c.cap * 6 * sizeof(float));
    icap = part->icount * 3 + 64;
    idx = malloc((size_t)icap * sizeof(uint16_t));
    if (!c.verts || !c.key || (part->uv4 && !c.uv4) || (part->colors && !c.colors) || (part->bump && !c.bump) || !idx) goto fail;
    memcpy(c.verts, part->verts, (size_t)part->vcount * 8 * sizeof(float));
    if (c.uv4) memcpy(c.uv4, part->uv4, (size_t)part->vcount * 8 * sizeof(float));
    if (c.colors) memcpy(c.colors, part->colors, (size_t)part->vcount * 2 * sizeof(uint32_t));
    if (c.bump) memcpy(c.bump, part->bump, (size_t)part->vcount * 6 * sizeof(float));
    for (t = 0; t + 2 < part->icount; t += 3) {
        /* The triangle's polygon cut by each side in turn; the pieces kept on a stack. */
        int poly[SOFT_CLIP_MAX * 4][SOFT_CLIP_MAX], pn[SOFT_CLIP_MAX * 4], npoly = 1, p, q;
        pn[0] = 3;
        for (k = 0; k < 3; k++) poly[0][k] = part->indices[t + k];
        for (p = 0; p < np; p++) {
            int count = npoly;
            for (q = 0; q < count; q++) {
                int side, out[2][SOFT_CLIP_MAX], on[2] = {0, 0}, j;
                float d[SOFT_CLIP_MAX];
                int lo = 0, hi = 0;
                for (j = 0; j < pn[q]; j++) {
                    d[j] = c.verts[(size_t)poly[q][j] * 8 + axis[p]] - plane[p];
                    if (d[j] < -1.0e-5f) lo = 1;
                    if (d[j] > 1.0e-5f) hi = 1;
                }
                if (!lo || !hi) continue;
                for (j = 0; j < pn[q]; j++) {
                    int a = poly[q][j], b = poly[q][(j + 1) % pn[q]];
                    float da = d[j], db = d[(j + 1) % pn[q]];
                    for (side = 0; side < 2; side++) {
                        int ina = side ? da >= -1.0e-5f : da <= 1.0e-5f;
                        if (ina && on[side] < SOFT_CLIP_MAX) out[side][on[side]++] = a;
                    }
                    if ((da < -1.0e-5f && db > 1.0e-5f) || (da > 1.0e-5f && db < -1.0e-5f)) {
                        int m = soft_clip_vertex(&c, part, a, b, p, da / (da - db));
                        if (m < 0) goto fail;
                        for (side = 0; side < 2; side++)
                            if (on[side] < SOFT_CLIP_MAX) out[side][on[side]++] = m;
                    }
                }
                /* This polygon becomes its low piece; its high piece goes on the stack. */
                memcpy(poly[q], out[0], (size_t)on[0] * sizeof(int));
                pn[q] = on[0];
                if (npoly < SOFT_CLIP_MAX * 4) {
                    memcpy(poly[npoly], out[1], (size_t)on[1] * sizeof(int));
                    pn[npoly++] = on[1];
                }
            }
        }
        for (q = 0; q < npoly; q++) {
            for (k = 1; k + 1 < pn[q]; k++) {
                if (ni + 3 > icap) {
                    uint16_t *g = realloc(idx, (size_t)(icap * 2) * sizeof(uint16_t));
                    if (!g) goto fail;
                    idx = g;
                    icap *= 2;
                }
                idx[ni++] = (uint16_t)poly[q][0];
                idx[ni++] = (uint16_t)poly[q][k];
                idx[ni++] = (uint16_t)poly[q][k + 1];
            }
        }
        if (c.n > 65535) goto fail;
    }
    track_scratch_free(part->verts);
    track_scratch_free(part->indices);
    track_scratch_free(part->uv4);
    track_scratch_free(part->colors);
    track_scratch_free(part->bump);
    part->verts = c.verts;
    part->uv4 = c.uv4;
    part->colors = c.colors;
    part->bump = c.bump;
    part->indices = idx;
    part->vcount = c.n;
    part->icount = ni;
    free(c.key);
    return 1;
fail:
    free(c.verts);
    free(c.uv4);
    free(c.colors);
    free(c.bump);
    free(c.key);
    free(idx);
    return 0;
}

/* A part's vertices cut by panel (its triangles each to the panel its middle lies in, a vertex one per panel of its
   triangles): the same triangles in the same order, each vertex's place and rest the same. 1 when it was cut. */
static int soft_split_part(SpinPart *part, const SoftLayout *L) {
    int *map, t, v, k, n = 0;
    float *verts = 0, *uv4 = 0, *bump = 0;
    uint32_t *colors = 0;
    uint16_t *idx = 0;
    if (!part->indices || part->icount < 3 || part->vcount <= 0) return 0;
    map = malloc((size_t)part->vcount * SOFT_PANELS * sizeof(int));
    if (!map) return 0;
    for (v = 0; v < part->vcount * SOFT_PANELS; v++) map[v] = -1;
    for (t = 0; t + 2 < part->icount; t += 3) {
        float c[3] = {0, 0, 0};
        int j, pn;
        for (j = 0; j < 3; j++)
            for (k = 0; k < 3; k++) c[k] += part->verts[(size_t)part->indices[t + j] * 8 + k] / 3.0f;
        pn = soft_panel_of(L, c);
        for (j = 0; j < 3; j++) {
            int *m = &map[(size_t)part->indices[t + j] * SOFT_PANELS + pn];
            if (*m < 0) *m = n++;
        }
    }
    if (n > 65535) {
        free(map);
        return 0;
    }
    verts = malloc((size_t)n * 8 * sizeof(float));
    idx = malloc((size_t)part->icount * sizeof(uint16_t));
    if (part->uv4) uv4 = malloc((size_t)n * 8 * sizeof(float));
    if (part->colors) colors = malloc((size_t)n * 2 * sizeof(uint32_t));
    if (part->bump) bump = malloc((size_t)n * 6 * sizeof(float));
    if (!verts || !idx || (part->uv4 && !uv4) || (part->colors && !colors) || (part->bump && !bump)) {
        free(map);
        free(verts);
        free(idx);
        free(uv4);
        free(colors);
        free(bump);
        return 0;
    }
    for (v = 0; v < part->vcount; v++) {
        int pn;
        for (pn = 0; pn < SOFT_PANELS; pn++) {
            int to = map[(size_t)v * SOFT_PANELS + pn];
            if (to < 0) continue;
            memcpy(verts + (size_t)to * 8, part->verts + (size_t)v * 8, 8 * sizeof(float));
            if (uv4) memcpy(uv4 + (size_t)to * 8, part->uv4 + (size_t)v * 8, 8 * sizeof(float));
            if (colors) memcpy(colors + (size_t)to * 2, part->colors + (size_t)v * 2, 2 * sizeof(uint32_t));
            if (bump) memcpy(bump + (size_t)to * 6, part->bump + (size_t)v * 6, 6 * sizeof(float));
        }
    }
    for (t = 0; t + 2 < part->icount; t += 3) {
        float c[3] = {0, 0, 0};
        int j, pn;
        for (j = 0; j < 3; j++)
            for (k = 0; k < 3; k++) c[k] += part->verts[(size_t)part->indices[t + j] * 8 + k] / 3.0f;
        pn = soft_panel_of(L, c);
        for (j = 0; j < 3; j++) idx[t + j] = (uint16_t)map[(size_t)part->indices[t + j] * SOFT_PANELS + pn];
    }
    free(map);
    track_scratch_free(part->verts);
    track_scratch_free(part->indices);
    track_scratch_free(part->uv4);
    track_scratch_free(part->colors);
    track_scratch_free(part->bump);
    part->verts = verts;
    part->indices = idx;
    part->uv4 = uv4;
    part->colors = colors;
    part->bump = bump;
    part->vcount = n;
    part->psplit = 1;
    return 1;
}

/* ---- The panels on their material (PORTING "Nothing hangs on nothing: pieces and panels without a support (port
   choice)") ----
   A panel is a cell of the piece's box: it may hold several groups of triangles that do not touch each other (a rear
   wing's upper and lower elements, joined only at the endplates of the panels at its ends), and a hinge's axis was the
   plate's middle along c, wherever the material is. The rF3's rear wing, its half hanging, folded about the air between
   its two elements (0.4 m apart in height): both left the kept half, and the elements of the middle panels, joined to
   nothing once the endplates had swung away, stayed in the air. The groups are now read at the model's load:
   - Each panel's triangles of the group's closest level that share a corner's place (within 0.2 mm) or touch
     (support_prepare's test: a corner within SUP_GAP of the other, an edge through it) make one group of triangles.
   - Two groups of neighbouring panels are joined where their triangles touch at the side between them (the cut by panel
     makes the halves of a triangle cut along the side share their corners): the heights of the points of touch along
     c, in spans (SOFT_SIDE_SPLIT apart: another element).
   - Each hinge runs on its material: the middle of the span of the join with the most points (with the groups that rest
     on the body first, support_panels: a wing folds about the element its pylons carry). A hinge no join crosses is
     apart; a panel no triangle lies in is empty; a panel's box is its triangles' (its corners on the ground).
   - The drawing: soft_settle. */
#define SOFT_SIDE_SPLIT 0.02f
#define SOFT_WELD_GRID 0.0002f
#define SUP_GAP 0.005f
static int sup_tris_touch(const float *const x[3], const float *const y[3], float at[3]);

typedef struct GeoTri {
    const float *v[3];
    float lo[3], hi[3];
    int part, at, pan;
} GeoTri;

typedef struct GeoKey {
    int64_t key;
    int tri;
} GeoKey;

typedef struct GeoTouch {
    int h, x, y;
    float c;
} GeoTouch;

static int g_geo_axis;

static int geo_tri_cmp(const void *a, const void *b) {
    const GeoTri *x = a, *y = b;
    return x->lo[g_geo_axis] < y->lo[g_geo_axis] ? -1 : x->lo[g_geo_axis] > y->lo[g_geo_axis] ? 1 : 0;
}

static int geo_key_cmp(const void *a, const void *b) {
    const GeoKey *x = a, *y = b;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    return x->tri - y->tri;
}

static int geo_touch_cmp(const void *a, const void *b) {
    const GeoTouch *x = a, *y = b;
    if (x->h != y->h) return x->h - y->h;
    if (x->x != y->x) return x->x - y->x;
    if (x->y != y->y) return x->y - y->y;
    return x->c < y->c ? -1 : x->c > y->c ? 1 : 0;
}

static int geo_find(int *par, int x) {
    while (par[x] != x) {
        par[x] = par[par[x]];
        x = par[x];
    }
    return x;
}

/* The hinge between panels p and q of the layout (neighbours in a row or a column), -1 none. */
static int soft_hinge_of(const SoftLayout *L, int p, int q) {
    int u0 = p % L->nu, v0 = p / L->nu, u1 = q % L->nu, v1 = q / L->nu;
    if (v0 == v1 && (u1 == u0 + 1 || u0 == u1 + 1)) return v0 * (L->nu - 1) + (u0 < u1 ? u0 : u1);
    if (u0 == u1 && (v1 == v0 + 1 || v0 == v1 + 1)) return L->nv * (L->nu - 1) + (v0 < v1 ? v0 : v1) * L->nu + u0;
    return -1;
}

/* Port tool (the log's load line): the hinges moved off the plate's middle, apart, the empty panels, the groups and joins
   read, the largest move, the groups that could not be told apart (more than SOFT_CLUSTERS or SOFT_LINKS: the panels
   alone, as before). */
static int g_hinge_moved, g_hinge_apart, g_panel_empty, g_geo_groups, g_geo_links, g_geo_plain;
static float g_hinge_most;
static uint64_t g_geo_us;

/* Each hinge's axis: the middle of the span of its joins with the most points, those whose groups rest on something
   first when it is known (sup: support_panels). */
static void soft_group_axes(SoftGroup *gr, int sup) {
    SoftLayout *L = &gr->L;
    float mid = 0.5f * (L->lo[L->c] + L->hi[L->c]);
    int h, k, s, nh = L->nv * (L->nu - 1) + (L->nv - 1) * L->nu;
    for (h = 0; h < nh; h++) {
        int best = -1;
        float bc = mid;
        for (k = 0; k < gr->nlink; k++) {
            const SoftLink *lk = &gr->link[k];
            int on = sup ? (gr->clu_sup[lk->a] != 0) + (gr->clu_sup[lk->b] != 0) : 0;
            if (lk->h != h) continue;
            for (s = 0; s < lk->ns; s++) {
                int score = on * 1000000 + lk->n[s];
                float c = 0.5f * (lk->lo[s] + lk->hi[s]);
                if (score > best || (score == best && fabsf(c - mid) < fabsf(bc - mid))) {
                    best = score;
                    bc = c;
                }
            }
        }
        L->hc[h] = bc;
    }
}

/* The group's triangles, their groups, joins, boxes and the hinges' axes; each vertex's group (the parts of the other
   levels: the group of the nearest vertex of the closest level in its panel). */
static void soft_group_geometry(SoftGroup *gr) {
    SoftLayout *L = &gr->L;
    float lodmin = 1e30f, mid = 0.5f * (L->lo[L->c] + L->hi[L->c]);
    GeoTri *tr = 0;
    GeoKey *keys = 0;
    GeoTouch *tc = 0;
    int *par = 0, *clu = 0, *big = 0, *percl = 0;
    size_t n = 0, cap = 0, nt = 0, tcap = 0, i, j;
    unsigned used = 0, linked = 0;
    int p, t, k, h, nh = L->nv * (L->nu - 1) + (L->nv - 1) * L->nu, np = L->nu * L->nv, nc = 0, ok = 1;
    gr->nclu = gr->nlink = 0;
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        if (part->instance == gr->inst && !part->scene && part->verts && part->indices && !part->corner && !part->susp && part->lod_in < lodmin)
            lodmin = part->lod_in;
    }
    /* The triangles of the closest level (every level's: the panels used). */
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        if (part->instance != gr->inst || part->scene || !part->verts || !part->indices || part->corner || part->susp) continue;
        for (t = 0; t + 2 < part->icount; t += 3) {
            float c[3] = {0, 0, 0};
            int pn;
            for (j = 0; j < 3; j++)
                for (k = 0; k < 3; k++) c[k] += part->verts[(size_t)part->indices[t + (int)j] * 8 + k] / 3.0f;
            pn = soft_panel_of(L, c);
            used |= 1u << pn;
            if (part->lod_in != lodmin) continue;
            if (n >= cap) {
                size_t ncap = cap ? 2 * cap : 256;
                GeoTri *grown = realloc(tr, ncap * sizeof(GeoTri));
                if (!grown) goto out;
                tr = grown;
                cap = ncap;
            }
            for (k = 0; k < 3; k++) {
                tr[n].lo[k] = 1e30f;
                tr[n].hi[k] = -1e30f;
            }
            for (j = 0; j < 3; j++) {
                tr[n].v[j] = part->verts + (size_t)part->indices[t + (int)j] * 8;
                for (k = 0; k < 3; k++) {
                    if (tr[n].v[j][k] < tr[n].lo[k]) tr[n].lo[k] = tr[n].v[j][k];
                    if (tr[n].v[j][k] > tr[n].hi[k]) tr[n].hi[k] = tr[n].v[j][k];
                }
            }
            tr[n].part = p;
            tr[n].at = t;
            tr[n].pan = pn;
            n++;
        }
    }
    L->empty = ~used & ((1u << np) - 1u);
    if (!n) goto out;
    g_geo_axis = L->a;
    qsort(tr, n, sizeof(GeoTri), geo_tri_cmp);
    par = malloc(n * sizeof(int));
    keys = malloc(3 * n * sizeof(GeoKey));
    if (!par || !keys) goto out;
    for (i = 0; i < n; i++) par[i] = (int)i;
    /* Corners at one place in one panel: one group. */
    for (i = 0; i < n; i++) {
        for (j = 0; j < 3; j++) {
            int64_t q0 = (int64_t)floorf(tr[i].v[j][0] / SOFT_WELD_GRID + 0.5f) & 0xFFFFF, q1 = (int64_t)floorf(tr[i].v[j][1] / SOFT_WELD_GRID + 0.5f) & 0xFFFFF,
                    q2 = (int64_t)floorf(tr[i].v[j][2] / SOFT_WELD_GRID + 0.5f) & 0xFFFFF;
            keys[3 * i + j].key = (int64_t)tr[i].pan << 60 | q0 << 40 | q1 << 20 | q2;
            keys[3 * i + j].tri = (int)i;
        }
    }
    qsort(keys, 3 * n, sizeof(GeoKey), geo_key_cmp);
    for (i = 1; i < 3 * n; i++) {
        if (keys[i].key == keys[i - 1].key) {
            int a = geo_find(par, keys[i].tri), b = geo_find(par, keys[i - 1].tri);
            if (a != b) par[a] = b;
        }
    }
    /* Triangles that touch: in one panel one group; across a hinge's side a join (its point's height). */
    for (i = 0; i < n; i++) {
        for (j = i + 1; j < n && tr[j].lo[L->a] <= tr[i].hi[L->a] + SUP_GAP; j++) {
            float at[3];
            int hh = -1;
            if (tr[j].lo[L->b] > tr[i].hi[L->b] + SUP_GAP || tr[i].lo[L->b] > tr[j].hi[L->b] + SUP_GAP || tr[j].lo[L->c] > tr[i].hi[L->c] + SUP_GAP ||
                tr[i].lo[L->c] > tr[j].hi[L->c] + SUP_GAP)
                continue;
            if (tr[i].pan == tr[j].pan) {
                if (geo_find(par, (int)i) == geo_find(par, (int)j)) continue;
            } else if ((hh = soft_hinge_of(L, tr[i].pan, tr[j].pan)) < 0) {
                continue;
            }
            if (!sup_tris_touch(tr[i].v, tr[j].v, at)) continue;
            if (hh < 0) {
                par[geo_find(par, (int)i)] = geo_find(par, (int)j);
                continue;
            }
            if (nt >= tcap) {
                size_t ncap = tcap ? 2 * tcap : 256;
                GeoTouch *grown = realloc(tc, ncap * sizeof(GeoTouch));
                if (!grown) goto out;
                tc = grown;
                tcap = ncap;
            }
            tc[nt].h = hh;
            tc[nt].x = (int)i;
            tc[nt].y = (int)j;
            tc[nt].c = at[L->c];
            nt++;
        }
    }
    /* The groups: within SOFT_CLUSTERS (else the panels alone, as before). */
    clu = malloc(n * sizeof(int));
    if (!clu) goto out;
    for (i = 0; i < n; i++) clu[i] = -1;
    for (i = 0; i < n; i++) {
        int r = geo_find(par, (int)i);
        if (clu[r] < 0) {
            if (nc >= SOFT_CLUSTERS) {
                ok = 0;
                break;
            }
            clu[r] = nc;
            gr->clu_pan[nc] = (unsigned char)tr[i].pan;
            for (k = 0; k < 3; k++) {
                gr->clu_lo[nc][k] = 1e30f;
                gr->clu_hi[nc][k] = -1e30f;
            }
            nc++;
        }
    }
    if (ok) {
        for (i = 0; i < n; i++) {
            int c = clu[geo_find(par, (int)i)];
            clu[i] = c;
            for (k = 0; k < 3; k++) {
                if (tr[i].lo[k] < gr->clu_lo[c][k]) gr->clu_lo[c][k] = tr[i].lo[k];
                if (tr[i].hi[k] > gr->clu_hi[c][k]) gr->clu_hi[c][k] = tr[i].hi[k];
            }
        }
        /* The joins: each pair of groups across a hinge, its heights in spans. */
        for (i = 0; i < nt; i++) {
            int a = clu[tc[i].x], b = clu[tc[i].y];
            tc[i].x = a < b ? a : b;
            tc[i].y = a < b ? b : a;
        }
        qsort(tc, nt, sizeof(GeoTouch), geo_touch_cmp);
        for (i = 0; i < nt && ok; i = j) {
            SoftLink *lk;
            size_t s0, s1;
            for (j = i; j < nt && tc[j].h == tc[i].h && tc[j].x == tc[i].x && tc[j].y == tc[i].y; j++) {}
            if (gr->nlink >= SOFT_LINKS) {
                ok = 0;
                break;
            }
            lk = &gr->link[gr->nlink++];
            memset(lk, 0, sizeof(*lk));
            lk->h = (unsigned char)tc[i].h;
            lk->a = (unsigned char)tc[i].x;
            lk->b = (unsigned char)tc[i].y;
            linked |= 1u << tc[i].h;
            for (s0 = i; s0 < j; s0 = s1) {
                int cnt;
                for (s1 = s0 + 1; s1 < j && tc[s1].c - tc[s1 - 1].c <= SOFT_SIDE_SPLIT; s1++) {}
                cnt = (int)(s1 - s0);
                if (lk->ns < SOFT_LINK_SPANS) {
                    lk->lo[lk->ns] = tc[s0].c;
                    lk->hi[lk->ns] = tc[s1 - 1].c;
                    lk->n[lk->ns] = cnt;
                    lk->ns++;
                } else {
                    /* The smallest span gives way. */
                    int s, low = 0;
                    for (s = 1; s < SOFT_LINK_SPANS; s++)
                        if (lk->n[s] < lk->n[low]) low = s;
                    if (cnt > lk->n[low]) {
                        lk->lo[low] = tc[s0].c;
                        lk->hi[low] = tc[s1 - 1].c;
                        lk->n[low] = cnt;
                    }
                }
            }
        }
    }
    if (!ok) {
        /* Too many groups or joins to tell apart: the panels alone, every hinge joined at the plate's middle. */
        gr->nclu = gr->nlink = 0;
        g_geo_plain++;
        goto out;
    }
    gr->nclu = nc;
    g_geo_groups += nc;
    g_geo_links += gr->nlink;
    /* Each panel's box: its groups'. */
    for (p = 0; p < np; p++) {
        int any = 0;
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (k = 0; k < nc; k++) {
            int e;
            if (gr->clu_pan[k] != p) continue;
            any = 1;
            for (e = 0; e < 3; e++) {
                if (gr->clu_lo[k][e] < lo[e]) lo[e] = gr->clu_lo[k][e];
                if (gr->clu_hi[k][e] > hi[e]) hi[e] = gr->clu_hi[k][e];
            }
        }
        if (any) {
            memcpy(L->blo[p], lo, sizeof(lo));
            memcpy(L->bhi[p], hi, sizeof(hi));
        }
    }
    L->apart = ~linked & ((1u << nh) - 1u);
    soft_group_axes(gr, 0);
    {
        /* Until what they touch is read (support_panels): the groups the joins do not tie to those of the panels its
           mounts hold on its car rest on themselves (as the model has them). */
        unsigned reach = 0, grow;
        int half = L->nu / 2;
        for (k = 0; k < nc; k++) {
            int col = gr->clu_pan[k] % L->nu;
            if (!gr->wing || col == half - 1 || col == half) reach |= 1u << k;
        }
        do {
            grow = reach;
            for (k = 0; k < gr->nlink; k++) {
                if (grow >> gr->link[k].a & 1u) grow |= 1u << gr->link[k].b;
                if (grow >> gr->link[k].b & 1u) grow |= 1u << gr->link[k].a;
            }
            if (grow == reach) break;
            reach = grow;
        } while (1);
        gr->clu_self = ~reach & (nc >= 32 ? 0xFFFFFFFFu : (1u << nc) - 1u);
    }
    for (h = 0; h < nh; h++) {
        float d = fabsf(L->hc[h] - mid);
        g_hinge_apart += (int)(L->apart >> h & 1u);
        if (d > 0.002f) g_hinge_moved++;
        if (d > g_hinge_most) g_hinge_most = d;
    }
    for (p = 0; p < np; p++) g_panel_empty += (int)(L->empty >> p & 1u);
    /* Each vertex's group: its triangles' at the closest level; at the others the nearest vertex's of the closest level in
       its panel (cells of 5 cm around it), else its panel's largest group. */
    big = malloc((size_t)np * sizeof(int));
    percl = calloc((size_t)nc, sizeof(int));
    if (!big || !percl) goto out;
    for (i = 0; i < n; i++) percl[clu[i]]++;
    for (p = 0; p < np; p++) {
        big[p] = 0xFF;
        for (k = 0; k < nc; k++)
            if (gr->clu_pan[k] == p && (big[p] == 0xFF || percl[k] > percl[big[p]])) big[p] = k;
    }
    for (i = 0; i < n; i++) {
        SpinPart *part = &g_parts[tr[i].part];
        if (!part->scl) {
            part->scl = malloc((size_t)part->vcount);
            if (!part->scl) continue;
            memset(part->scl, 0xFF, (size_t)part->vcount);
        }
        for (j = 0; j < 3; j++) part->scl[part->indices[tr[i].at + (int)j]] = (uint8_t)clu[i];
    }
    /* The closest level's corners by cell of 5 cm and panel (for the other levels). */
    for (i = 0; i < n; i++) {
        for (j = 0; j < 3; j++) {
            const float *v = tr[i].v[j];
            int64_t q0 = (int64_t)floorf(v[0] / 0.05f) & 0xFFFFF, q1 = (int64_t)floorf(v[1] / 0.05f) & 0xFFFFF, q2 = (int64_t)floorf(v[2] / 0.05f) & 0xFFFFF;
            keys[3 * i + j].key = (int64_t)tr[i].pan << 60 | q0 << 40 | q1 << 20 | q2;
            keys[3 * i + j].tri = (int)(3 * i + j);
        }
    }
    qsort(keys, 3 * n, sizeof(GeoKey), geo_key_cmp);
    for (p = 0; p < g_part_count; p++) {
        SpinPart *part = &g_parts[p];
        int v;
        if (part->instance != gr->inst || part->scene || !part->verts || !part->indices || part->corner || part->susp || part->lod_in == lodmin) continue;
        if (!part->scl && !(part->scl = malloc((size_t)part->vcount))) continue;
        /* Each vertex's panel first: its triangles' (scl holds it for now). */
        for (v = 0; v < part->vcount; v++) part->scl[v] = (uint8_t)soft_panel_of(L, part->verts + (size_t)v * 8);
        for (t = 0; t + 2 < part->icount; t += 3) {
            float c[3] = {0, 0, 0};
            int pn;
            for (j = 0; j < 3; j++)
                for (k = 0; k < 3; k++) c[k] += part->verts[(size_t)part->indices[t + (int)j] * 8 + k] / 3.0f;
            pn = soft_panel_of(L, c);
            for (j = 0; j < 3; j++) part->scl[part->indices[t + (int)j]] = (uint8_t)pn;
        }
        for (v = 0; v < part->vcount; v++) {
            const float *x = part->verts + (size_t)v * 8;
            int pn = part->scl[v], dx, dy, dz, bestc = -1;
            float bd = 1e30f;
            for (dx = -1; dx <= 1; dx++) {
                for (dy = -1; dy <= 1; dy++) {
                    for (dz = -1; dz <= 1; dz++) {
                        int64_t q0 = ((int64_t)floorf(x[0] / 0.05f) + dx) & 0xFFFFF, q1 = ((int64_t)floorf(x[1] / 0.05f) + dy) & 0xFFFFF,
                                q2 = ((int64_t)floorf(x[2] / 0.05f) + dz) & 0xFFFFF, key = (int64_t)pn << 60 | q0 << 40 | q1 << 20 | q2;
                        size_t lo = 0, hi = 3 * n, r;
                        while (lo < hi) {
                            size_t m = (lo + hi) / 2;
                            if (keys[m].key < key) lo = m + 1;
                            else hi = m;
                        }
                        for (r = lo; r < 3 * n && keys[r].key == key; r++) {
                            const float *y = tr[keys[r].tri / 3].v[keys[r].tri % 3];
                            float d = (x[0] - y[0]) * (x[0] - y[0]) + (x[1] - y[1]) * (x[1] - y[1]) + (x[2] - y[2]) * (x[2] - y[2]);
                            if (d < bd) {
                                bd = d;
                                bestc = clu[keys[r].tri / 3];
                            }
                        }
                    }
                }
            }
            part->scl[v] = (uint8_t)(bestc >= 0 ? bestc : pn < np ? big[pn] : 0xFF);
        }
    }
out:
    free(tr);
    free(keys);
    free(tc);
    free(par);
    free(clu);
    free(big);
    free(percl);
}

/* The model's groups, their panels and each of their vertices' panels, read at the model's load before its CPU meshes
   are let go (they are kept for these). With split, a part not yet cut by panel is cut: 1 when one was (the
   deformation's tables are then made again on the parts cut, and this is called again). */
static int soft_prepare(int split) {
    int i, p, v, k, cut = 0, parts = 0, v0 = 0, v1 = 0, t0 = 0, t1 = 0;
    soft_model_free(g_m);
    g_hinge_moved = g_hinge_apart = g_panel_empty = g_geo_groups = g_geo_links = g_geo_plain = 0;
    g_geo_us = 0;
    g_hinge_most = 0;
    g_soft_moves = port_on(PORT_SOFT_PIECES);
    if ((!g_soft_moves && !port_on(PORT_PART_AIR_TEAR)) || g_variant != VARIANT_RACE) return 0;
    g_soft_rule.freq = port_value(PORT_SOFT_HINGE_FREQUENCY);
    g_soft_rule.damp = port_value(PORT_SOFT_HINGE_DAMPING);
    g_soft_rule.yield = port_value(PORT_SOFT_HINGE_YIELD) * 0.017453293f;
    g_soft_rule.brk = port_value(PORT_SOFT_HINGE_BREAK) * 0.017453293f;
    for (i = 0; i < g_inst_count; i++) {
        const SpinInstance *in = &g_inst[i];
        SoftGroup g;
        float area[3] = {0, 0, 0};
        int follower = 0, any = 0;
        memset(&g, 0, sizeof(g));
        g.inst = i;
        g.bit = in->piece >= 4 && in->piece < PHYS_GONE_N ? in->piece : -1;
        for (k = 0; k < 3; k++) {
            g.lo[k] = 1e30f;
            g.hi[k] = -1e30f;
        }
        for (p = 0; p < g_part_count; p++) {
            const SpinPart *part = &g_parts[p];
            int t;
            if (part->instance != i || part->scene || !part->verts || part->vcount <= 0 || part->corner || part->susp) continue;
            if (part->dent == DENT_FLEX || part->dent == DENT_RIGID) follower = 1;
            any = 1;
            for (v = 0; v < part->vcount; v++) {
                for (k = 0; k < 3; k++) {
                    float x = part->verts[(size_t)v * 8 + k];
                    if (x < g.lo[k]) g.lo[k] = x;
                    if (x > g.hi[k]) g.hi[k] = x;
                }
            }
            /* The faces' areas along each axis: the plate's normal. */
            for (t = 0; part->indices && t + 2 < part->icount; t += 3) {
                const float *a = part->verts + (size_t)part->indices[t] * 8, *b = part->verts + (size_t)part->indices[t + 1] * 8,
                            *c = part->verts + (size_t)part->indices[t + 2] * 8;
                float e1[3], e2[3];
                for (k = 0; k < 3; k++) {
                    e1[k] = b[k] - a[k];
                    e2[k] = c[k] - a[k];
                }
                area[0] += fabsf(e1[1] * e2[2] - e1[2] * e2[1]);
                area[1] += fabsf(e1[2] * e2[0] - e1[0] * e2[2]);
                area[2] += fabsf(e1[0] * e2[1] - e1[1] * e2[0]);
            }
        }
        if (!any) continue;
        /* A follower of the body that is not small (a bumper, a front clip; a lamp or a mirror stays whole), with the
           panels moving only. */
        if (g.bit < 0) {
            float d = 0;
            for (k = 0; k < 3; k++) d += (g.hi[k] - g.lo[k]) * (g.hi[k] - g.lo[k]);
            if (!g_soft_moves || !follower || in->light != LIGHT_NONE || d < 0.36f) continue;
        }
        g.wing = g.bit == 4 || g.bit == 5;
        soft_layout(&g.L, g.lo, g.hi, area);
        /* The hinges on their material, once its parts are cut by panel (the panels moving only). */
        if (g_soft_moves) {
            int whole = 1;
            for (p = 0; split && p < g_part_count; p++) {
                const SpinPart *part = &g_parts[p];
                if (part->instance == i && !part->scene && part->verts && part->vcount > 0 && !part->corner && !part->susp && !part->psplit) whole = 0;
            }
            if (whole) {
                uint64_t t0 = prof_now();
                soft_group_geometry(&g);
                g_geo_us += prof_now() - t0;
            }
        }
        {
            SoftGroup *grown = realloc(g_m->sg, (size_t)(g_m->sg_n + 1) * sizeof(SoftGroup));
            if (!grown) break;
            g_m->sg = grown;
            g_m->sg[g_m->sg_n] = g;
        }
        for (p = 0; p < g_part_count; p++) {
            SpinPart *part = &g_parts[p];
            int t;
            if (part->instance != i || part->scene || !part->verts || part->vcount <= 0 || part->corner || part->susp) continue;
            if (split && !part->psplit) {
                v0 += part->vcount;
                t0 += part->icount / 3;
                if (soft_clip_part(part, &g.L)) cut = 1;
                if (soft_split_part(part, &g.L)) cut = 1;
                v1 += part->vcount;
                t1 += part->icount / 3;
                parts++;
            }
            if (cut) continue;
            part->sw = malloc((size_t)part->vcount * sizeof(uint32_t));
            if (!part->sw) continue;
            /* Each vertex's own panel; its triangles' (one, once cut); its distance to the sides between them. */
            for (v = 0; v < part->vcount; v++) {
                int at = soft_panel_of(&g.L, part->verts + (size_t)v * 8);
                part->sw[v] = soft_word(at, at, 0, 0.0f);
            }
            for (t = 0; part->indices && t + 2 < part->icount; t += 3) {
                float c[3] = {0, 0, 0};
                int j, pn;
                for (j = 0; j < 3; j++)
                    for (k = 0; k < 3; k++) c[k] += part->verts[(size_t)part->indices[t + j] * 8 + k] / 3.0f;
                pn = soft_panel_of(&g.L, c);
                for (j = 0; j < 3; j++) {
                    uint32_t *w = &part->sw[part->indices[t + j]];
                    int at = (int)(*w & 15u);
                    unsigned need = soft_hinges_between(&g.L, at, pn);
                    *w = soft_word(at, pn, need, soft_side_distance(&g.L, need, part->verts + (size_t)part->indices[t + j] * 8));
                }
            }
            part->soft = (int16_t)(g_m->sg_n + 1);
        }
        g_m->sg_n++;
    }
    if (cut) {
        /* Port tool (log): what the cut by panel added. */
        char line[200];
        snprintf(line, sizeof(line), "soft pieces: %d groups, %d parts cut by panel: %d vertices to %d, %d triangles to %d", g_m->sg_n, parts, v0, v1, t0,
                 t1);
        glview_log(line);
    } else if (g_soft_moves && g_m->sg_n > 0) {
        /* Port tool (log): the groups of triangles and the hinges on their material (soft_group_geometry). */
        char line[320];
        snprintf(line, sizeof(line),
                 "soft pieces: %d groups of triangles, %d joins (%d pieces the panels alone); hinges on their material: %d moved off the plate's "
                 "middle (at most %.3f m), %d apart, %d panels empty; %.1f ms",
                 g_geo_groups, g_geo_links, g_geo_plain, g_hinge_moved, (double)g_hinge_most, g_hinge_apart, g_panel_empty, (double)g_geo_us / 1000.0);
        glview_log(line);
    }
    return cut;
}

static SoftCar *soft_car(DentCar *dc, int make) {
    SoftCar *sc;
    int k;
    if (!dc || g_m->sg_n <= 0) return 0;
    sc = dc->soft;
    if (sc && (sc->groups != g_m->sg_n || sc->parts != g_part_count)) {
        soft_car_free(sc);
        dc->soft = sc = 0;
    }
    if (sc || !make) return sc;
    sc = calloc(1, sizeof(SoftCar));
    if (!sc) return 0;
    sc->groups = g_m->sg_n;
    sc->parts = g_part_count;
    for (k = 0; k < SOFT_KINDS; k++) {
        sc->st[k] = calloc((size_t)sc->groups, sizeof(SoftState *));
        sc->v[k] = calloc((size_t)sc->parts, sizeof(float *));
        sc->vbo[k] = calloc((size_t)sc->parts, sizeof(unsigned));
        sc->wv[k] = calloc((size_t)sc->parts, sizeof(unsigned));
        if (!sc->st[k] || !sc->v[k] || !sc->vbo[k] || !sc->wv[k]) {
            soft_car_free(sc);
            return 0;
        }
    }
    dc->soft = sc;
    return sc;
}

/* The group's state of that kind (SOFT_*), made (at rest, held at its mounts) when asked: a piece's object from the
   piece as it was on its car when it was knocked off. */
static SoftState *soft_state(SoftCar *sc, int g, int make, int kind) {
    SoftState **at = &sc->st[kind][g], *s = *at;
    if (s || !make) return s;
    s = calloc(1, sizeof(SoftState));
    if (!s) return 0;
    if (kind == SOFT_OBJECT && sc->st[SOFT_CAR][g]) {
        *s = *sc->st[SOFT_CAR][g];
        s->frame = 0;
    } else {
        soft_build(&s->b, &g_m->sg[g].L);
        memset(s->clu_body, CLU_OWN, sizeof(s->clu_body));
    }
    s->ver = 1;
    *at = s;
    return s;
}

/* The mounts of a group's panels in its mode: a wing's middle columns or every panel of another piece; the kept half of a
   hanging piece (its loose crease weak: the half swings on it); every panel (weakly, env.hold) of a knocked off piece or
   of a half's object. */
/* The panels a group's mounts hold in a mode (0 on its mounts, 1 / 2 hanging from its high / low half, 3 and 4 an
   object: all of them, weakly). */
static unsigned soft_mounts(const SoftGroup *g, int mode) {
    unsigned m = 0;
    int n, half = g->L.nu / 2;
    for (n = 0; n < g->L.nu * g->L.nv; n++) {
        int i = n % g->L.nu, mount = g->wing ? (i == half - 1 || i == half) : 1;
        if (mode == 1) mount = g->wing ? i == half : i >= half;
        if (mode == 2) mount = g->wing ? i == half - 1 : i < half;
        if (mode >= 3) mount = 1;
        if (mount) m |= 1u << n;
    }
    return m;
}

static void soft_holds(SoftState *s, const SoftGroup *g) {
    SoftBody *b = &s->b;
    unsigned crease = soft_half_hinges(&b->L), mounts = soft_mounts(g, s->mode);
    int n, h;
    for (n = 0; n < b->np; n++) b->hold[n] = n < b->ng && (mounts >> n & 1u) && !(b->loose >> n & 1u) ? 1.0f : 0.0f;
    for (h = 0; h < b->nh; h++) b->hk[h] = (s->mode == 1 || s->mode == 2) && (crease >> h & 1u) ? 0.02f : 1.0f;
    /* A piece's object (or a half's) is held at its middle (soft_anchors), its mounts weakly: a hinge may break there. */
    if (s->mode >= 3) b->anchor = 0;
}

/* The pieces knocked off the car drawn and its halves torn off now (spin_car_soft's arguments): what still holds. */
static unsigned g_sup_gone, g_sup_cut;

/* ~Part Needs A Support: the groups of triangles of group g on its car that rest on what holds them now
   (SoftGroup.clu_sup: the body, a piece's half still on the car) in a panel its mounts hold in the mode (soft_mounts: a
   group that touches the body in a panel nothing holds holds nothing); 0 when the model gave nothing. PORTING "Nothing
   hangs on nothing: pieces and panels without a support (port choice)". */
static unsigned soft_clu_anchors(const SoftGroup *gr, int mode) {
    unsigned on = PHYS_SUP_BODY, a = 0, mounts = soft_mounts(gr, mode);
    int i, k;
    if (!gr->pan_ok || gr->nclu <= 0) return 0;
    for (i = 0; i < PHYS_PARTS; i++) {
        unsigned cut = g_sup_cut >> (2 * i) & 3u;
        if (g_sup_gone >> (4 + i) & 1u) continue;
        if (cut != 1) on |= PHYS_SUP_BIT(i, 0);
        if (cut != 2) on |= PHYS_SUP_BIT(i, 1);
    }
    for (k = 0; k < gr->nclu; k++)
        if ((gr->clu_sup[k] & on) && (mounts >> gr->clu_pan[k] & 1u)) a |= 1u << k;
    return a;
}

/* The panels that hold those groups (SoftBody.anchor: where a hinge may break). */
static unsigned soft_geo_anchors(const SoftGroup *gr, int mode) {
    unsigned a = soft_clu_anchors(gr, mode), pan = 0;
    int k;
    for (k = 0; k < gr->nclu; k++)
        if (a >> k & 1u) pan |= 1u << gr->clu_pan[k];
    return pan & ~gr->L.empty;
}

/* Whether group g at rest on its car (no state made) has a group of triangles its anchors no longer reach through the
   joins (a piece it rested on knocked off): then its state is made, and that group comes off. The groups that rest on
   themselves (clu_self) ride with their panels. */
static int soft_unheld(const SoftGroup *gr) {
    unsigned reach = soft_clu_anchors(gr, 0), grow, all = (gr->nclu >= 32 ? 0xFFFFFFFFu : (1u << gr->nclu) - 1u) & ~gr->clu_self;
    int k;
    if (!reach) return 0;
    do {
        grow = reach;
        for (k = 0; k < gr->nlink; k++) {
            const SoftLink *lk = &gr->link[k];
            if (grow >> lk->a & 1u) grow |= 1u << lk->b;
            if (grow >> lk->b & 1u) grow |= 1u << lk->a;
        }
        if (grow == reach) break;
        reach = grow;
    } while (1);
    return (all & ~reach) != 0;
}

/* The simulation's half torn off (1 low, 2 high, 0 none) on the piece: its panels gone, its crease broken. */
static void soft_cut(SoftState *s, int cut) {
    if (s->cut == cut) return;
    s->cut = cut;
    if (cut) {
        /* (A panel that already came off stays where it fell.) */
        s->b.gone |= soft_half_panels(&s->b.L, cut) & ~s->b.loose;
        s->b.broken |= soft_half_hinges(&s->b.L);
    }
    s->b.quiet = 0;
    s->ver++;
}

/* Part p drawn from its group's state of that kind (SOFT_*): each vertex its dented place carried by its panel (by two,
   welded across a fold), its normal turned; a vertex of a panel gone at its panel's middle (its triangles have no area);
   a panel come off where it is in the world, brought into the frame drawn now. */
static void soft_write_part(DentCar *dc, SoftCar *sc, int p, int kind) {
    SpinPart *part = &g_parts[p];
    const SoftState *s = sc->st[kind][part->soft - 1];
    const SoftGroup *gr = &g_m->sg[part->soft - 1];
    float m[SOFT_BODIES][9], tr[SOFT_BODIES][3], *out, **keep = &sc->v[kind][p];
    unsigned *buf = &sc->vbo[kind][p];
    const float *base;
    GmtPrim prim;
    size_t bytes;
    uint8_t *data;
    int v, k, n;
    if (!part->sw || !part->verts) return;
    if (!*keep && !(*keep = malloc((size_t)part->vcount * 8 * sizeof(float)))) return;
    for (n = 0; n < s->b.np; n++) {
        soft_pose(&s->b, n, m[n], tr[n]);
        if ((s->b.loose >> n & 1u) && s->fon) {
            /* The world's pose into the frame's: x -> R (x - fp), M -> R M (R's rows the frame's axes, fr). */
            float mw[9], tw[3];
            int i, j;
            memcpy(mw, m[n], sizeof(mw));
            for (i = 0; i < 3; i++) tw[i] = tr[n][i] - s->fp[i];
            for (i = 0; i < 3; i++) {
                tr[n][i] = s->fr[3 * i] * tw[0] + s->fr[3 * i + 1] * tw[1] + s->fr[3 * i + 2] * tw[2];
                for (j = 0; j < 3; j++) m[n][3 * i + j] = s->fr[3 * i] * mw[j] + s->fr[3 * i + 1] * mw[3 + j] + s->fr[3 * i + 2] * mw[6 + j];
            }
        }
    }
    base = dent_verts(dc, p);
    out = *keep;
    for (v = 0; v < part->vcount; v++) {
        const float *x = base + (size_t)v * 8;
        float *o = out + (size_t)v * 8, d[3], f;
        int at, tri, j = soft_carrier(&s->b, part->sw[v], &at, &tri, &f), q, cl = part->scl ? part->scl[v] : CLU_OWN;
        if (cl < gr->nclu && s->clu_body[cl] != CLU_OWN) {
            /* Its group came off alone: carried by its own body (none here: at its panel's middle, no area). */
            int bd = s->clu_body[cl];
            if (bd == CLU_AWAY || bd >= s->b.np || (s->b.gone >> bd & 1u)) {
                memcpy(o, tr[tri], 3 * sizeof(float));
                memcpy(o + 3, x + 3, 5 * sizeof(float));
                continue;
            }
            j = bd;
        } else if (s->b.gone >> tri & 1u) {
            memcpy(o, tr[tri], 3 * sizeof(float));
            memcpy(o + 3, x + 3, 5 * sizeof(float));
            continue;
        }
        for (k = 0; k < 6; k++) o[k] = 0;
        for (q = 0; q < 2; q++) {
            int pn = j >= 0 ? j : q ? tri : at;
            float wq = j >= 0 ? (q ? 0.0f : 1.0f) : q ? f : 1.0f - f;
            if (!(wq > 0.0f)) continue;
            for (k = 0; k < 3; k++) d[k] = x[k] - s->b.c0[pn][k];
            for (k = 0; k < 3; k++) {
                o[k] += wq * (tr[pn][k] + m[pn][3 * k] * d[0] + m[pn][3 * k + 1] * d[1] + m[pn][3 * k + 2] * d[2]);
                o[3 + k] += wq * (m[pn][3 * k] * x[3] + m[pn][3 * k + 1] * x[4] + m[pn][3 * k + 2] * x[5]);
            }
        }
        if (j < 0) {
            float l = sqrtf(o[3] * o[3] + o[4] * o[4] + o[5] * o[5]);
            if (l > 1.0e-6f)
                for (k = 3; k < 6; k++) o[k] /= l;
        }
        o[6] = x[6];
        o[7] = x[7];
    }
    if (g_soft_measure && part->indices) {
        int t, e;
        for (t = 0; t + 2 < part->icount; t += 3) {
            int i0, i1;
            float f0;
            if (s->b.gone >> (part->sw[part->indices[t]] >> 4 & 15u) & 1u) continue;
            for (e = 0; e < 3; e++) {
                int va = part->indices[t + e], vb = part->indices[t + (e + 1) % 3];
                const float *a0 = base + (size_t)va * 8, *b0 = base + (size_t)vb * 8, *a1 = out + (size_t)va * 8, *b1 = out + (size_t)vb * 8;
                float l0 = 0, l1 = 0, r;
                int ca = soft_carrier(&s->b, part->sw[va], &i0, &i1, &f0), cb = soft_carrier(&s->b, part->sw[vb], &i0, &i1, &f0);
                for (k = 0; k < 3; k++) {
                    l0 += (a0[k] - b0[k]) * (a0[k] - b0[k]);
                    l1 += (a1[k] - b1[k]) * (a1[k] - b1[k]);
                }
                l0 = sqrtf(l0);
                l1 = sqrtf(l1);
                if (!(l0 > 0.002f)) continue;
                r = l1 / l0 - 1.0f;
                g_soft_edges.n++;
                if (ca >= 0 && ca == cb) {
                    if (r > g_soft_edges.up_in) g_soft_edges.up_in = r;
                    if (l1 - l0 > g_soft_edges.upm_in) g_soft_edges.upm_in = l1 - l0;
                } else {
                    if (r > g_soft_edges.up_x) g_soft_edges.up_x = r;
                    if (l1 - l0 > g_soft_edges.upm_x) g_soft_edges.upm_x = l1 - l0;
                }
                if (r < g_soft_edges.down) g_soft_edges.down = r;
            }
        }
    }
    memset(&prim, 0, sizeof(prim));
    prim.verts = out;
    prim.vcount = part->vcount;
    prim.uv4 = part->uv4;
    prim.colors = part->colors;
    prim.bump = part->bump;
    bytes = (size_t)part->vcount * (size_t)rvert_stride(part_rmat(part));
    data = malloc(bytes);
    if (!data) return;
    rvert_write(&prim, part_rmat(part), 0, data);
    if (!*buf) *buf = gfx_buf_new();
    if (!gfx_buf_data(*buf, GFX_VERTICES, bytes, data, 1, "soft car part")) gfx_buf_free(buf);
    free(data);
    g_soft_uploads++;
    sc->wv[kind][p] = s->ver;
}

/* A group's state of that kind given back with its buffers. */
static void soft_kind_off(SoftCar *sc, int g, int kind) {
    int p;
    free(sc->st[kind][g]);
    sc->st[kind][g] = 0;
    for (p = 0; p < sc->parts; p++) {
        if (g_parts[p].soft != g + 1) continue;
        free(sc->v[kind][p]);
        sc->v[kind][p] = 0;
        sc->wv[kind][p] = 0;
        gfx_buf_free(&sc->vbo[kind][p]);
    }
}

/* A group back at rest on its car (a repair, the car reloaded at the monitor, its half put back): the piece's state given
   back. The object of a piece knocked off and the object of a half the air tore off keep theirs: they still lie where
   they went (the game's pieces stay on the track until Parts Duration, spec_circuits 10.6). Until 25 November 2026 a
   repair gave the half's state back too, and the half lying on the track was no longer drawn. */
static void soft_group_off(SoftCar *sc, int g) {
    soft_kind_off(sc, g, SOFT_CAR);
}

/* A group before its tear (a replay gone back): the piece's state and its half's given back (the half's object is made
   again from the piece when the replay passes the tear again). */
static void soft_group_back(SoftCar *sc, int g) {
    soft_kind_off(sc, g, SOFT_CAR);
    soft_kind_off(sc, g, SOFT_HALF);
}

/* The buffer the car being drawn has for the part p from its soft piece (the state drawn: g_soft_which), made again first
   when its panels moved since (only the parts drawn are made: the level of detail seen), 0 none. */
static unsigned soft_vbo(int p) {
    DentCar *dc;
    SoftCar *sc;
    const SoftState *s;
    const SpinPart *part = &g_parts[p];
    if (!part->soft) return 0;
    dc = dent_car_of(g_draw_id, 0);
    sc = dc ? dc->soft : 0;
    if (!sc || sc->parts != g_part_count || p >= sc->parts) return 0;
    s = sc->st[g_soft_which][part->soft - 1];
    if (!s || !s->on) return 0;
    if (sc->wv[g_soft_which][p] != s->ver) {
        uint64_t t0 = prof_now();
        soft_write_part(dc, sc, p, g_soft_which);
        g_soft_us += (unsigned)(prof_now() - t0);
    }
    return sc->vbo[g_soft_which][p];
}

/* ---- Panels that come off (PORTING "Nothing hangs on nothing: pieces and panels without a support (port choice)") ----
   A panel whose hinges all broke on the way to the panels that hold the piece (its mounts on its car; a piece knocked off
   is held by its object, at its middle) hung on nothing: a weak spring to its rest, or no hold at all and its last pose
   drawn on. It comes off instead: from the frame's pose and velocity into the world's, no mount, no hinge to the rest,
   and it falls under gravity and the air onto the track's ground under it, where it slides and rests (the drawing only:
   its own state, made again when the drawn time goes back). The panels still held to the piece stay as they were. */

/* The panel of the piece nearest the point (car space) among those of the mask, -1 none. */
static int soft_nearest(const SoftBody *b, const float p[3], unsigned mask) {
    float best = 0;
    int n, k, at = -1;
    for (n = 0; n < b->np; n++) {
        float d = 0;
        if (!(mask >> n & 1u)) continue;
        for (k = 0; k < 3; k++) d += (b->c0[n][k] - p[k]) * (b->c0[n][k] - p[k]);
        if (at < 0 || d < best) {
            best = d;
            at = n;
        }
    }
    return at;
}

/* A quaternion (w, x, y, z) of a turn's matrix (m[3 i + j] row i, column j). */
static void soft_mat_quat(const float m[9], float q[4]) {
    float tr = m[0] + m[4] + m[8], r;
    if (tr > 0.0f) {
        r = sqrtf(1.0f + tr) * 2.0f;
        q[0] = 0.25f * r;
        q[1] = (m[7] - m[5]) / r;
        q[2] = (m[2] - m[6]) / r;
        q[3] = (m[3] - m[1]) / r;
    } else if (m[0] > m[4] && m[0] > m[8]) {
        r = sqrtf(1.0f + m[0] - m[4] - m[8]) * 2.0f;
        q[0] = (m[7] - m[5]) / r;
        q[1] = 0.25f * r;
        q[2] = (m[1] + m[3]) / r;
        q[3] = (m[2] + m[6]) / r;
    } else if (m[4] > m[8]) {
        r = sqrtf(1.0f + m[4] - m[0] - m[8]) * 2.0f;
        q[0] = (m[2] - m[6]) / r;
        q[1] = (m[1] + m[3]) / r;
        q[2] = 0.25f * r;
        q[3] = (m[5] + m[7]) / r;
    } else {
        r = sqrtf(1.0f + m[8] - m[0] - m[4]) * 2.0f;
        q[0] = (m[3] - m[1]) / r;
        q[1] = (m[2] + m[6]) / r;
        q[2] = (m[5] + m[7]) / r;
        q[3] = 0.25f * r;
    }
    r = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (r > 1.0e-12f) {
        int k;
        for (k = 0; k < 4; k++) q[k] /= r;
    }
}

/* The track's ground under each panel come off (its middle), else the last height found under it: each panel rests on
   the ground under it (one height for all of them, the one under their middle, left a panel that fell on a kerb, a bank
   or by a barrier in the air or under the ground). */
static void soft_loose_ground(SoftState *s) {
    int n;
    for (n = 0; n < s->b.np; n++) {
        float gy;
        if (!(s->b.loose >> n & 1u) || (s->b.gone >> n & 1u)) continue;
        if (track_height_draw(s->b.x[n][0], s->b.x[n][2], s->b.x[n][1] + 0.5f, &gy, 0)) s->lgy[n] = gy;
    }
}

/* Whether the car being drawn (its state drawn, g_soft_which; a piece's object: that piece) has a panel come off in the
   view (its cell's sphere about its place in the world). */
static int soft_loose_visible(void) {
    DentCar *dc = dent_car_of(g_draw_id, 0);
    SoftCar *sc = dc ? dc->soft : 0;
    int g, n;
    if (!sc || g_m->sg_n <= 0 || sc->groups != g_m->sg_n) return 0;
    for (g = 0; g < sc->groups; g++) {
        const SoftState *s = sc->st[g_soft_which][g];
        const SoftLayout *L;
        float r;
        if (!s || !s->b.loose || (g_piece_only >= 0 && g_m->sg[g].bit != g_piece_only)) continue;
        L = &s->b.L;
        r = 0.5f * sqrtf((L->hi[0] - L->lo[0]) * (L->hi[0] - L->lo[0]) + (L->hi[1] - L->lo[1]) * (L->hi[1] - L->lo[1]) +
                         (L->hi[2] - L->lo[2]) * (L->hi[2] - L->lo[2]));
        for (n = 0; n < s->b.np; n++) {
            if (((s->b.loose & ~s->b.gone) >> n & 1u) && sphere_visible(s->b.x[n], r)) return 1;
        }
    }
    return 0;
}

/* Whether the state drawn of the part's group has panels come off. */
static int soft_part_loose(const SpinPart *part) {
    DentCar *dc = dent_car_of(g_draw_id, 0);
    SoftCar *sc = dc ? dc->soft : 0;
    const SoftState *s;
    if (!sc || !part->soft || sc->parts != g_part_count || part->soft > sc->groups) return 0;
    s = sc->st[g_soft_which][part->soft - 1];
    return s && s->b.loose != 0;
}

/* The bodies of off (present panels, or bodies of their own just made for groups of triangles) come off at the time t
   (the state's frame, fp, fr, fv, set): their poses and velocities into the world's (the frame's turn not counted), no
   mount. */
static void soft_detach(SoftState *s, unsigned off, float t) {
    SoftBody *b = &s->b;
    int n, i, j;
    off &= ~b->loose & ~b->gone;
    if (!off || !s->fon) return;
    for (n = 0; n < b->np; n++) {
        float m[9], mw[9], tw[3], v[3], w[3];
        if (!(off >> n & 1u)) continue;
        soft_pose(b, n, m, tw);
        for (i = 0; i < 3; i++) {
            b->x[n][i] = s->fp[i] + s->fr[i] * tw[0] + s->fr[3 + i] * tw[1] + s->fr[6 + i] * tw[2];
            v[i] = s->fv[i] + s->fr[i] * b->v[n][0] + s->fr[3 + i] * b->v[n][1] + s->fr[6 + i] * b->v[n][2];
            w[i] = s->fr[i] * b->w[n][0] + s->fr[3 + i] * b->w[n][1] + s->fr[6 + i] * b->w[n][2];
            for (j = 0; j < 3; j++) mw[3 * i + j] = s->fr[i] * m[j] + s->fr[3 + i] * m[3 + j] + s->fr[6 + i] * m[6 + j];
        }
        memcpy(b->v[n], v, sizeof(v));
        memcpy(b->w[n], w, sizeof(w));
        soft_mat_quat(mw, b->q[n]);
        b->hold[n] = 0;
        g_soft_loose++;
    }
    if (!b->loose) s->lt = t;
    /* Its first ground: under each body, else a metre under it. */
    for (n = 0; n < b->np; n++) {
        if (off >> n & 1u) s->lgy[n] = b->x[n][1] - 1.0f;
    }
    b->loose |= off;
    s->lquiet = 0;
    soft_loose_ground(s);
    s->ver++;
}

static unsigned soft_anchors(const SoftState *s, int g, int kind);

/* The opening of a join's seam that stays (m): its points of touch's nearest distance to its hinge's axis times the
   hinge's set (the fold that stays: a panel that only shakes opens it for a moment). */
static float soft_join_gap(const SoftLink *lk, float hc, float set) {
    float d = 1e30f;
    int s;
    for (s = 0; s < lk->ns; s++) {
        float e = hc < lk->lo[s] ? lk->lo[s] - hc : hc > lk->hi[s] ? hc - lk->hi[s] : 0.0f;
        if (e < d) d = e;
    }
    return d * fabsf(set);
}

/* What no longer holds on comes off (PORTING "Nothing hangs on nothing: pieces and panels without a support (port
   choice)"), after each step of a group's state of that kind and each change of what holds it. Its groups of triangles
   (SoftGroup) are reached from those that rest on what holds the piece (soft_clu_anchors: on its car, those touching the
   body or a piece's half still on it, in its mode; else those of the panels soft_anchors gives) through the joins that
   hold: their hinge whole, their seam opened by less than ~Soft Seam Tear (soft_join_gap; 0: a seam never tears). A
   panel none of whose groups is reached comes off whole (its hinges broken: its vertices are its own); a group not
   reached in a panel that stays comes off alone, a body of its own from the panel's pose (soft_spare), and falls. A
   piece without groups read (more than SOFT_CLUSTERS): its panels the hinges no longer join to the anchors, as before. */
static void soft_settle(SoftState *s, int g, int kind, float t) {
    SoftBody *b = &s->b;
    const SoftGroup *gr = &g_m->sg[g];
    unsigned present = 0, panels, off = 0, cpres = 0, anc = 0, reach, grow, lost, held_pan = 0, with = 0, self_pan = 0;
    float tear = port_value(PORT_SOFT_SEAM_TEAR);
    int n, k, h;
    for (n = 0; n < b->np; n++) {
        if (!(b->gone >> n & 1u) && !(b->loose >> n & 1u)) present |= 1u << n;
    }
    if (!present || !s->fon) return;
    panels = soft_anchors(s, g, kind) & present;
    if (gr->nclu <= 0) {
        if (panels) soft_detach(s, present & ~soft_cluster(b, panels), t);
        return;
    }
    for (k = 0; k < gr->nclu; k++) {
        /* (The groups that rest on themselves ride with their panels: neither anchors nor lost.) */
        if (s->clu_body[k] == CLU_OWN && (present >> gr->clu_pan[k] & 1u) && !(gr->clu_self >> k & 1u)) cpres |= 1u << k;
    }
    if (kind == SOFT_CAR) anc = soft_clu_anchors(gr, s->mode) & cpres;
    if (!anc) {
        for (k = 0; k < gr->nclu; k++)
            if ((cpres >> k & 1u) && (panels >> gr->clu_pan[k] & 1u)) anc |= 1u << k;
    }
    if (!anc) return;
    reach = anc;
    do {
        grow = reach;
        for (k = 0; k < gr->nlink; k++) {
            const SoftLink *lk = &gr->link[k];
            if (!(cpres >> lk->a & 1u) || !(cpres >> lk->b & 1u) || (b->broken >> lk->h & 1u)) continue;
            if (tear > 0.0f && soft_join_gap(lk, b->L.hc[lk->h], b->set[lk->h]) > tear) continue;
            if (grow >> lk->a & 1u) grow |= 1u << lk->b;
            if (grow >> lk->b & 1u) grow |= 1u << lk->a;
        }
        if (grow == reach) break;
        reach = grow;
    } while (1);
    lost = cpres & ~reach;
    if (!lost) return;
    /* The panels none of whose groups is reached (and those without a group that the reached ones' panels no longer
       join): off whole, their hinges broken. */
    for (k = 0; k < gr->nclu; k++) {
        if (reach >> k & 1u) held_pan |= 1u << gr->clu_pan[k];
        if (cpres >> k & 1u) with |= 1u << gr->clu_pan[k];
        /* (A panel of groups that rest on themselves only stays as the model has it.) */
        if (gr->clu_self >> k & 1u) self_pan |= 1u << gr->clu_pan[k];
    }
    off = (with & ~held_pan) | (present & ~with & ~self_pan & ((1u << b->ng) - 1u) & ~soft_cluster(b, held_pan & present));
    off &= present;
    for (h = 0; h < b->nh; h++) {
        if ((off >> b->ha[h] & 1u) || (off >> b->hb[h] & 1u)) b->broken |= 1u << h;
    }
    /* The groups lost in a panel that stays: each a body of its own. */
    for (k = 0; k < gr->nclu; k++) {
        int sp;
        if (!(lost >> k & 1u) || (off >> gr->clu_pan[k] & 1u)) continue;
        sp = soft_spare(b, gr->clu_pan[k], gr->clu_lo[k], gr->clu_hi[k]);
        if (sp < 0) continue;
        s->clu_body[k] = (unsigned char)sp;
        off |= 1u << sp;
    }
    soft_detach(s, off, t);
}

/* The panels come off over the drawn time to t, in the world: gravity, still air, the track's ground under them. */
static void soft_loose_step(SoftState *s, float t) {
    SoftEnv env;
    float dt = t - s->lt;
    int quiet;
    uint64_t t0;
    if (!s->b.loose || !g_soft_moves) return;
    if (!(dt > 0.0f)) {
        if (dt < 0.0f) s->lt = t;
        return;
    }
    if (dt < 1.0f / 240.0f) return;
    s->lt = t;
    if (dt > 0.25f) dt = 0.25f;
    if (s->lquiet >= 60) return;
    t0 = prof_now();
    memset(&env, 0, sizeof(env));
    env.g[1] = -9.81f;
    env.t = t;
    soft_loose_ground(s);
    env.ground_y = -1e30f;
    env.ground_p = s->lgy;
    quiet = s->b.quiet;
    if (soft_step(&s->b, &g_soft_rule, &env, dt, 0, s->b.loose)) {
        s->lquiet = 0;
        s->ver++;
    } else {
        s->lquiet++;
    }
    s->b.quiet = quiet;
    g_soft_steps++;
    g_soft_us += (unsigned)(prof_now() - t0);
}

/* One step of a group's panels (chunk: its half's object) in the frame of axes rot (rows), moving at vel with acc
   (world), over dt. */
static void soft_group_step(DentCar *dc, SoftCar *sc, int g, const float rot[9], const float vel[3], const float acc[3], float dt, float t,
                            int kind) {
    SoftState *s = sc->st[kind][g];
    const SoftGroup *gr = &g_m->sg[g];
    SoftEnv env;
    SoftContact con;
    float gw[3] = {-acc[0], -9.81f - acc[1], -acc[2]};
    uint64_t t0 = prof_now();
    int k, c, n;
    memset(&env, 0, sizeof(env));
    for (k = 0; k < 3; k++) {
        env.g[k] = rot[3 * k] * gw[0] + rot[3 * k + 1] * gw[1] + rot[3 * k + 2] * gw[2];
        env.air[k] = -(rot[3 * k] * vel[0] + rot[3 * k + 1] * vel[1] + rot[3 * k + 2] * vel[2]);
    }
    /* A wing's downforce on the panels its mounts hold and the tips beside them (a half that hangs makes none). */
    env.lift = gr->wing && s->mode < 3 ? 0.008f : 0.0f;
    for (n = 0; n < s->b.np; n++) {
        int i = n % s->b.L.nu, half = s->b.L.nu / 2;
        if ((s->mode == 1 && i < half) || (s->mode == 2 && i >= half)) continue;
        env.lift_on |= 1u << n;
    }
    env.hold = s->mode >= 3 ? 0.05f : 1.0f - 0.7f * s->b.damage;
    env.t = t;
    env.ground_y = -1e30f;
    if (s->mode < 3) {
        /* The ground at rest under the car: its wheels' lowest points. */
        float gy = 0;
        int nw = 0;
        for (c = 0; c < 4; c++) {
            if (!g_wheel_found[c]) continue;
            gy += g_wheel_geom[c][1] - g_wheel_geom[c][3];
            nw++;
        }
        if (nw) env.ground_y = gy / (float)nw;
        memcpy(env.ground_v, env.air, sizeof(env.ground_v));
        env.ground_v[1] = 0;
    }
    {
        /* The panels still on the piece (those come off are the world's: soft_loose_step). */
        unsigned on = 0;
        for (n = 0; n < s->b.np; n++) {
            if (!(s->b.loose >> n & 1u)) on |= 1u << n;
        }
        if (soft_step(&s->b, &g_soft_rule, &env, dt, &con, on) || s->b.quiet < 60) s->ver++;
    }
    (void)dc;
    g_soft_steps++;
    g_soft_us += (unsigned)(prof_now() - t0);
}

/* What holds a group's panels to its piece now: on its car the panels its mounts hold in its mode (soft_holds); a
   piece's object (or a half's) is held at its middle, the panel nearest its object's origin (car space). */
static unsigned soft_anchors(const SoftState *s, int g, int kind) {
    const SoftBody *b = &s->b;
    unsigned present = 0, held = 0;
    int n;
    for (n = 0; n < b->np; n++) {
        if ((b->gone >> n & 1u) || (b->loose >> n & 1u)) continue;
        present |= 1u << n;
        if (b->hold[n] > 0.0f) held |= 1u << n;
    }
    if (kind == SOFT_CAR) {
        /* On its car: the panels that rest on what holds them (~Part Needs A Support), else those its mounts hold. */
        unsigned geo = soft_geo_anchors(&g_m->sg[g], s->mode) & present;
        return geo ? geo : held;
    }
    {
        const SoftGroup *gr = &g_m->sg[g];
        float o[3];
        int k;
        for (k = 0; k < 3; k++) o[k] = 0.5f * (gr->lo[k] + gr->hi[k]);
        if (gr->bit >= 4 && gr->bit < PHYS_GONE_N && g_m->piece[gr->bit].inst >= 0) {
            const SpinPiece *pc = &g_m->piece[gr->bit];
            const SpinInstance *in = &g_inst[pc->inst];
            for (k = 0; k < 3; k++) o[k] = in->pivot[k] + (kind == SOFT_HALF ? 0.5f * (pc->lo[k] + pc->hi[k]) : 0.0f);
            if (kind == SOFT_HALF && s->cut) {
                k = pc->hi[0] - pc->lo[0] >= pc->hi[2] - pc->lo[2] ? 0 : 2;
                o[k] += (s->cut == 2 ? -0.25f : 0.25f) * (pc->hi[k] - pc->lo[k]);
            }
        }
        n = soft_nearest(b, o, present);
        return n >= 0 ? 1u << n : 0;
    }
}

/* A dent of the car reaches its groups (spin_car_dent): kicked, softened, woken. A repair of either kind (the stop's trim,
   the reset's full repair) puts them back at rest. In a replay drawn from the records nothing here: the records hold what
   the dents and the repairs did. */
static void soft_dent(DentCar *dc, const DeformOp *op) {
    SoftCar *sc;
    int g, k;
    if (g_m->sg_n <= 0 || !op || g_soft_play) return;
    if (op->type != DEFORM_DENT) {
        if (!(sc = soft_car(dc, 0))) return;
        for (g = 0; g < sc->groups; g++) soft_group_off(sc, g);
        return;
    }
    if (!g_soft_moves || op->type != DEFORM_DENT || !(op->len > 0.0f) || !(sc = soft_car(dc, 1))) return;
    for (g = 0; g < sc->groups; g++) {
        const SoftGroup *gr = &g_m->sg[g];
        /* Its box within the dent's reach and 0.4 m more: a hit beside a piece shakes it. */
        float reach = op->len + 0.12f + 0.4f, dv[3];
        SoftState *s;
        int in = 1;
        for (k = 0; k < 3; k++) {
            if (op->p[k] < gr->lo[k] - reach || op->p[k] > gr->hi[k] + reach) in = 0;
        }
        if (!in || !(s = soft_state(sc, g, 1, 0))) continue;
        if (!s->on) {
            s->on = 1;
            soft_holds(s, gr);
        }
        s->b.damage += op->len / 0.25f;
        if (s->b.damage > 0.9f) s->b.damage = 0.9f;
        for (k = 0; k < 3; k++) dv[k] = op->v[k] / op->len * (op->len * 15.0f < 5.0f ? op->len * 15.0f : 5.0f);
        soft_kick(&s->b, op->p, dv, reach + 0.2f);
    }
}

/* A frame's pose that moved faster than any car between two times drawn jumped (a car put in its pit box or back on the
   track, a replay's cut): not a motion. Taken as one, its speed (the jump over a frame's time: thousands of m/s) and its
   acceleration (held to 30 g) flung the panels of its pieces, a hanging half above all, up over the car, and the folds
   kept their set there: plates standing in the air over the engine cover (PORTING "Nothing hangs on nothing: pieces and
   panels without a support (port choice)"). 200 m/s: 720 km/h, past any car's top speed and any piece's launch. */
#define SOFT_JUMP_SPEED 200.0f
static int soft_jump(const float now[3], const float before[3], float dt) {
    float d2 = 0;
    int k;
    for (k = 0; k < 3; k++) d2 += (now[k] - before[k]) * (now[k] - before[k]);
    return d2 > SOFT_JUMP_SPEED * SOFT_JUMP_SPEED * dt * dt;
}

/* Each frame, a car's groups on it (race.c, the main thread, before its views): its pose at the time drawn, its pieces
   hanging, the halves the air tore off (2 bits each, as semi) and the pieces knocked off. */
void spin_car_soft(int car, float t, const float pos[3], const float rot[9], unsigned semi, unsigned gone, unsigned cut) {
    DentCar *dc;
    SoftCar *sc;
    float dt, vel[3], acc[3];
    int g, k, back, make = (semi | cut) != 0;
    /* What holds the pieces' panels now (soft_geo_anchors); a piece knocked off may leave others' panels on nothing. */
    g_sup_gone = gone;
    g_sup_cut = cut;
    if (g_soft_moves && (gone >> 4) != 0) make = 1;
    if (g_m->sg_n <= 0 || !(dc = dent_car_of(car, make))) return;
    if (!(sc = soft_car(dc, make))) return;
    dt = t - sc->t;
    back = sc->seen && dt < 0.0f;
    if (back) {
        /* The drawn time went back (a replay without the records of its soft pieces, spin_car_soft_play): the panels that
           came off are not there yet; their pieces made again. */
        for (g = 0; g < sc->groups; g++) {
            int kd;
            for (kd = 0; kd < SOFT_KINDS; kd++) {
                if (sc->st[kd][g] && sc->st[kd][g]->b.loose) {
                    if (kd == SOFT_OBJECT) soft_kind_off(sc, g, kd);
                    else soft_group_back(sc, g);
                }
            }
        }
    }
    if (!sc->seen || dt < 0.0f || dt > 0.25f || soft_jump(pos, sc->pos, dt)) {
        memcpy(sc->pos, pos, sizeof(sc->pos));
        memset(sc->vel, 0, sizeof(sc->vel));
        memset(sc->acc, 0, sizeof(sc->acc));
        sc->t = t;
        sc->seen = 1;
        dt = 0.0f;
    }
    /* At most 240 steps a second (a frame shorter waits): the pose's differences over shorter times are noise. */
    if (dt < 1.0f / 240.0f) dt = 0.0f;
    if (dt > 0.0f) {
        float a = dt / (0.03f + dt);
        for (k = 0; k < 3; k++) {
            vel[k] = (pos[k] - sc->pos[k]) / dt;
            /* The frame's acceleration smoothed over 30 ms, held to 30 g (a crash's spike shakes the piece, no more). */
            acc[k] = sc->seen > 1 ? sc->acc[k] + a * ((vel[k] - sc->vel[k]) / dt - sc->acc[k]) : 0.0f;
            if (acc[k] > 300.0f) acc[k] = 300.0f;
            if (acc[k] < -300.0f) acc[k] = -300.0f;
        }
        memcpy(sc->pos, pos, sizeof(sc->pos));
        memcpy(sc->vel, vel, sizeof(sc->vel));
        memcpy(sc->acc, acc, sizeof(sc->acc));
        sc->t = t;
        sc->seen = 2;
    }
    for (g = 0; g < sc->groups; g++) {
        const SoftGroup *gr = &g_m->sg[g];
        int mode = 0, half = 0;
        SoftState *s;
        if (gr->bit >= 4) {
            mode = (int)(semi >> (2 * (gr->bit - 4)) & 3u);
            half = (int)(cut >> (2 * (gr->bit - 4)) & 3u);
            /* Knocked off just now: its object starts from the piece as it is (soft_state). */
            if ((gone >> gr->bit & 1u) && !(sc->gone >> gr->bit & 1u)) soft_kind_off(sc, g, SOFT_OBJECT);
            /* A half torn off just now (again after a repair): its object starts from the piece as it is
               (soft_object_frame); the state of a half torn off before the repair was its old object's. */
            if (half && half != (int)(sc->cut >> (2 * (gr->bit - 4)) & 3u)) soft_kind_off(sc, g, SOFT_HALF);
            if (gone >> gr->bit & 1u) continue; /* knocked off: its object's frame (soft_object_frame) */
        }
        {
            /* Made when it moves, when its half is torn off, or when a piece it rested on went (~Part Needs A Support). */
            int need = (g_soft_moves && mode != 0) || half != 0;
            if (!need && g_soft_moves && !sc->st[SOFT_CAR][g] && (gone >> 4) != 0) need = soft_unheld(gr);
            s = soft_state(sc, g, need, SOFT_CAR);
        }
        if (!s) continue;
        /* Its half put back (a repair, a replay gone back before the tear): the piece made again at rest (and, the time
           gone back, its half's object too). */
        if (s->cut && s->cut != half) {
            if (back) soft_group_back(sc, g);
            else soft_group_off(sc, g);
            if (!half && !(g_soft_moves && mode != 0)) continue;
            if (!(s = soft_state(sc, g, 1, SOFT_CAR))) continue;
        }
        /* Its frame now: the car's pose and velocity at the time drawn. */
        memcpy(s->fp, pos, sizeof(s->fp));
        memcpy(s->fr, rot, sizeof(s->fr));
        memcpy(s->fv, sc->vel, sizeof(s->fv));
        s->fon = 1;
        if (!s->on) {
            s->on = 1;
            if (mode != 0 && s->b.damage < 0.3f) s->b.damage = 0.3f;
            s->mode = -1;
        }
        if (s->mode != mode) {
            s->mode = mode;
            soft_holds(s, gr);
            s->b.quiet = 0;
        }
        /* What its panels rest on now: a hinge breaks only where each panel stays joined to one of them. */
        s->b.anchor = soft_geo_anchors(gr, mode);
        soft_cut(s, half);
        /* Without ~Soft Pieces the panels stand: the buffers made once, the half cut away. */
        if (!g_soft_moves || dt <= 0.0f) continue;
        /* The panels come off: where they lie in the world, drawn again as the car moves away from them. */
        if (s->b.loose) {
            soft_loose_step(s, t);
            if (dot3f(sc->vel, sc->vel) > 1.0e-6f) s->ver++;
        }
        /* Asleep after a second without motion, woken when the car moves faster than 1 m/s or turns hard. */
        if (s->b.quiet >= 60 && dot3f(sc->vel, sc->vel) < 1.0f && dot3f(sc->acc, sc->acc) < 4.0f) {
            soft_settle(s, g, SOFT_CAR, t);
            continue;
        }
        soft_group_step(dc, sc, g, rot, sc->vel, sc->acc, dt, t, SOFT_CAR);
        /* A panel its hinges no longer hold to the mounts comes off (a hinge broken, or the mounts changed). */
        soft_settle(s, g, SOFT_CAR, t);
    }
    sc->semi = semi;
    sc->gone = gone;
    sc->cut = cut;
}

/* The half's object made from the piece on its car (sc's SOFT_CAR state): its other panels gone, the crease broken; the
   panels of its half that already came off the car lie where they fell. */
static void soft_half_begin(SoftCar *sc, int g, SoftState *s, int half) {
    const SoftState *on = sc->st[SOFT_CAR][g];
    s->b.gone = soft_half_panels(&s->b.L, 3 - half) | (on ? on->b.loose & ((1u << s->b.ng) - 1u) : 0u) | s->b.L.empty;
    if (on) {
        int k;
        for (k = 0; k < SOFT_CLUSTERS; k++)
            if (on->clu_body[k] != CLU_OWN) s->clu_body[k] = CLU_AWAY;
    }
    s->b.broken |= soft_half_hinges(&s->b.L);
    s->cut = 3 - half;
    s->ver++;
    if (on) s->b.damage = on->b.damage;
}

/* A piece knocked off (spin_draw_piece, kind SOFT_OBJECT) or a half the air tore off (spin_draw_chunk, SOFT_HALF, its half
   drawn_half), drawn at its object's frame (P, R the car's frame that puts it there): its panels in that frame, once a
   frame. In a replay drawn from the records only the frame is set (spin_car_soft_play made the state). */
static void soft_object_frame(int bit, const float P[3], const float R[9], int kind, int drawn_half) {
    DentCar *dc;
    SoftCar *sc;
    SoftState *s;
    float c[3], cw[3], vel[3], acc[3], t = g_soft_clock, dt;
    unsigned frame = glview_frame_number();
    int g, k, half, chunk = kind == SOFT_HALF;
    if (g_m->sg_n <= 0 || !(dc = dent_car_of(g_draw_id, 1)) || !(sc = soft_car(dc, 1))) return;
    for (g = 0; g < sc->groups && g_m->sg[g].bit != bit; g++) {}
    if (g >= sc->groups) return;
    /* A half's object: the half drawn (race.c draws it from its tear on, also after a repair: it still lies where it
       went); the piece's object: the car's half torn off now. */
    half = chunk ? drawn_half : (int)(sc->cut >> (2 * (bit - 4)) & 3u);
    if (chunk && !half) return;
    if (!g_soft_moves && !half) return;
    if (g_soft_play) {
        /* The records hold the state; a half's object without one (never drawn live, so never recorded) is made from the
           piece as the record has it now, and stands. */
        s = sc->st[kind][g];
        if (!s && chunk && (s = soft_state(sc, g, 1, kind)) != 0) {
            soft_half_begin(sc, g, s, half);
            s->on = 1;
            s->rec_f = -1.0f;
        }
        if (!s || s->frame == frame) return;
        s->frame = frame;
        memcpy(s->fp, P, sizeof(s->fp));
        memcpy(s->fr, R, sizeof(s->fr));
        s->fon = 1;
        /* The panels come off live in the world: drawn again as the object moves. */
        if (s->b.loose) s->ver++;
        return;
    }
    if ((s = sc->st[kind][g]) && s->b.loose && s->seen && t < s->pt) {
        /* The drawn time went back (a replay): its panels that came off are not there yet. */
        soft_kind_off(sc, g, kind);
    }
    if (!(s = soft_state(sc, g, 1, kind)) || s->frame == frame) return;
    s->frame = frame;
    if (chunk && s->cut != 3 - half) {
        soft_half_begin(sc, g, s, half);
    } else if (!chunk) {
        soft_cut(s, half);
    }
    if (s->mode != (chunk ? 4 : 3)) {
        s->mode = chunk ? 4 : 3;
        s->on = 1;
        if (s->b.damage < 0.3f) s->b.damage = 0.3f;
        soft_holds(s, &g_m->sg[g]);
        s->seen = 0;
        s->b.quiet = 0;
    }
    /* Its frame now: the object's pose (its velocity below). */
    memcpy(s->fp, P, sizeof(s->fp));
    memcpy(s->fr, R, sizeof(s->fr));
    s->fon = 1;
    if (!g_soft_moves) return;
    for (k = 0; k < 3; k++) c[k] = 0.5f * (g_m->sg[g].lo[k] + g_m->sg[g].hi[k]);
    for (k = 0; k < 3; k++) cw[k] = P[k] + R[k] * c[0] + R[3 + k] * c[1] + R[6 + k] * c[2];
    dt = t - s->pt;
    /* The panels come off: where they lie in the world, drawn again as the object moves. */
    if (s->b.loose) {
        soft_loose_step(s, t);
        if (s->seen && dt > 0.0f) s->ver++;
    }
    if (s->seen && dt >= 0.0f && dt < 1.0f / 240.0f) return;
    if (!s->seen || !(dt > 0.0f) || dt > 0.25f || soft_jump(cw, s->pp, dt)) {
        memcpy(s->pp, cw, sizeof(s->pp));
        memset(s->pv, 0, sizeof(s->pv));
        memset(s->acc, 0, sizeof(s->acc));
        memset(s->fv, 0, sizeof(s->fv));
        s->pt = t;
        s->seen = 1;
        return;
    }
    for (k = 0; k < 3; k++) {
        vel[k] = (cw[k] - s->pp[k]) / dt;
        acc[k] = s->seen > 1 ? s->acc[k] + dt / (0.03f + dt) * ((vel[k] - s->pv[k]) / dt - s->acc[k]) : 0.0f;
        if (acc[k] > 300.0f) acc[k] = 300.0f;
        if (acc[k] < -300.0f) acc[k] = -300.0f;
    }
    memcpy(s->pp, cw, sizeof(s->pp));
    memcpy(s->pv, vel, sizeof(s->pv));
    memcpy(s->fv, vel, sizeof(s->fv));
    memcpy(s->acc, acc, sizeof(s->acc));
    s->pt = t;
    s->seen = 2;
    if (s->b.quiet >= 60 && dot3f(vel, vel) < 0.25f) return;
    soft_group_step(dc, sc, g, R, vel, acc, dt, t, kind);
    /* A panel its hinges no longer hold to the object's middle comes off. */
    soft_settle(s, g, kind, t);
}

/* ---- The soft pieces in the replays (PORTING "Soft pieces in the replays and at the monitor (port choice)") ----
   The soft pieces are the drawing's own simulation, stepped at the frames' times on the pose drawn. A replay's car is
   drawn from the samples the recorder thinned, at other frames' times: run again on it, the panels would not fold, break
   and come off as they did (the folds' set, the breaks and the panels that come off are thresholds), and a replay gone
   back started from the end's state. What the live drawing showed is recorded instead, as the game records its free
   objects rather than running them again (spec_replay 10.2): each group's state of each kind, whenever a panel moved
   past SNAP_TOL_X or SNAP_TOL_Q since its last record (at most once in SNAP_GAP) or its panels changed (a fold broken, a
   panel come off, a half cut, the state made or given back), in a record of its own (spin_car_soft_capture); race.c
   keeps them by car and time and the recorder writes them (the port's event, class 7). A replay draws each state from
   the records about its time (spin_car_soft_play): the last one at or before it, the panels' poses carried toward the
   next one by the share of the way; nothing steps. A replay without them (a file written before 25 November 2026) runs
   the panels again as before.
   A record (little-endian): its version, the group, the kind (bit 2: the state on; without it the state given back),
   the bodies np, the time (float); then the panels ng, the hinges nh, the mode, the half cut, the masks loose, gone and
   broken (16 bits), the count of the groups of triangles come off alone, the group's piece (its PHYS_GONE bit + 1, 0 a
   follower of the body) and a 16-bit sum of its box (snap_group_sign: a record of another model's group is left out),
   then each group come off alone (its index and its body); then each body not gone: on the piece its offset from its
   rest centre in the frame's axes (3 x int16, 1/SNAP_UNIT m), come off its place in the world (3 floats); then its turn
   as a rotation vector (3 x int16, 1/SNAP_TURN rad). */
#define SNAP_VER 1
#define SNAP_HEAD 22
#define SNAP_UNIT 4000.0f
#define SNAP_TURN (32767.0f / 3.14159265f)
#define SNAP_TOL_X 0.002f
#define SNAP_TOL_Q 0.004f
#define SNAP_GAP (1.0f / 30.0f)
/* A state whose frame stands still (a car stopped, a piece lying on the track: its frame moved less than 1 cm since its
   last record) and whose panels moved less than SNAP_STILL_X is recorded at most every SNAP_GAP_STILL: what still
   trembles is drawn between two records (a swing past it, a piece hit or torn, keeps SNAP_GAP). */
#define SNAP_GAP_STILL 0.25f
#define SNAP_STILL_X 0.01f

/* What the records last took of a state: its masks and poses, its frame's place, the record itself (written again at
   the last time the state was seen unchanged, before a record that follows a still spell: a replay then holds the still
   state until that moment instead of carrying it toward the next one over the whole spell). */
typedef struct SnapLast {
    int on, pending;
    unsigned ver;
    float t, tprev;
    int np, mode, cut;
    unsigned loose, gone, broken;
    unsigned char clu[SOFT_CLUSTERS];
    float x[SOFT_BODIES][3], q[SOFT_BODIES][4], fp[3];
    int rec_n;
    unsigned char rec[SPIN_SOFT_REC_MAX];
} SnapLast;

/* Port tool (the report): records made since the last report, and the time the records took (made or drawn), us. */
static unsigned g_snap_recs, g_snap_bytes, g_snap_us;

static void snap_put16(unsigned char *p, int v) {
    p[0] = (unsigned char)(v & 255);
    p[1] = (unsigned char)((v >> 8) & 255);
}

static int snap_get16(const unsigned char *p) {
    int v = p[0] | p[1] << 8;
    return v >= 32768 ? v - 65536 : v;
}

static int snap_q16(float v) {
    float r = v >= 0.0f ? v + 0.5f : v - 0.5f;
    if (r > 32767.0f) r = 32767.0f;
    if (r < -32767.0f) r = -32767.0f;
    return (int)r;
}

static float snap_most(float a, float b) {
    return a > b ? a : b;
}

/* A unit quaternion (w, x, y, z) as a rotation vector (its axis times its angle, the angle up to pi), and back. */
static void snap_quat_rv(const float q[4], float r[3]) {
    float w = q[0], x = q[1], y = q[2], z = q[3], s, a;
    int k;
    if (w < 0.0f) {
        w = -w;
        x = -x;
        y = -y;
        z = -z;
    }
    s = sqrtf(x * x + y * y + z * z);
    if (!(s > 1.0e-7f)) {
        r[0] = 2.0f * x;
        r[1] = 2.0f * y;
        r[2] = 2.0f * z;
        return;
    }
    a = 2.0f * atan2f(s, w);
    r[0] = x / s * a;
    r[1] = y / s * a;
    r[2] = z / s * a;
    for (k = 0; k < 3; k++) {
        if (!(r[k] == r[k])) r[k] = 0.0f;
    }
}

static void snap_rv_quat(const float r[3], float q[4]) {
    float a = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]), s;
    if (!(a > 1.0e-7f)) {
        q[0] = 1.0f;
        q[1] = 0.5f * r[0];
        q[2] = 0.5f * r[1];
        q[3] = 0.5f * r[2];
    } else {
        s = sinf(0.5f * a) / a;
        q[0] = cosf(0.5f * a);
        q[1] = r[0] * s;
        q[2] = r[1] * s;
        q[3] = r[2] * s;
    }
    s = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (s > 1.0e-12f) {
        int k;
        for (k = 0; k < 4; k++) q[k] /= s;
    }
}

/* A group's signature: its box at rest in millimetres, summed with weights (two models' groups of the same panels and
   hinges differ there). */
static int snap_group_sign(const SoftGroup *gr) {
    unsigned h = 0;
    int k;
    for (k = 0; k < 3; k++) {
        h = h * 31u + (unsigned)(int)floorf(gr->lo[k] * 1000.0f + 0.5f);
        h = h * 31u + (unsigned)(int)floorf(gr->hi[k] * 1000.0f + 0.5f);
    }
    return (int)(h & 0xFFFFu);
}

/* A state's record (SPIN_SOFT_REC_MAX bytes at most): its size. */
static int snap_encode(const SoftState *s, int g, int kind, float t, unsigned char *out) {
    const SoftBody *b = &s->b;
    const SoftGroup *gr = &g_m->sg[g];
    int n, k, at, ns = 0;
    out[0] = SNAP_VER;
    out[1] = (unsigned char)g;
    out[2] = (unsigned char)(kind | 4);
    out[3] = (unsigned char)b->np;
    memcpy(out + 4, &t, 4);
    out[8] = (unsigned char)b->ng;
    out[9] = (unsigned char)b->nh;
    out[10] = (unsigned char)(s->mode < 0 ? 0 : s->mode);
    out[11] = (unsigned char)s->cut;
    snap_put16(out + 12, (int)(b->loose & 0xFFFFu));
    snap_put16(out + 14, (int)(b->gone & 0xFFFFu));
    snap_put16(out + 16, (int)(b->broken & 0xFFFFu));
    at = SNAP_HEAD;
    for (k = 0; k < gr->nclu && k < SOFT_CLUSTERS; k++) {
        if (s->clu_body[k] == CLU_OWN) continue;
        out[at++] = (unsigned char)k;
        out[at++] = s->clu_body[k];
        ns++;
    }
    out[18] = (unsigned char)ns;
    out[19] = (unsigned char)(gr->bit + 1);
    snap_put16(out + 20, snap_group_sign(gr));
    for (n = 0; n < b->np; n++) {
        float r[3];
        if (b->gone >> n & 1u) continue;
        if (b->loose >> n & 1u) {
            memcpy(out + at, b->x[n], 12);
            at += 12;
        } else {
            for (k = 0; k < 3; k++) snap_put16(out + at + 2 * k, snap_q16((b->x[n][k] - b->c0[n][k]) * SNAP_UNIT));
            at += 6;
        }
        snap_quat_rv(b->q[n], r);
        for (k = 0; k < 3; k++) snap_put16(out + at + 2 * k, snap_q16(r[k] * SNAP_TURN));
        at += 6;
    }
    return at;
}

/* Whether a record fits group g of the model drawn (its panels and hinges, its bodies' entries all there). */
static int snap_fits(const unsigned char *r, int size, int g) {
    const SoftGroup *gr;
    unsigned loose, gone;
    int np, ns, n, need;
    if (!r || size < 8 || r[0] != SNAP_VER || r[1] != g || g >= g_m->sg_n) return 0;
    if (!(r[2] & 4)) return 1;
    gr = &g_m->sg[g];
    if (size < SNAP_HEAD || r[8] != gr->L.nu * gr->L.nv || r[9] != gr->L.nv * (gr->L.nu - 1) + (gr->L.nv - 1) * gr->L.nu) return 0;
    if (r[19] != gr->bit + 1 || (r[20] | r[21] << 8) != snap_group_sign(gr)) return 0;
    np = r[3];
    ns = r[18];
    if (np < r[8] || np > SOFT_BODIES || ns > SOFT_CLUSTERS) return 0;
    loose = (unsigned)(r[12] | r[13] << 8);
    gone = (unsigned)(r[14] | r[15] << 8);
    need = SNAP_HEAD + 2 * ns;
    for (n = 0; n < np; n++) {
        if (gone >> n & 1u) continue;
        need += (loose >> n & 1u) ? 18 : 12;
    }
    return size >= need;
}

/* The bodies' poses a record holds (each body not gone: its place, in the frame's axes or the world's, and its turn), c0
   the bodies' rest centres; the bodies given, a bit each. */
static unsigned snap_poses(const unsigned char *r, float (*c0)[3], float (*x)[3], float (*q)[4]) {
    unsigned loose = (unsigned)(r[12] | r[13] << 8), gone = (unsigned)(r[14] | r[15] << 8), have = 0;
    int n, k, at = SNAP_HEAD + 2 * r[18];
    for (n = 0; n < r[3]; n++) {
        float rv[3];
        if (gone >> n & 1u) continue;
        if (loose >> n & 1u) {
            memcpy(x[n], r + at, 12);
            at += 12;
        } else {
            for (k = 0; k < 3; k++) x[n][k] = c0[n][k] + (float)snap_get16(r + at + 2 * k) / SNAP_UNIT;
            at += 6;
        }
        for (k = 0; k < 3; k++) rv[k] = (float)snap_get16(r + at + 2 * k) / SNAP_TURN;
        at += 6;
        snap_rv_quat(rv, q[n]);
        have |= 1u << n;
    }
    return have;
}

/* State s of group g made from record a (its bodies' poses carried toward record b's by f, when b has the same bodies in
   the same places: on the piece or come off). */
static void snap_apply(SoftState *s, int g, const unsigned char *a, const unsigned char *b, float f) {
    const SoftGroup *gr = &g_m->sg[g];
    SoftBody *bd = &s->b;
    float xb[SOFT_BODIES][3], qb[SOFT_BODIES][4];
    unsigned have_a, have_b = 0;
    int n, k, ns = a[18], sp;
    soft_build(bd, &gr->L);
    memset(s->clu_body, CLU_OWN, sizeof(s->clu_body));
    /* The groups come off alone, each a body of its own made again from its panel (soft_spare), in their bodies' order. */
    for (sp = bd->ng; sp < a[3]; sp++) {
        for (k = 0; k < ns; k++) {
            int cl = a[SNAP_HEAD + 2 * k], body = a[SNAP_HEAD + 2 * k + 1];
            if (body != sp || cl >= gr->nclu) continue;
            soft_spare(bd, gr->clu_pan[cl], gr->clu_lo[cl], gr->clu_hi[cl]);
            break;
        }
        if (bd->np != sp + 1) soft_spare(bd, 0, bd->blo[0], bd->bhi[0]);
    }
    for (k = 0; k < ns; k++) {
        int cl = a[SNAP_HEAD + 2 * k];
        if (cl < SOFT_CLUSTERS) s->clu_body[cl] = a[SNAP_HEAD + 2 * k + 1];
    }
    bd->loose = (unsigned)(a[12] | a[13] << 8);
    bd->gone = (unsigned)(a[14] | a[15] << 8);
    bd->broken = (unsigned)(a[16] | a[17] << 8);
    s->mode = a[10];
    s->cut = a[11];
    have_a = snap_poses(a, bd->c0, bd->x, bd->q);
    /* Carried toward the next record only with the same bodies, the same panels come off, gone and broken (a change of
       them is the moment of the next record). */
    if (b && f > 0.0f && b[3] == a[3] && !memcmp(b + 12, a + 12, 6)) have_b = snap_poses(b, bd->c0, xb, qb);
    for (n = 0; n < bd->np; n++) {
        float d;
        if (!(have_a >> n & have_b >> n & 1u)) continue;
        d = bd->q[n][0] * qb[n][0] + bd->q[n][1] * qb[n][1] + bd->q[n][2] * qb[n][2] + bd->q[n][3] * qb[n][3];
        for (k = 0; k < 3; k++) bd->x[n][k] += f * (xb[n][k] - bd->x[n][k]);
        for (k = 0; k < 4; k++) bd->q[n][k] += f * ((d < 0.0f ? -qb[n][k] : qb[n][k]) - bd->q[n][k]);
        d = sqrtf(bd->q[n][0] * bd->q[n][0] + bd->q[n][1] * bd->q[n][1] + bd->q[n][2] * bd->q[n][2] + bd->q[n][3] * bd->q[n][3]);
        if (d > 1.0e-12f)
            for (k = 0; k < 4; k++) bd->q[n][k] /= d;
    }
    for (n = 0; n < bd->np; n++) bd->hold[n] = 0.0f;
    soft_refold(bd);
    s->on = 1;
    s->seen = 0;
    bd->quiet = 60;
}

void spin_car_soft_capture(int car, float t, SpinSoftPut put, void *ctx) {
    DentCar *dc;
    SoftCar *sc;
    unsigned char rec[SPIN_SOFT_REC_MAX];
    uint64_t t0;
    int g, kd, n, k;
    if (!put || g_soft_play || g_m->sg_n <= 0 || !(dc = dent_car_of(car, 0)) || !(sc = dc->soft) || sc->groups != g_m->sg_n) return;
    t0 = prof_now();
    for (kd = 0; kd < SOFT_KINDS; kd++) {
        for (g = 0; g < sc->groups; g++) {
            SoftState *s = sc->st[kd][g];
            SnapLast *L = sc->last[kd] ? sc->last[kd][g] : 0;
            const SoftBody *b;
            float ts, dev = 0;
            int discrete, size;
            if (!s || !s->on) {
                if (L && L->on) {
                    /* Given back (a repair, the car reloaded at the monitor, a piece knocked off again): a record
                       without the state. */
                    rec[0] = SNAP_VER;
                    rec[1] = (unsigned char)g;
                    rec[2] = (unsigned char)kd;
                    rec[3] = 0;
                    memcpy(rec + 4, &t, 4);
                    put(ctx, car, rec, 8);
                    g_snap_recs++;
                    g_snap_bytes += 8;
                    L->on = 0;
                    L->pending = 0;
                }
                continue;
            }
            /* A piece's object and a half's: the time of their last step (spin_draw_piece, spin_draw_chunk). */
            ts = kd == SOFT_CAR || !s->seen ? t : s->pt;
            if (L && L->on && s->ver == L->ver && !L->pending) {
                L->tprev = ts;
                continue;
            }
            if (!L) {
                if (!sc->last[kd] && !(sc->last[kd] = calloc((size_t)sc->groups, sizeof(SnapLast *)))) return;
                if (!(L = sc->last[kd][g] = calloc(1, sizeof(SnapLast)))) return;
            }
            b = &s->b;
            discrete = !L->on || L->np != b->np || L->mode != (s->mode < 0 ? 0 : s->mode) || L->cut != s->cut || L->loose != (b->loose & 0xFFFFu) ||
                       L->gone != (b->gone & 0xFFFFu) || L->broken != (b->broken & 0xFFFFu) || memcmp(L->clu, s->clu_body, sizeof(L->clu)) != 0;
            if (!discrete) {
                for (n = 0; n < b->np; n++) {
                    float dq = 0, sg;
                    if (b->gone >> n & 1u) continue;
                    for (k = 0; k < 3; k++) dev = snap_most(dev, fabsf(b->x[n][k] - L->x[n][k]));
                    for (k = 0; k < 4; k++) dq += b->q[n][k] * L->q[n][k];
                    sg = dq < 0.0f ? -1.0f : 1.0f;
                    for (k = 0; k < 4; k++) dev = snap_most(dev, fabsf(b->q[n][k] - sg * L->q[n][k]) * (SNAP_TOL_X / SNAP_TOL_Q));
                }
            }
            L->ver = s->ver;
            if (!discrete) {
                int still = L->on && dev < SNAP_STILL_X && fabsf(s->fp[0] - L->fp[0]) < 0.01f && fabsf(s->fp[1] - L->fp[1]) < 0.01f &&
                            fabsf(s->fp[2] - L->fp[2]) < 0.01f;
                /* Within the tolerance: nothing (a move left pending is recorded where it ends). */
                if (dev <= SNAP_TOL_X && !(L->pending && dev > 1.0e-4f)) {
                    L->pending = 0;
                    L->tprev = ts;
                    continue;
                }
                if (ts - L->t < (still ? SNAP_GAP_STILL : SNAP_GAP)) {
                    L->pending = 1;
                    L->tprev = ts;
                    continue;
                }
            }
            if (L->on && L->rec_n && !L->pending && L->tprev > L->t) {
                /* After a still spell: the last record again at the last time the state was seen so. */
                memcpy(rec, L->rec, (size_t)L->rec_n);
                memcpy(rec + 4, &L->tprev, 4);
                put(ctx, car, rec, L->rec_n);
                g_snap_recs++;
                g_snap_bytes += (unsigned)L->rec_n;
            }
            size = snap_encode(s, g, kd, ts, rec);
            put(ctx, car, rec, size);
            g_snap_recs++;
            g_snap_bytes += (unsigned)size;
            memcpy(L->rec, rec, (size_t)size);
            L->rec_n = size;
            memcpy(L->fp, s->fp, sizeof(L->fp));
            L->on = 1;
            L->pending = 0;
            L->t = ts;
            L->tprev = ts;
            L->np = b->np;
            L->mode = s->mode < 0 ? 0 : s->mode;
            L->cut = s->cut;
            L->loose = b->loose & 0xFFFFu;
            L->gone = b->gone & 0xFFFFu;
            L->broken = b->broken & 0xFFFFu;
            memcpy(L->clu, s->clu_body, sizeof(L->clu));
            memcpy(L->x, b->x, sizeof(L->x));
            memcpy(L->q, b->q, sizeof(L->q));
        }
    }
    g_snap_us += (unsigned)(prof_now() - t0);
}

void spin_soft_play(int on) {
    g_soft_play = on != 0;
}

void spin_car_soft_play(int car, float t, const float pos[3], const float rot[9], unsigned semi, unsigned gone, unsigned cut, SpinSoftGet get,
                        void *ctx) {
    DentCar *dc;
    SoftCar *sc;
    uint64_t t0 = prof_now();
    int g, kd;
    if (g_m->sg_n <= 0 || !get) return;
    dc = dent_car_of(car, 0);
    sc = dc ? soft_car(dc, 0) : 0;
    for (kd = 0; kd < SOFT_KINDS; kd++) {
        for (g = 0; g < g_m->sg_n; g++) {
            const unsigned char *a = 0, *b = 0;
            int asz = 0, bsz = 0;
            float f = 0;
            SoftState *s = sc ? sc->st[kd][g] : 0;
            if (!get(ctx, car, g * SOFT_KINDS + kd, t, &a, &asz, &b, &bsz, &f) || !snap_fits(a, asz, g) || !(a[2] & 4)) {
                /* At rest at this time (before its first record, or given back); a half's object made at its drawing
                   without a record (soft_object_frame) stays. */
                if (s && !(kd == SOFT_HALF && !s->rec_a && s->rec_f < 0.0f)) soft_kind_off(sc, g, kd);
                continue;
            }
            if (!sc) {
                if (!(dc = dent_car_of(car, 1)) || !(sc = soft_car(dc, 1))) {
                    g_snap_us += (unsigned)(prof_now() - t0);
                    return;
                }
            }
            if (b && (!snap_fits(b, bsz, g) || !(b[2] & 4))) b = 0;
            if (!s) {
                if (!(s = calloc(1, sizeof(SoftState)))) continue;
                sc->st[kd][g] = s;
                s->ver = 1;
            }
            if (s->rec_a != a || s->rec_b != b || s->rec_f != f) {
                snap_apply(s, g, a, b, f);
                s->rec_a = a;
                s->rec_b = b;
                s->rec_f = f;
                s->ver++;
            } else if (s->b.loose && kd == SOFT_CAR) {
                /* The panels come off live in the world: drawn again as the car moves. */
                s->ver++;
            }
            if (kd == SOFT_CAR) {
                memcpy(s->fp, pos, sizeof(s->fp));
                memcpy(s->fr, rot, sizeof(s->fr));
                s->fon = 1;
            }
        }
    }
    if (sc) {
        sc->semi = semi;
        sc->gone = gone;
        sc->cut = cut;
    }
    g_snap_us += (unsigned)(prof_now() - t0);
}

/* The live states while an instant replay draws the records (spin_soft_save, spin_soft_restore): every model's cars'
   states of every kind, and their cars' motion. */
typedef struct SoftSaved {
    SpinModel *m;
    int c, kind, g;
    SoftState st;
} SoftSaved;
typedef struct SoftSavedCar {
    SpinModel *m;
    int c, seen;
    float t, pos[3], vel[3], acc[3];
    unsigned semi, gone, cut;
} SoftSavedCar;
static SoftSaved *g_soft_saved;
static SoftSavedCar *g_soft_saved_car;
static int g_soft_saved_n, g_soft_saved_car_n, g_soft_saved_on;

void spin_soft_save(void) {
    int slot, c, kd, g, n = 0, nc = 0;
    g_soft_saved_n = g_soft_saved_car_n = 0;
    for (slot = 0; slot <= BODY_MODELS; slot++) {
        const SpinModel *m = g_models[slot];
        for (c = 0; m && c < m->dcar_n; c++) {
            const SoftCar *sc = m->dcar[c].soft;
            if (!sc) continue;
            nc++;
            for (kd = 0; kd < SOFT_KINDS; kd++)
                for (g = 0; g < sc->groups; g++) n += sc->st[kd][g] != 0;
        }
    }
    free(g_soft_saved);
    free(g_soft_saved_car);
    g_soft_saved = n ? malloc((size_t)n * sizeof(SoftSaved)) : 0;
    g_soft_saved_car = nc ? malloc((size_t)nc * sizeof(SoftSavedCar)) : 0;
    g_soft_saved_on = 1;
    for (slot = 0; slot <= BODY_MODELS; slot++) {
        SpinModel *m = g_models[slot];
        for (c = 0; m && c < m->dcar_n; c++) {
            const SoftCar *sc = m->dcar[c].soft;
            if (!sc) continue;
            if (g_soft_saved_car) {
                SoftSavedCar *k = &g_soft_saved_car[g_soft_saved_car_n++];
                k->m = m;
                k->c = c;
                k->seen = sc->seen;
                k->t = sc->t;
                memcpy(k->pos, sc->pos, sizeof(k->pos));
                memcpy(k->vel, sc->vel, sizeof(k->vel));
                memcpy(k->acc, sc->acc, sizeof(k->acc));
                k->semi = sc->semi;
                k->gone = sc->gone;
                k->cut = sc->cut;
            }
            for (kd = 0; kd < SOFT_KINDS; kd++) {
                for (g = 0; g < sc->groups; g++) {
                    SoftSaved *v;
                    if (!sc->st[kd][g] || !g_soft_saved) continue;
                    v = &g_soft_saved[g_soft_saved_n++];
                    v->m = m;
                    v->c = c;
                    v->kind = kd;
                    v->g = g;
                    v->st = *sc->st[kd][g];
                }
            }
        }
    }
}

void spin_soft_restore(void) {
    SpinModel *was = g_m;
    int slot, c, kd, g, i;
    if (!g_soft_saved_on) return;
    g_soft_saved_on = 0;
    for (slot = 0; slot <= BODY_MODELS; slot++) {
        SpinModel *m = g_models[slot];
        for (c = 0; m && c < m->dcar_n; c++) {
            SoftCar *sc = m->dcar[c].soft;
            if (!sc) continue;
            g_m = m;
            for (kd = 0; kd < SOFT_KINDS; kd++)
                for (g = 0; g < sc->groups; g++) soft_kind_off(sc, g, kd);
        }
    }
    for (i = 0; i < g_soft_saved_car_n; i++) {
        const SoftSavedCar *k = &g_soft_saved_car[i];
        SoftCar *sc = k->c < k->m->dcar_n ? k->m->dcar[k->c].soft : 0;
        if (!sc) continue;
        sc->seen = k->seen;
        sc->t = k->t;
        memcpy(sc->pos, k->pos, sizeof(sc->pos));
        memcpy(sc->vel, k->vel, sizeof(sc->vel));
        memcpy(sc->acc, k->acc, sizeof(sc->acc));
        sc->semi = k->semi;
        sc->gone = k->gone;
        sc->cut = k->cut;
    }
    for (i = 0; i < g_soft_saved_n; i++) {
        const SoftSaved *v = &g_soft_saved[i];
        SoftCar *sc = v->c < v->m->dcar_n ? v->m->dcar[v->c].soft : 0;
        SoftState *s;
        if (!sc || v->g >= sc->groups || sc->st[v->kind][v->g] || !(s = malloc(sizeof(SoftState)))) continue;
        *s = v->st;
        /* Its buffers made again at its next drawing (soft_kind_off gave them back). */
        s->ver++;
        s->frame = 0;
        sc->st[v->kind][v->g] = s;
    }
    g_m = was;
    free(g_soft_saved);
    free(g_soft_saved_car);
    g_soft_saved = 0;
    g_soft_saved_car = 0;
    g_soft_saved_n = g_soft_saved_car_n = 0;
}

void spin_car_soft_reload(int car) {
    DentCar *dc;
    SoftCar *sc;
    int g;
    if (g_m->sg_n <= 0 || !(dc = dent_car_of(car, 0)) || !(sc = soft_car(dc, 0))) return;
    for (g = 0; g < sc->groups; g++) soft_group_off(sc, g);
}

void spin_soft_digest(int car, char *out, size_t cap) {
    DentCar *dc = g_m->sg_n > 0 ? dent_car_of(car, 0) : 0;
    SoftCar *sc = dc ? dc->soft : 0;
    size_t n = 0;
    int g, kd;
    if (cap) out[0] = 0;
    if (!sc || sc->groups != g_m->sg_n) {
        snprintf(out, cap, "no soft pieces");
        return;
    }
    for (kd = 0; kd < SOFT_KINDS; kd++) {
        for (g = 0; g < sc->groups && n < cap; g++) {
            const SoftState *s = sc->st[kd][g];
            const SoftBody *b;
            float off = 0, turn = 0, lx = 0, ly = 0, lz = 0;
            int k, on = 0, lo = 0;
            if (!s || !s->on) continue;
            b = &s->b;
            for (k = 0; k < b->np; k++) {
                if (b->gone >> k & 1u) continue;
                if (b->loose >> k & 1u) {
                    lx += b->x[k][0];
                    ly += b->x[k][1];
                    lz += b->x[k][2];
                    lo++;
                    continue;
                }
                off += sqrtf((b->x[k][0] - b->c0[k][0]) * (b->x[k][0] - b->c0[k][0]) + (b->x[k][1] - b->c0[k][1]) * (b->x[k][1] - b->c0[k][1]) +
                             (b->x[k][2] - b->c0[k][2]) * (b->x[k][2] - b->c0[k][2]));
                turn += 2.0f * acosf(fabsf(b->q[k][0]) < 1.0f ? fabsf(b->q[k][0]) : 1.0f);
                on++;
            }
            n += (size_t)snprintf(out + n, cap - n, "%s%s %d: %d bodies, loose %#x gone %#x broken %#x, mean offset %.1f mm turn %.2f deg", n ? "; " : "",
                                  kd == SOFT_CAR ? "car" : kd == SOFT_HALF ? "half" : "object", g, b->np, b->loose, b->gone, b->broken,
                                  on ? 1000.0 * off / on : 0.0, on ? 57.29578 * turn / on : 0.0);
            if (lo && n < cap) n += (size_t)snprintf(out + n, cap - n, ", %d off at (%.2f %.2f %.2f)", lo, lx / lo, ly / lo, lz / lo);
        }
    }
    if (!n) snprintf(out, cap, "all at rest");
}

void spin_soft_rec_report(unsigned *recs, unsigned *bytes, unsigned *us) {
    *recs = g_snap_recs;
    *bytes = g_snap_bytes;
    *us = g_snap_us;
    g_snap_recs = g_snap_bytes = g_snap_us = 0;
}

/* ---- The port's followers of the body (port.h ~Lights Follow The Body, ~Parts Follow The Body, ~Follow Rigid Radius;
   PORTING "Deformation of the cars: the lights and the other parts follow the body (port choice)") ----
   The game dents only the meshes of the DeformableInstance (spec_deformation 7): the headlights, the rear lights, the
   mirrors, a front clip, an underside, the meshes of any instance the damage file does not name stay where they were
   while the body around them goes in, and float in front of a crushed nose. The port moves them with the body under
   them: each vertex of such a part takes the move of the FOLLOW_K body vertices nearest its rest place (the body's
   meshes of LODIn 0 the game dents), weighted by the inverse of their squared distance (a centimetre added); a small
   instance (its sphere's radius under ~Follow Rigid Radius: a lamp, a mirror, a handle) moves whole instead, turned and
   carried as the body vertices nearest it are (the rigid move that fits them best, Horn's quaternion), so that its shape
   is kept. The idea of carrying a rigid part by the body's points around it comes from the props and flexbodies of
   Rigs of Rods (docs.rigsofrods.org, the truck file's props and flexbodies; no code taken). Only the drawing moves: the
   simulation is the game's. Not followed: the wheels and their spindles, the spare wheels, the steering wheel, the
   wipers, the driver (helmet, body, arms), the cockpit's own instance, the suspension the wheels pull (the
   roadmap's "The deformation's suspension and hub"), the instruments, a showroom's scene. */
#define RIG_ANCH 32 /* the body vertices a rigid follower is carried by */
struct DentRig {
    int inst;
    int n;
    uint32_t anch[RIG_ANCH];
    float c0[3];
};

/* The body's vertices the followers are bound to: those of the parts the game dents, of LODIn 0, in cells of 0.1 m. */
typedef struct FollowBody {
    DentRec *rec;
    int n;
} FollowBody;

static int64_t follow_key(const float *q, int dx, int dy, int dz) {
    int64_t x = (int64_t)floorf(q[0] * 10.0f) + dx, y = (int64_t)floorf(q[1] * 10.0f) + dy, z = (int64_t)floorf(q[2] * 10.0f) + dz;
    return ((x & 0x1FFFFF) << 42) | ((y & 0x1FFFFF) << 21) | (z & 0x1FFFFF);
}

static const float *follow_rest(uint32_t ref) {
    return g_parts[ref >> 16].verts + (size_t)(ref & 0xFFFF) * 8;
}

/* The k body vertices nearest q (their refs and squared distances, nearest first), searched in growing shells of cells up
   to 2 m; how many were found. */
static int follow_nearest(const FollowBody *fb, const float *q, int k, uint32_t *ref, float *d2) {
    int found = 0, shell, i;
    for (shell = 0; shell <= 20 && found < k; shell++) {
        int dx, dy, dz;
        for (dx = -shell; dx <= shell; dx++) {
            for (dy = -shell; dy <= shell; dy++) {
                for (dz = -shell; dz <= shell; dz++) {
                    int64_t key;
                    int lo = 0, hi = fb->n, at;
                    if (dx != -shell && dx != shell && dy != -shell && dy != shell && dz != -shell && dz != shell) continue;
                    key = follow_key(q, dx, dy, dz);
                    while (lo < hi) {
                        int mid = (lo + hi) / 2;
                        if (fb->rec[mid].key < key) lo = mid + 1;
                        else hi = mid;
                    }
                    for (at = lo; at < fb->n && fb->rec[at].key == key; at++) {
                        uint32_t r = (uint32_t)fb->rec[at].part << 16 | (uint32_t)fb->rec[at].v;
                        const float *b = follow_rest(r);
                        float e = (b[0] - q[0]) * (b[0] - q[0]) + (b[1] - q[1]) * (b[1] - q[1]) + (b[2] - q[2]) * (b[2] - q[2]);
                        int j = found < k ? found : k;
                        if (found >= k && e >= d2[k - 1]) continue;
                        while (j > 0 && d2[j - 1] > e) {
                            if (j < k) {
                                d2[j] = d2[j - 1];
                                ref[j] = ref[j - 1];
                            }
                            j--;
                        }
                        d2[j] = e;
                        ref[j] = r;
                        if (found < k) found++;
                    }
                }
            }
        }
        /* A shell holds every vertex nearer than its inner side: once k are found, one more shell settles them. */
        if (found >= k && shell > 0 && d2[k - 1] <= (0.1f * (float)shell) * (0.1f * (float)shell)) break;
    }
    for (i = found; i < k; i++) ref[i] = 0xFFFFFFFFu;
    return found;
}

/* Whether an instance's parts may follow the body (the game's roles the port knows; see above). */
static int follow_inst_ok(int i) {
    static const char *const k_wipers[3] = {"WIPERLEFT", "WIPERFIGHT", "WIPERREAR"};
    const SpinInstance *in = &g_inst[i];
    int k;
    if (in->deform || in->steering || in->arms || in->driver || in->aux_corner || !(in->show & SHOW_OUTSIDE)) return 0;
    if (in->piece >= 0 && in->piece < 4) return 0;
    for (k = 0; k < 3; k++) {
        if (strcasecmp(in->name, k_wipers[k]) == 0) return 0;
    }
    if (strcasecmp(in->name, "SUSPENSION") == 0) return 0;
    for (k = 0; k < 4; k++) {
        if (g_m->susp_ins[k][0] && strcasecmp(in->name, g_m->susp_ins[k]) == 0) return 0;
    }
    /* Never follow/drag major body parts or debris (nosecones/sidepods/wings) with suspension/wheels. */
    if (strcasecmp(in->name, "FWING") == 0 || strcasecmp(in->name, "RWING") == 0 || strcasecmp(in->name, "BODY") == 0) return 0;
    if (strncasecmp(in->name, "DEBRIS", 6) == 0) return 0;
    return 1;
}

static void dent_follow_prepare(void) {
    int lights = port_on(PORT_LIGHTS_FOLLOW_BODY), others = port_on(PORT_PARTS_FOLLOW_BODY);
    float rigid_r = port_value(PORT_FOLLOW_RIGID_RADIUS);
    FollowBody fb;
    int p, v, i, k, n = 0;
    float *ilo, *ihi;
    if (!lights && !others) return;
    memset(&fb, 0, sizeof(fb));
    for (p = 0; p < g_part_count; p++) {
        if (g_parts[p].dent == DENT_GAME && g_parts[p].lod_in == 0.0f && g_parts[p].vcount < 65536) n += g_parts[p].vcount;
    }
    if (n <= 0 || g_part_count >= 65536) return;
    fb.rec = malloc((size_t)n * sizeof(DentRec));
    ilo = malloc((size_t)g_inst_count * 3 * sizeof(float));
    ihi = malloc((size_t)g_inst_count * 3 * sizeof(float));
    if (!fb.rec || !ilo || !ihi) goto out;
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        if (part->dent != DENT_GAME || part->lod_in != 0.0f || part->vcount >= 65536) continue;
        for (v = 0; v < part->vcount; v++) {
            fb.rec[fb.n].key = follow_key(part->verts + (size_t)v * 8, 0, 0, 0);
            fb.rec[fb.n].part = p;
            fb.rec[fb.n].v = v;
            fb.n++;
        }
    }
    qsort(fb.rec, (size_t)fb.n, sizeof(DentRec), dent_rec_cmp);
    /* Each instance's box over its parts (its sphere tells a small one). */
    for (i = 0; i < g_inst_count * 3; i++) {
        ilo[i] = 1e30f;
        ihi[i] = -1e30f;
    }
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        if (part->scene || part->instance < 0 || !part->verts) continue;
        for (v = 0; v < part->vcount; v++) {
            for (k = 0; k < 3; k++) {
                float x = part->verts[(size_t)v * 8 + k];
                if (x < ilo[part->instance * 3 + k]) ilo[part->instance * 3 + k] = x;
                if (x > ihi[part->instance * 3 + k]) ihi[part->instance * 3 + k] = x;
            }
        }
    }
    for (i = 0; i < g_inst_count; i++) {
        float c[3], r = 0.0f;
        int rigid, light = g_inst[i].light != LIGHT_NONE, any = 0, rg = -1;
        if (!follow_inst_ok(i) || !(light ? lights : others) || ihi[i * 3] < ilo[i * 3]) continue;
        for (k = 0; k < 3; k++) {
            c[k] = 0.5f * (ilo[i * 3 + k] + ihi[i * 3 + k]);
            r += (ihi[i * 3 + k] - ilo[i * 3 + k]) * (ihi[i * 3 + k] - ilo[i * 3 + k]);
        }
        r = 0.5f * sqrtf(r);
        rigid = r < rigid_r;
        for (p = 0; p < g_part_count; p++) {
            SpinPart *part = &g_parts[p];
            DentPart *dp;
            if (part->instance != i || part->scene || part->corner || part->susp || part->dash || part->dent || !part->verts || part->vcount <= 0) continue;
            if (!(dp = calloc(1, sizeof(DentPart)))) continue;
            dp->rig = -1;
            dent_bound(part, dp);
            if (!rigid) {
                dp->fref = malloc((size_t)part->vcount * FOLLOW_K * sizeof(uint32_t));
                dp->fw = malloc((size_t)part->vcount * FOLLOW_K * sizeof(float));
                if (!dp->fref || !dp->fw) {
                    dent_part_free(dp);
                    continue;
                }
                for (v = 0; v < part->vcount; v++) {
                    uint32_t *ref = dp->fref + (size_t)v * FOLLOW_K;
                    float *w = dp->fw + (size_t)v * FOLLOW_K, d2[FOLLOW_K], sum = 0.0f;
                    int got = follow_nearest(&fb, part->verts + (size_t)v * 8, FOLLOW_K, ref, d2), j;
                    for (j = 0; j < FOLLOW_K; j++) {
                        w[j] = j < got ? 1.0f / (d2[j] + 0.0001f) : 0.0f;
                        sum += w[j];
                    }
                    for (j = 0; j < FOLLOW_K; j++) w[j] = sum > 0.0f ? w[j] / sum : 0.0f;
                }
                part->dent = DENT_FLEX;
            } else {
                if (rg < 0) {
                    DentRig *grown = realloc(g_m->rig, (size_t)(g_m->rig_n + 1) * sizeof(DentRig));
                    float d2[RIG_ANCH];
                    if (!grown) {
                        dent_part_free(dp);
                        continue;
                    }
                    g_m->rig = grown;
                    rg = g_m->rig_n++;
                    memset(&g_m->rig[rg], 0, sizeof(DentRig));
                    g_m->rig[rg].inst = i;
                    /* Its anchors: the body vertices nearest its centre. */
                    g_m->rig[rg].n = follow_nearest(&fb, c, RIG_ANCH, g_m->rig[rg].anch, d2);
                    for (k = 0; k < g_m->rig[rg].n; k++) {
                        const float *b = follow_rest(g_m->rig[rg].anch[k]);
                        int j;
                        for (j = 0; j < 3; j++) g_m->rig[rg].c0[j] += b[j] / (float)g_m->rig[rg].n;
                    }
                }
                dp->rig = rg;
                part->dent = DENT_RIGID;
            }
            part->dp = dp;
            any = 1;
        }
        (void)any;
    }
out:
    free(fb.rec);
    free(ilo);
    free(ihi);
}

/* Port tool (test word "denttest", PORTING "Deformation of the cars: the lights and the other parts follow the body (port
   choice)"): a line for each model loaded, its instances by what the deformation does with them: the game dents them,
   they follow (lamps or others, whole or vertex by vertex), or they are left (the wheels, the driver...). */
static int g_dent_census;

void spin_dent_census(int on) {
    g_dent_census = on;
}

static void dent_census_line(void) {
    char out[2048];
    size_t len;
    int i, p, role;
    static const char *const k_roles[5] = {"dented", "lamps whole", "lamps by vertex", "others whole", "others by vertex"};
    if (!g_dent_census) return;
    {
        const char *name = strrchr(g_m->graphics, '/');
        const char *bs = strrchr(g_m->graphics, '\\');
        if (!name || (bs && bs > name)) name = bs;
        snprintf(out, sizeof(out), "spin: deformation census: %s:", name ? name + 1 : g_m->graphics);
    }
    for (role = 0; role < 6; role++) {
        int n = 0;
        len = strlen(out);
        snprintf(out + len, sizeof(out) - len, " %s [", role < 5 ? k_roles[role] : "left");
        for (i = 0; i < g_inst_count; i++) {
            int r = -1, any = 0;
            for (p = 0; p < g_part_count; p++) {
                const SpinPart *part = &g_parts[p];
                if (part->instance != i || part->scene) continue;
                any = 1;
                if (part->dent == DENT_GAME) r = 0;
                else if (part->dent == DENT_RIGID && r < 0) r = g_inst[i].light != LIGHT_NONE ? 1 : 3;
                else if (part->dent == DENT_FLEX && r < 0) r = g_inst[i].light != LIGHT_NONE ? 2 : 4;
            }
            if (!any) continue;
            if (r < 0) r = 5;
            if (r != role) continue;
            len = strlen(out);
            snprintf(out + len, sizeof(out) - len, "%s%s", n++ ? " " : "", g_inst[i].name);
        }
        len = strlen(out);
        snprintf(out + len, sizeof(out) - len, "]");
    }
    glview_log(out);
}

/* The rigid move (R, rest centroid c0 to c1) that carries a group's anchors from their rest places to their places of
   now best (least squares): Horn's unit quaternion, the eigenvector of the largest eigenvalue of his 4 x 4 matrix, by
   power iterations from no turn (a group whose anchors leave the turn undetermined keeps the nearest to none). 0 when
   every anchor is at rest. */
static int follow_rig_move(const DentCar *dc, const DentRig *rg, float r[9], float c1[3]) {
    double s[3][3] = {{0}}, nm[4][4], q[4] = {1, 0, 0, 0}, shift = 0.0;
    int k, i, j, it, moved = 0;
    if (rg->n <= 0) return 0;
    c1[0] = c1[1] = c1[2] = 0.0f;
    for (k = 0; k < rg->n; k++) {
        uint32_t ref = rg->anch[k];
        const float *a = dent_verts(dc, (int)(ref >> 16)) + (size_t)(ref & 0xFFFF) * 8, *b = follow_rest(ref);
        if (a[0] != b[0] || a[1] != b[1] || a[2] != b[2]) moved = 1;
        for (i = 0; i < 3; i++) c1[i] += a[i] / (float)rg->n;
    }
    if (!moved) return 0;
    for (k = 0; k < rg->n; k++) {
        uint32_t ref = rg->anch[k];
        const float *a = dent_verts(dc, (int)(ref >> 16)) + (size_t)(ref & 0xFFFF) * 8, *b = follow_rest(ref);
        for (i = 0; i < 3; i++) {
            for (j = 0; j < 3; j++) s[i][j] += (double)(b[i] - rg->c0[i]) * (double)(a[j] - c1[j]);
        }
    }
    nm[0][0] = s[0][0] + s[1][1] + s[2][2];
    nm[1][1] = s[0][0] - s[1][1] - s[2][2];
    nm[2][2] = -s[0][0] + s[1][1] - s[2][2];
    nm[3][3] = -s[0][0] - s[1][1] + s[2][2];
    nm[0][1] = nm[1][0] = s[1][2] - s[2][1];
    nm[0][2] = nm[2][0] = s[2][0] - s[0][2];
    nm[0][3] = nm[3][0] = s[0][1] - s[1][0];
    nm[1][2] = nm[2][1] = s[0][1] + s[1][0];
    nm[1][3] = nm[3][1] = s[2][0] + s[0][2];
    nm[2][3] = nm[3][2] = s[1][2] + s[2][1];
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 4; j++) shift += fabs(nm[i][j]);
    }
    for (i = 0; i < 4; i++) nm[i][i] += shift;
    for (it = 0; it < 64; it++) {
        double t[4] = {0, 0, 0, 0}, len = 0.0;
        for (i = 0; i < 4; i++) {
            for (j = 0; j < 4; j++) t[i] += nm[i][j] * q[j];
            len += t[i] * t[i];
        }
        if (!(len > 0.0)) break;
        len = 1.0 / sqrt(len);
        for (i = 0; i < 4; i++) q[i] = t[i] * len;
    }
    {
        double w = q[0], x = q[1], y = q[2], z = q[3];
        /* column-major as rot_apply reads it: r[0..2] the first column */
        r[0] = (float)(1 - 2 * (y * y + z * z));
        r[1] = (float)(2 * (x * y + w * z));
        r[2] = (float)(2 * (x * z - w * y));
        r[3] = (float)(2 * (x * y - w * z));
        r[4] = (float)(1 - 2 * (x * x + z * z));
        r[5] = (float)(2 * (y * z + w * x));
        r[6] = (float)(2 * (x * z + w * y));
        r[7] = (float)(2 * (y * z - w * x));
        r[8] = (float)(1 - 2 * (x * x + y * y));
    }
    return 1;
}

/* The followers of a car take its body's moves (dent_run, after its operations); touch: the parts moved. */
static void dent_follow(DentCar *dc, uint8_t *touch) {
    int p, v, k, g, any = 0;
    for (p = 0; p < g_part_count && !any; p++) any = touch[p] && g_parts[p].dent == DENT_GAME;
    if (!any) return;
    for (p = 0; p < g_part_count; p++) {
        SpinPart *part = &g_parts[p];
        const DentPart *dp = part->dp;
        float *q;
        int moved = 0;
        if (part->dent != DENT_FLEX || !dp || !dp->fref) continue;
        /* the body's moves under it */
        for (v = 0; v < part->vcount && !moved; v++) {
            for (k = 0; k < FOLLOW_K && !moved; k++) {
                uint32_t ref = dp->fref[(size_t)v * FOLLOW_K + k];
                const float *a, *b;
                if (ref == 0xFFFFFFFFu) continue;
                a = dent_verts(dc, (int)(ref >> 16)) + (size_t)(ref & 0xFFFF) * 8;
                b = follow_rest(ref);
                moved = a[0] != b[0] || a[1] != b[1] || a[2] != b[2];
            }
        }
        if (!moved && !dent_copy(dc, p, 0)) continue;
        if (!(q = dent_copy(dc, p, 1))) continue;
        for (v = 0; v < part->vcount; v++) {
            float *x = q + (size_t)v * 8;
            const float *r = part->verts + (size_t)v * 8;
            float d[3] = {0, 0, 0};
            for (k = 0; k < FOLLOW_K; k++) {
                uint32_t ref = dp->fref[(size_t)v * FOLLOW_K + k];
                float w = dp->fw[(size_t)v * FOLLOW_K + k];
                const float *a, *b;
                int j;
                if (ref == 0xFFFFFFFFu || w == 0.0f) continue;
                a = dent_verts(dc, (int)(ref >> 16)) + (size_t)(ref & 0xFFFF) * 8;
                b = follow_rest(ref);
                for (j = 0; j < 3; j++) d[j] += w * (a[j] - b[j]);
            }
            x[0] = r[0] + d[0];
            x[1] = r[1] + d[1];
            x[2] = r[2] + d[2];
        }
        touch[p] = 1;
    }
    for (g = 0; g < g_m->rig_n; g++) {
        const DentRig *rg = &g_m->rig[g];
        float rm[9], c1[3];
        int on = follow_rig_move(dc, rg, rm, c1);
        for (p = 0; p < g_part_count; p++) {
            SpinPart *part = &g_parts[p];
            float *q;
            if (part->dent != DENT_RIGID || !part->dp || part->dp->rig != g) continue;
            if (!on && !dent_copy(dc, p, 0)) continue;
            if (!(q = dent_copy(dc, p, 1))) continue;
            for (v = 0; v < part->vcount; v++) {
                float *x = q + (size_t)v * 8, e[3], o[3];
                const float *r = part->verts + (size_t)v * 8;
                if (!on) {
                    memcpy(x, r, 8 * sizeof(float));
                    continue;
                }
                for (k = 0; k < 3; k++) e[k] = r[k] - rg->c0[k];
                rot_apply(rm, e, o);
                for (k = 0; k < 3; k++) x[k] = o[k] + c1[k];
                rot_apply(rm, r + 3, x + 3);
            }
            touch[p] = 1;
        }
    }
}

/* Instance bounds are taken undamaged; then every piece goes to GPU buffers. Only deformable pieces keep
   their CPU vertices (re-uploaded after a hit), the rest are freed. */
/* The rain on the cars' survey of the race model just loaded (matsurvey with "matrain"): its parts of the nearest level
   (not the scene's), each kept by its material: how its draws take the rain, its class, dry by its exposure (none of its
   vertices over the exposure's floor), its area and its facing up, the cabin's glass and the windscreen's water. */
typedef struct RsvGroup {
    int mat, parts, kind, mod, dry, inside_only, glass_cab, unwrap, up_dry, src, dst, test, light;
    float area, area_dry, area_up_dry, expo_sum, up_h; /* up_h: the highest of its dry parts facing up, in the body's height (0..1) */
    long verts;
} RsvGroup;
/* The sky over the driver (rain_roof_over_cockpit): its directions, the cone within 30 degrees, a head's shell. */
enum { ROOF_RINGS = 13, ROOF_DIRS = 469, ROOF_CONE = 61 };
#define ROOF_SHELL 0.25f /* a head: every point of a helmet within 0.25 m of an eye inside it */

typedef struct {
    int cover;     /* the directions within 30 degrees that meet the roof (beyond the shell's reach when there is one) */
    int cover_all; /* the same, counting the shell's surfaces */
    int shell;     /* every direction down to the horizon met within ROOF_SHELL */
    float reach;   /* the farthest of the directions' nearest surfaces, -1 when a direction meets none */
} RoofSky;

static struct {
    int made;               /* the exposure made (rain_expo_prepare reached the survey) */
    int open, glass_model;  /* the cockpit open; the glass's unwrap made */
    float cock_mean;        /* the cockpit's view's opaque parts' mean exposure */
    int roof, eye_own;      /* the sky over the driver's eye sought (-1 not: its view under no open sky); the eye the car's own */
    float eye[3];
    RoofSky sky;
    RsvGroup *g;
    int n, cap;
} g_rsv;

static void rsv_reset(void) {
    g_rsv.made = g_rsv.open = g_rsv.glass_model = 0;
    g_rsv.cock_mean = 0.0f;
    g_rsv.roof = -1;
    g_rsv.eye_own = 0;
    g_rsv.n = 0;
}

static RsvGroup *rsv_group(int mat) {
    int i;
    for (i = 0; i < g_rsv.n; i++)
        if (g_rsv.g[i].mat == mat) return &g_rsv.g[i];
    if (g_rsv.n >= g_rsv.cap) {
        int c = g_rsv.cap ? g_rsv.cap * 2 : 64;
        RsvGroup *grown = realloc(g_rsv.g, (size_t)c * sizeof(RsvGroup));
        if (!grown) return 0;
        g_rsv.g = grown;
        g_rsv.cap = c;
    }
    memset(&g_rsv.g[g_rsv.n], 0, sizeof(RsvGroup));
    g_rsv.g[g_rsv.n].mat = mat;
    g_rsv.g[g_rsv.n].inside_only = 1;
    return &g_rsv.g[g_rsv.n++];
}

static void rain_body_box(float lo[3], float hi[3]);

static void rain_survey_parts(const uint8_t *expo, const int *first) {
    float blo[3], bhi[3], mid;
    int p, t, v;
    rain_body_box(blo, bhi);
    mid = 0.5f * (blo[1] + bhi[1]);
    g_rsv.made = 1;
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        const SpinInstance *in = part->instance >= 0 && part->instance < g_inst_count ? &g_inst[part->instance] : 0;
        RsvGroup *g;
        float area = 0.0f, up = 0.0f, y = 0.0f;
        int top = 0, inside_only = in && in->show == SHOW_COCKPIT;
        if (part->scene || !part->verts || part->vcount <= 0 || part->icount <= 0 || part->lod_in > 0.0f) continue;
        g = rsv_group(part->mat);
        if (!g) return;
        for (t = 0; t + 2 < part->icount; t += 3) {
            const float *a = part->verts + (size_t)part->indices[t] * 8, *b = part->verts + (size_t)part->indices[t + 1] * 8,
                        *c = part->verts + (size_t)part->indices[t + 2] * 8;
            float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
            float s = 0.5f * sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            area += s;
            /* its facing up: the vertices' normals (the file's, outward), weighted by the triangle's area */
            up += s * (a[4] + b[4] + c[4]) / 3.0f;
        }
        for (v = 0; v < part->vcount; v++) {
            int e = expo[(size_t)(first[p] + v) * 2];
            y += part->verts[(size_t)v * 8 + 1];
            if (e > top) top = e;
            g->expo_sum += (float)e / 127.0f;
        }
        y /= (float)part->vcount;
        g->parts++;
        g->light |= part->rx_cls == GFX_RAIN_LIGHT;
        g->src = part->src_blend;
        g->dst = part->dst_blend;
        g->test = part->alpha_test;
        g->verts += part->vcount;
        g->area += area;
        g->inside_only &= inside_only;
        g->kind = g_rsv_mat && part->mat >= 0 && part->mat < g_rsv_mat_cap ? g_rsv_mat[part->mat].kind : -1;
        g->mod = g_rsv_mat && part->mat >= 0 && part->mat < g_rsv_mat_cap ? g_rsv_mat[part->mat].mod : 0;
        if (top == 0) {
            g->dry++;
            g->area_dry += area;
            /* an outside surface facing up over the body's middle, dry: the sky over it hidden by the model itself */
            if (!inside_only && area > 0.0f && up / area > 0.5f && y > mid) {
                float h = (y - blo[1]) / (bhi[1] - blo[1] > 1e-3f ? bhi[1] - blo[1] : 1e-3f);
                g->up_dry++;
                g->area_up_dry += area;
                if (h > g->up_h) g->up_h = h;
            }
        }
        if (part->dst_blend != GFX_ZERO && !part->corner && y > mid &&
            !(in && (strncasecmp(in->name, "WIPER", 5) == 0 || in->light != LIGHT_NONE))) {
            g->glass_cab++;
            g->unwrap += part->rg_at > 0;
        }
    }
}

/* The rain on the cars' lines of the race model just loaded; out its counts (0 when no exposure was made). */
int spin_rain_report(void (*log)(const char *line), const char *car, SpinRainSurvey *out) {
    char line[4096], roof[400];
    size_t n;
    int i, pass;
    memset(out, 0, sizeof(*out));
    if (!g_rsv.made) {
        snprintf(line, sizeof(line), "matrain   %s: no exposure made (~Rain Car Wetness off, or a renderer without the rain on the cars)", car);
        log(line);
        return 0;
    }
    out->made = 1;
    out->open = g_rsv.open;
    out->cock_mean = g_rsv.cock_mean;
    out->glass_model = g_rsv.glass_model;
    for (i = 0; i < g_rsv.n; i++) {
        const RsvGroup *g = &g_rsv.g[i];
        out->mats++;
        out->parts += g->parts;
        out->area += g->area;
        if (g->light) {
            out->light_mats++;
        } else if (g->kind <= 0) {
            out->none_mats++;
            out->none_area += g->area;
        } else if (g->kind == 2) {
            if (g->mod) out->over_mod_mats++;
            else out->over_unlit_mats++;
            out->over_area += g->area;
        } else {
            out->own_mats++;
        }
        if (g->inside_only) out->dry_in_parts += g->dry;
        else {
            out->dry_out_parts += g->dry;
            out->dry_out_area += g->area_dry;
        }
        out->dry_up_parts += g->up_dry;
        out->dry_up_area += g->area_up_dry;
        out->glass_parts += g->glass_cab;
        out->glass_water += g->unwrap;
        if (g->glass_cab && g->kind == 2 && g->mod) out->glass_mod += g->unwrap;
    }
    /* the sky over the driver's eye (rain_roof_over_cockpit; sought when the view's parts see the sky, with the
       windscreen's water) */
    if (g_rsv.roof >= 0) {
        char reach[120];
        if (g_rsv.sky.shell)
            snprintf(reach, sizeof(reach), ", beyond a shell around the eye (every direction met within %.2f m; %d counting it)",
                     (double)g_rsv.sky.reach, g_rsv.sky.cover_all);
        else if (g_rsv.sky.reach >= 0.0f)
            snprintf(reach, sizeof(reach), " (every direction down to the horizon met within %.2f m)", (double)g_rsv.sky.reach);
        else
            snprintf(reach, sizeof(reach), " (a direction down to the horizon meets nothing)");
        snprintf(roof, sizeof(roof), "; the sky over the driver's eye (%.2f %.2f %.2f, %s) covered in %d of %d directions within 30 "
                 "degrees of the vertical%s", (double)g_rsv.eye[0], (double)g_rsv.eye[1], (double)g_rsv.eye[2],
                 g_rsv.eye_own ? "its cockpit camera's" : "the wheels' centre + 0.75 m", g_rsv.sky.cover, ROOF_CONE, reach);
    } else
        roof[0] = 0;
    snprintf(line, sizeof(line),
             "matrain   %s: %d materials, %d parts of its nearest level, %.2f m2; lights (a lamp's glow, a part adding its light: no "
             "water) %d; by their programs: their own %d, the rain drawn over them %d (a mod's shader %d, the port's unlit %d; %.2f m2), "
             "none %d (%.2f m2); dry by their exposure: outside %d parts "
             "(%.2f m2, facing up over the body's middle %d, %.2f m2), the cockpit's view only %d; the cockpit %s (its view's mean "
             "exposure %.2f%s); the cabin's glass %d parts, %d with the windscreen's water (%d drawn by a mod's shader)%s",
             car, out->mats, out->parts, out->area, out->light_mats, out->own_mats, out->over_mod_mats + out->over_unlit_mats, out->over_mod_mats,
             out->over_unlit_mats, out->over_area, out->none_mats, out->none_area, out->dry_out_parts, out->dry_out_area, out->dry_up_parts,
             out->dry_up_area, out->dry_in_parts, out->open ? "open" : "closed", out->cock_mean, roof, out->glass_parts, out->glass_water,
             out->glass_mod, port_on(PORT_RAIN_WINDSCREEN) && !out->glass_model ? "; no glass's unwrap" : "");
    log(line);
    /* the materials of each cause */
    for (pass = 0; pass < 4; pass++) {
        static const char *const head[4] = {"no rain (no program, or one that reads none)", "the rain drawn over them",
                                            "outside, facing up over the body's middle, dry by their exposure", "the cabin's glass without the windscreen's water"};
        int k = 0;
        n = (size_t)snprintf(line, sizeof(line), "matrain   %s: %s:", car, head[pass]);
        for (i = 0; i < g_rsv.n && n + 120 < sizeof(line); i++) {
            const RsvGroup *g = &g_rsv.g[i];
            const RsvMat *m = g->mat >= 0 && g->mat < g_rsv_mat_cap ? &g_rsv_mat[g->mat] : 0;
            int in = pass == 0   ? !g->light && g->kind <= 0
                     : pass == 1 ? !g->light && g->kind == 2
                     : pass == 2 ? g->up_dry > 0
                                 : port_on(PORT_RAIN_WINDSCREEN) && g->glass_cab > g->unwrap;
            if (!in) continue;
            k++;
            n += (size_t)snprintf(line + n, sizeof(line) - n, " %s (%s%s, %d parts, %.2f m2, %s %d/%d%s, exposure %.2f", m ? m->name : "?",
                                  m ? m->drawn : "?", g->mod ? ", a mod's" : "", pass == 3 ? g->glass_cab - g->unwrap : g->parts,
                                  pass == 2 ? g->area_up_dry : g->area, g->dst == GFX_ZERO ? "opaque" : "blended", g->src, g->dst,
                                  g->test ? ", tested" : "", g->verts ? g->expo_sum / (float)g->verts : 0.0f);
            if (pass == 2 && n < sizeof(line)) n += (size_t)snprintf(line + n, sizeof(line) - n, ", the highest at %.2f of the body's height", g->up_h);
            if (n < sizeof(line)) n += (size_t)snprintf(line + n, sizeof(line) - n, "%s)", g->inside_only ? ", the cockpit's view only" : "");
        }
        if (k) log(line);
    }
    return 1;
}

/* The port's rain on the cars (rainfx.h rainfx_expo_model, ~Rain Car Wetness, read at the load): the model's parts
   with their vertices, the occluding ones its opaque parts of the nearest level of detail; the heat of its wheels (each
   tyre's box centre, 0.3 x 0.5 x 0.5 m, 0.5) and of its exhausts (BACKFIRE's meshes: an ellipsoid of 0.3 x 0.3 x 0.6 m
   reaching 0.3 m forward of their centre, a sphere of 0.15 m at it, 0.5 each); each part's class: a tyre rough, a
   blended part glass, the rest paint. The glass shelters the parts the cockpit's view draws (the cockpit's model, the
   steering wheel...), not the outside's. With ~Rain Windscreen, the glass's unwrap (rain_glass_prepare). */
static void rain_glass_prepare(const char *veh_path, const char *name, const uint8_t *expo, const int *expo_first);
static void rain_own_wipers(void);
static int wslot_of_name(const char *name);

static void rain_expo_prepare(const char *veh_path) {
    RainExpoPart *pp;
    RainExpoIn in;
    uint8_t *expo = 0;
    int *first, p, k, c;
    float lo[5][3], hi[5][3];
    int has[5] = {0, 0, 0, 0, 0};
    GlTex t;
    const char *slash = strrchr(veh_path, '/');
    if (g_m->rx_tex) {
        gfx_tex_free(g_m->rx_tex);
        g_m->rx_tex = 0;
    }
    if (g_m->rg) {
        rainfx_glass_free(g_m->rg);
        g_m->rg = 0;
    }
    rainfx_drips_model_free(g_m->rd);
    g_m->rd = 0;
    g_m->rg_own_done = g_m->rg_own_n = 0;
    for (p = 0; p < g_part_count; p++) g_parts[p].rx_at = g_parts[p].rg_at = 0;
    rsv_reset();
    if (!port_on(PORT_RAIN_CAR_WET) || !gfx_rain_able() || g_part_count <= 0) return;
    pp = calloc((size_t)g_part_count, sizeof(*pp));
    first = calloc((size_t)g_part_count, sizeof(*first));
    if (!pp || !first) {
        free(pp);
        free(first);
        return;
    }
    memset(&in, 0, sizeof(in));
    memset(lo, 0, sizeof(lo));
    memset(hi, 0, sizeof(hi));
    memset(g_m->rx_wheel, 0, sizeof(g_m->rx_wheel));
    for (k = 0; k < 3; k++) {
        g_m->rx_lo[k] = 1e30f;
        g_m->rx_hi[k] = -1e30f;
    }
    for (p = 0; p < g_part_count; p++) {
        SpinPart *part = &g_parts[p];
        int b = -1, v;
        if (part->scene || !part->verts || part->vcount <= 0 || part->icount <= 0) continue;
        if (part->lod_in <= 0.0f)
            for (v = 0; v < part->vcount; v++)
                for (k = 0; k < 3; k++) {
                    float x = part->verts[(size_t)v * 8 + k];
                    if (x < g_m->rx_lo[k]) g_m->rx_lo[k] = x;
                    if (x > g_m->rx_hi[k]) g_m->rx_hi[k] = x;
                }
        pp[p].verts = part->verts;
        pp[p].vcount = part->vcount;
        pp[p].idx = part->indices;
        pp[p].icount = part->icount;
        pp[p].occluder = part->dst_blend == GFX_ZERO && part->lod_in <= 0.0f;
        pp[p].glass = part->dst_blend != GFX_ZERO && part->lod_in <= 0.0f;
        pp[p].inside = part->instance >= 0 && part->instance < g_inst_count && (g_inst[part->instance].show & SHOW_COCKPIT);
        pp[p].wheel = part->corner >= 1 && part->corner <= 4;
        /* a lamp's glow (a blended part of an instance the game switches as a light) or a part blended by adding its
           light (its destination's factor one: a flare, a glare) is light, not a surface: no water on it */
        part->rx_cls = (uint8_t)(part->corner >= 1 && part->corner <= 4 ? GFX_RAIN_ROUGH
                                 : part->dst_blend == GFX_ONE ||
                                         (part->dst_blend != GFX_ZERO && part->instance >= 0 && part->instance < g_inst_count && g_inst[part->instance].light != LIGHT_NONE)
                                     ? GFX_RAIN_LIGHT
                                 : part->dst_blend != GFX_ZERO ? GFX_RAIN_GLASS
                                                               : GFX_RAIN_PAINT);
        if (part->corner >= 1 && part->corner <= 4 && part->lod_in <= 0.0f) b = part->corner - 1;
        else if (part->instance >= 0 && part->instance < g_inst_count && g_inst[part->instance].backfire) b = 4;
        if (b < 0) continue;
        for (v = 0; v < part->vcount; v++) {
            for (k = 0; k < 3; k++) {
                float x = part->verts[(size_t)v * 8 + k];
                if (!has[b] || x < lo[b][k]) lo[b][k] = x;
                if (!has[b] || x > hi[b][k]) hi[b][k] = x;
            }
            has[b] = 1;
        }
    }
    for (c = 0; c < 4; c++) {
        static const float r[3] = {0.3f, 0.5f, 0.5f};
        if (!has[c]) continue;
        for (k = 0; k < 3; k++) {
            in.heat[in.nheat][k] = g_m->rx_wheel[c][k] = 0.5f * (lo[c][k] + hi[c][k]);
            in.heat[in.nheat][3 + k] = r[k];
        }
        in.heat[in.nheat++][6] = 0.5f;
    }
    if (has[4]) {
        for (k = 0; k < 3; k++) in.heat[in.nheat][k] = in.heat[in.nheat + 1][k] = 0.5f * (lo[4][k] + hi[4][k]);
        /* (forward is -z in the car's frame) */
        in.heat[in.nheat][2] -= 0.3f;
        in.heat[in.nheat][3] = 0.3f;
        in.heat[in.nheat][4] = 0.3f;
        in.heat[in.nheat][5] = 0.6f;
        in.heat[in.nheat++][6] = 0.5f;
        for (k = 3; k < 6; k++) in.heat[in.nheat][k] = 0.15f;
        in.heat[in.nheat++][6] = 0.5f;
    }
    in.name = slash ? slash + 1 : veh_path;
    in.parts = pp;
    in.nparts = g_part_count;
    in.keep = port_on(PORT_RAIN_WINDSCREEN) || g_rsv_on ? &expo : 0;
    t = rainfx_expo_model(&in, first);
    if (t.tex) {
        g_m->rx_tex = t.tex;
        for (p = 0; p < g_part_count; p++)
            if (pp[p].verts) g_parts[p].rx_at = first[p] + 1;
        if (expo && port_on(PORT_RAIN_WINDSCREEN)) rain_glass_prepare(veh_path, in.name, expo, first);
        if (expo && g_rsv_on) rain_survey_parts(expo, first);
        /* ~Rain Car Drips: its drops' sources, its wheels (each tyre's box: its centre, half its height) */
        {
            float wh[4][4];
            memset(wh, 0, sizeof(wh));
            for (c = 0; c < 4; c++) {
                if (!has[c]) continue;
                for (k = 0; k < 3; k++) wh[c][k] = 0.5f * (lo[c][k] + hi[c][k]);
                wh[c][3] = 0.5f * (hi[c][1] - lo[c][1]);
            }
            g_m->rd = rainfx_drips_model(&in, (const float(*)[4])wh, g_m->rx_lo[1]);
        }
    }
    free(expo);
    free(pp);
    free(first);
}

/* The body's box for rain_glass_prepare: along each axis its nearest level's vertices from the 0.1 % lowest to the 0.1 %
   highest, 5 cm wider each way (within the whole box), so that a stray piece of a mod (the Golf of Shift_Street: a
   triangle 4 m up in its cockpit) moves neither the middle of its height (its windows are told by it) nor the centre
   its glass's outward side is taken from (rainfx_glass_model: lifted 1.9 m, the windscreen's outside turned in, no
   drop landed). */
static void rain_body_box(float lo[3], float hi[3]) {
    enum { BINS = 1024 };
    static unsigned hist[3][BINS];
    float y0[3], span[3];
    size_t total = 0, cut, run;
    int p, v, b, k;
    memset(hist, 0, sizeof(hist));
    for (k = 0; k < 3; k++) {
        lo[k] = g_m->rx_lo[k];
        hi[k] = g_m->rx_hi[k];
        y0[k] = lo[k];
        span[k] = hi[k] - lo[k];
        if (!(span[k] > 0.0f)) return;
    }
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        if (part->scene || !part->verts || part->vcount <= 0 || part->icount <= 0 || part->lod_in > 0.0f) continue;
        for (v = 0; v < part->vcount; v++) {
            for (k = 0; k < 3; k++) {
                b = (int)((part->verts[(size_t)v * 8 + k] - y0[k]) / span[k] * (float)BINS);
                hist[k][b < 0 ? 0 : b >= BINS ? BINS - 1 : b]++;
            }
            total++;
        }
    }
    cut = total / 1000;
    for (k = 0; k < 3; k++) {
        float l = lo[k], h = hi[k];
        for (b = 0, run = 0; b < BINS; b++) {
            run += hist[k][b];
            if (run > cut) {
                l = y0[k] + span[k] * (float)b / (float)BINS - 0.05f;
                break;
            }
        }
        for (b = BINS - 1, run = 0; b >= 0; b--) {
            run += hist[k][b];
            if (run > cut) {
                h = y0[k] + span[k] * (float)(b + 1) / (float)BINS + 0.05f;
                break;
            }
        }
        lo[k] = l > lo[k] ? l : lo[k];
        hi[k] = h < hi[k] ? h : hi[k];
    }
}

/* The driver's eye for the sky over the driver (rain_roof_over_cockpit), in the car's frame where the game draws it: the
   cockpit camera's at rest (race.c race_vehicle_eye: the cockpit info's Eyepoint plus the COCKPIT camera's
   PositionOffset); a vehicle that gives neither, the game's base point without a cockpit file: the centre of its wheels
   (the tyres' boxes) + (0, 0.75, 0) (spec_cameras 4.1). 1 when the eye is the vehicle's own. */
static int rain_driver_eye(const char *veh_path, float eye[3]) {
    int c, k, n = 0;
    if (race_vehicle_eye(veh_path, g_body_load != 0, eye)) return 1;
    eye[0] = eye[1] = eye[2] = 0.0f;
    for (c = 0; c < 4; c++) {
        if (!g_wheel_found[c]) continue;
        for (k = 0; k < 3; k++) eye[k] += g_m->wheel_centre[c][k];
        n++;
    }
    for (k = 0; k < 3 && n > 0; k++) eye[k] /= (float)n;
    eye[1] += 0.75f;
    return 0;
}

/* The sky over the driver (rain_glass_prepare): directions from the driver's eye (rain_driver_eye) every 7.5 degrees
   from the vertical down to the horizon, rings of 1, 6, 12 ... 72 (469 directions; the first 61 lie within 30 degrees
   of the vertical), each meeting the triangles of the body's nearest level (opaque or glass) above the eye; each part
   laid out where the game draws it (SpinPart.lay: the eye's frame), none of a wheel's corner (its tyre, its spindle) or
   of the driver's own instances (HELMET, BODY or DRIVER, ARMS). A roof covers the sky over the driver: three quarters
   or more of the 61 directions within 30 degrees meet the body (a closed car's roof and windows: all of them; a
   windscreen's frame ahead of the eye, a roll hoop or an airbox: half of them at most). The eye inside a shell, every
   direction down to the horizon met within ROOF_SHELL of it: the head the camera sits in, modelled with the body or the
   cockpit but not as the game's driver, or a piece of the body around a camera set behind the driver; its surfaces are
   no roof, which is sought beyond them: a surface farther than the farthest of the directions' nearest ones, or one of
   a mesh that does not close every direction within ROOF_SHELL by itself (the shell's meshes: those that do). Until
   4 December 2026 five rays rose straight up from 0.3 m above the middle of the cockpit view's parts: most of those
   vertices are the dashboard's, so that middle lay ahead of the driver, under the windscreen, which stands less than
   0.3 m above it there: the rays started above the glass and ahead of the roof, and closed cars were taken for open
   ones (PORTING, "Rain on the cars (the port's own, after a clean-room spec)"). */
static void rain_roof_over_cockpit(const float eye[3], RoofSky *out) {
    float dir[ROOF_DIRS][3], near_t[ROOF_DIRS], far_t[ROOF_CONE], mesh_t[ROOF_DIRS];
    uint8_t other[ROOF_CONE]; /* met by a mesh that is not a shell by itself */
    int ring, a, p, t, j, k, d, nd = 0, mesh_at = -1;
    for (ring = 0; ring < ROOF_RINGS; ring++) {
        int m = ring ? 6 * ring : 1;
        float th = (float)ring * 7.5f * (3.14159265f / 180.0f);
        for (a = 0; a < m && nd < ROOF_DIRS; a++) {
            float ph = 6.2831853f * ((float)a + 0.5f * (float)(ring & 1)) / (float)m;
            dir[nd][0] = sinf(th) * cosf(ph);
            dir[nd][1] = cosf(th);
            dir[nd][2] = sinf(th) * sinf(ph);
            if (nd < ROOF_CONE) {
                far_t[nd] = 0.0f;
                other[nd] = 0;
            }
            near_t[nd++] = 1e30f;
        }
    }
    /* a mesh's parts follow each other (adopt_mesh): each mesh's nearest surfaces, then whether it closes every
       direction by itself */
    for (p = 0; p <= g_part_count; p++) {
        const SpinPart *part = p < g_part_count ? &g_parts[p] : 0;
        const float *l;
        if (mesh_at >= 0 && (!part || part->instance != g_parts[mesh_at].instance || part->mesh_no != g_parts[mesh_at].mesh_no)) {
            int closes = 1;
            for (d = 0; d < nd && closes; d++) closes = mesh_t[d] <= ROOF_SHELL;
            for (d = 0; d < ROOF_CONE && !closes; d++) other[d] |= mesh_t[d] < 1e29f;
            mesh_at = -1;
        }
        if (!part) break;
        if (part->scene || !part->verts || part->vcount <= 0 || part->icount <= 0 || part->lod_in > 0.0f || part->corner) continue;
        if (part->instance >= 0 && part->instance < g_inst_count && g_inst[part->instance].driver) continue;
        if (mesh_at < 0) {
            mesh_at = p;
            for (d = 0; d < nd; d++) mesh_t[d] = 1e30f;
        }
        l = part->lay > 0 && part->lay <= g_m->lay_n ? g_m->lay[part->lay - 1] : 0;
        for (t = 0; t + 2 < part->icount; t += 3) {
            float v[3][3], e1[3], e2[3], s[3];
            for (j = 0; j < 3; j++) {
                const float *q = part->verts + (size_t)part->indices[t + j] * 8;
                /* (the layout's rows: v' = v A + t), from the eye */
                for (k = 0; k < 3; k++) v[j][k] = (l ? q[0] * l[k] + q[1] * l[3 + k] + q[2] * l[6 + k] + l[9 + k] : q[k]) - eye[k];
            }
            if (v[0][1] < 0.0f && v[1][1] < 0.0f && v[2][1] < 0.0f) continue;
            for (k = 0; k < 3; k++) {
                e1[k] = v[1][k] - v[0][k];
                e2[k] = v[2][k] - v[0][k];
                s[k] = -v[0][k];
            }
            /* each direction against the triangle (Moller and Trumbore, 1997) */
            for (d = 0; d < nd; d++) {
                const float *D = dir[d];
                float h[3], q[3], det, f, u, w, dist;
                h[0] = D[1] * e2[2] - D[2] * e2[1];
                h[1] = D[2] * e2[0] - D[0] * e2[2];
                h[2] = D[0] * e2[1] - D[1] * e2[0];
                det = e1[0] * h[0] + e1[1] * h[1] + e1[2] * h[2];
                if (fabsf(det) < 1e-12f) continue;
                f = 1.0f / det;
                u = f * (s[0] * h[0] + s[1] * h[1] + s[2] * h[2]);
                if (u < 0.0f || u > 1.0f) continue;
                q[0] = s[1] * e1[2] - s[2] * e1[1];
                q[1] = s[2] * e1[0] - s[0] * e1[2];
                q[2] = s[0] * e1[1] - s[1] * e1[0];
                w = f * (D[0] * q[0] + D[1] * q[1] + D[2] * q[2]);
                if (w < 0.0f || u + w > 1.0f) continue;
                dist = f * (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]);
                if (dist <= 0.0f) continue;
                if (dist < near_t[d]) near_t[d] = dist;
                if (dist < mesh_t[d]) mesh_t[d] = dist;
                if (d < ROOF_CONE && dist > far_t[d]) far_t[d] = dist;
            }
        }
    }
    out->cover = out->cover_all = 0;
    out->shell = 1;
    out->reach = 0.0f;
    for (d = 0; d < nd; d++) {
        if (near_t[d] > ROOF_SHELL) out->shell = 0;
        if (out->reach >= 0.0f) out->reach = near_t[d] < 1e29f ? (near_t[d] > out->reach ? near_t[d] : out->reach) : -1.0f;
    }
    /* in a shell, a direction meets the roof when it meets a surface beyond the shell's farthest one or a mesh that is
       not a shell by itself */
    for (d = 0; d < ROOF_CONE; d++) {
        out->cover_all += near_t[d] < 1e29f;
        out->cover += out->shell ? far_t[d] > out->reach || other[d] : near_t[d] < 1e29f;
    }
}

/* ~Rain Windscreen (rainfx.h rainfx_glass_model): the glass the water lives on, the model's blended parts of its
   nearest level of detail whose middle stands above half its body's height (the cabin's windows; the lamps' covers
   below keep the drops of ~Rain Car Drops), not a wheel's, a wiper's or a lamp's (an instance the game switches as a
   light: its glow's quads are blended too); the cockpit's view's parts marked. An open
   cockpit: the opaque parts drawn in that view (its model, the steering wheel...) under the open sky, their mean
   exposure over 0.25 (a closed one's inside sees none: the glass and the roof shelter it), and no roof over the
   driver (rain_roof_over_cockpit). The body's box: rain_body_box. */
/* The port's own finding of the rain's glass (rain_glass_prepare): a blended part of the nearest level of detail, not a
   wheel's, a wiper's or a lamp's (an instance the game switches as a light), its middle above mid (half the body's
   height). A part is the unit: one primitive of a mesh (its faces of one material), taken or left whole. */
static int glass_auto(const SpinPart *part, float mid) {
    float y = 0.0f;
    int v;
    if (part->dst_blend == GFX_ZERO || part->lod_in > 0.0f || part->corner || part->vcount <= 0) return 0;
    if (part->instance >= 0 && part->instance < g_inst_count &&
        (strncasecmp(g_inst[part->instance].name, "WIPER", 5) == 0 || g_inst[part->instance].light != LIGHT_NONE))
        return 0;
    for (v = 0; v < part->vcount; v++) y += part->verts[(size_t)v * 8 + 1];
    return y / (float)part->vcount > mid;
}

/* A part a wiper file's [Glass] may give the rain (the wiper tool's Glass step lists them): blended, of the nearest
   level of detail, not a wheel's nor a blade's (a wiper's instance, a piece a wiper file detached). */
static int glass_candidate(const SpinPart *part) {
    if (part->scene || !part->verts || part->vcount <= 0 || part->icount <= 0 || part->dst_blend == GFX_ZERO || part->lod_in > 0.0f || part->corner ||
        part->wt_blade)
        return 0;
    return !(part->instance >= 0 && part->instance < g_inst_count &&
             (strncasecmp(g_inst[part->instance].name, "WIPER", 5) == 0 || wslot_of_name(g_inst[part->instance].name) >= 0));
}

static void rain_glass_prepare(const char *veh_path, const char *name, const uint8_t *expo, const int *expo_first) {
    RainGlassPart *gp;
    RainGlassIn in;
    int *gfirst, *map, p, n = 0, k, cock_n = 0, open = 0, hand = 0;
    float blo[3], bhi[3], mid;
    double cock = 0.0;
    rain_body_box(blo, bhi);
    mid = 0.5f * (blo[1] + bhi[1]);
    gp = calloc((size_t)g_part_count, sizeof(*gp));
    gfirst = calloc((size_t)g_part_count, sizeof(*gfirst));
    map = calloc((size_t)g_part_count, sizeof(*map));
    if (!gp || !gfirst || !map) {
        free(gp);
        free(gfirst);
        free(map);
        return;
    }
    memset(&in, 0, sizeof(in));
    for (p = 0; p < g_part_count; p++) {
        SpinPart *part = &g_parts[p];
        int inside = part->instance >= 0 && part->instance < g_inst_count && (g_inst[part->instance].show & SHOW_COCKPIT), v;
        if (part->scene || !part->verts || part->vcount <= 0 || part->icount <= 0) continue;
        if (inside && part->dst_blend == GFX_ZERO && part->lod_in <= 0.0f) {
            for (v = 0; v < part->vcount; v++) cock += expo[(size_t)(expo_first[p] + v) * 2];
            cock_n += part->vcount;
        }
        /* the wiper file's [Glass] first (a part left dry; one given the rain among the transparent ones), else the
           port's own finding */
        if (part->wf_glass == 2) {
            hand++;
            continue;
        }
        if (part->wf_glass == 1 && glass_candidate(part)) hand++;
        else if (!glass_auto(part, mid)) continue;
        gp[n].verts = part->verts;
        gp[n].vcount = part->vcount;
        gp[n].idx = part->indices;
        gp[n].icount = part->icount;
        gp[n].inside = inside;
        gp[n].expo_first = expo_first[p];
        map[n++] = p;
    }
    /* open: its view's parts under the open sky and no roof over the driver (rain_roof_over_cockpit) */
    if (cock_n > 0 && cock / (127.0 * cock_n) > 0.25) {
        float eye[3];
        RoofSky sky;
        int own = rain_driver_eye(veh_path, eye);
        rain_roof_over_cockpit(eye, &sky);
        open = sky.cover * 4 < ROOF_CONE * 3;
        g_rsv.sky = sky;
        g_rsv.roof = 1;
        g_rsv.eye_own = own;
        memcpy(g_rsv.eye, eye, sizeof(eye));
    }
    if (n > 0) {
        in.name = name;
        in.parts = gp;
        in.nparts = n;
        in.expo = expo;
        for (k = 0; k < 3; k++) {
            in.lo[k] = blo[k];
            in.hi[k] = bhi[k];
        }
        in.open = open;
        g_m->rg = rainfx_glass_model(&in, gfirst);
        if (g_m->rg)
            for (k = 0; k < n; k++)
                if (gfirst[k] >= 0) {
                    SpinPart *part = &g_parts[map[k]];
                    part->rg_at = gfirst[k] + 1;
                    part->rg_over = part->src_blend == GFX_SRC_ALPHA && part->dst_blend == GFX_INV_SRC_ALPHA;
                }
    }
    if (hand) {
        char line[200];
        snprintf(line, sizeof(line), "rain on the cars: %s: %d part(s) of its glass chosen by its wiper file's [Glass]", name, hand);
        glview_log(line);
    }
    /* (the survey: matsurvey with "matrain", spin_rain_report) */
    g_rsv.open = open;
    g_rsv.cock_mean = cock_n > 0 ? (float)(cock / (127.0 * cock_n)) : 0.0f;
    g_rsv.glass_model = g_m->rg != 0;
    free(gp);
    free(gfirst);
    free(map);
}

static void upload_parts(void) {
    int i, p, v, k, boxes = 0, was = glview_mem_category(g_cat_geo);
    for (i = 0; i < g_inst_count; i++) {
        g_inst[i].bounded = 0;
    }
    /* The occlusion's boxes of every part sent here, in one block of their size (part_boxes). */
    for (p = 0; p < g_part_count; p++) boxes += part_box_count(&g_parts[p]);
    if (boxes > 0) occ_room(g_m->occ_used + boxes);
    for (p = 0; p < g_part_count; p++) {
        SpinPart *part = &g_parts[p];
        if (!part->scene && part->instance >= 0 && part->verts) {
            SpinInstance *in = &g_inst[part->instance];
            for (v = 0; v < part->vcount; v++) {
                const float *s = part->verts + (size_t)v * 8;
                for (k = 0; k < 3; k++) {
                    if (!in->bounded || s[k] < in->lo[k]) in->lo[k] = s[k];
                    if (!in->bounded || s[k] > in->hi[k]) in->hi[k] = s[k];
                }
                in->bounded = 1;
            }
        }
        if (part->vbo || !part->verts || part->vcount <= 0 || part->icount <= 0) {
            continue;
        }
        part_boxes(part);
        g_m->occ_ok = 0;
        part->vbo = gfx_buf_new();
        {
            size_t bytes;
            uint8_t *data = part_vertices(part, &bytes);
            v = gfx_buf_data(part->vbo, GFX_VERTICES, bytes, data, 0, "car part vertices");
            free(data);
        }
        part->ibo = gfx_buf_new();
        if (v) v = gfx_buf_data(part->ibo, GFX_INDICES, (size_t)part->icount * sizeof(uint16_t), part->indices, 0, "car part indices");
        if (v) glview_check_indices(part->indices, part->icount, part->vcount);
        else {
            /* No GPU memory left (gfx_buf_data): the piece is not drawn (draw_part_tex needs its vbo). */
            gfx_buf_free(&part->vbo);
            gfx_buf_free(&part->ibo);
        }
        if (part->vbo && part->ibo) {
            /* The parts the deformation moves keep their CPU mesh: the rest each car's copy is made from (a soft piece's
               too). */
            int keep = part->dent != 0 || part->soft != 0 || (g_wt_keep && g_m == g_models[0]);
            if (!keep) {
                track_scratch_free(part->indices);
                part->indices = 0;
                track_scratch_free(part->verts);
                part->verts = 0;
                track_scratch_free(part->uv4);
                part->uv4 = 0;
                track_scratch_free(part->colors);
                part->colors = 0;
                track_scratch_free(part->bump);
                part->bump = 0;
            }
        }
    }
    gfx_bind_vertices(0);
    gfx_bind_indices(0);
    glview_mem_category(was);
}

int spin_instance_center(const char *name, float out[3]) {
    float lo[3], hi[3];
    use_player();
    int i, k, found = 0;
    if (!name || !name[0] || g_variant != VARIANT_RACE || g_car_count <= 0) {
        return 0;
    }
    for (i = 0; i < g_inst_count; i++) {
        const SpinInstance *in = &g_inst[i];
        if (!in->bounded || !name_match(in->name, name)) continue;
        for (k = 0; k < 3; k++) {
            if (!found || in->lo[k] < lo[k]) lo[k] = in->lo[k];
            if (!found || in->hi[k] > hi[k]) hi[k] = in->hi[k];
        }
        found = 1;
    }
    if (!found) {
        return 0;
    }
    for (k = 0; k < 3; k++) out[k] = (lo[k] + hi[k]) * 0.5f;
    return 1;
}

/* g7: WiperRates and WiperAngles of the cockpit info, a pair per wiper (left, "fight", rear): its first and second
   rate, its first and second angle (sub_5641F0; spec_retros_cockpit 5). */
/* The values of KEY=(a, b, ...) up to 6, in order: how many were read (parse_floats wants all of its n). */
static int wiper_floats(const char *p, const char *key, float v[6]) {
    const char *s = strstr(p, key);
    int n = 0;
    if (!s || !(s = strchr(s, '('))) return 0;
    s++;
    while (n < 6) {
        char *end;
        float x = strtof(s, &end);
        if (end == s) break;
        v[n++] = x;
        s = end;
        while (*s == ' ' || *s == ',' || *s == '\t') s++;
    }
    return n;
}

static void parse_wipers(const char *p) {
    float v[6];
    int n, k;
    if (strncasecmp(p, "WiperRates", 10) == 0 && (n = wiper_floats(p, "WiperRates", v)) > 0) {
        for (k = 0; k < n; k++) g_m->wiper[k / 2].rate[k % 2] = v[k];
    } else if (strncasecmp(p, "WiperAngles", 11) == 0 && (n = wiper_floats(p, "WiperAngles", v)) > 0) {
        for (k = 0; k < n; k++) g_m->wiper[k / 2].angle[k % 2] = v[k];
    }
}

/* WheelOffsets=(a, b, c, d): the four wheels' values (sub_5641F0 reads the four of one line; a line with fewer keeps
   those it has). */
static void wheel_offsets(const char *p) {
    float w[4];
    int n;
    for (n = 4; n > 0 && !parse_floats(p, "WheelOffsets", w, n); n--) {
    }
    if (n > 0) memcpy(g_m->wheel_offsets, w, (size_t)n * sizeof(float));
}

/* VEH Cockpit= file: SteeringWheelAxis (default 0,0,1), FrontWheelsInCockpit (default 1) and BodySparks (default 0,
   every car's: the game reads its cockpit info for each vehicle's graphics, sub_590CB0 as a landmark). The text is the
   game's merged one (sub_5662B0, phys_cockpit_text): the file (the VEH itself when it names none that is found), then
   the CPIT= lines of the vehicle's upgrade levels, an opponent body's being an AI car's; read only for a race model
   (race 1), the showroom keeps the defaults. */
static char *cockpit_text(const char *veh_path, const char *file) {
    char path[PATH_CAP], line[PATH_CAP + 96];
    int merged = 0;
    char *text = phys_cockpit_text(veh_path, g_body_load, veh_ref(file, ".ini", path, sizeof(path)) ? path : "", &merged);
    /* (the wiper tool's export edits the player's: spin_wipers_cockpit) */
    if (!g_body_load) str_copy(g_wt_cockpit, sizeof(g_wt_cockpit), file && file[0] && veh_ref(file, ".ini", path, sizeof(path)) ? path : "");
    if (text && merged > 0) {
        snprintf(line, sizeof(line), "spin: cockpit info %s with %d CPIT line(s) of its upgrades (%s's levels)", file && file[0] ? file : "(the VEH)",
                 merged, g_body_load ? "an AI car" : "the player");
        glview_log(line);
    }
    return text;
}

static void load_cockpit_info(const char *veh_path, const char *file, int race) {
    char *text = 0;
    float v[3], len;
    g_steer_axis[0] = 0;
    g_steer_axis[1] = 0;
    g_steer_axis[2] = 1;
    g_front_in_cockpit = 1;
    g_m->body_sparks = 0;
    memset(g_m->flow_center, 0, sizeof(g_m->flow_center));
    memset(g_m->wheel_offsets, 0, sizeof(g_m->wheel_offsets));
    /* An opponent body of another cockpit (not of the player's GEN) takes its own set of instruments, its cockpit info
       read into it and its materials bound to it, as the game loads each vehicle's (spec_lcd_tableau 11); with ~Shared
       Opponent Cockpits it keeps the player's dials and only the wheel axis (and BodySparks...) is read. */
    if (g_keep_cockpit && !g_body_twin && !port_on(PORT_SHARED_OPPONENT_COCKPITS) && settings_value("Load Opponent Cockpits", 1) >= 0.5f)
        g_m->ck_set = cockpit_set_new();
    if (g_keep_cockpit) {
        if (race && (text = cockpit_text(veh_path, file)) != 0) {
            const char *cursor = text;
            if (g_m->ck_set > 0) cockpit_parse(text);
            while (*cursor) {
                char line[256];
                char value[16];
                const char *p;
                cursor = next_line(cursor, line, sizeof(line));
                p = skip_blank(line);
                if (comment_line(p)) continue;
                if (strncasecmp(p, "SteeringWheelAxis", 17) == 0 && parse_floats(p, "SteeringWheelAxis", v, 3)) {
                    memcpy(g_steer_axis, v, sizeof(v));
                } else if (line_key(p, "FrontWheelsInCockpit", value, sizeof(value))) {
                    g_front_in_cockpit = atoi(value) != 0;
                } else if (line_key(p, "BodySparks", value, sizeof(value))) {
                    g_m->body_sparks = atoi(value) != 0;
                } else if (strncasecmp(p, "FlowCenter", 10) == 0 && parse_floats(p, "FlowCenter", v, 3)) {
                    memcpy(g_m->flow_center, v, sizeof(v));
                } else if (strncasecmp(p, "WheelOffsets", 12) == 0) {
                    wheel_offsets(p);
                }
                parse_wipers(p);
            }
            free(text);
        }
        len = sqrtf(g_steer_axis[0] * g_steer_axis[0] + g_steer_axis[1] * g_steer_axis[1] + g_steer_axis[2] * g_steer_axis[2]);
        if (len < 1e-5f) {
            g_steer_axis[0] = g_steer_axis[1] = 0;
            g_steer_axis[2] = len = 1.0f;
        }
        g_steer_axis[0] /= len;
        g_steer_axis[1] /= len;
        g_steer_axis[2] /= len;
        return;
    }
    /* The player's car: its set, 0. */
    cockpit_set_use(0);
    cockpit_reset();
    if (race && (text = cockpit_text(veh_path, file)) != 0) {
        const char *cursor = text;
        cockpit_parse(text);
        while (*cursor) {
            char line[256];
            char value[16];
            const char *p;
            cursor = next_line(cursor, line, sizeof(line));
            p = skip_blank(line);
            if (comment_line(p)) {
                continue;
            }
            if (strncasecmp(p, "SteeringWheelAxis", 17) == 0 && parse_floats(p, "SteeringWheelAxis", v, 3)) {
                memcpy(g_steer_axis, v, sizeof(v));
            } else if (line_key(p, "FrontWheelsInCockpit", value, sizeof(value))) {
                g_front_in_cockpit = atoi(value) != 0;
            } else if (line_key(p, "BodySparks", value, sizeof(value))) {
                g_m->body_sparks = atoi(value) != 0;
            } else if (strncasecmp(p, "FlowCenter", 10) == 0 && parse_floats(p, "FlowCenter", v, 3)) {
                memcpy(g_m->flow_center, v, sizeof(v));
            } else if (strncasecmp(p, "WheelOffsets", 12) == 0) {
                wheel_offsets(p);
            }
            parse_wipers(p);
        }
        free(text);
    }
    len = sqrtf(g_steer_axis[0] * g_steer_axis[0] + g_steer_axis[1] * g_steer_axis[1] + g_steer_axis[2] * g_steer_axis[2]);
    if (len < 1e-5f) {
        g_steer_axis[0] = g_steer_axis[1] = 0;
        g_steer_axis[2] = len = 1.0f;
    }
    g_steer_axis[0] /= len;
    g_steer_axis[1] /= len;
    g_steer_axis[2] /= len;
}

static void classify_instances(void) {
    static const char *const k_front[] = {"SUSPENSION", "LFTIRE", "RFTIRE", "LFSpindle", "RFSpindle"};
    int i, k, has_body = 0;
    for (i = 0; i < g_inst_count; i++) has_body |= strcasecmp(g_inst[i].name, "BODY") == 0;
    for (i = 0; i < g_inst_count; i++) {
        SpinInstance *in = &g_inst[i];
        in->steering = strcasecmp(in->name, "WHEEL") == 0;
        in->arms = strcasecmp(in->name, "ARMS") == 0;
        /* The driver's instances: HELMET, BODY (DRIVER when the model has no BODY), ARMS. */
        in->driver = in->arms || strcasecmp(in->name, "HELMET") == 0 || strcasecmp(in->name, "BODY") == 0 ||
                     (!has_body && strcasecmp(in->name, "DRIVER") == 0);
        /* The game finds BACKFIRE by its exact name and draws it as any mesh, its animated material showing the image of the
           car's backfire (spec_effets 7.2, 7.3): image 0 at rest. */
        in->backfire = strcasecmp(in->name, "BACKFIRE") == 0;
        if (strcasecmp(in->name, "COCKPIT") == 0) {
            in->show = SHOW_COCKPIT;
        } else if (in->steering || strcasecmp(in->name, "ARMS") == 0) {
            in->show = SHOW_OUTSIDE | SHOW_COCKPIT;
        } else {
            in->show = SHOW_OUTSIDE;
            for (k = 0; k < (int)(sizeof(k_front) / sizeof(k_front[0])); k++) {
                if (g_front_in_cockpit && strcasecmp(in->name, k_front[k]) == 0) {
                    in->show |= SHOW_COCKPIT;
                }
            }
        }
    }
}

/* The wheel turns about its mesh's object origin; a mesh exported without one turns about its bounding box centre. */
static void steering_pivot(const GmtMesh *mesh, int first) {
    float mn[3] = {1e9f, 1e9f, 1e9f}, mx[3] = {-1e9f, -1e9f, -1e9f};
    int p, v, k;
    if (mesh->origin[0] != 0.0f || mesh->origin[1] != 0.0f || mesh->origin[2] != 0.0f) {
        memcpy(g_steer_pivot, mesh->origin, sizeof(g_steer_pivot));
        g_steer_pivot_found = 1;
        return;
    }
    for (p = first; p < g_part_count; p++) {
        for (v = 0; v < g_parts[p].vcount; v++) {
            for (k = 0; k < 3; k++) {
                float s = g_parts[p].verts[(size_t)v * 8 + k];
                if (s < mn[k]) mn[k] = s;
                if (s > mx[k]) mx[k] = s;
            }
        }
    }
    if (mx[0] >= mn[0]) {
        for (k = 0; k < 3; k++) g_steer_pivot[k] = (mn[k] + mx[k]) * 0.5f;
        g_steer_pivot_found = 1;
    }
}

/* g7: a wiper turns about its instance's origin (sub_5D2E50, as the steering wheel): its first mesh's object origin,
   else that mesh's box centre (spec_retros_cockpit 5, 9.2). A blade in a posed instance below the root (the wiper
   tool's export: gen_poses composes its pose with that instance's) turns about that instance's y axis through the blade
   instance's own place in the car, as the game turns it. */
static int wslot_of_name(const char *name);
static void wiper_pivot(const GmtMesh *mesh, int first, int inst, int blk) {
    int w = wslot_of_name(g_inst[inst].name), p, v, k;
    if (w < 0 || g_m->wiper_pivot_ok[w]) return;
    if (w != 2 && blk >= 0 && blk < g_blk_n) {
        int pb = g_blk[blk].parent;
        if (pb >= 0 && !(g_blk[pb].parent < 0 && g_blk[pb].inst >= 0 && strcasecmp(g_inst[g_blk[pb].inst].name, "SLOT") == 0)) {
            memcpy(g_m->wiper_pivot[w], g_blk[blk].target + 9, sizeof(g_m->wiper_pivot[w]));
            memcpy(g_m->wiper_axis[w], g_blk[pb].world + 3, sizeof(g_m->wiper_axis[w]));
            g_m->wiper_pivot_ok[w] = 1;
            return;
        }
    }
    if (mesh->origin[0] != 0.0f || mesh->origin[1] != 0.0f || mesh->origin[2] != 0.0f) {
        memcpy(g_m->wiper_pivot[w], mesh->origin, sizeof(g_m->wiper_pivot[w]));
        g_m->wiper_pivot_ok[w] = 1;
        return;
    }
    {
        float mn[3] = {1e9f, 1e9f, 1e9f}, mx[3] = {-1e9f, -1e9f, -1e9f};
        for (p = first; p < g_part_count; p++) {
            for (v = 0; v < g_parts[p].vcount; v++) {
                for (k = 0; k < 3; k++) {
                    float s = g_parts[p].verts[(size_t)v * 8 + k];
                    if (s < mn[k]) mn[k] = s;
                    if (s > mx[k]) mx[k] = s;
                }
            }
        }
        if (mx[0] >= mn[0]) {
            for (k = 0; k < 3; k++) g_m->wiper_pivot[w][k] = (mn[k] + mx[k]) * 0.5f;
            g_m->wiper_pivot_ok[w] = 1;
        }
    }
}

/* The damage file's ActivateInstance and DeactivateInstance: the drawing switches them by the pieces knocked off the car
   drawn (inst_off). */
static void apply_activation(void) {
    int i;
    for (i = 0; i < g_inst_count; i++) {
        g_inst[i].act = 0;
        if (g_activate[0] && name_match(g_inst[i].name, g_activate)) g_inst[i].act = 1;
        if (g_deactivate[0] && name_match(g_inst[i].name, g_deactivate)) g_inst[i].act = 2;
    }
}

/* A piece's mesh while the model loads (sub_590CB0's pieces; spec_circuits 4.9): the instance takes the pose of its last
   mesh (spec_scene_reflets 2); a piece keeps its first mesh's vertices and the contact points' choice of its largest
   mesh, its own vertices (the GMT's, before its matrix: B (v - pivot)), their box and farthest one. */
static void piece_sample(SpinPiece *pc, const float *v, int n) {
    int want = n < 8 ? n : 8, got = 0, i, j;
    /* sub_558680's choice, geometry alone: the farthest from the origin, then each time the farthest from those taken
       (the first of equals). objects.c makes it again on these points, in this order, the same. */
    while (got < want) {
        float best = -1.0f;
        int bi = 0;
        for (i = 0; i < n; i++) {
            const float *q = v + (size_t)i * 3;
            float score;
            if (got == 0) {
                score = q[0] * q[0] + q[1] * q[1] + q[2] * q[2];
            } else {
                score = 3.4028235e38f;
                for (j = 0; j < got; j++) {
                    float dx = q[0] - pc->pts[j][0], dy = q[1] - pc->pts[j][1], dz = q[2] - pc->pts[j][2], d = dx * dx + dy * dy + dz * dz;
                    if (d < score) score = d;
                }
            }
            if (best < score) {
                best = score;
                bi = i;
            }
        }
        memcpy(pc->pts[got++], v + (size_t)bi * 3, 3 * sizeof(float));
    }
    pc->npts = got;
}

/* While a race model loads, each piece's meshes (spec_contact 18): the own vertices of its drawn meshes in load order
   (the first one's and the largest one's places kept), and for the centring the game gives its instance, the meshes of
   the instance's list (sub_589310's marks): the first one's vertices' sum, each mark's box. */
typedef struct PieceAcc {
    float *v;
    int nv, cap;
    int first_n;       /* the first drawn mesh: v[0 .. first_n) */
    int big0, big_n;   /* the largest drawn mesh: v[big0 .. big0 + big_n) */
    int listed;        /* meshes of the instance's list so far */
    float sum[3];      /* the list's first mesh: its vertices' sum (each addition stored as a float, as sub_442B20) */
    int sum_n;
    int mark_n[5];
    float lo[5][3], hi[5][3];
} PieceAcc;
static PieceAcc g_pacc[PHYS_GONE_N];

/* A vertex of a mesh in its GMT's own frame (before the GMT's matrix: B (v - pivot)), as the game keeps it. */
static void mesh_own(const GmtMesh *mesh, const float *q, float o[3]) {
    float d[3];
    int k;
    for (k = 0; k < 3; k++) d[k] = q[k] - mesh->origin[k];
    for (k = 0; k < 3; k++) o[k] = mesh->basis[3 * k] * d[0] + mesh->basis[3 * k + 1] * d[1] + mesh->basis[3 * k + 2] * d[2];
}

static void piece_begin(void) {
    int b;
    for (b = 0; b < PHYS_GONE_N; b++) {
        free(g_pacc[b].v);
        memset(&g_pacc[b], 0, sizeof(g_pacc[b]));
    }
}

static void piece_mesh(int inst, const GmtMesh *mesh) {
    SpinInstance *in;
    SpinPiece *pc;
    PieceAcc *a;
    int nv = 0, p, i;
    if (inst < 0 || inst >= g_inst_count) return;
    in = &g_inst[inst];
    memcpy(in->pivot, mesh->origin, sizeof(in->pivot));
    memcpy(in->basis, mesh->basis, sizeof(in->basis));
    in->posed = 1;
    if (in->piece < 0 || in->piece >= PHYS_GONE_N) return;
    pc = &g_m->piece[in->piece];
    a = &g_pacc[in->piece];
    for (p = 0; p < mesh->prim_count; p++) nv += mesh->prims[p].vcount;
    if (nv <= 0) return;
    if (!LIST_ROOM(a->v, a->cap, (a->nv + nv) * 3)) return;
    if (pc->inst < 0) {
        pc->inst = inst;
        a->first_n = nv;
    }
    if (nv > a->big_n) {
        a->big0 = a->nv;
        a->big_n = nv;
    }
    for (p = 0; p < mesh->prim_count; p++) {
        const GmtPrim *pr = &mesh->prims[p];
        for (i = 0; i < pr->vcount; i++) mesh_own(mesh, pr->verts + (size_t)i * 8, a->v + (size_t)a->nv++ * 3);
    }
}

/* Its mark in its instance's list (sub_589310): 0 unless LODIn is 0; then 4, or 2 for a shadow object whose shadow is
   made (the PLR Shadows allows the moving shadows for a Moveable instance, the fixed ones otherwise, spec_circuits 1.4),
   less 1 for a CollTarget. -1: not in the list (a ShadowObject without its shadow stays only as a CollTarget). */
static int mesh_mark(const MeshReq *r) {
    int shadow = 0;
    if (r->shadow) {
        int s = (int)settings_value("Shadows", 1.0f);
        shadow = g_inst[r->inst].moveable ? s >= 2 : (s == 1 || s >= 3);
        if (!shadow && !r->coll) return -1;
    }
    return r->lod_in != 0.0f ? 0 : (shadow ? 2 : 4) - (r->coll ? 1 : 0);
}

/* A mesh of a piece's instance list, in file order (the centring's inputs: sub_442B20, sub_58B2B0 through sub_5893A0). */
static void piece_list(const MeshReq *r, const GmtMesh *mesh) {
    PieceAcc *a;
    int b, mark, p, i, k;
    if (r->inst < 0 || r->inst >= g_inst_count || (b = g_inst[r->inst].piece) < 0 || b >= PHYS_GONE_N) return;
    if ((mark = mesh_mark(r)) < 0) return;
    a = &g_pacc[b];
    if (!a->mark_n[mark]) {
        for (k = 0; k < 3; k++) {
            a->lo[mark][k] = FLT_MAX;
            a->hi[mark][k] = -FLT_MAX;
        }
    }
    a->mark_n[mark]++;
    for (p = 0; p < mesh->prim_count; p++) {
        const GmtPrim *pr = &mesh->prims[p];
        for (i = 0; i < pr->vcount; i++) {
            float o[3];
            mesh_own(mesh, pr->verts + (size_t)i * 8, o);
            for (k = 0; k < 3; k++) {
                if (o[k] < a->lo[mark][k]) a->lo[mark][k] = o[k];
                if (o[k] > a->hi[mark][k]) a->hi[mark][k] = o[k];
                if (!a->listed) a->sum[k] = a->sum[k] + o[k];
            }
            if (!a->listed) a->sum_n++;
        }
    }
    a->listed++;
}

/* The model loaded: each piece's instance centred as the game does it at the car's load (spec_contact 18), then its own
   vertices about its origin (its first mesh's, the contact points' choice on its largest one, their box and farthest one).
   A wing or a DEBRIS (sub_590CB0 -> sub_587D00 -> sub_442B20, type 4 or 5): c = 0.3 x the mean of the vertices of the
   first mesh of the instance's list + 0.7 x the centre of the box of the meshes of the list's best mark (sub_5893A0).
   A tyre (sub_58B2B0): c = that box's centre, x moved by the cockpit info's WheelOffsets of the wheel (its object's
   origin: the cylinder of its contact points is about it; the damage measures a wheel from its hub, not from here).
   The instance's origin moves by c, unturned (sub_5D2D20), and its meshes' own vertices by -c (sub_442A20): the car is
   drawn as before when its GMT has no turn (every installed piece); the damage measures the piece from its new origin (a
   position of (0, 0, 0) in the damage file is its instance's) and the object it becomes is built about it. */
static void piece_finish(void) {
    int b, k, i;
    for (b = 0; b < PHYS_GONE_N; b++) {
        SpinPiece *pc = &g_m->piece[b];
        PieceAcc *a = &g_pacc[b];
        SpinInstance *in;
        float box[3] = {0, 0, 0}, c[3] = {0, 0, 0}, d;
        int m, best = -1;
        if (pc->inst < 0 || a->nv <= 0) {
            free(a->v);
            memset(a, 0, sizeof(*a));
            continue;
        }
        in = &g_inst[pc->inst];
        for (m = 4; m >= 0 && best < 0; m--) {
            if (a->mark_n[m]) best = m;
        }
        if (best >= 0) {
            for (k = 0; k < 3; k++) box[k] = (a->lo[best][k] + a->hi[best][k]) * 0.5f;
        }
        if (b >= 4) {
            const double w = 0.69999999f;
            double mean[3] = {0, 0, 0};
            if (a->sum_n > 0) {
                for (k = 0; k < 3; k++) mean[k] = (double)a->sum[k] * (1.0 / (double)a->sum_n);
            }
            for (k = 0; k < 3; k++) c[k] = (float)(mean[k] * (1.0 - w) + (double)box[k] * w);
        } else {
            memcpy(c, box, sizeof(c));
            c[0] = (float)((double)box[0] + (double)g_m->wheel_offsets[b]);
        }
        memcpy(pc->pivot0, in->pivot, sizeof(pc->pivot0));
        memcpy(pc->centre, c, sizeof(pc->centre));
        for (k = 0; k < 3; k++) in->pivot[k] = in->pivot[k] + c[k];
        pc->turned = 0;
        for (k = 0; k < 9; k++) {
            if (in->basis[k] != ((k % 4) == 0 ? 1.0f : 0.0f)) pc->turned = 1;
        }
        for (i = 0; i < a->nv; i++) {
            float *o = a->v + (size_t)i * 3;
            d = sqrtf(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
            if (d > pc->grid_r0) pc->grid_r0 = d;
            for (k = 0; k < 3; k++) o[k] = o[k] - c[k];
            for (k = 0; k < 3; k++) {
                if (i == 0 || o[k] < pc->lo[k]) pc->lo[k] = o[k];
                if (i == 0 || o[k] > pc->hi[k]) pc->hi[k] = o[k];
            }
            d = sqrtf(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
            if (d > pc->grid_r) pc->grid_r = d;
        }
        pc->big_n = a->big_n;
        piece_sample(pc, a->v + (size_t)a->big0 * 3, a->big_n);
        pc->first = malloc((size_t)a->first_n * 3 * sizeof(float));
        if (pc->first) {
            memcpy(pc->first, a->v, (size_t)a->first_n * 3 * sizeof(float));
            pc->nfirst = a->first_n;
        }
        free(a->v);
        memset(a, 0, sizeof(*a));
    }
}

/* A race model's wheels' centres (wheel_centre, spec_placement 3.1): each tyre instance's origin after the centring
   piece_finish made, the game's W_i, read by the physics and the drawing alike; an instance never posed (no mesh drawn)
   keeps its measure. The log gives each one's move from the tyre's measure where its own file's pivot puts it
   (wheel_geom, the physics' wheel until 29 November 2026): its length, then x y z. */
static void wheel_centres(void) {
    float d[4] = {0, 0, 0, 0}, e3[4][3] = {{0}};
    int c, k, moved = 0;
    for (c = 0; c < 4; c++) {
        const SpinPiece *pc = &g_m->piece[c];
        if (!g_wheel_found[c] || pc->inst < 0 || pc->inst >= g_inst_count || !g_inst[pc->inst].posed) continue;
        for (k = 0; k < 3; k++) {
            float e = g_inst[pc->inst].pivot[k] - g_wheel_geom[c][k];
            g_m->wheel_centre[c][k] = g_inst[pc->inst].pivot[k];
            e3[c][k] = e;
            d[c] += e * e;
        }
        d[c] = sqrtf(d[c]);
        if (d[c] > 0.00005f) moved = 1;
    }
    if (moved) {
        static const char *const k_name[4] = {"LF", "RF", "LR", "RR"};
        char line[400];
        size_t n = (size_t)snprintf(line, sizeof(line), "spin: the wheels' centres, their tyre instances' origins (spec_placement 3.1), from the tyres' measure:");
        for (c = 0; c < 4 && n < sizeof(line); c++) {
            n += (size_t)snprintf(line + n, sizeof(line) - n, " %s %.4f (%+.4f %+.4f %+.4f)", k_name[c], d[c], e3[c][0], e3[c][1], e3[c][2]);
        }
        if (n < sizeof(line)) snprintf(line + n, sizeof(line) - n, " m");
        glview_log(line);
    }
}

/* ~Part Torn Off By The Air (port.h): each piece's halves as objects of their own (physics.c chunk_go): the vertices of
   its first mesh on each side of its box's middle along its length (x or z, the longer: physics.c's halves), about the
   half's middle (its object's origin), in the piece's own axes. */
static void piece_halves(void) {
    int b, h, i, k;
    for (b = 4; b < PHYS_GONE_N; b++) {
        SpinPiece *pc = &g_m->piece[b];
        const SpinInstance *in;
        int ax;
        if (pc->inst < 0 || !pc->first || pc->nfirst <= 0) continue;
        in = &g_inst[pc->inst];
        ax = pc->hi[0] - pc->lo[0] >= pc->hi[2] - pc->lo[2] ? 0 : 2;
        for (h = 0; h < 2; h++) {
            float mid = 0.5f * (pc->lo[ax] + pc->hi[ax]), d[3], off[3];
            int n = 0;
            free(pc->hfirst[h]);
            pc->hfirst[h] = malloc((size_t)pc->nfirst * 3 * sizeof(float));
            pc->hn[h] = 0;
            pc->hr[h] = 0;
            if (!pc->hfirst[h]) continue;
            /* The half's middle from the piece's origin (car axes), in the piece's own axes. */
            for (k = 0; k < 3; k++) d[k] = 0.5f * (pc->lo[k] + pc->hi[k]);
            d[ax] += (h == 0 ? -0.25f : 0.25f) * (pc->hi[ax] - pc->lo[ax]);
            for (k = 0; k < 3; k++) off[k] = in->basis[3 * k] * d[0] + in->basis[3 * k + 1] * d[1] + in->basis[3 * k + 2] * d[2];
            for (i = 0; i < pc->nfirst; i++) {
                const float *o = pc->first + (size_t)i * 3;
                float car = 0, *to = pc->hfirst[h] + (size_t)n * 3, r;
                int j;
                /* Its place along the piece in the car's axes (the piece's origin plus its own axes turned). */
                for (j = 0; j < 3; j++) car += in->basis[3 * j + ax] * o[j];
                if ((h == 0) != (car < mid)) continue;
                for (k = 0; k < 3; k++) to[k] = o[k] - off[k];
                r = sqrtf(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
                for (k = 0; k < 3; k++) {
                    if (n == 0 || to[k] < pc->hlo[h][k]) pc->hlo[h][k] = to[k];
                    if (n == 0 || to[k] > pc->hhi[h][k]) pc->hhi[h][k] = to[k];
                }
                if (r > pc->hr[h]) pc->hr[h] = r;
                n++;
            }
            pc->hn[h] = n;
        }
    }
}

/* ---- The pieces' supports (port.h ~Part Needs A Support; PORTING "Nothing hangs on nothing: pieces and panels without a
   support (port choice)") ----
   The game's pieces have no support: each wing and DEBRIS is mounted on its car whatever went before it (spec_contact
   17.4, 18.1: a piece goes alone or with its child instances, of which no installed car has any). A piece that rests on
   another (a flap on its wing, a wing on its pylons, a fin on a cover) stays where it was when that one goes, held by
   nothing. The port reads what rests on what from the model's own meshes at its load: two instances touch where a vertex
   of one lies within 5 mm of a face of the other (the game's own tolerance for one point, the faces a normal is made
   from: sub_58A010) or an edge of one crosses a face of the other, at each one's closest level of detail; an instance
   that touches nothing rests on the nearest one. A piece's two halves (physics.c's, across its longest side) touch on
   their own sides of its middle. Held is what reaches the body (the root instance, SLOT) through touching instances
   (instances that never come off join the pieces they touch). The simulation drops a piece that no longer reaches the
   body (physics.c support_check: its PhysPartModel.support); the drawing carries an instance that never comes off and
   rests only on pieces gone with the first of them (inst_carrier). */
#define SUP_CELL 0.1f
#define SUP_MAX_CELLS 4096
typedef struct SupRec {
    int64_t key;
    int tri;
} SupRec;

static int sup_rec_cmp(const void *a, const void *b) {
    const SupRec *x = a, *y = b;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    return x->tri - y->tri;
}

static int64_t sup_key(int x, int y, int z) {
    return ((int64_t)(x & 0x1FFFFF) << 42) | ((int64_t)(y & 0x1FFFFF) << 21) | (int64_t)(z & 0x1FFFFF);
}

/* The squared distance of p to the triangle a, b, c (its closest point). */
static float sup_point_tri(const float *p, const float *a, const float *b, const float *c) {
    float ab[3], ac[3], ap[3], bp[3], cp[3], d1, d2, d3, d4, d5, d6, va, vb, vc, v, w, q[3], den;
    int k;
    for (k = 0; k < 3; k++) {
        ab[k] = b[k] - a[k];
        ac[k] = c[k] - a[k];
        ap[k] = p[k] - a[k];
        bp[k] = p[k] - b[k];
        cp[k] = p[k] - c[k];
    }
    d1 = dot3f(ab, ap);
    d2 = dot3f(ac, ap);
    d3 = dot3f(ab, bp);
    d4 = dot3f(ac, bp);
    d5 = dot3f(ab, cp);
    d6 = dot3f(ac, cp);
    if (d1 <= 0 && d2 <= 0) return dot3f(ap, ap);
    if (d3 >= 0 && d4 <= d3) return dot3f(bp, bp);
    if (d6 >= 0 && d5 <= d6) return dot3f(cp, cp);
    vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) {
        v = d1 / (d1 - d3);
        for (k = 0; k < 3; k++) q[k] = p[k] - (a[k] + v * ab[k]);
        return dot3f(q, q);
    }
    vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) {
        w = d2 / (d2 - d6);
        for (k = 0; k < 3; k++) q[k] = p[k] - (a[k] + w * ac[k]);
        return dot3f(q, q);
    }
    va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
        w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        for (k = 0; k < 3; k++) q[k] = p[k] - (b[k] + w * (c[k] - b[k]));
        return dot3f(q, q);
    }
    den = va + vb + vc;
    if (!(fabsf(den) > 1.0e-20f)) return dot3f(ap, ap);
    v = vb / den;
    w = vc / den;
    for (k = 0; k < 3; k++) q[k] = p[k] - (a[k] + ab[k] * v + ac[k] * w);
    return dot3f(q, q);
}

/* Whether the segment p0 p1 crosses the triangle a, b, c (its point in hit). */
static int sup_seg_tri(const float *p0, const float *p1, const float *a, const float *b, const float *c, float hit[3]) {
    float e1[3], e2[3], d[3], h[3], s[3], q[3], det, u, v, t;
    int k;
    for (k = 0; k < 3; k++) {
        e1[k] = b[k] - a[k];
        e2[k] = c[k] - a[k];
        d[k] = p1[k] - p0[k];
        s[k] = p0[k] - a[k];
    }
    h[0] = d[1] * e2[2] - d[2] * e2[1];
    h[1] = d[2] * e2[0] - d[0] * e2[2];
    h[2] = d[0] * e2[1] - d[1] * e2[0];
    det = dot3f(e1, h);
    if (fabsf(det) < 1.0e-12f) return 0;
    u = dot3f(s, h) / det;
    if (u < 0 || u > 1) return 0;
    q[0] = s[1] * e1[2] - s[2] * e1[1];
    q[1] = s[2] * e1[0] - s[0] * e1[2];
    q[2] = s[0] * e1[1] - s[1] * e1[0];
    v = dot3f(d, q) / det;
    if (v < 0 || u + v > 1) return 0;
    t = dot3f(e2, q) / det;
    if (t < 0 || t > 1) return 0;
    for (k = 0; k < 3; k++) hit[k] = p0[k] + t * d[k];
    return 1;
}

/* Whether the triangles x and y touch (a corner of one within the gap of the other, an edge of one through the other):
   the point where, in at. */
static int sup_tris_touch(const float *const x[3], const float *const y[3], float at[3]) {
    int s, k;
    for (s = 0; s < 2; s++) {
        const float *const *p = s ? y : x, *const *q = s ? x : y;
        for (k = 0; k < 3; k++) {
            if (sup_point_tri(p[k], q[0], q[1], q[2]) <= SUP_GAP * SUP_GAP) {
                memcpy(at, p[k], 3 * sizeof(float));
                return 1;
            }
        }
        for (k = 0; k < 3; k++) {
            if (sup_seg_tri(p[k], p[(k + 1) % 3], q[0], q[1], q[2], at)) return 1;
        }
    }
    return 0;
}

static int inst_gone(int i);
/* The instances that take part: what is drawn outside the car, but the wheels, their spindles and what turns with them,
   the steering wheel, the driver, the exhaust's flame. */
static int sup_inst_ok(int i) {
    const SpinInstance *in = &g_inst[i];
    int w = inst_gone(i);
    if (w >= 0 && w < 4) return 0;
    if (in->aux_corner || in->steering || in->arms || in->driver || in->backfire || !(in->show & SHOW_OUTSIDE)) return 0;
    return 1;
}

/* Which half of piece b a point (car space) lies in: 0 low, 1 high (physics.c's halves: its box's middle along x or z,
   the longer). */
static int sup_half(int b, const float p[3]) {
    const SpinPiece *pc = &g_m->piece[b];
    const SpinInstance *in;
    int ax;
    if (b < 4 || b >= PHYS_GONE_N || pc->inst < 0) return 0;
    in = &g_inst[pc->inst];
    ax = pc->hi[0] - pc->lo[0] >= pc->hi[2] - pc->lo[2] ? 0 : 2;
    return p[ax] < in->pivot[ax] + 0.5f * (pc->lo[ax] + pc->hi[ax]) ? 0 : 1;
}

/* Each vertex's distance to the hinges between its panels again (its soft_word), the hinges' axes moved. */
static void soft_words(int g) {
    const SoftLayout *L = &g_m->sg[g].L;
    int p, v;
    for (p = 0; p < g_part_count; p++) {
        SpinPart *part = &g_parts[p];
        if (part->soft != g + 1 || !part->sw) continue;
        for (v = 0; v < part->vcount; v++) {
            uint32_t w = part->sw[v];
            unsigned need = w >> 8 & 0x3FFu;
            part->sw[v] = soft_word((int)(w & 15u), (int)(w >> 4 & 15u), need, soft_side_distance(L, need, part->verts + (size_t)v * 8));
        }
    }
}

/* What a soft group's groups of triangles rest on (SoftGroup.clu_sup, pan_sup; the drawing's anchors, soft_settle):
   each triangle of its instance's closest level (its group: SpinPart.scl) against the triangles of the other instances
   in its cells, as support_prepare's test; what it touches gives the body (an instance that never comes off and is the
   body's), a piece's half (where it touches), or what an instance that never comes off and is not the body's rests on.
   The groups that touch nothing and that no group touching something reaches through the joins rest on themselves
   (clu_self: as the model has them, they never come off for this). Then each hinge runs on the join whose groups rest
   on something (a wing folds about the element its pylons carry: soft_group_axes). body_unit: the body's unit of
   unit_comp (the instances that never come off and touch). */
static void support_panels(int nn, const int *node_of, const int *node_inst, const int *unit_comp, int body_unit, const SupRec *rec, size_t nrec,
                           const int *tri_part, const int *tri_at, int nt) {
    unsigned char *got;
    int g, t, k;
    if (g_m->sg_n <= 0 || nn <= 0) return;
    got = malloc((size_t)SOFT_CLUSTERS * (size_t)nn);
    if (!got) return;
    for (g = 0; g < g_m->sg_n; g++) {
        SoftGroup *gr = &g_m->sg[g];
        int na = gr->inst >= 0 && gr->inst < g_inst_count ? node_of[gr->inst] : -1, any = 0;
        unsigned reach, grow;
        memset(gr->clu_sup, 0, sizeof(gr->clu_sup));
        memset(gr->pan_sup, 0, sizeof(gr->pan_sup));
        gr->pan_ok = 0;
        if (na < 0 || gr->nclu <= 0) continue;
        memset(got, 0, (size_t)SOFT_CLUSTERS * (size_t)nn);
        for (t = 0; t < nt; t++) {
            const SpinPart *pa = &g_parts[tri_part[t]];
            const float *x[3];
            float lo[3], hi[3];
            int c0[3], c1[3], cx, cy, cz, cl, j;
            if (pa->instance != gr->inst || !pa->scl) continue;
            cl = pa->scl[pa->indices[tri_at[t]]];
            if (cl >= gr->nclu) continue;
            for (k = 0; k < 3; k++) {
                lo[k] = 1e30f;
                hi[k] = -1e30f;
            }
            for (j = 0; j < 3; j++) {
                x[j] = pa->verts + (size_t)pa->indices[tri_at[t] + j] * 8;
                for (k = 0; k < 3; k++) {
                    if (x[j][k] < lo[k]) lo[k] = x[j][k];
                    if (x[j][k] > hi[k]) hi[k] = x[j][k];
                }
            }
            for (k = 0; k < 3; k++) {
                c0[k] = (int)floorf((lo[k] - SUP_GAP) / SUP_CELL);
                c1[k] = (int)floorf((hi[k] + SUP_GAP) / SUP_CELL);
            }
            for (cx = c0[0]; cx <= c1[0]; cx++) {
                for (cy = c0[1]; cy <= c1[1]; cy++) {
                    for (cz = c0[2]; cz <= c1[2]; cz++) {
                        int64_t key = sup_key(cx, cy, cz);
                        size_t l = 0, h = nrec, r;
                        while (l < h) {
                            size_t m = (l + h) / 2;
                            if (rec[m].key < key) l = m + 1;
                            else h = m;
                        }
                        for (r = l; r < nrec && rec[r].key == key; r++) {
                            const SpinPart *pb = &g_parts[tri_part[rec[r].tri]];
                            int nb = node_of[pb->instance], ib = g_inst[pb->instance].piece;
                            unsigned char *gt = &got[cl * nn + nb];
                            const float *y[3];
                            float at[3];
                            unsigned bits;
                            if (nb == na || *gt == 3 || (*gt && ib < 4)) continue;
                            for (j = 0; j < 3; j++) y[j] = pb->verts + (size_t)pb->indices[tri_at[rec[r].tri] + j] * 8;
                            if (!sup_tris_touch(x, y, at)) continue;
                            if (ib >= 4) {
                                int hb = sup_half(ib, at);
                                if (*gt >> hb & 1u) continue;
                                *gt |= (unsigned char)(1u << hb);
                                bits = PHYS_SUP_BIT(ib - 4, hb);
                            } else {
                                *gt = 3;
                                bits = unit_comp[nb] == body_unit ? PHYS_SUP_BODY : g_m->inst_sup[pb->instance];
                            }
                            gr->clu_sup[cl] |= bits;
                            if (bits) any = 1;
                        }
                    }
                }
            }
        }
        if (!any) continue;
        for (k = 0; k < gr->nclu; k++) gr->pan_sup[gr->clu_pan[k]] |= gr->clu_sup[k];
        /* The groups that touch nothing and that no touching group reaches rest on themselves. */
        reach = 0;
        for (k = 0; k < gr->nclu; k++)
            if (gr->clu_sup[k]) reach |= 1u << k;
        do {
            grow = reach;
            for (k = 0; k < gr->nlink; k++) {
                const SoftLink *lk = &gr->link[k];
                if (grow >> lk->a & 1u) grow |= 1u << lk->b;
                if (grow >> lk->b & 1u) grow |= 1u << lk->a;
            }
            if (grow == reach) break;
            reach = grow;
        } while (1);
        gr->clu_self = ~reach & (gr->nclu >= 32 ? 0xFFFFFFFFu : (1u << gr->nclu) - 1u);
        gr->pan_ok = 1;
        /* The hinges on the joins of what rests on something; the vertices' distances to them again. */
        soft_group_axes(gr, 1);
        soft_words(g);
    }
    free(got);
}

/* Port tool (test word "denttest", the census; PORTING "Nothing hangs on nothing: pieces and panels without a support
   (port choice)"): the groups of triangles of the instances that never come off (their closest level; a group: the
   triangles that share a corner's place, within 0.2 mm) that touch no group joined to the body's but touch a piece:
   what would hang on the pieces' halves once they are gone, below the instance's level that inst_carrier carries. */
typedef struct IslV {
    int64_t key;
    int v;
} IslV;

static int isl_v_cmp(const void *a, const void *b) {
    const IslV *x = a, *y = b;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    return x->v - y->v;
}

static int isl_find(int *par, int x) {
    while (par[x] != x) {
        par[x] = par[par[x]];
        x = par[x];
    }
    return x;
}

static void island_census(int nn, const int *node_of, const int *node_inst, const SupRec *rec, size_t nrec, const int *tri_part, const int *tri_at,
                          int nt) {
    int *tri_isl = 0, *par = 0, *isl_inst = 0, *isl_tris = 0, *comp = 0, p, t, k, ni = 0, root = dv_find("SLOT"), body = -1, most = 0;
    unsigned *isl_on = 0;
    char out[1600];
    size_t len, a0, a1, a, b;
    int n_on = 0, t_on = 0, n_none = 0, t_none = 0, n_all = 0;
    if (!g_dent_census || nt <= 0) return;
    tri_isl = malloc((size_t)nt * sizeof(int));
    if (!tri_isl) return;
    for (t = 0; t < nt; t++) tri_isl[t] = -1;
    /* The groups of each part of the instances that never come off: the triangles sharing a corner's place. */
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        IslV *v = 0;
        int *rep = 0, *vpar = 0, *root_isl = 0, i;
        if (part->instance < 0 || node_of[part->instance] < 0 || g_inst[part->instance].piece >= 4) continue;
        for (t = 0; t < nt && tri_part[t] != p; t++) {}
        if (t >= nt) continue;
        v = malloc((size_t)part->vcount * sizeof(IslV));
        rep = malloc((size_t)part->vcount * sizeof(int));
        vpar = malloc((size_t)part->vcount * sizeof(int));
        root_isl = malloc((size_t)part->vcount * sizeof(int));
        if (!v || !rep || !vpar || !root_isl) {
            free(v);
            free(rep);
            free(vpar);
            free(root_isl);
            continue;
        }
        for (i = 0; i < part->vcount; i++) {
            const float *x = part->verts + (size_t)i * 8;
            int64_t q[3];
            for (k = 0; k < 3; k++) q[k] = (int64_t)floorf(x[k] / 0.0002f + 0.5f) & 0x1FFFFF;
            v[i].key = q[0] << 42 | q[1] << 21 | q[2];
            v[i].v = i;
            vpar[i] = i;
            root_isl[i] = -1;
        }
        qsort(v, (size_t)part->vcount, sizeof(IslV), isl_v_cmp);
        for (i = 0; i < part->vcount; i++) rep[v[i].v] = i > 0 && v[i].key == v[i - 1].key ? rep[v[i - 1].v] : v[i].v;
        for (t = 0; t < nt; t++) {
            int x0, x1, x2;
            if (tri_part[t] != p) continue;
            x0 = isl_find(vpar, rep[part->indices[tri_at[t]]]);
            x1 = isl_find(vpar, rep[part->indices[tri_at[t] + 1]]);
            x2 = isl_find(vpar, rep[part->indices[tri_at[t] + 2]]);
            if (x0 != x1) vpar[x0] = x1;
            x1 = isl_find(vpar, x1);
            if (x2 != x1) vpar[x2] = x1;
        }
        for (t = 0; t < nt; t++) {
            int r;
            if (tri_part[t] != p) continue;
            r = isl_find(vpar, rep[part->indices[tri_at[t]]]);
            if (root_isl[r] < 0) root_isl[r] = ni++;
            tri_isl[t] = root_isl[r];
        }
        free(v);
        free(rep);
        free(vpar);
        free(root_isl);
    }
    /* The pieces: one group each (per instance). */
    {
        int *piece_isl = malloc((size_t)nn * sizeof(int));
        if (!piece_isl) goto out;
        for (k = 0; k < nn; k++) piece_isl[k] = g_inst[node_inst[k]].piece >= 4 ? ni++ : -1;
        for (t = 0; t < nt; t++) {
            if (tri_isl[t] < 0) tri_isl[t] = piece_isl[node_of[g_parts[tri_part[t]].instance]];
        }
        free(piece_isl);
    }
    par = malloc((size_t)ni * sizeof(int));
    isl_inst = malloc((size_t)ni * sizeof(int));
    isl_tris = calloc((size_t)ni, sizeof(int));
    isl_on = calloc((size_t)ni, sizeof(unsigned));
    comp = malloc((size_t)ni * sizeof(int));
    if (!par || !isl_inst || !isl_tris || !isl_on || !comp) goto out;
    for (k = 0; k < ni; k++) par[k] = k;
    for (t = 0; t < nt; t++) {
        if (tri_isl[t] < 0) continue;
        isl_inst[tri_isl[t]] = g_parts[tri_part[t]].instance;
        isl_tris[tri_isl[t]]++;
    }
    /* Each pair of triangles of two groups in a cell: groups of the instances that never come off join where they
       touch; a group touching a piece notes it. */
    for (a0 = 0; a0 < nrec; a0 = a1) {
        for (a1 = a0 + 1; a1 < nrec && rec[a1].key == rec[a0].key; a1++) {}
        for (a = a0; a < a1; a++) {
            int ta = rec[a].tri, ia = tri_isl[ta], pa = g_inst[g_parts[tri_part[ta]].instance].piece;
            const float *x[3];
            if (ia < 0) continue;
            for (k = 0; k < 3; k++) x[k] = g_parts[tri_part[ta]].verts + (size_t)g_parts[tri_part[ta]].indices[tri_at[ta] + k] * 8;
            for (b = a + 1; b < a1; b++) {
                int tb = rec[b].tri, ib = tri_isl[tb], pb = g_inst[g_parts[tri_part[tb]].instance].piece;
                const float *y[3];
                float at[3];
                if (ib < 0 || ib == ia || (pa >= 4 && pb >= 4)) continue;
                if (pa < 4 && pb < 4 && isl_find(par, ia) == isl_find(par, ib)) continue;
                if (pa >= 4 && (isl_on[ib] >> (pa - 4) & 1u)) continue;
                if (pb >= 4 && (isl_on[ia] >> (pb - 4) & 1u)) continue;
                for (k = 0; k < 3; k++) y[k] = g_parts[tri_part[tb]].verts + (size_t)g_parts[tri_part[tb]].indices[tri_at[tb] + k] * 8;
                if (!sup_tris_touch(x, y, at)) continue;
                if (pa >= 4) isl_on[ib] |= 1u << (pa - 4);
                else if (pb >= 4) isl_on[ia] |= 1u << (pb - 4);
                else par[isl_find(par, ia)] = isl_find(par, ib);
            }
        }
    }
    /* The body's: the component of the root's largest group. */
    for (k = 0; k < ni; k++) {
        comp[k] = isl_find(par, k);
        if (isl_inst[k] == root && isl_tris[k] > most) {
            most = isl_tris[k];
            body = comp[k];
        }
    }
    {
        /* A component's pieces touched. */
        unsigned *comp_on = calloc((size_t)ni, sizeof(unsigned));
        if (!comp_on) goto out;
        for (k = 0; k < ni; k++)
            if (g_inst[isl_inst[k]].piece < 4) comp_on[comp[k]] |= isl_on[k];
        snprintf(out, sizeof(out), "spin: islands census: %s:", strrchr(g_m->graphics, '/') ? strrchr(g_m->graphics, '/') + 1 : g_m->graphics);
        for (k = 0; k < ni; k++) {
            if (g_inst[isl_inst[k]].piece >= 4) continue;
            n_all++;
            if (comp[k] == body) continue;
            if (comp_on[comp[k]]) {
                n_on++;
                t_on += isl_tris[k];
                len = strlen(out);
                if (len < sizeof(out) - 64)
                    snprintf(out + len, sizeof(out) - len, " %s(%d tris, on %#x%s)", g_inst[isl_inst[k]].name, isl_tris[k], comp_on[comp[k]],
                             g_m->inst_sup && g_m->inst_sup[isl_inst[k]] ? ", carried" : "");
            } else {
                n_none++;
                t_none += isl_tris[k];
            }
        }
        len = strlen(out);
        snprintf(out + len, sizeof(out) - len, "; %d groups, %d on pieces only (%d triangles), %d touching nothing joined (%d triangles)", n_all, n_on, t_on,
                 n_none, t_none);
        glview_log(out);
        free(comp_on);
    }
out:
    free(tri_isl);
    free(par);
    free(isl_inst);
    free(isl_tris);
    free(isl_on);
    free(comp);
}

/* Port tool (test word "denttest", the census): a line per model on what rests on what. */
static void support_census(int nn, const int *node_inst, const unsigned char *touch, const int *linked);

static void support_prepare(void) {
    int *node_of = 0, *node_inst = 0, *tri_part = 0, *tri_at = 0, *unit_comp = 0, *linked = 0;
    unsigned char *touch = 0;
    float *lod = 0;
    SupRec *rec = 0;
    size_t nrec = 0, cap = 0;
    int i, p, t, k, nn = 0, nt = 0, root, nu, changed;
    uint64_t t0 = prof_now();
    memset(g_m->sup, 0, sizeof(g_m->sup));
    free(g_m->inst_sup);
    g_m->inst_sup = 0;
    g_m->sup_ok = 0;
    if (!port_on(PORT_PART_SUPPORT) || g_inst_count <= 0) return;
    root = dv_find("SLOT");
    node_of = malloc((size_t)g_inst_count * sizeof(int));
    node_inst = malloc((size_t)g_inst_count * sizeof(int));
    lod = malloc((size_t)g_inst_count * sizeof(float));
    g_m->inst_sup = calloc((size_t)g_inst_count, sizeof(unsigned));
    if (root < 0 || !node_of || !node_inst || !lod || !g_m->inst_sup) goto out;
    /* Each instance's closest level of detail. */
    for (i = 0; i < g_inst_count; i++) {
        lod[i] = 1e30f;
        node_of[i] = -1;
    }
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        if (part->instance < 0 || part->scene || part->corner || !part->verts || !part->indices || part->icount < 3) continue;
        if (part->lod_in < lod[part->instance]) lod[part->instance] = part->lod_in;
    }
    for (i = 0; i < g_inst_count; i++) {
        if (lod[i] < 1e29f && (i == root || sup_inst_ok(i))) {
            node_of[i] = nn;
            node_inst[nn++] = i;
        }
    }
    if (node_of[root] < 0 || nn < 2) goto out;
    /* The triangles of those levels, and the cells of 10 cm their boxes (5 mm more) cover. */
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        if (part->instance < 0 || node_of[part->instance] < 0 || part->scene || part->corner || !part->verts || !part->indices ||
            part->lod_in != lod[part->instance])
            continue;
        nt += part->icount / 3;
    }
    tri_part = malloc((size_t)(nt > 0 ? nt : 1) * sizeof(int));
    tri_at = malloc((size_t)(nt > 0 ? nt : 1) * sizeof(int));
    touch = calloc((size_t)nn * (size_t)nn, 1);
    if (!tri_part || !tri_at || !touch) goto out;
    nt = 0;
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        if (part->instance < 0 || node_of[part->instance] < 0 || part->scene || part->corner || !part->verts || !part->indices ||
            part->lod_in != lod[part->instance])
            continue;
        for (t = 0; t + 2 < part->icount; t += 3) {
            float lo[3], hi[3];
            int c0[3], c1[3], x, y, z, j;
            for (k = 0; k < 3; k++) {
                lo[k] = 1e30f;
                hi[k] = -1e30f;
            }
            for (j = 0; j < 3; j++) {
                const float *v = part->verts + (size_t)part->indices[t + j] * 8;
                for (k = 0; k < 3; k++) {
                    if (v[k] < lo[k]) lo[k] = v[k];
                    if (v[k] > hi[k]) hi[k] = v[k];
                }
            }
            for (k = 0; k < 3; k++) {
                c0[k] = (int)floorf((lo[k] - SUP_GAP) / SUP_CELL);
                c1[k] = (int)floorf((hi[k] + SUP_GAP) / SUP_CELL);
            }
            if ((int64_t)(c1[0] - c0[0] + 1) * (c1[1] - c0[1] + 1) * (c1[2] - c0[2] + 1) > SUP_MAX_CELLS) continue;
            tri_part[nt] = p;
            tri_at[nt] = t;
            for (x = c0[0]; x <= c1[0]; x++) {
                for (y = c0[1]; y <= c1[1]; y++) {
                    for (z = c0[2]; z <= c1[2]; z++) {
                        if (nrec >= cap) {
                            size_t nc = cap ? 2 * cap : 4096;
                            SupRec *grown = realloc(rec, nc * sizeof(SupRec));
                            if (!grown) goto out;
                            rec = grown;
                            cap = nc;
                        }
                        rec[nrec].key = sup_key(x, y, z);
                        rec[nrec].tri = nt;
                        nrec++;
                    }
                }
            }
            nt++;
        }
    }
    qsort(rec, nrec, sizeof(SupRec), sup_rec_cmp);
    /* Each pair of triangles of two instances in a cell (sorted by instance: a cell of one instance's only is passed),
       once (in the cell of the lowest corner of their boxes' common part): whether they touch, on which halves of the
       pieces. */
    {
        size_t a0, a1, a, b, room = 0;
        SupRec *run = 0;
        for (a0 = 0; a0 < nrec; a0 = a1) {
            int mixed = 0, cell[3];
            for (a1 = a0 + 1; a1 < nrec && rec[a1].key == rec[a0].key; a1++) {
                if (node_of[g_parts[tri_part[rec[a1].tri]].instance] != node_of[g_parts[tri_part[rec[a0].tri]].instance]) mixed = 1;
            }
            if (!mixed) continue;
            if (a1 - a0 > room) {
                SupRec *grown = realloc(run, (a1 - a0) * sizeof(SupRec));
                if (!grown) break;
                run = grown;
                room = a1 - a0;
            }
            /* The run by instance (its key the instance's node). */
            for (a = a0; a < a1; a++) {
                run[a - a0].key = node_of[g_parts[tri_part[rec[a].tri]].instance];
                run[a - a0].tri = rec[a].tri;
            }
            qsort(run, a1 - a0, sizeof(SupRec), sup_rec_cmp);
            cell[0] = (int)(rec[a0].key >> 42 & 0x1FFFFF);
            cell[1] = (int)(rec[a0].key >> 21 & 0x1FFFFF);
            cell[2] = (int)(rec[a0].key & 0x1FFFFF);
            for (a = 0; a < a1 - a0; a++) {
                const SpinPart *pa = &g_parts[tri_part[run[a].tri]];
                int na = (int)run[a].key;
                const float *x[3];
                for (k = 0; k < 3; k++) x[k] = pa->verts + (size_t)pa->indices[tri_at[run[a].tri] + k] * 8;
                for (b = a + 1; b < a1 - a0 && run[b].key == run[a].key; b++) {}
                for (; b < a1 - a0; b++) {
                    const SpinPart *pb = &g_parts[tri_part[run[b].tri]];
                    int nb = (int)run[b].key, ia, ib, j, lo0[3];
                    const float *y[3];
                    float at[3], lo[3];
                    unsigned char bit, tb = touch[na * nn + nb];
                    ia = g_inst[node_inst[na]].piece;
                    ib = g_inst[node_inst[nb]].piece;
                    /* Done already: a plain pair touches once; a pair with a piece on each of its halves. */
                    if (tb == 15 || (tb && ia < 4 && ib < 4) || (ia < 4 && ib >= 4 && (tb & 3u) == 3u) || (ib < 4 && ia >= 4 && (tb & 5u) == 5u))
                        continue;
                    for (k = 0; k < 3; k++) y[k] = pb->verts + (size_t)pb->indices[tri_at[run[b].tri] + k] * 8;
                    for (k = 0; k < 3; k++) {
                        float l0 = 1e30f, l1 = 1e30f;
                        for (j = 0; j < 3; j++) {
                            if (x[j][k] < l0) l0 = x[j][k];
                            if (y[j][k] < l1) l1 = y[j][k];
                        }
                        lo[k] = (l0 > l1 ? l0 : l1) - SUP_GAP;
                        lo0[k] = (int)floorf(lo[k] / SUP_CELL);
                    }
                    if ((lo0[0] & 0x1FFFFF) != cell[0] || (lo0[1] & 0x1FFFFF) != cell[1] || (lo0[2] & 0x1FFFFF) != cell[2]) continue;
                    if (!sup_tris_touch(x, y, at)) continue;
                    bit = (unsigned char)(1u << (2 * (ia >= 4 ? sup_half(ia, at) : 0) + (ib >= 4 ? sup_half(ib, at) : 0)));
                    touch[na * nn + nb] |= bit;
                    touch[nb * nn + na] |= (unsigned char)(1u << (2 * (ib >= 4 ? sup_half(ib, at) : 0) + (ia >= 4 ? sup_half(ia, at) : 0)));
                }
            }
        }
        free(run);
    }
    /* What touches nothing that reaches the body rests on the nearest instance (its vertices' nearest to the others'):
       a piece set a little apart by its maker. Units: a piece's half or an instance; a piece's halves join at its
       crease. */
    nu = 2 * nn;
    unit_comp = malloc((size_t)nu * sizeof(int));
    linked = calloc((size_t)nn, sizeof(int));
    if (!unit_comp || !linked) goto out;
    do {
        int a, b, hit, best_a = -1, best_b = -1;
        float best = 1e30f, bp[3] = {0, 0, 0};
        changed = 0;
        for (a = 0; a < nu; a++) unit_comp[a] = a;
        do {
            hit = 0;
            for (a = 0; a < nn; a++) {
                for (b = 0; b < nn; b++) {
                    unsigned char tb = touch[a * nn + b];
                    int ha, hb;
                    for (ha = 0; ha < 2; ha++) {
                        for (hb = 0; hb < 2; hb++) {
                            int ua = 2 * a + ha, ub = 2 * b + hb, m;
                            if (!(tb >> (2 * ha + hb) & 1u)) continue;
                            m = unit_comp[ua] < unit_comp[ub] ? unit_comp[ua] : unit_comp[ub];
                            if (unit_comp[ua] != m || unit_comp[ub] != m) {
                                unit_comp[ua] = unit_comp[ub] = m;
                                hit = 1;
                            }
                        }
                    }
                }
                /* A piece's crease; an instance's two units are one. */
                if (unit_comp[2 * a] != unit_comp[2 * a + 1]) {
                    int m = unit_comp[2 * a] < unit_comp[2 * a + 1] ? unit_comp[2 * a] : unit_comp[2 * a + 1];
                    unit_comp[2 * a] = unit_comp[2 * a + 1] = m;
                    hit = 1;
                }
            }
        } while (hit);
        /* The first instance not with the body: the nearest of the others to it, by their vertices (at their closest
           levels; its own at most 256, the others' in the cells within 0.3 m of its box, else 1 m). */
        for (a = 0; a < nn && unit_comp[2 * a] == unit_comp[2 * node_of[root]]; a++) {}
        if (a >= nn) break;
        {
            float ilo[3] = {1e30f, 1e30f, 1e30f}, ihi[3] = {-1e30f, -1e30f, -1e30f}, reach;
            int nv = 0, stride, pass;
            for (p = 0; p < g_part_count; p++) {
                const SpinPart *pa = &g_parts[p];
                int v;
                if (pa->instance != node_inst[a] || pa->scene || pa->corner || !pa->verts || pa->lod_in != lod[pa->instance]) continue;
                for (v = 0; v < pa->vcount; v++) {
                    for (k = 0; k < 3; k++) {
                        if (pa->verts[(size_t)v * 8 + k] < ilo[k]) ilo[k] = pa->verts[(size_t)v * 8 + k];
                        if (pa->verts[(size_t)v * 8 + k] > ihi[k]) ihi[k] = pa->verts[(size_t)v * 8 + k];
                    }
                }
                nv += pa->vcount;
            }
            stride = nv > 256 ? nv / 256 : 1;
            for (pass = 0; pass < 2 && best_b < 0 && nv > 0; pass++) {
                int c0[3], c1[3], x, y, z;
                reach = pass ? 1.0f : 0.3f;
                for (k = 0; k < 3; k++) {
                    c0[k] = (int)floorf((ilo[k] - reach) / SUP_CELL);
                    c1[k] = (int)floorf((ihi[k] + reach) / SUP_CELL);
                }
                for (x = c0[0]; x <= c1[0]; x++) {
                    for (y = c0[1]; y <= c1[1]; y++) {
                        for (z = c0[2]; z <= c1[2]; z++) {
                            int64_t key = sup_key(x, y, z);
                            size_t lo = 0, hi = nrec, r;
                            while (lo < hi) {
                                size_t mid = (lo + hi) / 2;
                                if (rec[mid].key < key) lo = mid + 1;
                                else hi = mid;
                            }
                            for (r = lo; r < nrec && rec[r].key == key; r++) {
                                const SpinPart *pb = &g_parts[tri_part[rec[r].tri]];
                                int nb = node_of[pb->instance], j, v = 0;
                                if (unit_comp[2 * nb] == unit_comp[2 * a]) continue;
                                for (p = 0; p < g_part_count; p++) {
                                    const SpinPart *pa = &g_parts[p];
                                    int vv;
                                    if (pa->instance != node_inst[a] || pa->scene || pa->corner || !pa->verts || pa->lod_in != lod[pa->instance])
                                        continue;
                                    for (vv = 0; vv < pa->vcount; vv++, v++) {
                                        const float *q = pa->verts + (size_t)vv * 8;
                                        if (v % stride) continue;
                                        for (j = 0; j < 3; j++) {
                                            const float *s = pb->verts + (size_t)pb->indices[tri_at[rec[r].tri] + j] * 8;
                                            float d = (q[0] - s[0]) * (q[0] - s[0]) + (q[1] - s[1]) * (q[1] - s[1]) + (q[2] - s[2]) * (q[2] - s[2]);
                                            if (d < best) {
                                                best = d;
                                                best_a = a;
                                                best_b = nb;
                                                memcpy(bp, s, sizeof(bp));
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        if (best_a < 0 || best_b < 0) {
            best_a = a;
            best_b = node_of[root];
        }
        {
            int ia = g_inst[node_inst[best_a]].piece, ib = g_inst[node_inst[best_b]].piece;
            touch[best_a * nn + best_b] |= (unsigned char)(1u << (2 * (ia >= 4 ? sup_half(ia, bp) : 0) + (ib >= 4 ? sup_half(ib, bp) : 0)));
            touch[best_b * nn + best_a] |= (unsigned char)(1u << (2 * (ib >= 4 ? sup_half(ib, bp) : 0) + (ia >= 4 ? sup_half(ia, bp) : 0)));
            linked[best_a] = best_b + 1;
        }
        changed = 1;
    } while (changed);
    /* The instances that never come off, joined where they touch (a piece apart): the one with the body is the body. */
    {
        int a, b, hit;
        for (a = 0; a < nn; a++) unit_comp[a] = a;
        do {
            hit = 0;
            for (a = 0; a < nn; a++) {
                if (g_inst[node_inst[a]].piece >= 4) continue;
                for (b = 0; b < nn; b++) {
                    int m;
                    if (g_inst[node_inst[b]].piece >= 4 || !touch[a * nn + b]) continue;
                    m = unit_comp[a] < unit_comp[b] ? unit_comp[a] : unit_comp[b];
                    if (unit_comp[a] != m || unit_comp[b] != m) {
                        unit_comp[a] = unit_comp[b] = m;
                        hit = 1;
                    }
                }
            }
        } while (hit);
        /* Each piece's halves: the halves of the pieces it touches, the body when it touches the body's instances, every
           piece touching an instance it touches that is not the body's (a bracket between two pieces). An instance not
           the body's: the pieces' halves it rests on. */
        for (a = 0; a < nn; a++) {
            int ia = g_inst[node_inst[a]].piece;
            if (ia >= 4) continue;
            if (unit_comp[a] == unit_comp[node_of[root]]) continue;
            for (b = 0; b < nn; b++) {
                int c, ib;
                for (c = 0; c < nn; c++) {
                    if (unit_comp[c] != unit_comp[a]) continue;
                    ib = g_inst[node_inst[b]].piece;
                    if (ib < 4 || !touch[c * nn + b]) continue;
                    if (touch[c * nn + b] & 5u) g_m->inst_sup[node_inst[a]] |= PHYS_SUP_BIT(ib - 4, 0);
                    if (touch[c * nn + b] & 10u) g_m->inst_sup[node_inst[a]] |= PHYS_SUP_BIT(ib - 4, 1);
                }
            }
        }
        for (a = 0; a < nn; a++) {
            int ia = g_inst[node_inst[a]].piece, ha;
            if (ia < 4) continue;
            for (b = 0; b < nn; b++) {
                int ib = g_inst[node_inst[b]].piece;
                for (ha = 0; ha < 2; ha++) {
                    unsigned tb = touch[a * nn + b] >> (2 * ha) & 3u, *s = &g_m->sup[ia - 4][ha];
                    if (!tb) continue;
                    if (ib >= 4) {
                        if (tb & 1u) *s |= PHYS_SUP_BIT(ib - 4, 0);
                        if (tb & 2u) *s |= PHYS_SUP_BIT(ib - 4, 1);
                    } else if (unit_comp[b] == unit_comp[node_of[root]]) {
                        *s |= PHYS_SUP_BODY;
                    } else {
                        *s |= g_m->inst_sup[node_inst[b]] & ~(PHYS_SUP_BIT(ia - 4, 0) | PHYS_SUP_BIT(ia - 4, 1));
                    }
                }
            }
        }
    }
    /* The soft groups' panels: what each one's triangles touch (the drawing's anchors). */
    support_panels(nn, node_of, node_inst, unit_comp, unit_comp[node_of[root]], rec, nrec, tri_part, tri_at, nt);
    g_m->sup_ok = 1;
    support_census(nn, node_inst, touch, linked);
    island_census(nn, node_of, node_inst, rec, nrec, tri_part, tri_at, nt);
    {
        char line[160];
        snprintf(line, sizeof(line), "supports: %d instances, %d triangles, %u cells taken, %.1f ms", nn, nt, (unsigned)nrec,
                 (double)(prof_now() - t0) / 1000.0);
        glview_log(line);
    }
out:
    free(node_of);
    free(node_inst);
    free(lod);
    free(tri_part);
    free(tri_at);
    free(touch);
    free(rec);
    free(unit_comp);
    free(linked);
}

static void support_census(int nn, const int *node_inst, const unsigned char *touch, const int *linked) {
    char out[3000];
    size_t len;
    int a, b, n = 0;
    if (!g_dent_census) return;
    {
        const char *name = strrchr(g_m->graphics, '/');
        const char *bs = strrchr(g_m->graphics, '\\');
        if (!name || (bs && bs > name)) name = bs;
        snprintf(out, sizeof(out), "spin: supports census: %s:", name ? name + 1 : g_m->graphics);
    }
    for (a = 0; a < nn; a++) {
        const SpinInstance *in = &g_inst[node_inst[a]];
        int h;
        if (in->piece < 4 && !g_m->inst_sup[node_inst[a]]) continue;
        len = strlen(out);
        snprintf(out + len, sizeof(out) - len, "%s %s%s [", n++ ? ";" : "", in->name, in->piece >= 4 ? "" : " (on pieces only)");
        for (b = 0; b < nn; b++) {
            if (!touch[a * nn + b]) continue;
            len = strlen(out);
            snprintf(out + len, sizeof(out) - len, " %s%s", g_inst[node_inst[b]].name, linked[a] == b + 1 ? "(nearest)" : "");
        }
        len = strlen(out);
        snprintf(out + len, sizeof(out) - len, " ]");
        if (in->piece >= 4) {
            for (h = 0; h < 2; h++) {
                len = strlen(out);
                snprintf(out + len, sizeof(out) - len, " h%d %#x", h + 1, g_m->sup[in->piece - 4][h]);
            }
        }
    }
    glview_log(out);
}

/* Port tool, in log.txt at each race model's load: its pieces that can come off (the instances it has) and what their
   objects' copies of the vertices take (the first meshes kept). */
static void piece_log(void) {
    char out[640];
    size_t len, cap = sizeof(out);
    unsigned bytes = 0;
    int b, n = 0;
    snprintf(out, cap, "pieces that can come off:");
    for (b = 0; b < PHYS_GONE_N; b++) {
        const SpinPiece *pc = &g_m->piece[b];
        if (pc->inst < 0) continue;
        len = strlen(out);
        snprintf(out + len, cap - len, " %s (%d/%d)", g_inst[pc->inst].name, pc->nfirst, pc->big_n);
        bytes += (unsigned)pc->nfirst * 12u;
        n++;
    }
    len = strlen(out);
    snprintf(out + len, cap - len, "%s; first meshes kept %u KiB", n ? "" : " none", (bytes + 1023u) / 1024u);
    glview_log(out);
}

/* A file the VEH names, found the game's way (spec_shared.md 1): from the VEH folder up to VehiclesDir, nothing else;
   without a VehiclesDir on the card no file of a VEH is found. */
static int veh_ref(const char *name, const char *ext, char *out, size_t cap) {
    char vrel[96];
    char vabs[PATH_CAP];
    if (!name || !name[0]) {
        return 0;
    }
    vehicles_dir(vrel, sizeof(vrel));
    return g_root[0] && resolve_from(g_root, vrel, vabs, sizeof(vabs)) && veh_ref_find(g_veh_dir, vabs, name, ext, out, cap);
}

/* Texture detail of a car load (spec_cameras 5.2.4): the override when set (>= 0), else the detail. */
static int texture_level(const char *detail_key, const char *override_key, float detail_default) {
    int level = (int)settings_value(override_key, -1.0f);
    if (level < 0) {
        level = (int)settings_value(detail_key, detail_default);
    }
    return level < 0 ? 0 : level > 3 ? 3 : level;
}

/* The search window of the GEN about to load: the showroom scene's lines first for the spinner, the GEN's own lines,
   then cmaps.mas for the cockpit maps (the game opens it for the instruments) unless the GEN lists it. */
/* A part's layout kept in the model: its index + 1 (0 when the heap has no room: drawn where its own pivot put it). */
static int lay_add(const float lay[12]) {
    if (!LIST_ROOM(g_m->lay, g_m->lay_cap, g_m->lay_n + 1)) return 0;
    memcpy(g_m->lay[g_m->lay_n], lay, sizeof(g_m->lay[0]));
    memcpy(g_mark_lay, lay, sizeof(g_mark_lay));
    return ++g_m->lay_n;
}

/* The wheel a mesh turns with (1..4 a tyre, 5..8 a spindle, 0 none), as the game finds it: in a race model the first
   instance of the exact name LFTIRE..RRTIRE, LFSPINDLE..RRSPINDLE under the root (sub_5D3370, strcmp, gen_poses), which
   the game places at the wheel at each frame (sub_588E20, sub_588D50); in the showroom only the tyres it tilts, LFTIRE..
   or that name with _n (sub_4E8190, showroom_tilt). Until 28 November 2026 the port took any instance whose name began
   with LF..RR and TIRE or SPINDLE (LRSPINDLESPIN, LRTIRE_B: 3 of SSTR's race GENs) and any mesh whose MeshFile was a
   <LFTIRE..> token: parts the game keeps on the body turned with a wheel. (The AUX..TIRE instances: aux_tyre_corner.) */
static int game_corner(const MeshReq *r) {
    static const char *const k_tyre[4] = {"LFTIRE", "RFTIRE", "LRTIRE", "RRTIRE"};
    const char *name, *p;
    int c;
    if (r->inst < 0) return 0;
    if (g_variant == VARIANT_RACE) return r->blk >= 0 && r->blk < g_blk_n && !g_blk[r->blk].dropped ? g_blk[r->blk].corner : 0;
    name = g_inst[r->inst].name;
    for (c = 0; c < 4; c++) {
        if (strncasecmp(name, k_tyre[c], 6) != 0) continue;
        p = name + 6;
        if (*p == '_' && p[1]) {
            for (p++; *p >= '0' && *p <= '9'; p++) {
            }
        }
        if (!*p) return c + 1;
    }
    return 0;
}

/* c = a then b, poses as rows (turn, then place): v (a b) = (v a) b. */
static void blk_mul(const float a[12], const float b[12], float c[12]) {
    float t[12];
    int i, j;
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 3; j++) t[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j] + (i == 3 ? b[9 + j] : 0.0f);
    }
    memcpy(c, t, sizeof(t));
}

/* The blocks of a subtree, its children first (sub_5D3370's search: each child's children before the child itself). */
static void blk_post(int b, int *order, int *n) {
    int c;
    for (c = b + 1; c < g_blk_n; c++) {
        if (g_blk[c].parent == b) blk_post(c, order, n);
    }
    order[b] = (*n)++;
}

/* Each block's pose and where its meshes are laid out (GenBlock), once the GEN is read and its window open: the pose of
   its last MeshFile (its header, read from the file's first bytes) or of its Pos= / Orient= line; its meshes in that
   pose, but the root's (drawn in the car's frame as their files hold them) and, in a race model, a corner's: the tyre
   and spindle of a wheel in the tyre's frame (its pose's place, unturned: the game turns them with the wheel). */
/* A wiper slot's instance name (WSLOTS). */
static void wslot_name(int w, char *out, size_t cap) {
    static const char *const k_wiper[3] = {"WIPERLEFT", "WIPERFIGHT", "WIPERREAR"};
    if (w < 3) str_copy(out, cap, k_wiper[w < 0 ? 0 : w]);
    else wiper_port_name(w - 3, out, cap);
}

/* The slot of a wiper's instance name, -1 none. */
static int wslot_of_name(const char *name) {
    char n[24];
    int w;
    for (w = 0; w < WSLOTS; w++) {
        wslot_name(w, n, sizeof(n));
        if (strcasecmp(name, n) == 0) return w;
    }
    return -1;
}

/* A moving wiper an instance name is (WIPERLEFT, WIPERFIGHT, spec_retros_cockpit 5; or a wiper file's blade of the
   port's only), -1 none. */
static int wiper_name(const char *name) {
    int w = wslot_of_name(name);
    return w == 2 ? -1 : w;
}

static void gen_poses(void) {
    static const char *const k_corner[8] = {"LFTIRE", "RFTIRE", "LRTIRE", "RRTIRE", "LFSPINDLE", "RFSPINDLE", "LRSPINDLE", "RRSPINDLE"};
    static const float k_id[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    int corner_blk[8] = {-1, -1, -1, -1, -1, -1, -1, -1}, root = -1, b, k, n = 0;
    int *order;
    for (b = 0; b < g_blk_n; b++) {
        GenBlock *g = &g_blk[b];
        memcpy(g->pose, k_id, sizeof(k_id));
        g->corner = 0;
        if (g->kind == 1) {
            uint8_t head[768];
            size_t got = 0, full = 0;
            if (!mas_search_peek(&g_search, g->file, head, sizeof(head), &got, &full) || !gmt_head_pose(head, got, full, g->pose))
                memcpy(g->pose, k_id, sizeof(k_id));
        } else if (g->kind == 2) {
            gmt_pose_rows(g->pos, g->ori, g->pose);
        }
        if (root < 0 && g->parent < 0 && g->inst >= 0 && strcasecmp(g_inst[g->inst].name, "SLOT") == 0) root = b;
    }
    order = root >= 0 && g_blk_n > 0 ? malloc((size_t)g_blk_n * sizeof(int)) : 0;
    if (order) {
        for (b = 0; b < g_blk_n; b++) order[b] = -1;
        for (b = root + 1; b < g_blk_n; b++) {
            if (g_blk[b].parent == root) blk_post(b, order, &n);
        }
        for (b = 0; b < g_blk_n; b++) {
            if (order[b] < 0 || g_blk[b].dropped || g_blk[b].inst < 0) continue;
            for (k = 0; k < 8; k++) {
                if (strcasecmp(g_inst[g_blk[b].inst].name, k_corner[k]) == 0 && (corner_blk[k] < 0 || order[b] < order[corner_blk[k]])) corner_blk[k] = b;
            }
        }
        free(order);
    }
    for (k = 0; k < 8; k++) {
        if (corner_blk[k] >= 0) g_blk[corner_blk[k]].corner = k + 1;
    }
    for (b = 0; b < g_blk_n; b++) {
        GenBlock *g = &g_blk[b];
        /* (its parent's pose is not composed: see GenBlock; but a wiper's, WIPERLEFT or WIPERFIGHT in a posed instance
           below the root: the wiper tool's export puts a blade there so that the game turns it about that instance's
           y, its world that pose's, as the game's, PORTING "The wiper tool (the port's own)") */
        const float *up = k_id;
        if (g->parent >= 0 && g->parent != root && g->inst >= 0 && wiper_name(g_inst[g->inst].name) >= 0) up = g_blk[g->parent].world;
        if (b == root) {
            memcpy(g->world, k_id, sizeof(k_id));
            memcpy(g->target, k_id, sizeof(k_id));
            continue;
        }
        blk_mul(g->pose, up, g->world);
        memcpy(g->target, g->world, sizeof(g->target));
        if (g_variant == VARIANT_RACE && g->corner && corner_blk[(g->corner - 1) & 3] >= 0) {
            float place[12];
            memcpy(place, k_id, sizeof(k_id));
            memcpy(place + 9, g_blk[corner_blk[(g->corner - 1) & 3]].pose + 9, 3 * sizeof(float));
            blk_mul(place, up, g->target);
        }
    }
}

/* A showroom scene's SearchPath and MASFile lines into the window, base its folder (SearchPath=.). left (may be 0):
   the MASFile lines no folder of the window so far holds. */
static void scene_window(const char *base, const char *text, GenDirs *left) {
    const char *cursor = text;
    GenDirs scene = {0, 0, 0};
    int i;
    str_copy(g_search.base, sizeof(g_search.base), base);
    while (*cursor) {
        char raw[256];
        char line[256];
        cursor = next_line(cursor, raw, sizeof(raw));
        if (normalize_line(raw, line, sizeof(line))) {
            gen_dir_line(line, &scene);
        }
    }
    for (i = 0; i < scene.n; i++) {
        if (scene.v[i].kind == 'P') {
            mas_search_path(&g_search, scene.v[i].value);
        } else if (!mas_search_mas(&g_search, scene.v[i].value) && left && LIST_ROOM(left->v, left->cap, left->n + 1)) {
            left->v[left->n++] = scene.v[i];
        }
    }
    free(scene.v);
}

/* The pack's MASFile lines it does not hold (docs/MODS.md, "Showrooms": its MASFile=shared.MAS is Shift Street's): from
   the window's folders (the series', then the car's), unless the series' scene or the car's GEN opened an archive of
   that name already; else ignored, as the game ignores a MAS it does not find (the log says it once for each series).
   open_window opens them after the car's lines (PORTING "The showroom picked (port choice)"): a file they hold serves
   the car only when its own window has none of that name. */
static void pack_mas_left(const GenDirs *left, const char *series_dir) {
    static char said[PATH_CAP + 8];
    char line[PATH_CAP + 400];
    size_t at = 0;
    int i, k, missing = 0;
    line[0] = 0;
    for (i = 0; i < left->n; i++) {
        const char *want = base_name_of(left->v[i].value);
        for (k = 0; k < g_search.mas_count && strcasecmp(base_name_of(g_search.mas[k].path), want) != 0; k++) {
        }
        /* (a window the car's lines filled: left out, the car's files are all there) */
        if (k < g_search.mas_count || g_search.mas_count >= MAS_SEARCH_MAS || mas_search_mas(&g_search, left->v[i].value)) continue;
        missing++;
        if (at < sizeof(line)) at += (size_t)snprintf(line + at, sizeof(line) - at, "%s%s", at ? ", " : "", left->v[i].value);
    }
    if (missing && strcmp(said, series_dir) != 0) {
        char out[PATH_CAP * 2 + 500];
        snprintf(out, sizeof(out),
                 "showroom: the pack's MASFile %s found neither in the pack nor in the series' and the car's folders (%s): ignored, as the game "
                 "ignores a MAS it does not find",
                 line, series_dir[0] ? series_dir : "none");
        glview_log(out);
        str_copy(said, sizeof(said), series_dir);
    }
}

/* The car's own part of the window open_window opened: its GEN's folders [g_win_dir0, g_win_dir1) and archives
   [g_win_mas0, g_win_mas1), the showroom's lines around them; g_win_full: the GEN's lines it had no room for
   (MAS_SEARCH_PATHS, MAS_SEARCH_MAS). Read by partsurvey (spin_parts_begin). */
static int g_win_dir0, g_win_dir1, g_win_mas0, g_win_mas1, g_win_full;

static void open_window(const GenDirs *list, int variant) {
    const GenDir *dirs = list->v;
    int dir_count = list->n;
    int i, has_cmaps = 0;
    GenDirs left = {0, 0, 0};
    char series_dir[PATH_CAP];
    series_dir[0] = 0;
    mas_search_free(&g_search);
    mas_search_init(&g_search, g_root, "");
    g_win_late = -1;
    g_late_kept_n = g_late_cube_n = 0;
    if (variant == VARIANT_SPINNER) {
        char vdir[PATH_CAP];
        uint8_t *text = 0;
        size_t size = 0;
        /* The pack picked (~Showroom) first, its folder the base of its lines; its MASFile lines it does not hold are
           kept for after the car's lines. */
        if (pack_scene(vdir, sizeof(vdir), &text, &size)) {
            scene_window(vdir, (const char *)text, &left);
            free(text);
            text = 0;
        }
        /* Then the series' own, as the game stages it (with a pack, what the series' cars may name in it). */
        if (series_scene(vdir, sizeof(vdir), &text, &size)) {
            scene_window(vdir, (const char *)text, 0);
            free(text);
            str_copy(series_dir, sizeof(series_dir), vdir);
        }
    }
    g_win_dir0 = g_search.dir_count;
    g_win_mas0 = g_search.mas_count;
    g_win_full = 0;
    for (i = 0; i < dir_count; i++) {
        if (dirs[i].kind == 'P') {
            int full = g_search.dir_count >= 1 + MAS_SEARCH_PATHS;
            int ok = mas_search_path(&g_search, dirs[i].value);
            g_win_full += full;
            if (g_survey_fn) survey_note(SPIN_SURVEY_PATH, dirs[i].value, ok ? g_search.dirs[g_search.dir_count - 1].path : full ? "FULL" : 0);
        } else {
            int full = g_search.mas_count >= MAS_SEARCH_MAS;
            int ok;
            if (strcasecmp(base_name_of(dirs[i].value), "cmaps.mas") == 0) has_cmaps = 1;
            ok = mas_search_mas(&g_search, dirs[i].value);
            g_win_full += full;
            if (g_survey_fn) survey_note(SPIN_SURVEY_MAS, dirs[i].value, ok ? g_search.mas[g_search.mas_count - 1].path : full ? "FULL" : 0);
        }
    }
    g_win_dir1 = g_search.dir_count;
    g_win_mas1 = g_search.mas_count;
    /* The pack's MASFile lines it does not hold (its shared.MAS: Shift Street's, 10 tiny GMTs WCCARBODY.GMT...) after the
       car's lines, not before them: the pack (~Showroom) is the port's, and the game shows the car whole in its series'
       own showroom; before the car's lines, the 6 triangles of that WCCARBODY.GMT took the place of the body of every
       car whose body has that name (PORTING "The showroom picked (port choice)"). They come last for a texture's
       files too (g_win_late, texture_files): a <name>.DDS of theirs never takes the place of the car's <name><ext>. */
    if (left.n) {
        int first = g_search.mas_count;
        pack_mas_left(&left, series_dir);
        if (g_search.mas_count > first) g_win_late = first;
    }
    free(left.v);
    if (variant == VARIANT_RACE && !has_cmaps && g_root[0]) {
        char vrel[96];
        char rel[128];
        vehicles_dir(vrel, sizeof(vrel));
        snprintf(rel, sizeof(rel), "%scmaps.mas", vrel);
        mas_search_mas(&g_search, rel);
    }
}

/* ---- partsurvey (port tool, spin.h SpinPartSurvey; apps.c apps_part_survey) ----
   While on (spin_parts_begin), a showroom load notes what became of each mesh its GEN draws: where the window gave it,
   whether it was found and read (ps_mesh, ps_refused); after the LOD (ps_census) each car part keeps its mesh's name,
   and spin_parts_end, once the textures are bound, tells which parts the showroom does not draw and why. */
enum { PS_TAKEN, PS_MISSING, PS_REFUSED, PS_FULL, PS_EMPTY, PS_OFF, PS_VIS, PS_COCKPIT, PS_BARE, PS_LOD_NONE, PS_LOD_OTHER, PS_TEX_KEPT, PS_CAUSES };
static int g_ps_on;
static int g_ps_n[PS_CAUSES];
static int g_ps_meshes, g_ps_parts;
static char g_ps_list[PS_CAUSES][1600];
static char (*g_ps_name)[64];
static int *g_ps_part, g_ps_part_n;

static void ps_add(int cause, const char *name, const char *more) {
    char *l = g_ps_list[cause];
    size_t n = strlen(l), cap = sizeof(g_ps_list[0]);
    g_ps_n[cause]++;
    if (n + strlen(name) + (more ? strlen(more) : 0) + 12 < cap) {
        snprintf(l + n, cap - n, " %s%s%s;", name, more ? " " : "", more ? more : "");
    } else if (n + 5 < cap && !strstr(l, " ...")) {
        snprintf(l + n, cap - n, " ...");
    }
}

/* Whether the car's own part of the window (open_window: its GEN's folders and archives) holds, first, a file of that
   name other than the one the window gives (w): another file whose bytes differ (the same archive opened again by the
   car's GEN, or a copy of the same file, is the car's own). */
static int ps_car_holds(const char *name, const MasWhere *w) {
    char path[PATH_CAP];
    uint8_t *a = 0, *b = 0;
    size_t an = 0, bn = 0;
    int k, other = 0, found = 0;
    for (k = g_win_dir0; k < g_win_dir1 && !found; k++) {
        if (find_ci(g_search.dirs[k].path, name, path, sizeof(path))) {
            found = 1;
            if (w->mas >= 0 || strcasecmp(path, w->path) != 0) other = read_file(path, &b, &bn) ? 2 : 1;
        }
    }
    for (k = g_win_mas0; k < g_win_mas1 && !found; k++) {
        if (mas_index_entry(&g_search.mas[k], name)) {
            found = 1;
            if (w->mas < 0 || strcasecmp(g_search.mas[k].path, w->path) != 0) other = mas_index_extract(&g_search.mas[k], name, &b, &bn) ? 2 : 1;
        }
    }
    if (other == 2) {
        int same = 0;
        if (w->mas >= 0 ? mas_index_extract(&g_search.mas[w->mas], name, &a, &an) : read_file(w->path, &a, &an))
            same = an == bn && memcmp(a, b, an) == 0;
        other = !same;
    }
    free(a);
    free(b);
    return other != 0;
}

/* A mesh the showroom draws, before it is read: found nowhere, or given by the showroom's lines (a folder or an archive
   outside the car's part of the window) though the car's own part holds one of that name. */
static void ps_mesh(MeshReq *r) {
    MasWhere w;
    char where[PATH_CAP + 140];
    int car = 0, k;
    g_ps_meshes++;
    if (!mas_search_where(&g_search, r->file, &w)) {
        ps_add(PS_MISSING, r->file, 0);
        r->ps_lost = 1;
        return;
    }
    if (w.mas >= 0) {
        car = w.mas >= g_win_mas0 && w.mas < g_win_mas1;
    } else {
        char dir[PATH_CAP];
        parent_of(w.path, dir, sizeof(dir));
        for (k = 0; k < g_search.dir_count && strcasecmp(g_search.dirs[k].path, dir) != 0; k++) {
        }
        car = k >= g_win_dir0 && k < g_win_dir1;
    }
    if (!car && ps_car_holds(r->file, &w)) {
        snprintf(where, sizeof(where), "(from %s%s%s)", w.path, w.mas >= 0 ? " : " : "", w.member);
        ps_add(PS_TAKEN, r->file, where);
    }
}

/* A mesh found and not read as a GMT. */
static void ps_refused(MeshReq *r) {
    ps_add(PS_REFUSED, r->file, 0);
    r->ps_lost = 1;
}

/* After the load's LOD: each car part's mesh name, the meshes read that made no part. */
static void ps_census(const MeshReq *reqs, int count, int car_parts) {
    int i, p;
    free(g_ps_name);
    free(g_ps_part);
    g_ps_name = count > 0 ? calloc((size_t)count, sizeof(*g_ps_name)) : 0;
    g_ps_part = car_parts > 0 ? malloc((size_t)car_parts * sizeof(int)) : 0;
    g_ps_part_n = g_ps_part ? car_parts : 0;
    for (p = 0; p < g_ps_part_n; p++) g_ps_part[p] = -1;
    for (i = 0; i < count; i++) {
        const MeshReq *r = &reqs[i];
        if (g_ps_name) str_copy(g_ps_name[i], sizeof(g_ps_name[0]), r->file);
        if (r->feel_only || r->reg_only) continue;
        if (r->part_end <= r->first_part && !r->ps_lost) ps_add(PS_EMPTY, r->file, "(no part)");
        for (p = r->first_part; p < r->part_end && p < g_ps_part_n; p++) {
            if (g_ps_name) g_ps_part[p] = i;
            g_ps_parts++;
        }
    }
    if (g_win_full) {
        char n[24];
        snprintf(n, sizeof(n), "%d", g_win_full);
        ps_add(PS_FULL, n, "GEN lines");
        g_ps_n[PS_FULL] += g_win_full - 1;
    }
}

/* Vertex and index bytes of the current model's buffers (port tool, the "mem" lines). */
static unsigned model_geom_bytes(void) {
    unsigned sum = 0;
    int p;
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        if (!part->vbo) continue;
        sum += (unsigned)part->vcount * (unsigned)rvert_stride(part_rmat(part)) + (unsigned)part->icount * 2u;
    }
    return sum;
}

/* Port tool: the CPU meshes the current model keeps (deformable parts), and the bytes of its buffers vitaGL put in the
   newlib heap. */
static unsigned model_cpu_bytes(void) {
    unsigned sum = 0;
    int p;
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        unsigned v = (unsigned)part->vcount;
        if (part->verts) sum += v * 32u;
        if (part->uv4) sum += v * 32u;
        if (part->colors) sum += v * 8u;
        if (part->bump) sum += v * 24u;
        if (part->indices) sum += (unsigned)part->icount * 2u;
    }
    return sum;
}

/* The model's own tables (port tool, the "body N account" lines): the model and its lists (parts, instances, materials,
   images, occlusion boxes, dents), as the heap holds them. */
static unsigned model_table_bytes(const SpinModel *m) {
    size_t n = sizeof(*m) + (size_t)m->part_cap * sizeof(SpinPart) + (size_t)m->inst_cap * sizeof(SpinInstance) +
               (size_t)m->mat_cap * sizeof(SpinMat) + (size_t)(m->frame_cap + m->bf_cap) * sizeof(unsigned) +
               (size_t)m->occ_cap * sizeof(OcclPiece) + (size_t)m->dcar_n * sizeof(DentCar);
    return (unsigned)n;
}

static unsigned model_buf_spill(void) {
    unsigned sum = 0;
    int p;
    for (p = 0; p < g_part_count; p++) sum += buf_heap_bytes(g_parts[p].vbo) + buf_heap_bytes(g_parts[p].ibo);
    return sum;
}

/* Texture bytes of the current model that vitaGL put in the newlib heap (shared ones counted in each holder). */
static unsigned model_tex_spill(void) {
    unsigned sum = 0;
    int t, r;
    for (t = 0; t < g_texture_count; t++) {
        for (r = 0; r < g_reg_count; r++) {
            if (g_reg[r].tex == g_textures[t]) {
                sum += g_reg[r].spill;
                break;
            }
        }
    }
    return sum;
}

/* Texture bytes the current model holds (a texture it shares with another model counts in both). */
static unsigned model_tex_bytes(void) {
    unsigned sum = 0;
    int t, r;
    for (t = 0; t < g_texture_count; t++) {
        for (r = 0; r < g_reg_count; r++) {
            if (g_reg[r].tex == g_textures[t]) {
                sum += g_reg[r].bytes;
                break;
            }
        }
    }
    return sum;
}

/* LOD of the loaded meshes (spec_modeles_voiture 3.5): the meshes of each instance are walked in file order; where
   one's LODOut meets the next one's LODIn (within 1e-4), the first is stretched by 1.0001 and the next takes the same
   LOD reference, the distance measured from the same centre, so the change leaves no gap. Then each part gets its
   mesh's range and centre. */
static void lod_chains(MeshReq *reqs, int count) {
    int i, j, p;
    for (i = 0; i < count; i++) {
        if (reqs[i].part_end <= reqs[i].first_part) continue;
        for (j = i + 1; j < count; j++) {
            if (reqs[j].inst == reqs[i].inst && reqs[j].part_end > reqs[j].first_part) break;
        }
        if (j < count && fabsf(reqs[i].lod_out - reqs[j].lod_in) <= 1e-4f) {
            reqs[i].lod_out *= 1.0001f;
            memcpy(reqs[j].centre, reqs[i].centre, sizeof(reqs[j].centre));
        }
    }
    for (i = 0; i < count; i++) {
        for (p = reqs[i].first_part; p < reqs[i].part_end; p++) {
            g_parts[p].lod_in = reqs[i].lod_in;
            g_parts[p].lod_out = reqs[i].lod_out;
            memcpy(g_parts[p].lod_c, reqs[i].centre, sizeof(g_parts[p].lod_c));
        }
    }
}

/* The feeler generation's directions (spin.h, SpinFeelShape; the constants of sub_5A1630). */
static const float k_feel_dir[SPIN_FEEL_DIRS][3] = {
    {1.0f, 0.0f, -1.0f}, {-1.0f, 0.0f, -1.0f}, {1.0f, 0.0f, 1.0f}, {-1.0f, 0.0f, 1.0f},
    {-0.1f, 1.0f, 0.0f}, {0.1f, 1.0f, 0.0f}, {-0.5f, 1.0f, -0.1f}, {0.5f, 1.0f, -0.1f},
    {-0.1f, 1.0f, 0.8f}, {0.1f, 1.0f, 0.8f}, {-0.5f, 1.0f, 0.8f}, {0.5f, 1.0f, 0.8f},
};

/* While a race model loads: for each instance the generation reads and each mark 0..4 of its meshes, the support points
   so far and their reach along their direction, and the root's box (sub_589620, sub_5893A0 and sub_589310). */
typedef struct FeelAcc {
    int n[FEEL_ROLES][5];
    double reach[FEEL_ROLES][5][SPIN_FEEL_DIRS];
    float pt[FEEL_ROLES][5][SPIN_FEEL_DIRS][3];
    float lo[5][3], hi[5][3];
} FeelAcc;
static FeelAcc g_feel;

static void feel_begin(void) {
    int i;
    memset(&g_feel, 0, sizeof(g_feel));
    /* Each instance's role (g_feel_role, as many as the instances: inst_scratch_room). */
    for (i = 0; i < g_inst_count; i++) g_feel_role[i] = (signed char)feel_role(i);
}

/* The directions an instance is asked along: the root all of them; a tyre its corner's; FWING the front corners';
   RWING the top rear ones. */
static int feel_dir_used(int role, int k) {
    if (role == FEEL_ROOT) return 1;
    if (role < FEEL_FWING) return k == role - FEEL_TYRE0;
    if (role == FEEL_FWING) return k < 2;
    return k >= 8;
}

/* One mesh of a race model, in file order, with its mark in its instance's list (mesh_mark). */
static void feel_mesh(const MeshReq *r, const GmtMesh *mesh) {
    FeelAcc *a = &g_feel;
    int role = r->inst >= 0 && r->inst < g_inst_count ? g_feel_role[r->inst] : -1;
    int mark, p, v, k;
    if (role < 0) return;
    if ((mark = mesh_mark(r)) < 0) return;
    if (!a->n[role][mark]) {
        /* A support point starts at the instance's origin: the model's for the root and the wings, the tyre's centre
           (its instance is centred on its meshes' box), where every direction has a vertex beyond. */
        for (k = 0; k < SPIN_FEEL_DIRS; k++) a->reach[role][mark][k] = role >= FEEL_TYRE0 && role < FEEL_FWING ? -DBL_MAX : 0.0;
        if (role == FEEL_ROOT) {
            for (k = 0; k < 3; k++) {
                a->lo[mark][k] = FLT_MAX;
                a->hi[mark][k] = -FLT_MAX;
            }
        }
    }
    a->n[role][mark]++;
    for (p = 0; p < mesh->prim_count; p++) {
        const GmtPrim *prim = &mesh->prims[p];
        if (!prim->verts) continue;
        for (v = 0; v < prim->vcount; v++) {
            const float *s = prim->verts + (size_t)v * 8;
            if (role == FEEL_ROOT) {
                for (k = 0; k < 3; k++) {
                    if (s[k] < a->lo[mark][k]) a->lo[mark][k] = s[k];
                    if (s[k] > a->hi[mark][k]) a->hi[mark][k] = s[k];
                }
            }
            for (k = 0; k < SPIN_FEEL_DIRS; k++) {
                const float *e = k_feel_dir[k];
                double d;
                if (!feel_dir_used(role, k)) continue;
                d = (double)e[2] * s[2] + (double)e[1] * s[1] + (double)e[0] * s[0];
                if (d > a->reach[role][mark][k]) {
                    a->reach[role][mark][k] = d;
                    memcpy(a->pt[role][mark][k], s, 3 * sizeof(float));
                }
            }
        }
    }
}

/* The model's shape: each instance's meshes of its best mark only. */
static void feel_end(SpinFeelShape *out) {
    FeelAcc *a = &g_feel;
    int best[FEEL_ROLES], role, m, k;
    memset(out, 0, sizeof(*out));
    for (role = 0; role < FEEL_ROLES; role++) {
        best[role] = -1;
        for (m = 4; m >= 0 && best[role] < 0; m--) {
            if (a->n[role][m]) best[role] = m;
        }
    }
    if (best[FEEL_ROOT] < 0) return;
    m = best[FEEL_ROOT];
    out->ok = 1;
    memcpy(out->lo, a->lo[m], sizeof(out->lo));
    memcpy(out->hi, a->hi[m], sizeof(out->hi));
    memcpy(out->body, a->pt[FEEL_ROOT][m], sizeof(out->body));
    memcpy(out->body_reach, a->reach[FEEL_ROOT][m], sizeof(out->body_reach));
    for (k = 0; k < 4; k++) {
        m = best[FEEL_TYRE0 + k];
        out->tyre_on[k] = m >= 0;
        if (m >= 0) memcpy(out->tyre[k], a->pt[FEEL_TYRE0 + k][m][k], sizeof(out->tyre[k]));
    }
    if ((m = best[FEEL_FWING]) >= 0) {
        out->fwing_on = 1;
        memcpy(out->fwing, a->pt[FEEL_FWING][m], sizeof(out->fwing));
    }
    if ((m = best[FEEL_RWING]) >= 0) {
        out->rwing_on = 1;
        memcpy(out->rwing, a->pt[FEEL_RWING][m][8], sizeof(out->rwing));
        memcpy(out->rwing_reach, &a->reach[FEEL_RWING][m][8], sizeof(out->rwing_reach));
    }
}

/* Whether a race model's mesh belongs to its collision hull: CollTarget=True in the root instance SLOT<ID> (spec_contact
   16.2: the game tests the root's own meshes only, drawn or not, whatever their LOD). */
static int hull_wanted(const MeshReq *r) {
    return g_variant == VARIANT_RACE && r->coll && r->inst >= 0 && r->inst < g_inst_count && g_feel_role[r->inst] == FEEL_ROOT;
}

/* One mesh of the collision hull: its primitives' vertices, then its triangles in the order the game tests them, the
   mesh's own list (the file's, GmtMesh.tris), else its primitives' lists in order. */
static void hull_mesh(const GmtMesh *mesh) {
    SpinModel *m = g_m;
    int n = 0, nv = 0, p, t, k, at, *base;
    for (p = 0; p < mesh->prim_count; p++) {
        if (!mesh->prims[p].verts) continue;
        nv += mesh->prims[p].vcount;
        if (!mesh->tris && mesh->prims[p].indices) n += mesh->prims[p].icount / 3;
    }
    if (mesh->tris) n = mesh->tri_count;
    if (n <= 0 || nv <= 0) return;
    if (m->hull_vn + nv > m->hull_vroom) {
        int room = m->hull_vn + nv + 256;
        float *v = realloc(m->hull_v, (size_t)room * 3 * sizeof(float));
        if (!v) return;
        m->hull_v = v;
        m->hull_vroom = room;
    }
    if (m->hull_n + n > m->hull_room) {
        int room = m->hull_n + n + 256;
        int *i = realloc(m->hull_i, (size_t)room * 3 * sizeof(int));
        if (!i) return;
        m->hull_i = i;
        m->hull_room = room;
    }
    if (m->hull_meshes + 1 > m->hull_mroom) {
        int room = m->hull_meshes + 8;
        int *e = realloc(m->hull_mend, (size_t)room * sizeof(int));
        if (!e) return;
        m->hull_mend = e;
        m->hull_mroom = room;
    }
    /* Each primitive's first vertex in the hull (as many as the mesh has, gmt.h). */
    base = malloc((size_t)mesh->prim_count * sizeof(int));
    if (!base) return;
    for (p = 0; p < mesh->prim_count; p++) {
        const GmtPrim *pr = &mesh->prims[p];
        base[p] = m->hull_vn;
        if (!pr->verts) continue;
        for (k = 0; k < pr->vcount; k++) memcpy(m->hull_v + (size_t)(m->hull_vn + k) * 3, pr->verts + (size_t)k * 8, 3 * sizeof(float));
        m->hull_vn += pr->vcount;
    }
    at = m->hull_n;
    if (mesh->tris) {
        for (t = 0; t < mesh->tri_count; t++) {
            const GmtTri *tr = &mesh->tris[t];
            for (k = 0; k < 3; k++) m->hull_i[(size_t)at * 3 + k] = base[tr->prim] + tr->v[k];
            at++;
        }
    } else {
        for (p = 0; p < mesh->prim_count; p++) {
            const GmtPrim *pr = &mesh->prims[p];
            if (!pr->verts || !pr->indices) continue;
            for (t = 0; t + 2 < pr->icount; t += 3) {
                for (k = 0; k < 3; k++) m->hull_i[(size_t)at * 3 + k] = base[p] + pr->indices[t + k];
                at++;
            }
        }
    }
    free(base);
    m->hull_n = at;
    m->hull_mend[m->hull_meshes++] = at;
}

/* The showroom uses the VEH Spinner GEN; driving uses the Graphics GEN, which carries the lamp glows,
   disc glows, headlight projector and the instance names the damage file refers to. */
static int scn_body(const char *path);
/* ---- The model's wiper file (port choice ~Wiper Files; wiperfile.h; PORTING "The wiper tool (the port's own)") ----
   rFactor 1.255 turns a car's WIPERLEFT and WIPERFIGHT (spec_retros_cockpit 5); a car whose files name neither (every
   car tried) keeps them still. The port reads, for the GEN it loads, the player's file (plat_wipers_dir, the wiper
   tool's) or the modder's beside the GEN: in mesh mode the car's own blades become the game's wipers (an instance
   renamed, or faces taken out of a mesh into a new instance), turned as the game turns them about the file's axis
   through its pivot, from its first angle to its second at its speed; in shader mode the port's blades (~Rain Wipers)
   are laid where the file says; its [Glass] names the parts the rain's glass takes or leaves (wf_glass_mark). A car
   whose own files declare the game's wipers keeps them: of the file only its port-only blades and its [Glass]. */

static short dv_find(const char *name);

/* path under the folder root (no case, either slash), 0 when it is not under it. */
static const char *wf_under(const char *path, const char *root) {
    size_t n = strlen(root), i;
    if (!n) return 0;
    for (i = 0; i < n; i++) {
        char a = path[i], b = root[i];
        if (!a) return 0;
        if (a == '\\') a = '/';
        if (b == '\\') b = '/';
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    if (path[n] != '/' && path[n] != '\\') return 0;
    return path + n + 1;
}

/* The GEN's path under the game's GameData/Vehicles, '\' between its folders (the file's key). */
static void wf_gen_key(const char *gen, char *out, size_t cap) {
    char base[PATH_CAP];
    const char *rel;
    size_t i;
    snprintf(base, sizeof(base), "%s/GameData/Vehicles", g_root);
    rel = wf_under(gen, base);
    if (!rel) {
        rel = strrchr(gen, '/');
        if (!rel || (strrchr(gen, '\\') && strrchr(gen, '\\') > rel)) rel = strrchr(gen, '\\');
        rel = rel ? rel + 1 : gen;
    }
    str_copy(out, cap, rel);
    for (i = 0; out[i]; i++) out[i] = out[i] == '/' ? '\\' : out[i];
}

static int wf_key_eq(const char *a, const char *b) {
    for (; *a && *b; a++, b++) {
        char x = *a == '/' ? '\\' : (char)tolower((unsigned char)*a), y = *b == '/' ? '\\' : (char)tolower((unsigned char)*b);
        if (x != y) return 0;
    }
    return *a == *b;
}

static int wf_read(const char *path, WiperFile *f) {
    uint8_t *d = 0;
    size_t n = 0;
    char *t;
    int ok;
    if (!read_file(path, &d, &n) || !d) return 0;
    t = realloc(d, n + 1);
    if (!t) {
        free(d);
        return 0;
    }
    t[n] = 0;
    ok = wiper_file_parse(t, f);
    free(t);
    return ok;
}

/* Two MeshFile names the same file (no case; a folder written before one of them left out). */
static int wf_mesh_eq(const char *a, const char *b) {
    const char *x = a, *y = b, *s;
    if (strcasecmp(a, b) == 0) return 1;
    for (s = a; *s; s++) {
        if (*s == '/' || *s == '\\') x = s + 1;
    }
    for (s = b; *s; s++) {
        if (*s == '/' || *s == '\\') y = s + 1;
    }
    return strcasecmp(x, y) == 0;
}

/* The model's slot of the wiper file's blade k (WSLOTS: the game's rank, else 3 + k), -1 a blade not applied: a drawn
   blade (shader), or one of the game's two on a car whose own files turn them (wf_own). */
static int wf_slot(int k) {
    const WiperFile *f = g_m->wf;
    int r;
    if (!f || !g_m->wf_on || k < 0 || k >= f->count || k >= WIPER_BLADES || f->blade[k].kind != WIPER_MODE_MESH) return -1;
    r = wiper_game_rank(f, k);
    if (r >= 0) return g_m->wf_own ? -1 : r;
    return 3 + k;
}

/* The file's blade a slot turns (-1 none). */
static int wf_blade_of(int w) {
    const WiperFile *f = g_m->wf;
    int k;
    if (!f || !g_m->wf_on) return -1;
    for (k = 0; k < f->count && k < WIPER_BLADES; k++) {
        if (wf_slot(k) == w) return k;
    }
    return -1;
}

/* After the GEN is read: the model's file; a car whose own files turn the game's wipers keeps them, the file's blades of
   the port's only added (the modder's file beside the GEN, which a mod's export ships, unless the player's own is not
   an exported one); its blades of instances renamed as their slots'. */
static void wf_begin(void) {
    WiperFile *f;
    char key[PATH_CAP], name[PATH_CAP], path[PATH_CAP], dir[PATH_CAP], line[PATH_CAP + 160];
    int src = 0, k, own;
    free(g_m->wf);
    g_m->wf = 0;
    g_m->wf_on = g_m->wf_src = g_m->wf_own = 0;
    if (!port_on(PORT_WIPER_FILES) || !g_m->graphics[0]) return;
    f = calloc(1, sizeof(*f));
    if (!f) return;
    wf_gen_key(g_m->graphics, key, sizeof(key));
    own = (dv_find(k_wiper_game_names[0]) >= 0 || dv_find(k_wiper_game_names[1]) >= 0) && (g_m->wiper[0].rate[1] > 0.0f || g_m->wiper[1].rate[1] > 0.0f);
    if (!g_body_load && g_wt_live) {
        memcpy(f, g_wt_live, sizeof(*f));
        src = f->mode != WIPER_MODE_NONE ? 3 : 0;
    } else {
        const char *wd = plat_wipers_dir();
        wiper_file_name(key, name, sizeof(name));
        snprintf(path, sizeof(path), "%s/%s", wd, name);
        /* (the player's file of a car since exported names the meshes the export replaced: the modder's is read) */
        if (wd[0] && wf_read(path, f) && wf_key_eq(f->gen, key) && !(own && f->exported)) src = 1;
        if (!src) {
            parent_of(g_m->graphics, dir, sizeof(dir));
            wiper_modder_name(g_m->graphics, name, sizeof(name));
            if (find_ci(dir, name, path, sizeof(path)) && wf_read(path, f)) src = 2;
        }
    }
    if (!src) {
        free(f);
        return;
    }
    g_m->wf = f;
    g_m->wf_src = src;
    g_m->wf_on = 1;
    g_m->wf_own = own;
    if (own) {
        snprintf(line, sizeof(line), "wipers: %s: its own files turn the game's wipers (WiperRates): only the %s wiper file's blades of the port's only are applied", key,
                 src == 1 ? "player's" : src == 2 ? "modder's" : "wiper tool's");
        glview_log(line);
    }
    for (k = 0; k < f->count && k < WIPER_BLADES; k++) {
        const WiperBlade *b = &f->blade[k];
        int i, w = wf_slot(k);
        if (w < 0 || !b->instance[0] || (b->mesh[0] && b->nfaces > 0)) continue;
        for (i = 0; i < g_inst_count; i++) {
            if (strcasecmp(g_inst[i].name, b->instance) == 0) {
                wslot_name(w, g_inst[i].name, sizeof(g_inst[i].name));
                break;
            }
        }
    }
    snprintf(line, sizeof(line), "wipers: %s: %s wiper file, %d blade(s)", key, src == 1 ? "the player's" : src == 2 ? "the modder's" : "the wiper tool's", f->count);
    glview_log(line);
}

/* A part's triangle t: its number in its primitive as loaded (wt_tri, the faces' numbers of wiperfile.h). */
#define WT_TRI(part, t) ((part)->wt_tri ? (part)->wt_tri[t] : (uint32_t)(t))

static void *wf_dup(const void *p, size_t n) {
    void *q = p ? malloc(n) : 0;
    if (q) memcpy(q, p, n);
    return q;
}

/* A mesh just adopted (its parts from `first`): the faces a blade of the file takes out of it go to that blade's
   instance (a new one under the root, as the export writes it), its part cut in two when it keeps others. */
static void wf_split(const MeshReq *r, int first) {
    const WiperFile *f = g_m->wf;
    int k, end = g_part_count;
    if (!f || !g_m->wf_on) return;
    for (k = 0; k < f->count && k < WIPER_BLADES; k++) {
        const WiperBlade *b = &f->blade[k];
        int p, inst = -1, w = wf_slot(k);
        char iname[24];
        if (w < 0 || !b->mesh[0] || b->nfaces <= 0 || !wf_mesh_eq(r->file, b->mesh)) continue;
        wslot_name(w, iname, sizeof(iname));
        for (p = first; p < end; p++) {
            SpinPart *src = &g_parts[p], *dst;
            int t, nt = src->icount / 3, sel = 0, o = 0, q = 0;
            uint16_t *take;
            uint32_t *dmap, *smap;
            if (src->wt_blade || !src->indices) continue;
            for (t = 0; t < nt; t++) sel += wiper_has_face(b, WIPER_FACE(src->prim_rank, WT_TRI(src, t)));
            if (!sel) continue;
            if (inst < 0) {
                short root = dv_find("SLOT");
                inst = add_instance(iname);
                if (inst < 0) return;
                g_inst[inst].parent = root;
                g_inst[inst].moveable = 1;
                src = &g_parts[p];
            }
            if (sel == nt) {
                /* the whole primitive: the part itself goes */
                src->instance = inst;
                src->wt_blade = (int8_t)(k + 1);
                continue;
            }
            take = malloc((size_t)sel * 3 * sizeof(uint16_t));
            dmap = malloc((size_t)sel * sizeof(uint32_t));
            smap = malloc((size_t)(nt - sel + 1) * sizeof(uint32_t));
            if (!take || !dmap || !smap || !part_room(g_part_count + 1)) {
                free(take);
                free(dmap);
                free(smap);
                return;
            }
            src = &g_parts[p];
            dst = &g_parts[g_part_count];
            *dst = *src;
            dst->verts = wf_dup(src->verts, (size_t)src->vcount * 8 * sizeof(float));
            dst->uv4 = wf_dup(src->uv4, (size_t)src->vcount * 8 * sizeof(float));
            dst->colors = wf_dup(src->colors, (size_t)src->vcount * 2 * sizeof(uint32_t));
            dst->bump = wf_dup(src->bump, (size_t)src->vcount * 6 * sizeof(float));
            if (!dst->verts) {
                free(take);
                free(dmap);
                free(smap);
                free(dst->uv4);
                free(dst->colors);
                free(dst->bump);
                return;
            }
            for (t = 0; t < nt; t++) {
                const uint16_t *ix = src->indices + (size_t)t * 3;
                uint32_t was = WT_TRI(src, t);
                if (wiper_has_face(b, WIPER_FACE(src->prim_rank, was))) {
                    memcpy(take + (size_t)o * 3, ix, 3 * sizeof(uint16_t));
                    dmap[o++] = was;
                } else {
                    memmove(src->indices + (size_t)q * 3, ix, 3 * sizeof(uint16_t));
                    smap[q++] = was;
                }
            }
            src->icount = q * 3;
            free(src->wt_tri);
            src->wt_tri = smap;
            dst->wt_tri = dmap;
            dst->indices = take;
            dst->icount = o * 3;
            dst->instance = inst;
            dst->wt_blade = (int8_t)(k + 1);
            g_pend[g_part_count] = g_pend[p];
            g_pend_slot[g_part_count] = g_pend_slot[p];
            g_pend_span[g_part_count] = g_pend_span[p];
            g_part_count++;
        }
    }
}

/* A mesh just adopted (its parts from `first`): each part the wiper file's [Glass] names given the rain's glass (1) or
   left dry (2), the others as the rain finds them (0: rain_glass_prepare). */
static void wf_glass_mark(const char *file, int first) {
    const WiperFile *f = g_m->wf_on ? g_m->wf : 0;
    int p;
    for (p = first; p < g_part_count; p++) {
        int i = f ? wiper_glass_find(f, file, g_parts[p].prim_rank) : -1;
        g_parts[p].wf_glass = (uint8_t)(i < 0 ? 0 : f->glass[i].on ? 1 : 2);
    }
}

/* The player's model in the wiper tool: the plain file of a mesh its file names (or the instance a blade takes), kept
   before it is parsed (the export edits these bytes), and the names of its meshes by their load's rank. */
static void wf_keep_mesh(const MeshReq *r, const uint8_t *data, size_t size) {
    const WiperFile *f = g_m->wf;
    int k, want = 0;
    char orig[24] = "";
    if (!g_wt_keep || g_body_load || g_m != g_models[0] || !f) return;
    for (k = 0; k < f->count && k < WIPER_BLADES; k++) {
        const WiperBlade *b = &f->blade[k];
        char iname[24];
        int w = wf_slot(k);
        if (w < 0) continue;
        wslot_name(w, iname, sizeof(iname));
        if (b->mesh[0] && b->nfaces > 0 && wf_mesh_eq(r->file, b->mesh)) want = 1;
        if (b->instance[0] && !(b->mesh[0] && b->nfaces > 0) && r->inst >= 0 && strcasecmp(g_inst[r->inst].name, iname) == 0) {
            want = 1;
            str_copy(orig, sizeof(orig), b->instance);
        }
    }
    if (!want) return;
    {
        SpinWiperMesh *m = realloc(g_wt_mesh, sizeof(*m) * (size_t)(g_wt_mesh_n + 1));
        if (!m) return;
        g_wt_mesh = m;
        m = &g_wt_mesh[g_wt_mesh_n];
        memset(m, 0, sizeof(*m));
        m->plain = gmt_plain_copy(data, size, &m->size);
        if (!m->plain) return;
        str_copy(m->file, sizeof(m->file), r->file);
        str_copy(m->inst, sizeof(m->inst), orig[0] ? orig : r->inst >= 0 ? g_inst[r->inst].name : "");
        m->lod_in = r->lod_in;
        m->lod_out = r->lod_out;
        g_wt_mesh_n++;
    }
}

static void wf_name_mesh(const char *file) {
    if (!g_wt_keep || g_body_load || g_m != g_models[0]) return;
    if (g_m->mesh_serial >= g_wt_names_n) {
        int n = g_m->mesh_serial + 64;
        char(*t)[64] = realloc(g_wt_names, sizeof(*t) * (size_t)n);
        if (!t) return;
        memset(t + g_wt_names_n, 0, sizeof(*t) * (size_t)(n - g_wt_names_n));
        g_wt_names = t;
        g_wt_names_n = n;
    }
    str_copy(g_wt_names[g_m->mesh_serial], sizeof(g_wt_names[0]), file);
}

/* Every mesh in: the file's blades turned as the game turns its wipers (spin_wipers_step), about their axis. */
/* A blade's pivot and axis from its file; a pivot or an axis the file leaves at 0 keeps the model's own (wiper_pivot: the
   blade instance's origin, its parent's y axis), which the tool then reads back (spin_wipers_now). */
static void wf_place(int k, const WiperBlade *b) {
    int has_p = b->pivot[0] != 0.0f || b->pivot[1] != 0.0f || b->pivot[2] != 0.0f;
    int has_a = b->axis[0] != 0.0f || b->axis[1] != 0.0f || b->axis[2] != 0.0f;
    if (has_p || !g_m->wiper_pivot_ok[k]) memcpy(g_m->wiper_pivot[k], b->pivot, sizeof(g_m->wiper_pivot[k]));
    if (has_a) memcpy(g_m->wiper_axis[k], b->axis, sizeof(g_m->wiper_axis[k]));
    g_m->wiper_pivot_ok[k] = 1;
    /* its piece moved or turned (Move=, Turn=), its wait at the start (Delay=) */
    g_m->wiper_pm_on[k] = (unsigned char)wiper_blade_moved(b);
    if (g_m->wiper_pm_on[k]) wiper_blade_matrix(b, g_m->wiper_pm[k]);
    g_m->wiper_delay[k] = b->delay;
}

/* A slot's wiper from the file's blade: its angles and speed (the game's keys' meaning), at its start. */
static void wf_set(int w, const WiperBlade *b) {
    RvWiper *rw = &g_m->wiper[w];
    rw->angle[0] = b->angle[0] * 0.017453293f;
    rw->angle[1] = b->angle[1] * 0.017453293f;
    rw->rate[0] = rw->rate[1] = b->rate * 0.017453293f;
    rw->cur = rw->angle[0];
    rw->back = 0;
    wf_place(w, b);
    g_m->wiper_wait[w] = b->delay;
}

static void wf_end(void) {
    const WiperFile *f = g_m->wf;
    int k;
    if (!f || !g_m->wf_on) return;
    for (k = 0; k < f->count && k < WIPER_BLADES; k++) {
        int w = wf_slot(k);
        if (w >= 0) wf_set(w, &f->blade[k]);
    }
    g_m->disp_roles_ok = 0;
}

static int load_vehicle_run(const char *veh_path, const SpinUpgradePick *picks, int pick_count, int variant);
/* The lists of the load under way (load_vehicle_run): its search paths and MAS files, its MeshFile lines, its upgrade
   tokens; emptied when a load starts, given back when it ends (load_vehicle_do). */
static GenDirs g_ld_dirs;
static MeshReqs g_ld_reqs;
static TokenDefs g_ld_defs;

/* A model's load, counted under its categories of the GPU memory budget (port): the showroom's car, the player's race
   model, an opponent model. */
static int load_vehicle_do(const char *veh_path, const SpinUpgradePick *picks, int pick_count, int variant);

/* A model's load, timed for the texture cache's line of log.txt. */
static int load_vehicle(const char *veh_path, const SpinUpgradePick *picks, int pick_count, int variant) {
    uint64_t t0 = thread_now_us();
    int ok = load_vehicle_do(veh_path, picks, pick_count, variant);
    texcache_note_model(thread_now_us() - t0, 1);
    return ok;
}

static int load_vehicle_do(const char *veh_path, const SpinUpgradePick *picks, int pick_count, int variant) {
    int was, ok, race = variant == VARIANT_RACE;
    g_cat_tex = !race ? GLM_SHOWROOM : g_body_load ? GLM_OPP_TEX : GLM_PLAYER_TEX;
    g_cat_geo = !race ? GLM_SHOWROOM : g_body_load ? GLM_OPP_GEO : GLM_PLAYER_GEO;
    was = glview_mem_category(g_cat_tex);
    g_want_n = 0;
    if (race && !g_body_load) g_auto_opp = 0;
    g_ld_dirs.n = g_ld_reqs.n = g_ld_defs.n = 0;
    ok = load_vehicle_run(veh_path, picks, pick_count, variant);
    /* The model's lists are complete: cut to their size (no part, instance, material or image is added after a load). */
    LIST_FIT(g_m->parts, g_m->part_cap, g_part_count);
    LIST_FIT(g_m->inst, g_m->inst_cap, g_inst_count);
    LIST_FIT(g_m->mats, g_m->mat_cap, g_mat_count);
    LIST_FIT(g_m->frame_tex, g_m->frame_cap, g_m->frame_used);
    LIST_FIT(g_m->bf_tex, g_m->bf_cap, g_m->bf_used);
    free(g_ld_dirs.v);
    free(g_ld_reqs.v);
    free(g_ld_defs.v);
    memset(&g_ld_dirs, 0, sizeof(g_ld_dirs));
    memset(&g_ld_reqs, 0, sizeof(g_ld_reqs));
    memset(&g_ld_defs, 0, sizeof(g_ld_defs));
    g_want_n = 0;
    if (race && !g_body_load) {
        glview_budget_done(GLM_PLAYER_GEO);
        glview_budget_done(GLM_PLAYER_TEX);
    }
    glview_mem_category(was);
    return ok;
}

/* C89 helper: identify meshes that should actually spin with a wheel/tyre corner. */
static int is_spinning_wheel_mesh(const char *file) {
    char buf[128];
    int i;
    static const char *const no[] = {
        "WHEEL_PART", "_PART", "DG_", "_LFS", "_RFS", "_LRS", "_RRS", "SHADOW",
        "BODY", "WING", "SIDE", "NOSE", "SUSP", "DEBRIS", "DEBRIES", "COCKPIT", "MIRROR", "WINDOW", "GLASS",
        "CALIPER", "BRAKE", "BRK", "UPRIGHT", "DUCT"
    };
    static const char *const yes[] = {"TIRE", "TYRE", "RIM", "DISC", "ROTOR", "GLOW", "NUT"};
    if (!file || !file[0]) return 0;
    for (i = 0; file[i] && i < (int)sizeof(buf) - 1; i++) {
        char c = file[i];
        buf[i] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
    }
    buf[i] = 0;
    for (i = 0; i < (int)(sizeof(no) / sizeof(no[0])); i++) {
        if (strstr(buf, no[i])) return 0;
    }
    for (i = 0; i < (int)(sizeof(yes) / sizeof(yes[0])); i++) {
        if (strstr(buf, yes[i])) return 1;
    }
    return 0;
}

static int load_vehicle_run(const char *veh_path, const SpinUpgradePick *picks, int pick_count, int variant) {
    char spinner[96] = "";
    char graphics[96] = "";
    char upgrades[96] = "";
    char hdv[96] = "";
    char cockpit[96] = "";
    char path[PATH_CAP];
    static GmtMesh mesh;
    uint8_t *text = 0;
    size_t text_size = 0;
    int car_parts;
    int spinner_own = 0;
    int found;
    int aux_count = 0;
    int i;
    GenCtx ctx;
    parent_of(veh_path, g_veh_dir, sizeof(g_veh_dir));
    g_variant = variant;
    peak_sync();
    default_view();
    find_root();
    shaders_init(g_root);
    memset(&ctx, 0, sizeof(ctx));
    vehicles_dir(ctx.vehdir, sizeof(ctx.vehdir));
    team_dir(ctx.teamdir, sizeof(ctx.teamdir));
    g_genstring[0] = 0;
    if (!read_file(veh_path, &text, &text_size)) {
        str_copy(g_status, sizeof(g_status), "spinner: veh unreadable");
        return 0;
    }
    {
        const char *cursor = (char *)text;
        while (*cursor) {
            char line[256];
            cursor = next_line(cursor, line, sizeof(line));
            if (comment_line(line)) {
                continue;
            }
            if (!spinner[0]) veh_key(line, "Spinner", spinner, sizeof(spinner));
            if (!graphics[0]) veh_key(line, "Graphics", graphics, sizeof(graphics));
            if (!upgrades[0]) veh_key(line, "Upgrades", upgrades, sizeof(upgrades));
            if (!hdv[0]) veh_key(line, "HDVehicle", hdv, sizeof(hdv));
            if (!g_genstring[0]) veh_key(line, "GenString", g_genstring, sizeof(g_genstring));
            if (!cockpit[0]) veh_key(line, "Cockpit", cockpit, sizeof(cockpit));
        }
    }
    /* An opponent body takes its paint from the AI drawn with it (ghost_set). */
    if (!g_body_load) {
        player_livery((char *)text);
    }
    free(text);
    text = 0;
    load_cockpit_info(veh_path, cockpit, variant == VARIANT_RACE);
    if (veh_ref(upgrades, ".ini", path, sizeof(path))) {
        SpinUpgradePick defp[32];
        const char *types[32];
        int levels[32];
        int np = 0;
        int k;
        const SpinUpgradePick *use_picks = picks;
        int use_count = pick_count;
        /* Showroom with no explicit picks: use vehicle default/AI upgrade levels (like race path)
           so class-specific tokens such as EXTRA_MAS resolve. */
        if (variant == VARIANT_SPINNER && pick_count == 0) {
            np = phys_veh_levels(veh_path, 1, types, levels, 32);
            for (k = 0; k < np; k++) {
                defp[k].type = types[k];
                defp[k].level = levels[k];
            }
            use_picks = defp;
            use_count = np;
        }
        parse_upgrade_defs(path, &g_ld_defs, use_picks, use_count);
    }
    /* Same fallback as the game: a missing spinner GEN falls back to the vehicle's normal GEN. A scene file given for a
       body (the multiplayer's temporary vehicle) is its own. */
    if (scn_body(veh_path)) {
        str_copy(path, sizeof(path), veh_path);
        found = 1;
    } else if (variant == VARIANT_RACE) {
        found = veh_ref(graphics, ".gen", path, sizeof(path)) || veh_ref(spinner, ".gen", path, sizeof(path));
    } else {
        spinner_own = spinner[0] && strcasecmp(spinner, graphics) != 0 && veh_ref(spinner, ".gen", path, sizeof(path));
        found = spinner_own || veh_ref(spinner, ".gen", path, sizeof(path)) || veh_ref(graphics, ".gen", path, sizeof(path));
    }
    if (!found) {
        str_copy(g_status, sizeof(g_status), "spinner: gen not found");
        return 0;
    }
    str_copy(g_m->graphics, sizeof(g_m->graphics), path);
    str_copy(g_m->genstring, sizeof(g_m->genstring), g_genstring);
    if (!read_file(path, &text, &text_size)) {
        str_copy(g_status, sizeof(g_status), "spinner: gen unreadable");
        return 0;
    }
    ctx.defs = g_ld_defs.v;
    ctx.def_count = g_ld_defs.n;
    /* Race models: the local player's car follows "Player Detail" (0..3 = LOW..MAX) with the high-detail dash, an
       opponent "Opponent Detail" with the low-detail dash (sub_58C300, spec_cameras 5.2.3). Mips skipped on its
       textures: 3 - the texture level; the showroom keeps the global Texture Detail (spec_cameras 5.2.4). The showroom
       expands a separate spinner GEN in spin mode; a GEN shared with the race model is in spin mode only when it is
       written for it (<SPIN>/<NOTSPIN>), else at MAX detail. */
    if (variant == VARIANT_RACE) {
        int detail = g_body_load ? (int)settings_value("Opponent Detail", 1.0f) : (int)settings_value("Player Detail", 3.0f);
        ctx.mode = GEN_LOW + (detail < 0 ? 0 : detail > 3 ? 3 : detail);
        ctx.dash_high = !g_body_load;
        g_tex_skip = 3 - (g_body_load ? texture_level("Opponent Detail", "Opponent Texture Override", 1.0f)
                                      : texture_level("Player Detail", "Player Texture Override", 3.0f));
    } else {
        g_tex_skip = settings_texture_skip();
        if (spinner_own) {
            ctx.mode = GEN_SPIN;
        } else {
            ctx.mode = has_text_ci((char *)text, "<SPIN>") || has_text_ci((char *)text, "<NOTSPIN>") ? GEN_SPIN : GEN_MAX;
        }
    }
    parse_gen((char *)text, &ctx, &g_ld_reqs, &g_ld_dirs);
    /* The model's wiper file (~Wiper Files): read, its instances renamed, before the poses and the meshes. */
    wf_begin();
    g_tk_n = 0;
    /* The lists kept for each instance (one more for the parts outside an instance), also for a model without one. */
    inst_scratch_room(g_inst_count);
    free(text);
    text = 0;
    open_window(&g_ld_dirs, variant);
    gen_poses();
    g_pose_moved = 0;
    g_pose_most = 0.0f;
    g_pose_most_mesh[0] = 0;
    if (variant == VARIANT_RACE) {
        feel_begin();
        piece_begin();
    }
    for (i = 0; i < g_ld_reqs.n; i++) {
        uint8_t *owned = 0;
        size_t bytes_size = 0;
        MeshReq *r = &g_ld_reqs.v[i];
        r->first_part = r->part_end = g_part_count;
        if (g_ps_on && variant == VARIANT_SPINNER && !r->feel_only && !r->reg_only) ps_mesh(r);
        /* Port load peak: a big GMT is read into the block the track keeps for it (track_scratch_alloc), and the file
           goes as soon as it is parsed, before its meshes join the model. */
        owned = mas_search_read_alloc(&g_search, r->file, &bytes_size, track_scratch_alloc, track_scratch_free);
        if (owned || pull_named(r->file, &owned, &bytes_size)) {
            /* A file of the track's block stays whole; one of the heap may be cut as it is read (~Mesh File Shrink:
               RallyWorld's safety car body, 25.6 MiB, at the start of a race). */
            int parsed, hull = hull_wanted(r), scratch = track_scratch_holds(owned), light = LIGHT_NONE;
            /* An opponent model keeps none of its meshes' arrays once they are in the GPU's buffers: they come from
               that block too. The player's deformable pieces keep theirs for the session: from the heap. A mesh of the
               collision hull is game geometry: its own triangle list is read (the order the game tests it in). */
            gmt_set_allocator(g_body_load ? track_scratch_alloc : 0, track_scratch_free);
            if (hull) gmt_need_geometry(1);
            wf_keep_mesh(r, owned, bytes_size);
            parsed = scratch ? gmt_parse_full_owned(owned, bytes_size, &mesh) : gmt_parse_full_heap(&owned, bytes_size, &mesh);
            if (hull) gmt_need_geometry(0);
            gmt_set_allocator(0, track_scratch_free);
            if (!parsed && g_ps_on && variant == VARIANT_SPINNER && !r->feel_only && !r->reg_only) ps_refused(r);
            g_adopt_lay = 0;
            if (parsed && r->blk >= 0 && r->blk < g_blk_n && !g_blk[r->blk].dropped) {
                /* Where the game draws it: in its instance's pose (gen_poses); the move kept for the drawing (lay_add). */
                float lay[12];
                float moved = gmt_layout(&mesh, g_blk[r->blk].target, lay);
                if (moved > 0.001f) {
                    g_adopt_lay = lay_add(lay);
                    if (g_pose_moved < POSE_LIST) {
                        str_copy(g_pose_list[g_pose_moved].mesh, sizeof(g_pose_list[0].mesh), r->file);
                        str_copy(g_pose_list[g_pose_moved].inst, sizeof(g_pose_list[0].inst), r->inst >= 0 ? g_inst[r->inst].name : "-");
                        g_pose_list[g_pose_moved].moved = moved;
                    }
                    g_pose_moved++;
                    if (moved > g_pose_most) {
                        g_pose_most = moved;
                        str_copy(g_pose_most_mesh, sizeof(g_pose_most_mesh), r->file);
                    }
                }
            }
            if (parsed && hull) hull_mesh(&mesh);
            track_scratch_free(owned);
            owned = 0;
            if (parsed) {
                /* Without LODIn / LODOut on its line the mesh keeps its GMT's own (spec_modeles_voiture 3.5). */
                if (!r->has_in) r->lod_in = mesh.lod_in;
                if (!r->has_out) r->lod_out = mesh.lod_out;
                /* Its name is its MeshFile's (spec_modeles_voiture 4.1), and a lamp's glow is the first mesh of its
                   instance with the glow's name, drawn or not (mesh_light). */
                gmt_mesh_name(&mesh, r->file);
                light = mesh_light(r->inst, mesh.name);
                /* The feeler generation reads the meshes of its instances, drawn or not (SpinFeelShape); a mesh read for
                   it only goes now. */
                /* A mesh the game keeps without drawing it: its materials registered by name, in the GEN's order. */
                if (r->reg) {
                    /* (not drawn: left out of the cars' count of GMTs taking an earlier definition, and of matsurvey's) */
                    int sv = g_sv_on;
                    g_sv_on = 0;
                    matreg_mesh(&mesh, &g_m->matreg);
                    g_sv_on = sv;
                    /* its textures created as the game creates them (tex_kind_mesh) */
                    if (r->feel_only || r->reg_only) tex_kind_mesh(&mesh, 0);
                }
                if (variant == VARIANT_RACE && !r->reg_only) {
                    feel_mesh(r, &mesh);
                    piece_list(r, &mesh);
                }
                /* The instance's pose, a piece's own vertices (not a ShadowObject's mesh). */
                if (variant == VARIANT_RACE && !r->shadow && !r->reg_only) piece_mesh(r->inst, &mesh);
                /* The shadow's own mesh (a ShadowObject whose shadow is made, or a caster not drawn: Render=False):
                   kept apart, for its map alone. */
                if (r->cast && r->feel_only && (variant != VARIANT_RACE || shadow_made(r->inst))) shadow_mesh_add(r, &mesh);
                if (r->feel_only || r->reg_only) parsed = 0;
            }
            if (parsed) {
                int first = g_part_count;
                int corner = game_corner(r);
                int by_token = corner_of(r->token);
                int aux = !corner && r->inst >= 0 && aux_count < 8 ? aux_tyre_corner(g_inst[r->inst].name) : 0;
                /* The scene's one registry of materials by name (spec_materiaux_textures 1): the track, loaded first,
                   and the cars loaded before keep their definition of a name. */
                if (matreg_mesh(&mesh, &g_m->matreg)) g_matreg_taken++;
                tex_kind_mesh(&mesh, 1);
                /* Far/mirror LODs: never let body/wing/chassis meshes rotate/steer with wheels. */
                if (!aux && r->lod_in > 0.0f && corner >= 1 && corner <= 8) {
                    int is_wheel = is_spinning_wheel_mesh(r->file);
                    if (!is_wheel) {
                        corner = 0;
                    } else if (corner >= 1 && corner <= 4 && mesh.prims) {
                        float bmn[3];
                        float bmx[3];
                        int bi, bv, bk;
                        bmn[0] = bmn[1] = bmn[2] = 1e9f;
                        bmx[0] = bmx[1] = bmx[2] = -1e9f;
                        for (bi = 0; bi < mesh.prim_count; bi++) {
                            if (!mesh.prims[bi].verts) continue;
                            for (bv = 0; bv < mesh.prims[bi].vcount; bv++) {
                                for (bk = 0; bk < 3; bk++) {
                                    float sv = mesh.prims[bi].verts[(size_t)bv * 8 + bk];
                                    if (sv < bmn[bk]) bmn[bk] = sv;
                                    if (sv > bmx[bk]) bmx[bk] = sv;
                                }
                            }
                        }
                        if (bmx[0] - bmn[0] > 1.1f || bmx[1] - bmn[1] > 1.1f || bmx[2] - bmn[2] > 1.1f) {
                            corner = 0;
                        }
                    }
                }
                adopt_mesh(&mesh, r->inst, light, r->lod_in, r->lod_out, r->file);
                wf_name_mesh(r->file);
                wf_glass_mark(r->file, first);
                wf_split(r, first);
                r->part_end = g_part_count;
                {
                    int rp;
                    for (rp = first; rp < g_part_count; rp++) g_parts[rp].reflect = r->reflect;
                }
                if (g_part_count > first) {
                    memcpy(r->centre, g_parts[first].lod_c, sizeof(r->centre));
                }
                {
                    /* Shadows: a drawn mesh that casts (its shadow made: a track's scene follows the PLR, the showroom's
                       has every shadow, spec_ombres 2.4), one that receives. */
                    int casts = r->cast == 1 && (variant != VARIANT_RACE || shadow_made(r->inst)), p;
                    int top = r->inst, guard = 0;
                    while (top >= 0 && top < g_inst_count && g_inst[top].parent >= 0 && guard++ < g_inst_count) top = g_inst[top].parent;
                    for (p = first; p < g_part_count; p++) {
                        g_parts[p].cast = (uint8_t)casts;
                        g_parts[p].recv = r->recv;
                        /* The lists hold top instances (spec_ombres 1.3): a car's receiving meshes are in the moving
                           list when its top instance is Moveable (every installed spinner GEN's SLOT<ID>). */
                        g_parts[p].recv_mobile = (uint8_t)(top >= 0 && top < g_inst_count && g_inst[top].moveable);
                    }
                    if (casts && g_part_count > first) model_shadow(r, g_parts[first].mesh_c, g_parts[first].mesh_r);
                }
                if (aux) {
                    if (!g_inst[r->inst].aux_corner) aux_count++;
                    g_inst[r->inst].aux_corner = aux;
                    mark_corner(first, aux, 0, 0);
                } else {
                    /* Only actual wheel/tyre/rim/disc/rotor/glow/nut meshes spin; calipers/brakes steer but don't spin. */
                    if (corner >= 1 && corner <= 4 && by_token == 0 && !is_spinning_wheel_mesh(r->file)) {
                        /* Demote front/rear non-spinning tyre-corner meshes to non-spinning spindle corner (steers, no spin). */
                        corner = corner + 4;
                    } else if (corner >= 5 && corner <= 8 && !is_spinning_wheel_mesh(r->file)) {
                        char ubuf[128];
                        int ui;
                        int has_spin = 0;
                        int has_part = 0;
                        for (ui = 0; r->file[ui] && ui < (int)sizeof(ubuf) - 1; ui++) {
                            char c = r->file[ui];
                            ubuf[ui] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
                        }
                        ubuf[ui] = 0;
                        if (strstr(ubuf, "SPIN")) has_spin = 1;
                        if (strstr(ubuf, "PART")) has_part = 1;
                        if (!(has_spin && !has_part)) corner = 0;
                    }
                    mark_corner(first, corner, corner >= 1 && corner <= 4 && by_token >= 1 && by_token <= 4, 1);
                }
                if (r->inst >= 0 && strcasecmp(g_inst[r->inst].name, "WHEEL") == 0 && !g_steer_pivot_found) {
                    steering_pivot(&mesh, first);
                }
                if (r->inst >= 0) wiper_pivot(&mesh, first, r->inst, r->blk);
            }
            gmt_free(&mesh);
        }
        free(owned);
        peak_watch(r->file, bytes_size);
    }
    g_adopt_lay = 0;
    if (g_pose_moved) {
        char pl[160];
        snprintf(pl, sizeof(pl), "spin: %d meshes laid out in their instance's pose (gen_poses), the largest move %.3f m (%s)", g_pose_moved,
                 g_pose_most, g_pose_most_mesh);
        glview_log(pl);
    }
    /* The meshes the shadows reach, as the game lists them (the showroom's and the race's alike). */
    receivers_by_top();
    if (variant == VARIANT_RACE) {
        feel_end(&g_m->feel);
        piece_finish();
        wheel_centres();
        /* The port's halves torn off by the air (~Part Torn Off By The Air): their objects' shapes. */
        if (port_on(PORT_PART_AIR_TEAR)) piece_halves();
    } else {
        memset(&g_m->feel, 0, sizeof(g_m->feel));
    }
    lod_chains(g_ld_reqs.v, g_ld_reqs.n);
    if (g_ps_on && variant == VARIANT_SPINNER) ps_census(g_ld_reqs.v, g_ld_reqs.n, g_part_count);
    {
        /* The car's generic materials renamed after its load (sub_589120, spec_materiaux_textures 1.2): shared inside
           the car, never by the next one. The game's suffix is the car's slot; the port's, its loads' count. */
        static int car_tag;
        char line[220];
        matreg_car_end(++car_tag);
        matreg_line(line, sizeof(line));
        glview_log(line);
        snprintf(line, sizeof(line), "materials: car models so far: %u GMT with a material read before, %u maps the track made first",
                 g_matreg_taken, g_track_taken);
        glview_log(line);
    }
    car_parts = g_part_count;
    if (variant != VARIANT_RACE && car_parts > 0) {
        /* (test word "matsurvey": the car's materials, not the showroom scene's) */
        int sv = g_sv_on;
        g_sv_on = 0;
        load_showroom();
        g_sv_on = sv;
    }
    /* The meshes go to their buffers before the textures are read (port load peak: a texture's file and its decoding
       no longer sit on top of every CPU mesh of the model). What reads the CPU meshes comes first: the UV spans of the
       textures to come, the measures, the deformation. The same is loaded, in another order. */
    pending_spans(0);
    if (car_parts > 0) {
        wf_end();
        classify_instances();
        lamp_pairs();
        measure();
        projector_lamps();
        g_car_count = car_parts;
        if (variant == VARIANT_RACE) {
            load_hdv(hdv);
            resolve_discs();
            apply_activation();
            /* spec_circuits 11.4: the suspension pulled with the wheels (its CPU vertices are read before the upload). */
            susp_prepare();
            /* The deformation's tables (spec_deformation): the player's model always; an opponent model with ~Deform AI
               Cars (its deformable meshes kept on the CPU, a port choice of memory). The cars' lists done again on the
               model's new meshes. */
            if (!g_body_load || port_on(PORT_DEFORM_AI_CARS)) {
                dent_prepare();
                /* The port's soft pieces (~Soft Pieces, ~Part Torn Off By The Air): their groups, their parts cut by panel
                   (the deformation's tables then made again on the parts cut), each vertex's panels, the CPU meshes they
                   need kept. */
                if (soft_prepare(1)) {
                    dent_prepare();
                    soft_prepare(0);
                }
            }
            dent_reload();
            car_kind_measure(veh_path);
            /* ~Part Needs A Support: what rests on what (the CPU meshes, before the upload). */
            support_prepare();
            /* ~Rain Car Wetness: each vertex's exposure to the rain (its CPU meshes, before the upload). */
            rain_expo_prepare(veh_path);
            /* ~Rain Wipers: the surface each turned piece wipes, measured on the piece's own vertices (its CPU meshes,
               before the upload frees them: rain_own_wipers). */
            rain_own_wipers();
        }
        upload_parts();
    }
    if (variant == VARIANT_RACE) {
        upload_projector();
    }
    upload_blot();
    /* The showroom's shadow program, at the load (blurred: its scene's flags). */
    if (variant != VARIANT_RACE && g_m->shadow.valid) shader_shadow_ready(g_m->shadow.spec.blot != 0, 1);
    /* GPU memory budget (port): the geometry is in; the model's textures at the level their sizes allow. */
    if (variant == VARIANT_RACE && !g_body_load) glview_budget_done(GLM_PLAYER_GEO);
    {
        const char *slash = strrchr(veh_path, '/');
        if (g_body_load && g_defer_on && car_parts > 0) {
            /* A model of the field being planted: its textures wait for the other models' geometry (bodies_finish). */
            defer_save(slash ? slash + 1 : veh_path);
        } else {
            int add = plan_textures(0, slash ? slash + 1 : veh_path);
            g_tex_skip += add;
            if (g_body_load && add > g_auto_opp) g_auto_opp = add;
            bind_wants();
            bind_pending(0);
            late_kept_line();
            mas_search_free(&g_search);
        }
    }
    g_tex_skip = 0;
    if (!g_body_load) g_player_set.body_known = 1;
    if (car_parts <= 0) {
        str_copy(g_status, sizeof(g_status), "spinner: no mesh");
        return 0;
    }
    if (variant == VARIANT_RACE) {
        int feel_only = 0;
        for (i = 0; i < g_ld_reqs.n; i++) feel_only += g_ld_reqs.v[i].feel_only;
        snprintf(g_status, sizeof(g_status), "car: %d meshes %d pieces %d textures, %d instances, deform %d, tex %u/%u KiB",
                 g_ld_reqs.n - feel_only, g_car_count, g_texture_count, g_inst_count, g_deform_count, model_tex_bytes() / 1024u,
                 g_tex_total / 1024u);
    } else {
        snprintf(g_status, sizeof(g_status), "spinner: %d meshes %d pieces %d textures, showroom %d", g_ld_reqs.n, car_parts, g_texture_count, g_part_count - car_parts);
    }
    return 1;
}

static void remember_vehicle(const char *veh_path, const SpinUpgradePick *picks, int pick_count) {
    int i;
    str_copy(g_veh_path, sizeof(g_veh_path), veh_path);
    if (pick_count < 0) pick_count = 0;
    g_pick_count = LIST_ROOM(g_picks, g_pick_cap, pick_count) && LIST_ROOM(g_pick_type, g_pick_type_cap, pick_count) ? pick_count : 0;
    for (i = 0; i < g_pick_count; i++) {
        str_copy(g_pick_type[i], sizeof(g_pick_type[i]), picks[i].type ? picks[i].type : "");
        g_picks[i].type = picks[i].type ? g_pick_type[i] : 0;
        g_picks[i].level = picks[i].level;
    }
}

static void switch_variant(int variant) {
    size_t heap0, heap1;
    use_player();
    if (!g_veh_path[0]) {
        return;
    }
    heap0 = heap_in_use();
    clear_model();
    heap1 = heap_in_use();
    if (!load_vehicle(g_veh_path, g_picks, g_pick_count, variant)) {
        g_variant = variant;
    }
    if (variant == VARIANT_RACE) {
        char what[120], line[300];
        snprintf(what, sizeof(what), "after the player's car (cockpit), %d pieces (%u KiB), %d textures (%u KiB)", g_part_count,
                 model_geom_bytes() / 1024u, g_texture_count, model_tex_bytes() / 1024u);
        glview_mem_log(what);
        snprintf(line, sizeof(line),
                 "player's car account: showroom model freed, heap %+ld KiB; race model load heap %+ld KiB (CPU meshes kept %u KiB; "
                 "put in the heap by vitaGL: textures %u KiB, buffers %u KiB)",
                 ((long)heap1 - (long)heap0) / 1024, ((long)heap_in_use() - (long)heap1) / 1024, model_cpu_bytes() / 1024u,
                 model_tex_spill() / 1024u, model_buf_spill() / 1024u);
        glview_log(line);
        piece_log();
        {
            /* Port tool: the cockpit's displays and gauges and the path of their faces, in every run. */
            char line[1200];
            cockpit_report(line, sizeof(line));
            glview_log(line);
        }
        lit_report("");
    }
}

static int read_veh_value(const char *veh, const char *key, char *out, size_t cap) {
    uint8_t *text = 0;
    size_t size = 0;
    const char *cursor;
    if (!out || cap < 2) return 0;
    out[0] = 0;
    if (!veh || !veh[0] || !read_file(veh, &text, &size)) return 0;
    cursor = (char *)text;
    while (*cursor && !out[0]) {
        char line[256];
        cursor = next_line(cursor, line, sizeof(line));
        if (comment_line(line)) continue;
        veh_key(line, key, out, cap);
    }
    free(text);
    return out[0] != 0;
}

/* A scene file given in place of a VEH (the multiplayer's temporary vehicle, <VehiclesDir>MultiplayerVehicle.SCN,
   sub_460FC0): the file is its own GEN, without a VEH's keys. */
static int scn_body(const char *path) {
    size_t n = path ? strlen(path) : 0;
    return n > 4 && strcasecmp(path + n - 4, ".scn") == 0;
}

static int read_graphics(const char *veh, char *out, size_t cap) {
    if (scn_body(veh)) {
        str_copy(out, cap, veh);
        return 1;
    }
    return read_veh_value(veh, "Graphics", out, cap);
}

/* The GEN tokens an upgrade file (up_path, "" none) defines at those levels (parse_upgrade_defs), as one number: two
   opponents of one GEN share a model when their levels define the same tokens. */
static unsigned up_tokens_key(const char *up_path, const SpinUpgradePick *picks, int n) {
    TokenDefs defs;
    unsigned h = 2166136261u;
    int i;
    const char *p;
    memset(&defs, 0, sizeof(defs));
    if (up_path && up_path[0]) parse_upgrade_defs(up_path, &defs, picks, n);
    for (i = 0; i < defs.n; i++) {
        for (p = defs.v[i].name; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
        h = (h ^ '=') * 16777619u;
        for (p = defs.v[i].value; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
        h = (h ^ ';') * 16777619u;
    }
    free(defs.v);
    return h;
}

static void slot_defaults(SpinModel *m) {
    m->radius = 2.0f;
    m->steer_axis[0] = 0;
    m->steer_axis[1] = 0;
    m->steer_axis[2] = 1.0f;
    m->front_in_cockpit = 1;
    m->genstring[0] = 0;
}

/* An opponent model given back: its meshes, buffers and its references in the texture registry (a texture another model
   shares stays with it), then the slot. Its account in log.txt (port tool): what the model held and what the heap got
   back. */
static int free_body(int i) {
    char line[260];
    size_t heap0;
    unsigned cpu, tex, spill, bspill;
    int parts, texn;
    g_m = g_models[i];
    parts = g_part_count;
    texn = g_texture_count;
    cpu = model_cpu_bytes();
    tex = model_tex_bytes();
    spill = model_tex_spill();
    bspill = model_buf_spill();
    heap0 = heap_in_use();
    clear_model();
    dent_model_free(g_m, 1);
    free(g_models[i]);
    g_models[i] = 0;
    use_player();
    if (parts <= 0) return 0;
    snprintf(line, sizeof(line),
             "body %d freed: %d pieces, %d textures (%u KiB); heap %+ld KiB (CPU meshes %u KiB, put in the heap by vitaGL: "
             "textures %u KiB, buffers %u KiB); registry left %u KiB",
             i, parts, texn, tex / 1024u, ((long)heap_in_use() - (long)heap0) / 1024, cpu / 1024u, spill / 1024u, bspill / 1024u,
             g_tex_total / 1024u);
    glview_log(line);
    return 1;
}

/* On the main thread (vitaGL): every opponent model (*all) or those the field did not take. */
static void drop_bodies_main(void *arg) {
    int all = *(const int *)arg, i, dropped = 0, kept = 0;
    hd_free();
    for (i = 1; i <= BODY_MODELS; i++) {
        if (!g_models[i]) continue;
        if (all || !g_models[i]->wanted) dropped += free_body(i);
        else kept++;
    }
    /* The field is planted: the textures of its new models, planned together (GPU memory budget). */
    g_defer_on = 0;
    if (!all) {
        /* The textures of the field's models: their time joins the models' in the texture cache's line. */
        uint64_t t0 = thread_now_us();
        bodies_finish();
        texcache_note_model(thread_now_us() - t0, 0);
    }
    use_player();
    if (all) {
        if (dropped) glview_mem_log("after dropping the opponent models");
    } else {
        /* Each field planted (session start, the race's grid): the models it kept and the heap (port tool). */
        char what[96];
        snprintf(what, sizeof(what), "after planting the field (%d opponent models in use, %d freed)", kept, dropped);
        glview_mem_log(what);
        {
            /* The occlusion's boxes and cones (occl.h): kept in each model, counted here. */
            int used = g_player_model.occ_used, models = 1;
            size_t held = (size_t)g_player_model.occ_cap * sizeof(OcclPiece);
            for (i = 1; i <= BODY_MODELS; i++) {
                if (!g_models[i]) continue;
                used += g_models[i]->occ_used;
                held += (size_t)g_models[i]->occ_cap * sizeof(OcclPiece);
                models++;
            }
            snprintf(what, sizeof(what), "occlusion: %d boxes in use, %u KiB held for %d car models, %d parts whole", used,
                     (unsigned)(held / 1024u), models, g_occ_over);
            glview_log(what);
        }
    }
}

size_t spin_survey_lamps(int body, char *out, size_t cap) {
    static const char *const role_name[] = {"none", "head", "brake", "reverse", "rain", "warning"};
    const SpinModel *m = body >= 0 && body <= BODY_MODELS ? g_models[body] : 0;
    size_t at = 0;
    int i, p, mirrors = 0, mirror_tris = 0, switched[6] = {0, 0, 0, 0, 0, 0};
    if (!cap) return 0;
    out[0] = 0;
    if (!m || m->part_count <= 0) return (size_t)snprintf(out, cap, "no model");
    for (i = 0; i < m->inst_count && at + 1 < cap; i++) {
        const SpinInstance *in = &m->inst[i];
        int parts = 0, lit = 0, frames = 0, v;
        float zlo = 1e30f, zhi = -1e30f, ylo = 1e30f, yhi = -1e30f;
        if (in->light == LIGHT_NONE) continue;
        for (p = 0; p < m->part_count; p++) {
            const SpinPart *part = &m->parts[p];
            if (part->instance != i) continue;
            parts++;
            if (part->light != LIGHT_NONE) {
                lit++;
                if (part->frame_count > frames) frames = part->frame_count;
                for (v = 0; part->verts && v < part->vcount; v++) {
                    const float *q = part->verts + (size_t)v * 8;
                    if (q[2] < zlo) zlo = q[2];
                    if (q[2] > zhi) zhi = q[2];
                    if (q[1] < ylo) ylo = q[1];
                    if (q[1] > yhi) yhi = q[1];
                }
            }
        }
        switched[in->light] += lit > 0;
        at += (size_t)snprintf(out + at, cap - at, "%s%s %s: %d parts, %d switched (%d images)%s", at ? "; " : "", in->name, role_name[in->light], parts,
                               lit, frames,
                               (in->light == LIGHT_HEAD || in->light == LIGHT_BRAKE) ? (in->lamp_taken ? ", its glow mesh found" : ", NO glow mesh of its name")
                                                                                     : "");
        if (lit && at + 1 < cap) at += (size_t)snprintf(out + at, cap - at, " (y %.2f..%.2f, z %.2f..%.2f)", (double)ylo, (double)yhi, (double)zlo, (double)zhi);
        if (at >= cap) at = cap - 1;
        if (at >= cap) at = cap - 1;
    }
    for (p = 0; p < m->part_count; p++) {
        if (m->parts[p].dash && cockpit_is_mirror(m->parts[p].dash)) {
            mirrors++;
            mirror_tris += m->parts[p].icount / 3;
        }
    }
    if (at + 1 < cap)
        at += (size_t)snprintf(out + at, cap - at,
                               "%sswitched: head %d, brake %d, reverse %d, rain %d, warning %d; mirrors %d (%d triangles); projector %s%s: head "
                               "%.2f %.2f %.2f | %.2f %.2f %.2f, tail %.2f %.2f %.2f | %.2f %.2f %.2f; the body's front z %.2f, centre z %.2f",
                               at ? " | " : "", switched[LIGHT_HEAD], switched[LIGHT_BRAKE], switched[LIGHT_REVERSE], switched[LIGHT_RAIN],
                               switched[LIGHT_WARN], mirrors, mirror_tris,
                               !m->proj.valid ? "(not made) "
                               : m->proj.paired ? ""
                               : m->proj.active ? "(always on: no HLIGHTDS and HLIGHTPS, Active) "
                                                : "(never on: no HLIGHTDS and HLIGHTPS) ",
                               m->proj.head_mesh ? "on the head lamps' faces" : "at the nose (no head lamp face)", (double)m->proj.head[0][0],
                               (double)m->proj.head[0][1], (double)m->proj.head[0][2], (double)m->proj.head[1][0], (double)m->proj.head[1][1],
                               (double)m->proj.head[1][2], (double)m->proj.tail[0][0], (double)m->proj.tail[0][1], (double)m->proj.tail[0][2],
                               (double)m->proj.tail[1][0], (double)m->proj.tail[1][1], (double)m->proj.tail[1][2], (double)m->front_z, (double)m->cz);
    return at < cap ? at : cap - 1;
}

void spin_drop_bodies(void) {
    int all = 1;
    sim_on_main(drop_bodies_main, &all, "spin bodies");
}

void spin_release_showroom(void) {
    use_player();
    if (g_variant == VARIANT_RACE || g_part_count <= 0) return;
    /* The showroom's car goes before the track loads (GPU memory budget; before, it stayed until the player's race
       model replaced it, after the track). Its key stays: the race model takes its place (spin_race_model), and a
       load that fails puts it back (spin_restore_showroom). */
    clear_model();
}

void spin_restore_showroom(void) {
    use_player();
    if (g_variant != VARIANT_RACE && g_part_count <= 0 && g_veh_path[0]) switch_variant(VARIANT_SPINNER);
}

int spin_series_refresh(void) {
    int had;
    /* Port choice ~Series Refresh (apps.c series_refresh): every car model goes, the showroom's included, its key
       forgotten: the next spin_sync loads it again as a start on the new series would (the new VehiclesDir's
       vview.scn, the new ShadersDir's programs, the series' archive's files). The opponents' models are gone in the
       menus already (race.c leaves them with the track). */
    spin_drop_bodies();
    use_player();
    had = g_part_count > 0;
    /* The player's model whatever its variant: back in the menus the session's race model stays until the showroom is
       drawn a few frames (spin_draw), and its materials hold programs of the shaders let go of next. */
    clear_model();
    g_loaded[0] = 0;
    g_variant = VARIANT_SPINNER;
    return had;
}

void spin_budget_models(int models) {
    g_plan_models_left = models > 0 ? models : 0;
}

int spin_veh_graphics(const char *veh_path, char *out, size_t cap) {
    return read_graphics(veh_path, out, cap);
}

unsigned spin_showroom_tex_kib(const char *veh_path) {
    SpinModel *m = g_models[0];
    unsigned sum = 0;
    int t, r;
    if (!m || m->variant == VARIANT_RACE || m->car_count <= 0 || !veh_path || strncmp(m->loaded, veh_path, strlen(veh_path)) != 0) return 0;
    for (t = 0; t < m->texture_count; t++) {
        for (r = 0; r < g_reg_count; r++) {
            if (g_reg[r].tex == m->textures[t]) {
                sum += g_reg[r].bytes;
                break;
            }
        }
    }
    return sum / 1024u;
}

void spin_field_room(int cars) {
    LiverySet *grown;
    if (cars <= g_sets_n) return;
    grown = calloc((size_t)cars, sizeof(LiverySet));
    if (!grown) return;
    memcpy(grown, g_sets, sizeof(LiverySet) * (size_t)g_sets_n);
    if (g_sets != g_sets0) free(g_sets);
    g_sets = grown;
    g_sets_n = cars;
    g_ghost_set = 0;
}

void spin_bodies_begin(void) {
    int i;
    sim_exclusive("spin bodies");
    g_defer_on = 1;
    for (i = 1; i <= BODY_MODELS; i++) {
        if (g_models[i]) g_models[i]->wanted = 0;
    }
}

void spin_body_keep(int id) {
    if (id >= 1 && id <= BODY_MODELS && g_models[id]) g_models[id]->wanted = 1;
}

void spin_bodies_end(void) {
    int all = 0;
    sim_on_main(drop_bodies_main, &all, "spin bodies");
}

void spin_use_body(int id) {
    /* The current model is the drawing's: a step that selects one waits for the main thread to be done with it. */
    sim_exclusive("spin body");
    if (id < 1 || id > BODY_MODELS || !g_models[id] || g_models[id]->part_count <= 0) {
        use_player();
        return;
    }
    g_m = g_models[id];
}

static int load_body(const char *veh_path);

typedef struct LoadBody {
    const char *path;
    int body;
} LoadBody;

static void load_body_main(void *arg) {
    LoadBody *l = arg;
    l->body = load_body(l->path);
}

/* A model loads its textures through vitaGL: on the main thread, a step waiting (simthread.h: the safety car, loaded at
   the first AI tick of a race). */
int spin_load_body(const char *veh_path) {
    LoadBody l;
    l.path = veh_path;
    l.body = 0;
    sim_on_main(load_body_main, &l, "spin load");
    return l.body;
}

static int load_body(const char *veh_path) {
    char graphics[96], upgrades[96] = "", up_path[PATH_CAP] = "";
    char gen[320];
    char veh_gen[24];
    static SpinUpgradePick picks[32];
    const char *types[32];
    int levels[32], np, k;
    unsigned key;
    static char saved_dir[PATH_CAP], saved_root[PATH_CAP], saved_gen[24];
    static GlviewScene saved_view;
    int i, slot = 0, ok;
    size_t heap0;
    veh_gen[0] = 0;
    if (!read_graphics(veh_path, graphics, sizeof(graphics))) return 0;
    if (!scn_body(veh_path)) read_veh_value(veh_path, "GenString", veh_gen, sizeof(veh_gen));
    str_copy(saved_dir, sizeof(saved_dir), g_veh_dir);
    str_copy(saved_root, sizeof(saved_root), g_root);
    /* The GEN file this VEH loads, found the game's way: two vehicles share a model only through the same file. */
    parent_of(veh_path, g_veh_dir, sizeof(g_veh_dir));
    find_root();
    shaders_init(g_root);
    if (scn_body(veh_path)) {
        str_copy(gen, sizeof(gen), veh_path);
    } else if (!veh_ref(graphics, ".gen", gen, sizeof(gen))) {
        str_copy(gen, sizeof(gen), graphics);
    }
    if (!(read_veh_value(veh_path, "Upgrades", upgrades, sizeof(upgrades)) && veh_ref(upgrades, ".ini", up_path, sizeof(up_path)))) up_path[0] = 0;
    str_copy(g_veh_dir, sizeof(g_veh_dir), saved_dir);
    str_copy(g_root, sizeof(g_root), saved_root);
    /* Its GEN tokens of its own levels (the vehicle's list as its physics takes it, sub_47FD30: its AIUpgradeClass, or a
       replayed car's code, then the track's configuration; spec_son 19.3, spec_modeles_voiture 3.1). */
    np = phys_veh_levels(veh_path, 1, types, levels, 32);
    for (k = 0; k < np; k++) {
        picks[k].type = types[k];
        picks[k].level = levels[k];
    }
    key = up_tokens_key(up_path, picks, np);
    /* An opponent with the player's GEN is still loaded at Opponent Detail with <DASHLOW> (sub_58C300, spec_cameras
       5.2.3, spec_perf 3.5); its textures are the player's, shared by name through the registry, as in the game.
       "notwin" in vita3k.txt (emulator only, memory measures) gives it the player's model instead. */
    if ((glview_compat_flags() & 4096u) && g_models[0]->graphics[0] && strcasecmp(g_models[0]->graphics, gen) == 0 && strcmp(g_models[0]->genstring, veh_gen) == 0) return 0;
    /* A GEN already loaded: another car of the field, or this car at an earlier session of the weekend (the game loads
       a car once and keeps it from session to session). GenString matters: the same GEN can resolve different meshes
       (e.g. <34>) per team. */
    for (i = 1; i <= BODY_MODELS; i++) {
        if (g_models[i] && g_models[i]->part_count > 0 && strcasecmp(g_models[i]->graphics, gen) == 0 && g_models[i]->up_key == key && strcmp(g_models[i]->genstring, veh_gen) == 0) {
            g_models[i]->wanted = 1;
            return i;
        }
    }
    for (i = 1; i <= BODY_MODELS && !slot; i++) {
        if (!g_models[i] || !g_models[i]->graphics[0]) slot = i;
    }
    for (i = 1; i <= BODY_MODELS && !slot; i++) {
        /* Every slot taken: a model the field being planted has not taken (spin_bodies_end would free it) gives its
           slot. */
        if (!g_models[i]->wanted) {
            free_body(i);
            slot = i;
        }
    }
    if (!slot) return 0;
    if (!g_models[slot]) {
        g_models[slot] = calloc(1, sizeof(SpinModel));
        if (!g_models[slot]) return 0;
    }
    str_copy(saved_gen, sizeof(saved_gen), g_genstring);
    memcpy(&saved_view, &g_view, sizeof(saved_view));
    heap0 = heap_in_use();
    g_m = g_models[slot];
    clear_model();
    slot_defaults(g_m);
    g_keep_cockpit = 1;
    g_body_twin = g_models[0]->graphics[0] && strcasecmp(g_models[0]->graphics, gen) == 0 && strcmp(g_models[0]->genstring, veh_gen) == 0;
    g_body_load = 1;
    ok = load_vehicle(veh_path, picks, np, VARIANT_RACE);
    g_body_load = 0;
    g_m->up_key = key;
    {
        /* The log: the model's GEN tokens' levels (its types above level 0) and their key. */
        char line[PATH_CAP + 400];
        size_t n = (size_t)snprintf(line, sizeof(line), "body %d: %s, its upgrade levels", slot, base_name_of(veh_path));
        int any = 0;
        for (k = 0; k < np && n + 1 < sizeof(line); k++) {
            if (picks[k].level <= 0) continue;
            n += (size_t)snprintf(line + n, sizeof(line) - n, "%s %s=%d", any ? "," : "", picks[k].type, picks[k].level);
            any = 1;
        }
        if (n + 1 < sizeof(line)) snprintf(line + n, sizeof(line) - n, "%s (GEN tokens %08x)", any ? "" : " all 0", key);
        glview_log(line);
    }
    g_keep_cockpit = 0;
    g_body_twin = 0;
    if (!ok) {
        /* Port tool (log.txt): why an opponent's race model did not load. */
        char line[PATH_CAP + 120];
        snprintf(line, sizeof(line), "body %d: %s: no race model (%s)", slot, veh_path, g_status);
        glview_log(line);
    }
    if (ok && g_m->ck_set > 0) {
        /* Port tool: its own set's displays and gauges, as the player's. */
        char line[1200];
        int n = snprintf(line, sizeof(line), "body %d instruments (set %d): ", slot, g_m->ck_set);
        cockpit_report(line + n, sizeof(line) - (size_t)n);
        glview_log(line);
    }
    {
        char who[24];
        snprintf(who, sizeof(who), " of body %d", slot);
        lit_report(who);
    }
    /* Its instruments were read into its own set: the player's is current again. */
    cockpit_set_use(0);
    /* One opponent model less to come (GPU memory budget): what is held back for their geometry follows. */
    if (g_plan_models_left > 0) g_plan_models_left--;
    glview_budget_models(g_plan_models_left);
    if (!ok || g_part_count <= 0) {
        clear_model();
        g_m->graphics[0] = 0;
        g_m->genstring[0] = 0;
        g_m->loaded[0] = 0;
        ok = 0;
    } else {
        str_copy(g_m->loaded, sizeof(g_m->loaded), veh_path);
        g_m->wanted = 1;
        g_m->twin = g_models[0]->graphics[0] && strcasecmp(g_models[0]->graphics, gen) == 0 && strcmp(g_models[0]->genstring, veh_gen) == 0;
        /* Logged by the main loop: the memory the opponent models take, and what the GPU heaps have left. */
        snprintf(g_status, sizeof(g_status), "body %d: %d pieces %d textures, tex %u/%u KiB, gpu free %u KiB", slot,
                 g_part_count, g_texture_count, model_tex_bytes() / 1024u, g_tex_total / 1024u,
                 gfx_mem_free_kib());
        {
            /* Each load in log.txt with what is left (port tool): the main loop shows only the last status line. The
               model's account: heap taken by the load, CPU meshes kept, textures and buffers vitaGL put in the heap. */
            char what[160], line[400];
            long delta = (long)heap_in_use() - (long)heap0;
            snprintf(what, sizeof(what), "after body %d%s, %d pieces (%u KiB), %d textures (%u KiB, %u KiB in the registry)", slot,
                     g_m->twin ? " (opponent model of the player's GEN, Opponent Detail)" : "", g_part_count,
                     model_geom_bytes() / 1024u, g_texture_count, model_tex_bytes() / 1024u, g_tex_total / 1024u);
            glview_mem_log(what);
            track_scratch_note(line, sizeof(line));
            if (line[0]) glview_log(line);
            snprintf(line, sizeof(line),
                     "body %d account: load heap %+ld KiB (CPU meshes kept %u KiB; put in the heap by vitaGL: textures %u KiB, "
                     "buffers %u KiB; all models' textures there %u KiB); its tables %u KiB (%d parts, %d instances, %d materials, %d images, %d boxes)",
                     slot, delta / 1024, model_cpu_bytes() / 1024u, model_tex_spill() / 1024u, model_buf_spill() / 1024u,
                     g_spill_total / 1024u, model_table_bytes(g_m) / 1024u, g_m->part_cap, g_m->inst_cap, g_m->mat_cap,
                     g_m->frame_cap + g_m->bf_cap, g_m->occ_cap);
            glview_log(line);
            piece_log();
        }
    }
    str_copy(g_veh_dir, sizeof(g_veh_dir), saved_dir);
    str_copy(g_root, sizeof(g_root), saved_root);
    str_copy(g_genstring, sizeof(g_genstring), saved_gen);
    memcpy(&g_view, &saved_view, sizeof(g_view));
    i = ok ? slot : 0;
    use_player();
    return i;
}

int spin_sync(const char *veh_path, const SpinUpgradePick *picks, int pick_count) {
    char key[sizeof(g_loaded)];
    size_t n;
    int i;
    use_player();
    if (!veh_path || !veh_path[0]) {
        return 0;
    }
    str_copy(key, sizeof(key), veh_path);
    for (i = 0; i < pick_count; i++) {
        n = strlen(key);
        if (picks[i].level > 0 && n + 8 < sizeof(key)) {
            snprintf(key + n, sizeof(key) - n, "|%d:%d", i, picks[i].level);
        }
    }
    if (str_eq(g_loaded, key)) {
        return g_car_count > 0;
    }
    if (strncmp(g_loaded, veh_path, strlen(veh_path)) != 0 && !g_turn.game) {
        g_yaw = 28.0f;
    }
    clear_model();
    str_copy(g_loaded, sizeof(g_loaded), key);
    remember_vehicle(veh_path, picks, pick_count);
    {
        int ok = load_vehicle(veh_path, g_picks, g_pick_count, VARIANT_SPINNER);
        char what[120];
        snprintf(what, sizeof(what), "after the showroom car, %d pieces, %d textures (%u KiB)", g_part_count, g_texture_count,
                 model_tex_bytes() / 1024u);
        glview_mem_log(what);
        return ok;
    }
}

/* The same levels: each type either list names has the same level in both (a type a list does not name: level 0). */
static int same_picks(const SpinUpgradePick *a, int an, const SpinUpgradePick *b, int bn) {
    int i;
    for (i = 0; i < an; i++) {
        if (a[i].type && picked_level(b, bn, a[i].type) != a[i].level) return 0;
    }
    for (i = 0; i < bn; i++) {
        if (b[i].type && picked_level(a, an, b[i].type) != b[i].level) return 0;
    }
    return 1;
}

void spin_race_model(const char *veh_path, const SpinUpgradePick *picks, int pick_count) {
    use_player();
    if (veh_path && veh_path[0] && (!str_eq(g_veh_path, veh_path) || (picks && !same_picks(picks, pick_count, g_picks, g_pick_count)))) {
        /* A car the showroom has not shown (a test word's: upgrades at level 0, without levels given), or other levels
           than the showroom's (the session's: the installed ones and the track's configuration, a replay's code): its own
           model; the showroom loads its car again when the menus come back. */
        remember_vehicle(veh_path, picks, picks ? pick_count : 0);
        g_loaded[0] = 0;
        g_variant = VARIANT_SPINNER;
    }
    if (g_variant != VARIANT_RACE) {
        switch_variant(VARIANT_RACE);
    }
}

/* The model-view of the part being drawn (column-major): the view of the scene times the car's placement, times a
   wheel's, the steering wheel's or a piece of debris' (gfx_mat_*, as the GL stack used to give it). The basic program
   takes it when it draws (ffp_modelview); the programs take it as their parameter. */
static const float *g_cur_mv;
/* The showroom's: the turntable's model-view, and a part's on it. */
static float g_room_mv[16], g_part_mv[16];
static float g_ffp_mv[16];
static int g_ffp_loaded; /* g_ffp_mv is the basic program's model-view now */

static void ffp_modelview(void) {
    if (g_ffp_loaded && !memcmp(g_ffp_mv, g_cur_mv, sizeof(g_ffp_mv))) return;
    memcpy(g_ffp_mv, g_cur_mv, sizeof(g_ffp_mv));
    gfx_basic_modelview(g_ffp_mv);
    g_ffp_loaded = 1;
}

/* After the cars: the basic program's model-view back to the scene's view, as the GL stack's pop gave it. */
static void ffp_restore(const float *view) {
    if (g_ffp_loaded && memcmp(g_ffp_mv, view, sizeof(g_ffp_mv))) gfx_basic_modelview(view);
    g_ffp_loaded = 0;
}

/* Blended only with the material's 0x20 / 0x40000 (spec_shaders 6.1). */
static int part_opaque(const SpinPart *part) {
    return !part_rmat(part)->blend;
}

/* ---- g7: the watched car's display modes (spec_retros_cockpit 3) ----
   Each instance has the game's two switches (sub_5D2FC0): walked (its subtree is visited) and meshes (its own meshes
   are drawn). The watched car's mode (0 outside, 1 cockpit, 2 TV cockpit, 3 nothing) sets them (sub_58D060), then the
   pre-drawing of the view: the main view's (sub_436D90) or the rear view's (0x436F90). A part is drawn when its instance
   has its meshes on and it and every instance above it are walked. g_dv_mode -1: the car drawn is not the watched one
   (the outside rule of SHOW_OUTSIDE). */
static int g_dv_mode = -1, g_dv_rear;

/* The first instance of that name (any case) under the root SLOT<ID>, as sub_5D3370 looks for it; -1 without. */
static short dv_find(const char *name) {
    int i, root = -1;
    if (!name || !name[0]) return -1;
    for (i = 0; i < g_inst_count && root < 0; i++) {
        if (strcasecmp(g_inst[i].name, "SLOT") == 0) root = i;
    }
    if (strcasecmp(name, "SLOT") == 0) return (short)root;
    for (i = 0; i < g_inst_count; i++) {
        int up, guard;
        if (strcasecmp(g_inst[i].name, name) != 0) continue;
        for (up = g_inst[i].parent, guard = 0; up >= 0 && guard < g_inst_count; up = g_inst[up].parent, guard++) {
            if (up == root) return (short)i;
        }
    }
    return -1;
}

static void dv_roles(void) {
    static const char *const k_tire[4] = {"LFTIRE", "RFTIRE", "LRTIRE", "RRTIRE"};
    static const char *const k_spindle[4] = {"LFSPINDLE", "RFSPINDLE", "LRSPINDLE", "RRSPINDLE"};
    short *r = g_m->disp_role;
    int k;
    char name[16];
    if (g_m->disp_roles_ok) return;
    r[DR_ROOT] = dv_find("SLOT");
    for (k = 0; k < 4; k++) {
        r[DR_TIRE0 + k] = dv_find(k_tire[k]);
        r[DR_SPINDLE0 + k] = dv_find(k_spindle[k]);
        r[DR_SUSPINS0 + k] = dv_find(g_m->susp_ins[k]);
    }
    r[DR_FWING] = dv_find("FWING");
    r[DR_RWING] = dv_find("RWING");
    for (k = 0; k < 12; k++) {
        snprintf(name, sizeof(name), "DEBRIS%d", k);
        r[DR_DEBRIS0 + k] = dv_find(name);
    }
    r[DR_COCKPIT] = dv_find("COCKPIT");
    r[DR_SUSPENSION] = dv_find("SUSPENSION");
    r[DR_HELMET] = dv_find("HELMET");
    r[DR_ARMS] = dv_find("ARMS");
    r[DR_BODY] = dv_find("BODY");
    if (r[DR_BODY] < 0) r[DR_BODY] = dv_find("DRIVER");
    r[DR_WHEEL] = dv_find("WHEEL");
    r[DR_INTACT] = dv_find(g_deactivate);
    r[DR_DAMAGED] = dv_find(g_activate);
    for (k = 0; k < WSLOTS; k++) {
        wslot_name(k, name, sizeof(name));
        r[DR_WIPER0 + k] = dv_find(name);
    }
    g_m->disp_roles_ok = 1;
}

/* walk, meshes: 1 on, 0 off, -1 left as it is; whole: the instance's subtree too. */
static void dv_set(unsigned char *walk, unsigned char *mesh, int inst, int w, int m, int whole) {
    int i;
    if (inst < 0) return;
    if (w >= 0) walk[inst] = (unsigned char)w;
    if (m >= 0) mesh[inst] = (unsigned char)m;
    if (!whole) return;
    for (i = 0; i < g_inst_count; i++) {
        int up, guard;
        for (up = g_inst[i].parent, guard = 0; up >= 0 && guard < g_inst_count; up = g_inst[up].parent, guard++) {
            if (up == inst) {
                if (w >= 0) walk[i] = (unsigned char)w;
                if (m >= 0) mesh[i] = (unsigned char)m;
                break;
            }
        }
    }
}

#define DV_ON(role) dv_set(walk, mesh, r[role], 1, 1, 0)
#define DV_TRAV(role) dv_set(walk, mesh, r[role], 1, 0, 0)
#define DV_OFF(role) dv_set(walk, mesh, r[role], 0, 0, 0)

/* The instances' switches of the watched car for its mode and the view drawn (rear: the rear view's pre-drawing, else the
   main view's), then which instances are drawn (g_dv_on). */
static void dv_compute(int mode, int rear) {
    unsigned char *walk = g_dv_walk, *mesh = g_dv_mesh;
    const short *r;
    int self_tv = (int)settings_value("Self In TV Rearview", 0.0f), self_ck = (int)settings_value("Self In Cockpit Rearview", 0.0f);
    int knocked = g_gone_mask != 0, k, i;
    dv_roles();
    r = g_m->disp_role;
    if (g_inst_count > 0) {
        memset(walk, 1, (size_t)g_inst_count);
        memset(mesh, 1, (size_t)g_inst_count);
    }
    /* The mode (sub_58D060). Mode 0: everything on, COCKPIT off (the port's knocked-off parts, its inactive variant and
       its debris keep their own rules: every loaded instance has its driver, wheels and debris shown). */
    if (mode == 0) {
        DV_OFF(DR_COCKPIT);
    } else {
        dv_set(walk, mesh, r[DR_ROOT], 0, 0, 1);
        DV_TRAV(DR_ROOT);
        if (mode == 1) {
            DV_ON(DR_FWING);
            if (self_ck & 1) {
                DV_ON(DR_RWING);
                DV_ON(DR_TIRE0 + 2);
                DV_ON(DR_TIRE0 + 3);
            }
            /* Wheels Visible In Cockpit and the cockpit info's FrontWheelsInCockpit (+0xCE4). */
            if (settings_value("Wheels Visible In Cockpit", 1.0f) != 0.0f && g_front_in_cockpit) {
                for (k = 0; k < 2; k++) {
                    DV_ON(DR_TIRE0 + k);
                    DV_ON(DR_SPINDLE0 + k);
                    DV_ON(DR_SUSPINS0 + k);
                }
                DV_ON(DR_SUSPENSION);
            }
            DV_ON(DR_ARMS);
            DV_ON(DR_WHEEL);
            DV_ON(DR_COCKPIT);
            DV_ON(knocked ? DR_DAMAGED : DR_INTACT);
        } else if (mode == 2) {
            if (self_tv & 1) {
                DV_ON(DR_RWING);
                DV_ON(DR_TIRE0 + 2);
                DV_ON(DR_TIRE0 + 3);
            }
            DV_ON(DR_FWING);
            for (k = 0; k < 2; k++) {
                DV_ON(DR_TIRE0 + k);
                DV_ON(DR_SPINDLE0 + k);
            }
            DV_ON(DR_SUSPENSION);
            for (k = 0; k < 4; k++) DV_ON(DR_SUSPINS0 + k);
            DV_ON(DR_ARMS);
            DV_ON(DR_WHEEL);
            for (k = 0; k < 12; k++) DV_ON(DR_DEBRIS0 + k);
            DV_ON(knocked ? DR_DAMAGED : DR_INTACT);
        }
    }
    /* The view's pre-drawing. */
    if (!rear) {
        if (mode == 0) {
            DV_ON(DR_ROOT);
            DV_TRAV(DR_COCKPIT);
            for (k = 0; k < 4; k++) DV_ON(DR_SUSPINS0 + k);
        } else if (mode == 1) {
            DV_TRAV(DR_ROOT);
            DV_ON(DR_COCKPIT);
            for (k = 0; k < 4; k++) DV_ON(DR_SUSPINS0 + k);
        } else if (mode == 2) {
            DV_ON(DR_ROOT);
            for (k = 0; k < 4; k++) DV_ON(DR_SUSPINS0 + k);
            DV_ON(DR_HELMET);
            DV_ON(DR_BODY);
            DV_ON(DR_ARMS);
        }
    } else if (mode == 0) {
        if (self_tv & 2) {
            DV_ON(DR_ROOT);
            for (k = 0; k < 4; k++) DV_ON(DR_SUSPINS0 + k);
        } else {
            DV_OFF(DR_ROOT);
        }
        if (self_tv & 4) DV_ON(DR_COCKPIT);
        else DV_OFF(DR_COCKPIT);
    } else if (mode == 1) {
        if (self_ck & 2) {
            DV_ON(DR_ROOT);
            for (k = 0; k < 4; k++) DV_ON(DR_SUSPINS0 + k);
        } else {
            DV_TRAV(DR_ROOT);
            for (k = 0; k < 4; k++) DV_TRAV(DR_SUSPINS0 + k);
        }
        if (self_ck & 4) DV_ON(DR_COCKPIT);
        else DV_TRAV(DR_COCKPIT);
    } else if (mode == 2) {
        DV_TRAV(DR_ROOT);
        DV_TRAV(DR_COCKPIT);
        for (k = 0; k < 4; k++) DV_TRAV(DR_SUSPINS0 + k);
        DV_TRAV(DR_HELMET);
        DV_TRAV(DR_ARMS);
        DV_TRAV(DR_BODY);
    }
    /* ~Wiper Files (the port's addition): the game draws its wipers in the outside's mode only (spec_retros_cockpit 5:
       WIPERLEFT, WIPERFIGHT and WIPERREAR are instances of the root's like the others, off in the cockpit's modes). A
       wiper file's turned pieces are drawn in the cockpit's modes too (the cockpit, the TV cockpit), they alone, not
       the rest of the mesh they were cut from, the instances above them walked without their meshes. The game's own
       wipers of a car whose files turn them (wf_slot: none) keep the game's rule; the rear view's pre-drawing too. */
    if (!rear && (mode == 1 || mode == 2) && g_m->wf_on) {
        for (k = 0; k < WSLOTS; k++) {
            int in = r[DR_WIPER0 + k], up, guard;
            if (in < 0 || wf_blade_of(k) < 0) continue;
            dv_set(walk, mesh, in, 1, 1, 1);
            for (up = g_inst[in].parent, guard = 0; up >= 0 && guard < g_inst_count; up = g_inst[up].parent, guard++) walk[up] = 1;
        }
    }
    for (i = 0; i < g_inst_count; i++) {
        int up, guard, on = walk[i] && mesh[i];
        for (up = g_inst[i].parent, guard = 0; on && up >= 0 && guard < g_inst_count; up = g_inst[up].parent, guard++) on = walk[up];
        g_dv_on[i] = (unsigned char)on;
    }
}

#undef DV_ON
#undef DV_TRAV
#undef DV_OFF

int spin_wheel_report(void (*log)(const char *line), const char *car) {
    char line[600];
    size_t n;
    int i, w = -1, up, guard;
    for (i = 0; i < g_inst_count && w < 0; i++) {
        if (g_inst[i].steering) w = i;
    }
    if (w < 0) return 0;
    dv_compute(1, 0);
    if (g_dv_on[w]) return 1;
    n = (size_t)snprintf(line, sizeof(line), "matsurvey   %s: its steering wheel (WHEEL) is not drawn in the cockpit's view; the instances above it:", car);
    for (up = g_inst[w].parent, guard = 0; up >= 0 && guard < g_inst_count && n + 40 < sizeof(line); up = g_inst[up].parent, guard++)
        n += (size_t)snprintf(line + n, sizeof(line) - n, " %s", g_inst[up].name);
    log(line);
    return 2;
}

void spin_set_display(int mode, int rear_view) {
    g_dv_mode = mode >= 0 && mode <= 3 ? mode : -1;
    g_dv_rear = rear_view != 0;
}

/* The wipers of every model, once a frame (sub_58D890: every car, whatever its distance; spec_retros_cockpit 5). */
void spin_wipers_step(float dt) {
    int m, k;
    for (m = 0; m < 1 + BODY_MODELS; m++) {
        SpinModel *sm = g_models[m];
        if (!sm || sm->part_count <= 0) continue;
        /* The game's frame moves two of them, WIPERLEFT and WIPERFIGHT (sub_58D890's loop runs twice): WIPERREAR keeps
           the orientation it was loaded with (spec_objets_etat 9). The port's: a wiper file's blades of its own (slots
           3 on), and each blade's wait at the start (Delay=). */
        for (k = 0; k < WSLOTS; k++) {
            if (k == 2) continue;
            if (sm->wiper_wait[k] > 0.0f) {
                sm->wiper_wait[k] -= dt;
                continue;
            }
            if (k < 2 || sm->wiper[k].rate[1] > 0.0f) rv_wiper_step(&sm->wiper[k], dt);
        }
    }
}

/* The piece an instance goes with: its own, else its nearest parent's (-1 none). */
static int inst_gone(int i) {
    int depth;
    for (depth = 0; i >= 0 && i < g_inst_count && depth < g_inst_count; depth++) {
        if (g_inst[i].gone >= 0) return g_inst[i].gone;
        i = g_inst[i].parent;
    }
    return -1;
}

/* An instance in the piece's object (its instance or a child of it). */
/* The half (1 low, 2 high) whose object is being drawn (spin_draw_chunk), 0 none. */
static int g_chunk_half;

/* The halves the air tore off the car drawn (2 bits a piece, physics.c's cut), as its soft pieces have them now. */
static unsigned drawn_cut(void) {
    DentCar *dc = dent_car_of(g_draw_id, 0);
    return dc && dc->soft ? dc->soft->cut : 0u;
}

/* ~Part Needs A Support (support_prepare): the piece (PHYS_GONE bit) whose object carries an instance that never comes
   off and rested only on pieces' halves, once all of them are gone from the car drawn (its pieces knocked off,
   g_gone_mask; its halves the air tore off, drawn_cut): the first of them knocked off, else the first half torn off (in
   *half, 1 low or 2 high: that half's object; 0 the piece's); -1 on its car. */
static int inst_carrier_half(int i, int *half) {
    unsigned on, gone = 0, cut;
    int b;
    *half = 0;
    if (!g_m->sup_ok || !g_m->inst_sup || i < 0 || i >= g_inst_count || !(on = g_m->inst_sup[i])) return -1;
    cut = drawn_cut();
    for (b = 0; b < PHYS_PARTS; b++) {
        unsigned c = cut >> (2 * b) & 3u;
        if (g_gone_mask >> (4 + b) & 1u) gone |= PHYS_SUP_BIT(b, 0) | PHYS_SUP_BIT(b, 1);
        if (c == 1) gone |= PHYS_SUP_BIT(b, 0);
        if (c == 2) gone |= PHYS_SUP_BIT(b, 1);
    }
    if (on & ~gone) return -1;
    for (b = 0; b < PHYS_PARTS; b++) {
        if ((on & (PHYS_SUP_BIT(b, 0) | PHYS_SUP_BIT(b, 1))) && (g_gone_mask >> (4 + b) & 1u)) return 4 + b;
    }
    for (b = 0; b < PHYS_PARTS; b++) {
        unsigned c = cut >> (2 * b) & 3u;
        if (c && (on & PHYS_SUP_BIT(b, (int)c - 1))) {
            *half = (int)c;
            return 4 + b;
        }
    }
    return -1;
}

static int inst_carrier(int i) {
    int half;
    return inst_carrier_half(i, &half);
}

static int inst_in_piece(int i, int piece) {
    int depth, at = i, half;
    for (depth = 0; i >= 0 && i < g_inst_count && depth < g_inst_count; depth++) {
        if (g_inst[i].piece == piece) return 1;
        i = g_inst[i].parent;
    }
    /* What rested only on the piece goes with its object, what rested only on a half the air tore off with that half's. */
    if (inst_carrier_half(at, &half) != piece) return 0;
    return g_soft_which == SOFT_HALF ? half == g_chunk_half : half == 0;
}

/* Off on the car drawn: the piece it goes with knocked off (sub_58FFB0 hides it; ~Part Needs A Support: the pieces it
   rested on all knocked off), or the damage file's switch (ActivateInstance on, DeactivateInstance off, once any piece
   is off). A piece drawn alone keeps its instances. */
static int inst_off(int i) {
    const SpinInstance *in = &g_inst[i];
    int knocked = g_gone_mask != 0, gone;
    if (g_piece_only < 0 && (gone = inst_gone(i)) >= 0 && (g_gone_mask >> gone & 1u)) return 1;
    if (g_piece_only < 0 && inst_carrier(i) >= 0) return 1;
    return (in->act == 1 && !knocked) || (in->act == 2 && knocked);
}

/* The pass being drawn for the port's maps (spin_caster_pass, below): 0 none, 1 the sun's cascades, 2 the cars' cover map. */
static int g_caster;

static int wt_hidden(const SpinPart *part);
static int part_hidden(const SpinPart *part) {
    const SpinInstance *in;
    /* the wiper tool's parts list hides some of the player's model */
    if (wt_hidden(part)) return 1;
    if (part->instance < 0) {
        return 0;
    }
    in = &g_inst[part->instance];
    if (inst_off(part->instance) || (in->vis & ~(g_run_mask & track_run_mask()))) {
        return 1;
    }
    /* A car whose driver has left it is drawn empty (sub_58D060 with the driver flag off). */
    if (in->driver && g_draw_ghost && !g_ghost_driver) return 1;
    /* The cars' cover map (~Rain Car Shelter): the outside body covers its cockpit, whatever the view. */
    if (g_caster == 2 && (in->show & SHOW_OUTSIDE)) return 0;
    if (g_dv_mode >= 0) return !g_dv_on[part->instance];
    return !(in->show & (g_view_mode == SPIN_VIEW_COCKPIT ? SHOW_COCKPIT : SHOW_OUTSIDE));
}

void spin_parts_begin(void) {
    g_ps_on = 1;
    g_ps_meshes = g_ps_parts = 0;
    memset(g_ps_n, 0, sizeof(g_ps_n));
    memset(g_ps_list, 0, sizeof(g_ps_list));
    free(g_ps_name);
    free(g_ps_part);
    g_ps_name = 0;
    g_ps_part = 0;
    g_ps_part_n = 0;
}

/* Whether the showroom draws a car part at its distance d2 (squared), as draw_pass draws it (its LOD out of the
   question when lod is 0); else the cause, PS_*. */
static int ps_part_cause(const SpinPart *part, float d2, int lod) {
    const SpinInstance *in = part->instance >= 0 ? &g_inst[part->instance] : 0;
    if (part->icount <= 0 || part->vcount <= 0) return PS_EMPTY;
    if (in && inst_off(part->instance)) return PS_OFF;
    if (in && (in->vis & ~(g_run_mask & track_run_mask()))) return PS_VIS;
    if (in && !(in->show & SHOW_OUTSIDE)) return PS_COCKPIT;
    if (!part_opaque(part) && !part->tex) return PS_BARE;
    if (lod && (d2 < part->lod_in * part->lod_in || d2 >= part->lod_out * part->lod_out)) return PS_LOD_NONE;
    return -1;
}

void spin_parts_end(void (*log)(const char *line), const char *car, SpinPartSurvey *out) {
    static const char *const k_cause[PS_CAUSES] = {"taken from the showroom's files", "not found", "not read as a GMT",
                                                  "window full", "empty", "instance off", "visibility mask",
                                                  "cockpit view only", "blended without a texture", "LOD, no level drawn",
                                                  "LOD, another level drawn", "textures of the window's own file, not the pack's .DDS"};
    char line[2000];
    float d2 = g_room_dist * g_room_dist;
    int p, k, c, drawn = 0;
    g_ps_on = 0;
    for (p = 0; p < g_ps_part_n && p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        char more[96];
        if (part->scene || part->overlay || g_ps_part[p] < 0) continue;
        c = ps_part_cause(part, d2, 1);
        if (c < 0) {
            drawn++;
            continue;
        }
        if (c == PS_LOD_NONE && part->instance >= 0) {
            /* another level of its instance drawn there: the game's LOD */
            for (k = 0; k < g_ps_part_n && k < g_part_count; k++) {
                if (k != p && g_ps_part[k] >= 0 && g_parts[k].instance == part->instance && ps_part_cause(&g_parts[k], d2, 1) < 0) break;
            }
            if (k < g_ps_part_n && k < g_part_count) c = PS_LOD_OTHER;
        }
        if (c == PS_LOD_NONE || c == PS_LOD_OTHER)
            snprintf(more, sizeof(more), "(%s, %.1f-%.1f m)", part->instance >= 0 ? g_inst[part->instance].name : "-", part->lod_in, part->lod_out);
        else
            snprintf(more, sizeof(more), "(%s)", part->instance >= 0 ? g_inst[part->instance].name : "-");
        ps_add(c, g_ps_name[g_ps_part[p]], more);
    }
    /* The textures the window read from its own file though the pack's last archives hold their .DDS (texture_files). */
    for (k = 0; k < g_late_kept_n && k < LATE_KEPT; k++) ps_add(PS_TEX_KEPT, g_late_kept[k], g_late_cube[k] ? "(cube stage)" : 0);
    if (g_late_kept_n > LATE_KEPT) g_ps_n[PS_TEX_KEPT] += g_late_kept_n - LATE_KEPT;
    memset(out, 0, sizeof(*out));
    out->meshes = g_ps_meshes;
    out->parts = g_ps_parts;
    out->drawn = drawn;
    out->taken = g_ps_n[PS_TAKEN];
    out->missing = g_ps_n[PS_MISSING];
    out->refused = g_ps_n[PS_REFUSED];
    out->full = g_ps_n[PS_FULL];
    out->empty = g_ps_n[PS_EMPTY];
    out->off = g_ps_n[PS_OFF];
    out->vis = g_ps_n[PS_VIS];
    out->cockpit = g_ps_n[PS_COCKPIT];
    out->bare = g_ps_n[PS_BARE];
    out->lod_none = g_ps_n[PS_LOD_NONE];
    out->lod_other = g_ps_n[PS_LOD_OTHER];
    out->tex_kept = g_ps_n[PS_TEX_KEPT];
    out->tex_cube = g_late_cube_n;
    snprintf(line, sizeof(line), "partsurvey   %s: %d meshes drawn by the GEN, %d parts, %d drawn at %.1f m", car, out->meshes, out->parts, drawn,
             g_room_dist);
    log(line);
    for (c = 0; c < PS_CAUSES; c++) {
        if (!g_ps_n[c]) continue;
        snprintf(line, sizeof(line), "partsurvey   %s: %s %d:%s", car, k_cause[c], g_ps_n[c], g_ps_list[c]);
        log(line);
    }
    free(g_ps_name);
    free(g_ps_part);
    g_ps_name = 0;
    g_ps_part = 0;
    g_ps_part_n = 0;
}

/* GL state as last set by the part loop; -1 = unknown. */
typedef struct DrawCache {
    int textured;
    unsigned tex;
    float bias;   /* the level bias the basic program samples tex with */
    int test;
    int lighting;
    int cull;
    int src, dst;
    float color[4];
    float ref;
    int prog;     /* a program drew last */
    /* The material the bound program holds (model, material, base map, colour, unlit): the same again is not bound
       again. */
    const void *b_model;
    int b_mat, b_bright, b_prog;
    unsigned b_tex;
    int b_entry; /* g_part_entry */
    float b_c[4];
} DrawCache;

/* The model-view each program holds since the last cache_reset (programs are shared with the track, which sets its
   own in between): a part with the same matrix as the last one of its program does not send it again. */
#define MV_PROGS 384
static float g_prog_mv[MV_PROGS][16];
static unsigned g_prog_mv_epoch[MV_PROGS];
static unsigned g_mv_epoch = 1;

static void cache_reset(DrawCache *dc) {
    dc->textured = dc->test = dc->lighting = dc->cull = dc->src = dc->dst = -1;
    dc->tex = 0;
    dc->bias = 0.0f;
    dc->color[0] = -1.0f;
    dc->ref = -1.0f;
    dc->prog = 0;
    dc->b_model = 0;
    dc->b_mat = -1;
    dc->b_prog = -2;
    dc->b_entry = -1;
    g_mv_epoch++;
}

/* Opaque bodywork is single-sided. The view already mirrors Z (left-handed gMotor into GL), so GL_BACK
   drops the inside of the exterior shell in the cockpit without hiding the faces that point at the camera. */
static void cache_cull(DrawCache *dc, int on) {
    if (on == dc->cull) return;
    gfx_cull(on);
    dc->cull = on;
}

static void cache_blend(DrawCache *dc, int src, int dst) {
    if (src != dc->src || dst != dc->dst) {
        gfx_blend_func(src, dst);
        dc->src = src;
        dc->dst = dst;
    }
}

static void cache_lighting(DrawCache *dc, int on) {
    if (on != dc->lighting) {
        gfx_basic_lighting(on);
        dc->lighting = on;
    }
}

/* Leaves the GL state as the track's draw expects it: no alpha test, buffers unbound, opaque white. */
static void cache_end(DrawCache *dc) {
    shader_unbind();
    if (dc->test > 0) gfx_basic_alpha_test(0, 0.0f);
    if (dc->cull > 0) gfx_cull(0);
    gfx_bind_vertices(0);
    gfx_bind_indices(0);
    gfx_basic_color(1, 1, 1, 1);
    cache_reset(dc);
}

/* Emulator tests (occl.h's reference picture): the kind of the car being drawn, -1 outside a car. */
static int g_ref_kind = -1;

/* The stretches of a part's indices to draw (occlusion, port): n 0 all of it; else n stretches, the pieces kept (and
   the short gaps between them: a draw costs the processor more than a few pieces sent for nothing cost the GPU). */
#define PART_GAP 2
#define PART_RUNS 16
typedef struct PartRuns {
    int n;
    int first[PART_RUNS], count[PART_RUNS];
} PartRuns;
/* Test words "occlgap=N" and "occlruns=N" of vita3k.txt (the emulator): other values for the two, to weigh them. */
static int g_part_gap = PART_GAP, g_part_runs = PART_RUNS;

/* The part's indices: all of them, or the stretches kept. */
static void part_elements(const SpinPart *part, const PartRuns *runs, int ffp) {
    int k;
    if (!runs || runs->n <= 0) {
        gfx_draw_indexed(0, part->icount);
        glview_count_draw(part->icount / 3, ffp);
        return;
    }
    for (k = 0; k < runs->n; k++) {
        gfx_draw_indexed(runs->first[k], runs->count[k]);
        glview_count_draw(runs->count[k] / 3, ffp);
    }
    occl_count_draws(runs->n - 1);
}

/* Port tool ("prof vita3k:"): each stretch past the first is a draw that reaches the part's vertices again. */
static void part_fetch_again(const PartRuns *runs) {
    int k;
    for (k = 1; runs && k < runs->n; k++) glview_count_fetch_again();
}

/* The omni lights of the part being drawn (spec_eclairage 2.2, 3): its instance's list in this view when its mesh asks
   for them, 0 none (set by the callers of draw_part_tex). */
static const OmniList *g_part_lights;
/* The entry of the part's playback order its car's counter points at (texanim_entry: the image its other stages with
   several images show, SpinMat.img), -1 none (their image at rest); set with the part's base map for its draw. */
static int g_part_entry = -1;
/* The car being drawn: its instances' lists in this view (g_car_lights, slot inst_count: the parts outside an instance),
   made while the scene has a light on (g_car_lit). */
static int g_car_lit;

/* Port tool ("prof car:" in log.txt, PORTING "Cost of the cars' drawing on the console"): where the processor's time
   of the cars' draws goes, so that a console run can tell it (Vita3K does not time the GPU driver's calls as the console
   does). Times in microseconds since the last line: before the parts (prep), the parts' state (images, liveries, cockpit
   faces), the pulled suspension blocks, the occlusion and view tests, the dented parts' uploads, the material binds
   (program, uniforms, maps, model-view, arrays), the draw calls; the slowest part drawn and its time. Nothing else. */
static struct {
    uint64_t prep, state, susp, cull, upload, bind, draw, worst;
    unsigned calls, parts, binds, draws, uploads, upload_kib;
    char worst_name[40];
    int worst_v, worst_i;
} g_cp;

void spin_prof_line(char *out, size_t cap, int frames) {
    float f = frames > 0 ? 1.0f / (float)frames : 0.0f;
#define CPMS(x) ((float)g_cp.x / 1000.0f * f)
    snprintf(out, cap,
             "prof car: %.1f draws of a car, %.1f parts, %.1f materials bound, %.1f draw calls, %.1f dented uploads (%.0f KiB) a frame; ms a "
             "frame: prep %.2f, state %.2f, suspension %.2f, tests %.2f, uploads %.2f, binds %.2f, draw calls %.2f; slowest part "
             "%.3f ms (%s, %d vertices, %d indices)",
             (float)g_cp.calls * f, (float)g_cp.parts * f, (float)g_cp.binds * f, (float)g_cp.draws * f, (float)g_cp.uploads * f,
             (float)g_cp.upload_kib * f, CPMS(prep), CPMS(state), CPMS(susp), CPMS(cull), CPMS(upload), CPMS(bind), CPMS(draw),
             (float)g_cp.worst / 1000.0f, g_cp.worst_name[0] ? g_cp.worst_name : "-", g_cp.worst_v, g_cp.worst_i);
#undef CPMS
    memset(&g_cp, 0, sizeof(g_cp));
}

static void cp_worst(const SpinPart *part, uint64_t us) {
    if (us <= g_cp.worst) return;
    g_cp.worst = us;
    str_copy(g_cp.worst_name, sizeof(g_cp.worst_name),
             part->instance >= 0 && part->instance < g_inst_count ? g_inst[part->instance].name : "(no instance)");
    g_cp.worst_v = part->vcount;
    g_cp.worst_i = part->icount;
}

/* A part drawn: t0 its draw's start, t1 after its upload, t2 after its states and bind. */
static void cp_drawn(const SpinPart *part, const PartRuns *runs, uint64_t t0, uint64_t t1, uint64_t t2) {
    uint64_t t3 = prof_now();
    g_cp.bind += t2 - t1;
    g_cp.draw += t3 - t2;
    g_cp.parts++;
    g_cp.draws += runs && runs->n > 0 ? (unsigned)runs->n : 1u;
    cp_worst(part, t3 - t0);
}

/* A part with its material's states (spec_shaders 6.1): culling unless double-sided, the test of a chroma stage
   (">=" its reference), its program, or the fixed pipeline with the base map. bright draws it unlit (a lit lamp).
   Into the port's maps (g_caster: the sun's cascades, the cars' cover map) the depth program alone draws it, the
   backend's for the basic program in such a pass: its place through its model-view, cut by its base map's alpha as the
   depth of its program cuts it (shader_caster_cut), its material neither bound nor its maps; the same depth as through
   its program. Until 26 November 2026 the whole draw of the part (its material's program and parameters, its maps): the
   most of the cascades' cost at a race's start, every car near the eye drawn into four of them. */
/* ---- the port's rain on the cars (rainfx.h, ~Rain Car Wetness): each car's block for the lit programs by its draw
   slot (its draw id + 2: the safety car 0, the player 2, the AI i 3 + i), and whether one is bound ---- */
#define RAIN_SLOTS 136
static GfxRainCar g_rain_blk[RAIN_SLOTS];
static int g_rain_bound;

static void rain_slot_bind(int slot) {
    g_rain_bound = slot >= 0 && slot < RAIN_SLOTS;
    gfx_rain_car(g_rain_bound ? &g_rain_blk[slot] : 0);
}

static void wt_turn(const float v[3], const float n[3], float a, float out[3]);
static void wt_lay_point(const SpinPart *part, const float *v, float out[3]);

/* A turned piece's vertices one by one (wiper_line): the parts of wiper slot w's instance (lod_all 0: its nearest level
   of detail only), the vertices of their triangles (a piece detached from a mesh keeps the whole mesh's vertices), each
   where it is drawn at the blade's angle 0 (wt_lay_point, then its file's Move= and Turn=: wiper_pm). *it from zeros; 1
   while there is one (in p). */
typedef struct WlIt {
    int part, v;
} WlIt;
static int wl_next(int w, int lod_all, WlIt *it, float p[3]) {
    for (; it->part < g_part_count; it->part++, it->v = 0) {
        const SpinPart *part = &g_parts[it->part];
        int n, c;
        if (part->scene || part->instance != g_m->disp_role[DR_WIPER0 + w] || !part->verts || (!lod_all && part->lod_in > 0.0f)) continue;
        n = part->indices ? part->icount : part->vcount;
        if (it->v >= n) continue;
        wt_lay_point(part, part->verts + (size_t)(part->indices ? part->indices[it->v] : it->v) * 8, p);
        it->v++;
        if (g_m->wiper_pm_on[w]) {
            const float *m = g_m->wiper_pm[w];
            float q[3];
            for (c = 0; c < 3; c++) q[c] = m[c] * p[0] + m[4 + c] * p[1] + m[8 + c] * p[2] + m[12 + c];
            memcpy(p, q, sizeof(q));
        }
        return 1;
    }
    return 0;
}

/* A point p across wiper slot w's axis through its pivot: d (car space), its height h along the axis, its distance r
   from the axis. */
static void wl_across(int w, const float p[3], float d[3], float *h, float *r) {
    const float *pv = g_m->wiper_pivot[w], *ax = g_m->wiper_axis[w];
    int c;
    for (c = 0; c < 3; c++) d[c] = p[c] - pv[c];
    *h = d[0] * ax[0] + d[1] * ax[1] + d[2] * ax[2];
    for (c = 0; c < 3; c++) d[c] -= *h * ax[c];
    *r = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

/* ~Rain Wipers: the one rule of the surface a turned piece wipes (the game's WIPERLEFT and WIPERFIGHT, a wiper file's
   pieces), for the rain (rain_own_wipers) and for the wiper tool's wiped surface (spin_wipers_line): taken on the blade
   itself, not on its arm. The piece's vertices (wl_next) across the axis; its reach along the arm its wiper file's,
   else from the farthest vertex (the blade its outer 65 %, as the port's). Within the reach, in each of WL_RINGS rings,
   the vertices within 15 mm of the lowest toward its glass (the side of the glass's point nearest them: rainfx.h
   rainfx_glass_nearest; the rubber lies on the glass, the arm rides higher), their mean a point of the blade; the line
   through those points (their main axis), each point more than 2 cm off it left out once. rest: the blade's way from the
   pivot at angle 0 (unit, across the axis, outward along its line); off: the line's distance from the pivot along axis x
   rest (rainfx.h RainWiper off: the wiped surface then starts and ends along the blade however it leans on its arm).
   Without a vertex in the reach (or the reach empty) its vertices' mean way, off 0. 0 when the piece has no vertex or
   reaches less than 10 cm. */
#define WL_RINGS 16
static int wiper_line(int w, float rest[3], float *off, float *r0, float *r1) {
    const float *ax = g_m->wiper_axis[w];
    const WiperFile *f = g_m->wf_on ? g_m->wf : 0;
    float rmax = 0.0f, sum[3] = {0.0f, 0.0f, 0.0f}, cen[3] = {0.0f, 0.0f, 0.0f}, b1[3], b2[3], p[3], d[3], q[3], h, r, l, side = 1.0f;
    float low[WL_RINGS], sx[WL_RINGS], sy[WL_RINGS], mx = 0.0f, my = 0.0f, ux = 1.0f, uy = 0.0f;
    int sn[WL_RINGS], on[WL_RINGS], fb = wf_blade_of(w), lod_all, n = 0, m = 0, k, c, pass, kept;
    WlIt it;
    /* the nearest level of detail, else every one (a piece drawn only from afar) */
    for (lod_all = 0; lod_all < 2 && !n; lod_all++) {
        memset(&it, 0, sizeof(it));
        while (wl_next(w, lod_all, &it, p)) {
            wl_across(w, p, d, &h, &r);
            if (r > rmax) rmax = r;
            for (c = 0; c < 3; c++) sum[c] += d[c];
            n++;
        }
    }
    lod_all--;
    l = sqrtf(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
    if (!n || rmax < 0.1f || !(l > 0.0f)) return 0;
    *r0 = 0.35f * rmax;
    *r1 = rmax;
    if (f && fb >= 0) {
        *r0 = f->blade[fb].reach[0];
        *r1 = f->blade[fb].reach[1];
    }
    /* the plane's frame: b1 the vertices' mean way, b2 = axis x b1 */
    for (c = 0; c < 3; c++) b1[c] = sum[c] / l;
    b2[0] = ax[1] * b1[2] - ax[2] * b1[1];
    b2[1] = ax[2] * b1[0] - ax[0] * b1[2];
    b2[2] = ax[0] * b1[1] - ax[1] * b1[0];
    memcpy(rest, b1, sizeof(b1));
    *off = 0.0f;
    if (!(*r1 > *r0)) return 1;
    /* the side of its glass: the vertices within the reach above the glass's nearest point along the axis or below */
    memset(&it, 0, sizeof(it));
    while (wl_next(w, lod_all, &it, p)) {
        wl_across(w, p, d, &h, &r);
        if (r < *r0 || r > *r1) continue;
        for (c = 0; c < 3; c++) cen[c] += p[c];
        m++;
    }
    if (!m) return 1;
    for (c = 0; c < 3; c++) cen[c] /= (float)m;
    if (g_m->rg && rainfx_glass_nearest(g_m->rg, cen, q)) side = (cen[0] - q[0]) * ax[0] + (cen[1] - q[1]) * ax[1] + (cen[2] - q[2]) * ax[2] < 0.0f ? -1.0f : 1.0f;
    /* each ring's lowest toward the glass, then the mean of those within 15 mm of it */
    for (k = 0; k < WL_RINGS; k++) {
        low[k] = 1e30f;
        sx[k] = sy[k] = 0.0f;
        sn[k] = 0;
    }
    for (pass = 0; pass < 2; pass++) {
        memset(&it, 0, sizeof(it));
        while (wl_next(w, lod_all, &it, p)) {
            wl_across(w, p, d, &h, &r);
            if (r < *r0 || r > *r1) continue;
            k = (int)((r - *r0) / (*r1 - *r0) * (float)WL_RINGS);
            k = k < 0 ? 0 : k >= WL_RINGS ? WL_RINGS - 1 : k;
            h *= side;
            if (pass == 0) {
                if (h < low[k]) low[k] = h;
            } else if (h <= low[k] + 0.015f) {
                sx[k] += d[0] * b1[0] + d[1] * b1[1] + d[2] * b1[2];
                sy[k] += d[0] * b2[0] + d[1] * b2[1] + d[2] * b2[2];
                sn[k]++;
            }
        }
    }
    for (k = 0; k < WL_RINGS; k++) {
        on[k] = sn[k] > 0;
        if (on[k]) {
            sx[k] /= (float)sn[k];
            sy[k] /= (float)sn[k];
        }
    }
    /* the line through the rings' points (their main axis), the points more than 2 cm off it left out once */
    for (pass = 0; pass < 2; pass++) {
        float sxx = 0.0f, sxy = 0.0f, syy = 0.0f, t;
        kept = 0;
        mx = my = 0.0f;
        for (k = 0; k < WL_RINGS; k++) {
            if (!on[k]) continue;
            mx += sx[k];
            my += sy[k];
            kept++;
        }
        if (!kept) return 1;
        mx /= (float)kept;
        my /= (float)kept;
        if (kept < 2) {
            /* one ring: the blade along the radius through it */
            l = sqrtf(mx * mx + my * my);
            ux = l > 1e-6f ? mx / l : 1.0f;
            uy = l > 1e-6f ? my / l : 0.0f;
            break;
        }
        for (k = 0; k < WL_RINGS; k++) {
            if (!on[k]) continue;
            sxx += (sx[k] - mx) * (sx[k] - mx);
            sxy += (sx[k] - mx) * (sy[k] - my);
            syy += (sy[k] - my) * (sy[k] - my);
        }
        t = 0.5f * atan2f(2.0f * sxy, sxx - syy);
        ux = cosf(t);
        uy = sinf(t);
        if (pass == 0) {
            int out = 0;
            for (k = 0; k < WL_RINGS; k++) {
                if (on[k] && fabsf((sx[k] - mx) * uy - (sy[k] - my) * ux) > 0.02f) out++;
            }
            if (!out || kept - out < 2) break;
            for (k = 0; k < WL_RINGS; k++) {
                if (on[k] && fabsf((sx[k] - mx) * uy - (sy[k] - my) * ux) > 0.02f) on[k] = 0;
            }
        }
    }
    /* outward along the line; its distance from the pivot along axis x rest (ax x b1 = b2, ax x b2 = -b1) */
    if (mx * ux + my * uy < 0.0f) {
        ux = -ux;
        uy = -uy;
    }
    for (c = 0; c < 3; c++) rest[c] = ux * b1[c] + uy * b2[c];
    *off = my * ux - mx * uy;
    return 1;
}

int spin_wipers_line(int k, float rest[3], float *off) {
    SpinModel *was = g_m;
    float r0, r1;
    int w, ok = 0;
    use_player();
    dv_roles();
    w = wf_slot(k);
    if (w >= 0 && g_m->wiper_pivot_ok[w] && g_m->disp_role[DR_WIPER0 + w] >= 0) ok = wiper_line(w, rest, off, &r0, &r1);
    g_m = was;
    return ok;
}

/* ~Rain Wipers: the model's own wipers, given once to its glass (rainfx.h rainfx_glass_set_wipers) at the load, before
   the upload frees the pieces' CPU meshes wiper_line measures (the wiper tool keeps them: again after each change): the game's
   WIPERLEFT and WIPERFIGHT and a wiper file's turned pieces of the port's only (spin_wipers_step: about their axis
   through their pivot, from their first angle to their second at their second rate and back), the surface each wipes
   by the one rule of wiper_line (its blade's line and reach, its wiper file's width); a wiper file's drawn blades
   (shader) laid where it says, each on its own glass, along the radius. */
static void rain_own_wipers(void) {
    RainWiper w[RAIN_WIPERS];
    const WiperFile *f = g_m->wf_on ? g_m->wf : 0;
    float period = 0.0f;
    int n = 0, k;
    g_m->rg_own_done = 1;
    g_m->rg_own_n = 0;
    if (!g_m->rg) return;
    rainfx_glass_reset_wipers(g_m->rg);
    dv_roles();
    for (k = 0; k < WSLOTS && n < RAIN_WIPERS; k++) {
        const RvWiper *rw = &g_m->wiper[k];
        float a = rw->angle[0], sweep = rw->angle[1] - rw->angle[0], rest[3], off, r0, r1;
        int fb = wf_blade_of(k);
        if (k == 2 || !g_m->wiper_pivot_ok[k] || !(sweep > 0.01f) || !(rw->rate[1] > 0.0f) || g_m->disp_role[DR_WIPER0 + k] < 0) continue;
        if (!wiper_line(k, rest, &off, &r0, &r1)) continue;
        memset(&w[n], 0, sizeof(w[n]));
        memcpy(w[n].pivot, g_m->wiper_pivot[k], sizeof(w[n].pivot));
        memcpy(w[n].axis, g_m->wiper_axis[k], sizeof(w[n].axis));
        /* the way at its first angle: the rest's turned by it about the axis, as gfx_mat_rotate turns the part */
        wt_turn(rest, g_m->wiper_axis[k], a, w[n].ref);
        w[n].r0 = r0;
        w[n].r1 = r1;
        w[n].off = off;
        w[n].half = f && fb >= 0 ? f->blade[fb].width : 0.012f;
        w[n].sweep = sweep;
        w[n].tol = 1.0f;
        w[n].law = 1;
        w[n].a0 = a;
        w[n].rate = rw->rate[1];
        g_m->rg_own_k[n++] = (signed char)k;
    }
    for (k = 0; f && k < f->count && k < WIPER_BLADES && n < RAIN_WIPERS; k++) {
        /* the file's drawn blades (shader): where it lays them */
        const WiperBlade *b = &f->blade[k];
        float sweep = (b->angle[1] - b->angle[0]) * 0.017453293f;
        if (b->kind != WIPER_MODE_SHADER || !(sweep > 0.01f)) continue;
        memset(&w[n], 0, sizeof(w[n]));
        memcpy(w[n].pivot, b->pivot, sizeof(w[n].pivot));
        memcpy(w[n].axis, b->axis, sizeof(w[n].axis));
        wt_turn(b->rest, b->axis, b->angle[0] * 0.017453293f, w[n].ref);
        w[n].r0 = b->reach[0];
        w[n].r1 = b->reach[1];
        w[n].sweep = sweep;
        w[n].half = b->width;
        w[n].tol = 1.0f;
        w[n].rate = b->rate * 0.017453293f;
        w[n].delay = b->delay;
        w[n].flat = b->glass[0] != 0;
        if (!(period > 0.0f) && b->rate > 0.0f) period = 2.0f * sweep / w[n].rate;
        g_m->rg_own_k[n++] = -1;
    }
    g_m->rg_own_n = n;
    if (n > 0) rainfx_glass_set_wipers(g_m->rg, w, n, period);
}

/* The model's own wipers' angles now (rainfx.h rainfx_wipers_now: the angle and 1 on the way back, of each), 0 none. */
static const float *rain_own_angles(float own[2 * RAIN_WIPERS]) {
    int k;
    if (!g_m->rg_own_done) rain_own_wipers();
    if (g_m->rg_own_n <= 0) return 0;
    for (k = 0; k < g_m->rg_own_n; k++) {
        int w = g_m->rg_own_k[k];
        own[k * 2] = w >= 0 ? g_m->wiper[w].cur : 0.0f;
        own[k * 2 + 1] = w >= 0 && g_m->wiper[w].back ? 1.0f : 0.0f;
    }
    return own;
}

/* ~Rain Wipers: the port's wipers of the car being drawn (rainfx.h rainfx_wipers_mesh), after its opaque parts (its
   glass drawn over them), black, by the basic program, within 80 m, while the track holds water (a dry race shows the
   cars as the game draws them). */
static void wt_marks_draw(const float *car_mv, DrawCache *dc);
static void rain_wipers_draw(const float *car_mv, const float pos[3], DrawCache *dc) {
    float xyz[RAIN_WIPERS * 44 * 3], uv[RAIN_WIPERS * 44 * 2], own[2 * RAIN_WIPERS], d2 = 0.0f;
    uint16_t idx[RAIN_WIPERS * 300];
    RainWiperNow now[RAIN_WIPERS];
    const RainFxNow *w = rainfx_now();
    int ni, k;
    if (!g_m->rg || !(w->I > 0.0f || w->W > 0.0f)) return;
    for (k = 0; k < 3; k++) d2 += (g_cam_eye[k] - pos[k]) * (g_cam_eye[k] - pos[k]);
    if (g_cam_valid && d2 > 80.0f * 80.0f) return;
    if (rainfx_wipers_now(g_draw_id, g_m->rg, rain_own_angles(own), now) <= 0) return;
    ni = rainfx_wipers_mesh(g_m->rg, now, xyz, RAIN_WIPERS * 44, idx, RAIN_WIPERS * 300);
    if (ni <= 0) return;
    cache_end(dc);
    gfx_rain_part(0, -1, 0);
    memset(uv, 0, sizeof(uv));
    g_cur_mv = car_mv;
    ffp_modelview();
    gfx_basic_texture(0);
    gfx_basic_lighting(0);
    gfx_blend(0);
    gfx_cull(0);
    gfx_depth_test(1);
    gfx_depth_write(1);
    gfx_basic_color(0.03f, 0.03f, 0.035f, 1.0f);
    gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_UV);
    gfx_basic_client(xyz, uv);
    gfx_draw_indexed_client(idx, ni);
    gfx_basic_arrays_off(GFX_ARR_POS | GFX_ARR_UV);
    gfx_basic_color(1, 1, 1, 1);
    gfx_basic_texture(1);
}

/* The car about to be drawn (spin_draw_car): its block made and bound; none for a caster's depth, a piece knocked off,
   a model without the exposure, a car the rain leaves alone. */
static void rain_car_bind(const float pos[3], const float rot[9]) {
    int slot = g_draw_id + 2, k;
    RainCarIn in;
    float d2 = 0.0f, own[2 * RAIN_WIPERS];
    const float *ow;
    if (g_caster || g_piece_only >= 0 || !g_m->rx_tex || slot < 0 || slot >= RAIN_SLOTS) {
        if (g_rain_bound) rain_slot_bind(-1);
        return;
    }
    memset(&in, 0, sizeof(in));
    in.pos = pos;
    in.rot = rot;
    memcpy(in.lo, g_m->rx_lo, sizeof(in.lo));
    memcpy(in.hi, g_m->rx_hi, sizeof(in.hi));
    memcpy(in.wheel, g_m->rx_wheel, sizeof(in.wheel));
    for (k = 0; k < 3; k++) d2 += (g_cam_eye[k] - pos[k]) * (g_cam_eye[k] - pos[k]);
    in.dist = g_cam_valid ? sqrtf(d2) : 0.0f;
    in.inside = g_view_mode == SPIN_VIEW_COCKPIT;
    in.glass_water = g_m->rg && rainfx_glass_on(g_draw_id, g_m->rg);
    ow = g_m->rg ? rain_own_angles(own) : 0;
    in.glass = g_m->rg;
    in.own = ow;
    if (!rainfx_car_block(g_draw_id, &in, &g_rain_blk[slot])) {
        if (g_rain_bound) rain_slot_bind(-1);
        return;
    }
    rain_slot_bind(slot);
    /* ~Rain Windscreen: the followed car's glass seen (its water's frame, rainfx.h rainfx_glass_frame) */
    if (g_m->rg) rainfx_glass_seen(g_draw_id, g_m->rg, pos, rot, ow);
    /* ~Rain Car Drips: the car of the frame, its drops' sources */
    if (g_m->rd && g_cam_valid) rainfx_drips_car(g_draw_id, g_m->rd, pos, rot, in.dist);
}

/* ~Rain Glass Refraction: the screen copied once a frame, at the first glass of the active car the cockpit's view
   draws (what is behind the glass drawn: the glass's draws come after the opaque ones). */
static unsigned g_rg_copy, g_rg_copy_frame;

static unsigned rain_glass_copy(void) {
    unsigned f = gfx_frame_number();
    if (g_rg_copy && g_rg_copy_frame == f) return g_rg_copy;
    g_rg_copy = gfx_rain_glass_copy();
    g_rg_copy_frame = f;
    return g_rg_copy;
}

static void draw_part_tex(SpinPart *part, unsigned tex, float alpha, DrawCache *dc, int bright, const PartRuns *runs) {
    const RMat *r = part_rmat(part);
    /* With a light on in the scene, the program with omni lights when its family takes one (shader_bind_lit). */
    int omni_on = omni_live() > 0;
    int lit = r->prog >= 0 && shader_omni_used(r, omni_on, g_part_lights ? g_part_lights->n : 0);
    int stride = rvert_stride(r);
    /* A faded part (disc glow) must not be cut by the material's alpha test. */
    int test = part->alpha_test && alpha >= 1.0f;
    int textured = tex != 0;
    /* The base map's uv pair and the test's reference (the fixed pipeline's; a caster's as its program's depth). */
    int uv = rvert_base_uv(r);
    float ref = r->ref;
    float c[4];
    uint64_t t0, t1, t2;
    if (!part->vbo) {
        return;
    }
    t0 = prof_now();
    c[0] = textured ? 1.0f : 0.72f;
    c[1] = textured ? 1.0f : 0.74f;
    c[2] = textured ? 1.0f : 0.78f;
    c[3] = alpha;
    /* the renderer's diagnostic label: the part's instance and its car (gfx.h gfx_mark) */
    gfx_mark(part->instance >= 0 && part->instance < g_inst_count ? g_inst[part->instance].name : "a car's part", g_draw_id);
    cache_cull(dc, r->cull);
    gfx_bind_vertices(part->vbo);
    t1 = prof_now();
    g_cp.upload += t1 - t0;
    gfx_bind_indices(part->ibo);
    if (g_caster) {
        /* The depth of its program: cut by its base map when the program cuts it (its own, tested; or blended into the
           cover map, which the backend's basic draw cuts as the program's: a basic draw textured, blended, without a
           test of its own), with the program's reference (0 for a faded part: shader_bind_lit's); a program never cut
           (a mod's) untextured. Without a program that binds, as its whole draw: the fixed pipeline's rule below. */
        int cut = shader_caster_cut(r, &uv);
        if (cut >= 0) {
            textured = cut > 0 && tex != 0;
            test = textured && r->test;
            ref = alpha < 1.0f ? 0.0f : r->ref;
        }
        /* (The basic program's state needs no program bound: one left by a draw before is let go below.) */
        if (!dc->prog && shader_bound()) dc->prog = 1;
    } else if (r->prog >= 0) {
        int ok;
        if (dc->test > 0) {
            gfx_basic_alpha_test(0, 0.0f);
            dc->test = 0;
        }
        if (!lit && dc->prog && dc->b_model == (const void *)g_m && dc->b_mat == part->mat && dc->b_tex == tex && dc->b_entry == g_part_entry &&
            dc->b_bright == bright && dc->b_prog == r->prog && !memcmp(dc->b_c, c, sizeof(c))) {
            /* The program holds this material already: its uniforms and maps stay. */
            ok = 1;
            glview_count(GLC_MAT_KEPT, 1);
        } else {
            unsigned t[RS_COUNT];
            memcpy(t, g_mats[part->mat].tex, sizeof(t));
            t[RS_T0] = tex;
            if (g_part_entry > 0 && g_part_entry < STAGE_IMAGES) {
                /* the other stages with several images: each its own order's file at the counter (sub_5D1350) */
                int s;
                for (s = RS_T1; s < RS_COUNT; s++)
                    if (g_mats[part->mat].img[s][g_part_entry]) t[s] = g_mats[part->mat].img[s][g_part_entry];
            }
            ok = shader_bind_lit(r, t, c, bright, omni_on, g_part_lights);
            g_cp.binds++;
            glview_count(GLC_MAT, 1);
            if ((lit ? r->prog_omni : r->prog) != dc->b_prog) glview_count(GLC_PROG, 1);
            if (tex != dc->b_tex) glview_count(GLC_TEX, 1);
            dc->b_model = ok ? (const void *)g_m : 0;
            dc->b_mat = part->mat;
            dc->b_tex = tex;
            dc->b_entry = g_part_entry;
            dc->b_bright = bright;
            dc->b_prog = lit ? r->prog_omni : r->prog;
            memcpy(dc->b_c, c, sizeof(c));
        }
        if (ok) {
            const float *mv = g_cur_mv;
            int p = lit ? r->prog_omni : r->prog;
            if (p < 0 || p >= MV_PROGS || g_prog_mv_epoch[p] != g_mv_epoch || memcmp(g_prog_mv[p], mv, sizeof(g_prog_mv[p])) != 0) {
                shader_modelview(mv);
                glview_count(GLC_MV, 1);
                if (p >= 0 && p < MV_PROGS) {
                    memcpy(g_prog_mv[p], mv, sizeof(g_prog_mv[p]));
                    g_prog_mv_epoch[p] = g_mv_epoch;
                }
            }
            shader_arrays(r, 0);
            dc->prog = 1;
            t2 = prof_now();
            /* ~Rain Car Wetness: the part's vertices' exposure (its car bound, rain_car_bind); ~Rain Windscreen: the
               active car's glass, its places in the atlas, bent from the cockpit (~Rain Glass Refraction) */
            if (g_rain_bound) {
                int gl = part->rg_at > 0 && part->rx_at > 0 && rainfx_glass_on(g_draw_id, g_m->rg), fl = 0;
                unsigned copy = 0;
                if (gl) {
                    fl = 1;
                    if (part->rg_over && g_view_mode == SPIN_VIEW_COCKPIT && port_on(PORT_RAIN_GLASS_REFRACTION)) copy = rain_glass_copy();
                    if (copy) fl |= 2;
                }
                gfx_rain_part(part->rx_at > 0 ? g_m->rx_tex : 0, part->rx_at - 1, part->rx_cls);
                /* the share of it the material draws, for the rain drawn over a program that does not read it: its base
                   map's alpha at its uv pair, cut by its test (shader_bind_lit's reference) */
                gfx_rain_part_cover(tex, uv, test ? r->ref : -1.0f);
                if (gl) gfx_rain_glass_part(rainfx_glass_uv_tex(g_m->rg), part->rg_at - 1, fl, copy);
            }
            part_elements(part, runs, 0);
            glview_count_fetch((size_t)part->vcount * (size_t)stride);
            part_fetch_again(runs);
            glview_count(GLC_PARTS, 1);
            prof_count(PROFC_CAR_PARTS, 1);
            cp_drawn(part, runs, t0, t1, t2);
            return;
        }
    }
    if (dc->prog) {
        /* Back to the fixed pipeline: the programs moved the texture units. */
        shader_unbind();
        dc->prog = 0;
        dc->textured = -1;
        dc->tex = 0;
        dc->b_model = 0;
        dc->b_prog = -2;
    }
    if (textured != dc->textured) {
        gfx_basic_texture(textured);
        dc->textured = textured;
    }
    if (textured) {
        /* The base map with its stage's level bias (spec_materiaux_textures 5); binding takes the bias back to 0. */
        float bias = shader_map_bias(r, RS_T0);
        if (tex != dc->tex) {
            gfx_basic_bind(tex);
            dc->tex = tex;
            dc->bias = 0.0f;
        }
        if (bias != dc->bias) {
            gfx_basic_bias(bias);
            dc->bias = bias;
        }
    }
    /* (A caster's depth has no colour.) */
    if (!g_caster && memcmp(c, dc->color, sizeof(c)) != 0) {
        gfx_basic_color(c[0], c[1], c[2], c[3]);
        memcpy(dc->color, c, sizeof(c));
    }
    if (test != dc->test || (test && ref != dc->ref)) {
        if (test) {
            gfx_basic_alpha_test(GFX_GEQUAL, ref);
            dc->ref = ref;
        } else {
            gfx_basic_alpha_test(0, 0.0f);
        }
        dc->test = test;
    }
    ffp_modelview();
    gfx_basic_pointers(stride, 0, 3, 12, uv);
    t2 = prof_now();
    part_elements(part, runs, 1);
    glview_fetch_streams(3);
    glview_count_fetch((size_t)part->vcount * (size_t)stride);
    part_fetch_again(runs);
    glview_count(GLC_PARTS, 1);
    prof_count(PROFC_CAR_PARTS, 1);
    cp_drawn(part, runs, t0, t1, t2);
}

/* Blended parts of the cars drawn inside a track scene wait for their bucket (spec_shaders 6.4: 4, 5, 7 after the
   track's of the same bucket), with the model-view they had. */
typedef struct BlendItem {
    SpinModel *model;
    int part;
    unsigned tex;
    int entry; /* g_part_entry */
    float alpha;
    int bright;
    int bucket;
    PartRuns runs;
    float mv[16];
    OmniList lights; /* its instance's omni lights in the view (n -1: none) */
    int flip;        /* a reflected copy: the other winding is front (gfx_front_flip) */
    int rain;        /* its car's rain block (g_rain_blk), -1 none */
} BlendItem;
#define BLEND_MAX 768
static BlendItem g_blend[BLEND_MAX];
static int g_blend_count;

static int blend_bucket(const SpinPart *part) {
    int b = part_rmat(part)->bucket;
    return b == 6 ? 5 : b;
}

/* Occlusion (port, occl.h) inside a track scene, with the model-view the part is drawn with: 0 when nothing of the
   part can give a pixel; else the stretches to draw. g_car_drop: the whole car was left out (the part loop then only
   runs for the emulator's reference picture). */
static int g_car_drop;
static unsigned g_car_tests = ~0u;

/* The current model's box (see SpinModel): 0 when a part has none. */
static int car_box(void) {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    int i, k, any = 0;
    if (g_m->occ_ok) return g_m->occ_ok > 0;
    g_m->occ_ok = -1;
    for (i = 0; i < g_part_count; i++) {
        const SpinPart *part = &g_parts[i];
        if (part->scene || !part->vbo) continue;
        if (!part->occ) return 0;
        for (k = 0; k < 3; k++) {
            if (part->occ[0].c[k] - part->occ[0].e[k] < lo[k]) lo[k] = part->occ[0].c[k] - part->occ[0].e[k];
            if (part->occ[0].c[k] + part->occ[0].e[k] > hi[k]) hi[k] = part->occ[0].c[k] + part->occ[0].e[k];
        }
        any = 1;
    }
    if (!any) return 0;
    for (k = 0; k < 3; k++) {
        g_m->occ_c[k] = 0.5f * (lo[k] + hi[k]);
        g_m->occ_e[k] = 0.5f * (hi[k] - lo[k]) + 0.5f;
    }
    g_m->occ_ok = 1;
    return 1;
}

static int part_cull(SpinPart *part, float alpha, PartRuns *runs) {
    static uint8_t drop[1024];
    const float *mv = g_cur_mv;
    OcclXf x;
    int keep = 1, ref = g_ref_kind >= 0 && occl_ref_on(), all = g_car_drop, p, n = part->occ_n, inside = 0;
    unsigned tests = 0;
    runs->n = 0;
    if (!track_in_scene() || !part->vbo || (!occl_view_on() && !ref)) return 1;
    if (!ref && !all && !n && !g_car_tests) return 1;
    {
        static int read;
        if (!read) {
            read = 1;
            g_part_gap = glview_compat_value("occlgap", PART_GAP);
            g_part_runs = glview_compat_value("occlruns", PART_RUNS);
            if (g_part_runs < 1) g_part_runs = 1;
            if (g_part_runs > PART_RUNS) g_part_runs = PART_RUNS;
        }
    }
    if (n > (int)sizeof(drop)) n = 0;
    if (all) occl_count_out(all, part->icount / 3);
    if (!all && part->occ && occl_view_on()) {
        occl_xf(&x, mv);
        all = occl_test_box(&x, part->occ[0].c, part->occ[0].e, part->icount / 3, &inside);
        if (!all && n) tests = occl_piece_tests(&x, part->occ[0].c, part->occ[0].e, part->occ_emin, part->occ_cones, inside);
        if (!all && n && tests) {
            /* Its pieces; the stretches kept, with the short gaps left in. */
            int nr = 0, last_end = -1, max_runs = g_part_runs;
            for (p = 0; p < n; p++) {
                int i0 = p * OCCL_PIECE_IDX, c = i0 + OCCL_PIECE_IDX < part->icount ? OCCL_PIECE_IDX : part->icount - i0;
                const OcclPiece *pc = &part->occ[1 + p];
                drop[p] = (uint8_t)occl_test_piece(&x, pc, c / 3, tests);
                if (drop[p]) continue;
                if (nr && p - last_end <= g_part_gap) {
                    int g;
                    for (g = last_end; g < p; g++) {
                        occl_count_sent(OCCL_PIECE_IDX / 3);
                        drop[g] = 0;
                    }
                    runs->count[nr - 1] = i0 + c - runs->first[nr - 1];
                } else if (nr < max_runs) {
                    runs->first[nr] = i0;
                    runs->count[nr] = c;
                    nr++;
                } else {
                    /* No stretch left: the last one runs on to this piece. */
                    int g;
                    for (g = last_end; g < p; g++) {
                        occl_count_sent(OCCL_PIECE_IDX / 3);
                        drop[g] = 0;
                    }
                    runs->count[nr - 1] = i0 + c - runs->first[nr - 1];
                }
                last_end = p + 1;
            }
            if (nr > 1 && !glview_fetch_room((size_t)(nr - 1) * (size_t)part->vcount * (size_t)rvert_stride(part_rmat(part)))) {
                /* The emulator only: its vertex ring has no room for these draws; one stretch, first piece kept to last. */
                int p0 = runs->first[0] / OCCL_PIECE_IDX, p1 = (runs->first[nr - 1] + runs->count[nr - 1] + OCCL_PIECE_IDX - 1) / OCCL_PIECE_IDX;
                for (p = p0; p < p1 && p < n; p++) {
                    if (drop[p]) occl_count_sent(OCCL_PIECE_IDX / 3);
                    drop[p] = 0;
                }
                runs->count[0] = runs->first[nr - 1] + runs->count[nr - 1] - runs->first[0];
                nr = 1;
            }
            if (!nr) keep = 0;
            else if (nr == 1 && runs->first[0] == 0 && runs->count[0] == part->icount) nr = 0;
            runs->n = nr;
        } else {
            n = 0;
        }
    } else {
        n = 0;
    }
    if (all) keep = 0;
    if (ref) {
        /* Emulator tests: the part goes to the reference picture too, with what was decided. */
        const RMat *r = part_rmat(part);
        OcclDraw d;
        memset(&d, 0, sizeof(d));
        d.verts = gfx_buf_peek(GFX_VERTICES, part->vbo);
        d.idx = gfx_buf_peek(GFX_INDICES, part->ibo);
        d.stride = rvert_stride(r);
        d.count = part->icount;
        d.mv = mv;
        d.kind = g_ref_kind;
        d.mode = r->blend ? OCCL_BLENDED : (part->alpha_test && alpha >= 1.0f) || r->test ? OCCL_TESTED : OCCL_OPAQUE;
        d.cull = r->cull;
        d.drop_all = all;
        d.drop = !all && n && keep ? drop : 0;
        if (!all && n && !keep) d.drop_all = drop[0] ? drop[0] : OCCL_BY_VIEW;
        occl_ref_draw(&d);
    }
    return keep;
}

/* Draws a part now, or (blended, inside a track scene) queues it for its bucket. */
static void receiver_add(SpinPart *part, unsigned tex, const PartRuns *runs);

/* ---- reflected copies (spec_scene_reflets 5.2) ----
   With a plane in the scene, a part with Reflect=True is drawn twice in its bucket: its copy through the plane first
   (P' = P - 2 (n.P + d) n, the culling the other way), then itself. g_reflect_eye: that reflection as seen from the
   view (view x reflection x view's inverse), so that a part's model-view times it gives its copy's. */
static int g_reflect_on, g_reflect_out;
static float g_reflect_eye[16];

/* The view-space reflection for a world plane (unit normal, d) and a rigid view (its 3 x 3 orthogonal, a mirror of z
   included). */
static void reflect_setup(const float view[16], const float plane[4]) {
    float r[16], inv[16], t[16];
    int i, j;
    for (i = 0; i < 16; i++) r[i] = (i % 5) == 0 ? 1.0f : 0.0f;
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) r[j * 4 + i] -= 2.0f * plane[i] * plane[j];
        r[12 + i] = -2.0f * plane[3] * plane[i];
    }
    /* The view's inverse: the transpose of its turn, the place brought back. */
    for (i = 0; i < 16; i++) inv[i] = 0.0f;
    for (i = 0; i < 3; i++)
        for (j = 0; j < 3; j++) inv[j * 4 + i] = view[i * 4 + j];
    for (i = 0; i < 3; i++) inv[12 + i] = -(inv[i] * view[12] + inv[4 + i] * view[13] + inv[8 + i] * view[14]);
    inv[15] = 1.0f;
    gfx_mat_mul(t, r, inv);
    gfx_mat_mul(g_reflect_eye, view, t);
}

/* The scene's plane in a race: the last loaded model whose GEN has one (a car's GEN puts it in the track's scene). */
const float *spin_scene_plane(void) {
    const float *pl = 0;
    int i;
    for (i = 0; i <= BODY_MODELS; i++)
        if (g_models[i] && g_models[i]->rplane_on) pl = g_models[i]->rplane;
    return pl;
}

/* The plane of the main view's reflected copies: none once a PLANAR reflection mapper took the scene's (sub_5EDCB0 clears
   the scene's 0x400 and sets 0x2: the copies are drawn into its map instead, spec_scene_reflets 5.4). */
static const float *race_reflect_plane(void) {
    return track_planar_mapper() ? 0 : spin_scene_plane();
}

static void part_out(SpinPart *part, unsigned tex, float alpha, DrawCache *dc, int bright, int pass);

/* A part and, with the scene's plane, its reflected copy before it. */
/* The sun's cascades being drawn (spin_caster_pass 1, ~Dynamic Shadows): the opaque parts only, drawn at once, no
   reflected copy, no receiver kept. The cars' cover map (2, ~Rain Car Shelter, track_car_cover): every part, the blended
   ones (the glass) too, and a car seen from its cockpit with its outside body as well (part_hidden). g_caster: above. */

void spin_caster_pass(int on) {
    g_caster = on;
}

/* mv x the part's layout (gen_poses): its vertices where the game draws them; out may be mv. */
static void lay_mv(float out[16], const float mv[16], const SpinPart *part) {
    const float *l;
    float m[16];
    if (!part->lay || part->lay > g_m->lay_n) {
        if (out != mv) memcpy(out, mv, 16 * sizeof(float));
        return;
    }
    l = g_m->lay[part->lay - 1];
    /* column-major: column c is the image of axis c (row c of the turn), the place in the last column */
    m[0] = l[0], m[1] = l[1], m[2] = l[2], m[3] = 0.0f;
    m[4] = l[3], m[5] = l[4], m[6] = l[5], m[7] = 0.0f;
    m[8] = l[6], m[9] = l[7], m[10] = l[8], m[11] = 0.0f;
    m[12] = l[9], m[13] = l[10], m[14] = l[11], m[15] = 1.0f;
    gfx_mat_mul(out, mv, m);
}

static void part_out_lay(SpinPart *part, unsigned tex, float alpha, DrawCache *dc, int bright, int pass);
static void part_out_r(SpinPart *part, unsigned tex, float alpha, DrawCache *dc, int bright, int pass) {
    float lmv[16];
    const float *keep = g_cur_mv;
    if (part->lay) {
        lay_mv(lmv, g_cur_mv, part);
        g_cur_mv = lmv;
    }
    part_out_lay(part, tex, alpha, dc, bright, pass);
    g_cur_mv = keep;
}

static void part_out_lay(SpinPart *part, unsigned tex, float alpha, DrawCache *dc, int bright, int pass) {
    if (g_reflect_on && part->reflect && !g_caster) {
        float mv[16];
        const float *was = g_cur_mv;
        gfx_mat_mul(mv, g_reflect_eye, was);
        g_cur_mv = mv;
        g_reflect_out = 1;
        gfx_front_flip(1);
        part_out(part, tex, alpha, dc, bright, pass);
        gfx_front_flip(0);
        g_reflect_out = 0;
        g_cur_mv = was;
    }
    part_out(part, tex, alpha, dc, bright, pass);
}

static int soft_part_loose(const SpinPart *part);
static void part_out(SpinPart *part, unsigned tex, float alpha, DrawCache *dc, int bright, int pass) {
    PartRuns runs;
    uint64_t t = prof_now();
    int keep;
    /* A soft part with panels come off: they lie where they fell, outside its boxes (drawn whole). */
    if (part->soft && soft_part_loose(part)) {
        runs.n = 0;
        keep = 1;
    } else {
        keep = part_cull(part, alpha, &runs);
    }
    g_cp.cull += prof_now() - t;
    if (!keep) return;
    if (g_caster) {
        if (pass || g_caster == 2) draw_part_tex(part, tex, alpha, dc, bright, &runs);
        return;
    }
    receiver_add(part, tex, &runs);
    if (!pass && track_in_scene() && g_blend_count < BLEND_MAX) {
        BlendItem *it = &g_blend[g_blend_count++];
        it->model = g_m;
        it->part = (int)(part - g_parts);
        it->tex = tex;
        it->entry = g_part_entry;
        it->alpha = alpha;
        it->bright = bright;
        it->bucket = blend_bucket(part);
        it->runs = runs;
        memcpy(it->mv, g_cur_mv, sizeof(it->mv));
        it->flip = g_reflect_out;
        it->rain = g_rain_bound ? g_draw_id + 2 : -1;
        if (g_part_lights) it->lights = *g_part_lights;
        else it->lights.n = -1;
        return;
    }
    /* Drawn now (no scene, or the queue full): a blended part writes the depth in bucket 4 only. */
    if (!pass) gfx_depth_write(blend_bucket(part) == 4);
    draw_part_tex(part, tex, alpha, dc, bright, &runs);
}

void spin_draw_blended(int bucket) {
    SpinModel *was = g_m;
    const float *was_mv = g_cur_mv;
    DrawCache dc;
    int lit;
    int i, any = 0, rain_at = -1;
    for (i = 0; i < g_blend_count && !any; i++) any = bucket < 0 || g_blend[i].bucket == bucket;
    if (!any) {
        if (bucket < 0) g_blend_count = 0;
        return;
    }
    lit = gfx_basic_lit();
    cache_reset(&dc);
    gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
    gfx_blend(1);
    /* the cars' blended parts (~Rain Car Shelter, shader_car_draw) */
    shader_car_draw(1);
    /* The game's depth states of the blended buckets (spec_materiaux_textures 7): written in bucket 4, not from 5 on,
       tested "<" as everything else. */
    gfx_depth_func(GFX_LESS);
    {
        int writes = -1;
        for (i = 0; i < g_blend_count; i++) {
            BlendItem *it = &g_blend[i];
            SpinPart *part;
            if (it->bucket < 0 || (bucket >= 0 && it->bucket != bucket)) continue;
            if ((it->bucket == 4) != writes) {
                writes = it->bucket == 4;
                gfx_depth_write(writes);
            }
            g_m = it->model;
            part = &g_parts[it->part];
            g_cur_mv = it->mv;
            cache_blend(&dc, part->src_blend, part->dst_blend);
            if (lit) cache_lighting(&dc, it->bright != SHADE_UNLIT);
            g_part_lights = it->lights.n >= 0 ? &it->lights : 0;
            if (it->flip) gfx_front_flip(1);
            g_part_entry = it->entry;
            if (it->rain != rain_at) {
                rain_at = it->rain;
                rain_slot_bind(rain_at);
            }
            draw_part_tex(part, it->tex, it->alpha, &dc, it->bright, &it->runs);
            g_part_entry = -1;
            if (it->flip) gfx_front_flip(0);
            g_part_lights = 0;
            it->bucket = -1;
        }
    }
    gfx_depth_write(0);
    if (rain_at >= 0) rain_slot_bind(-1);
    shader_car_draw(0);
    cache_end(&dc);
    if (lit) gfx_basic_lighting(1);
    ffp_restore(track_view_mv());
    g_cur_mv = was_mv;
    g_m = was;
    if (bucket < 0) g_blend_count = 0;
}

/* Showroom meshes live in turntable space; the car sits on the floor at the turntable centre. */
/* last: 0 every part of the pass, 1 those before the last bucket (7), 2 those of the last bucket. */
/* spec_objets_etat 5 (sub_4E8190): in the showroom, each tyre instance (LFTIRE, RFTIRE, LRTIRE, RRTIRE, or that name
   with _n) is turned about the car's length through its centre: +0.041 rad the left front, -0.041 the right front,
   +0.016 and -0.016 the rears, the game's own angles (their sense M: the tops lean in). 0 for any other part. */
static int showroom_tilt(const SpinPart *part, float mv[16]) {
    static const char *const k_tyre[4] = {"LFTIRE", "RFTIRE", "LRTIRE", "RRTIRE"};
    static const float k_tilt[4] = {0.041f, -0.041f, 0.016f, -0.016f};
    int c = part->corner - 1;
    const char *name, *p;
    const float *g;
    if (g_variant != VARIANT_SPINNER || c < 0 || c > 3 || part->instance < 0 || !g_wheel_found[c]) return 0;
    name = g_inst[part->instance].name;
    if (strncasecmp(name, k_tyre[c], 6) != 0) return 0;
    p = name + 6;
    if (*p == '_' && p[1]) {
        for (p++; *p >= '0' && *p <= '9'; p++) {
        }
    }
    if (*p) return 0;
    g = g_m->wheel_centre[c];
    gfx_mat_translate(mv, g[0], g[1], g[2]);
    gfx_mat_rotate(mv, k_tilt[c] * 57.2957795f, 0.0f, 0.0f, 1.0f);
    gfx_mat_translate(mv, -g[0], -g[1], -g[2]);
    return 1;
}

/* The menu themes' car (spin_car_view): while set, the showroom scene's own objects (its floor, its panels, its sphere:
   the parts of Vview.scn) are left out, the car alone drawn. */
static int g_car_only;

/* sky: 1 the parts of the sky's buckets alone (a material with 0x100, spec_ciel 2.3), 0 every other part. */
static void draw_pass(int opaque, int sky, DrawCache *dc, float lod_d2, int last) {
    int i;
    for (i = 0; i < g_part_count; i++) {
        SpinPart *part = &g_parts[i];
        if (part_rmat(part)->sky != sky || part_opaque(part) != opaque || (!opaque && !part->tex) || part_hidden(part)) {
            continue;
        }
        if (g_car_only && (part->scene || part->overlay)) {
            continue;
        }
        if (last && (part_rmat(part)->bucket == 7) != (last == 2)) {
            continue;
        }
        if (part->overlay && part->overlay != g_showroom_state) {
            continue;
        }
        if (!part->scene && (lod_d2 < part->lod_in * part->lod_in || lod_d2 >= part->lod_out * part->lod_out)) {
            continue;
        }
        if (!opaque) {
            cache_blend(dc, part->src_blend, part->dst_blend);
            /* Bucket 4 (0x40000) writes the depth, the later ones do not (spec_materiaux_textures 7). */
            gfx_depth_write(part->mat >= 0 && part_rmat(part)->bucket == 4);
        }
        if (!part->scene) {
            /* Showroom meshes on the turntable: the car's centre over its middle, on the floor. */
            float off[3];
            memcpy(g_part_mv, g_room_mv, sizeof(g_part_mv));
            room_car_offset(off);
            gfx_mat_translate(g_part_mv, off[0], off[1], off[2]);
            showroom_tilt(part, g_part_mv);
            lay_mv(g_part_mv, g_part_mv, part);
            g_cur_mv = g_part_mv;
        }
        if (g_reflect_on && part->reflect) {
            /* Its copy under the showroom's floor first (spec_scene_reflets 5.2), seen through the blended floor. */
            float mv[16];
            const float *was = g_cur_mv;
            gfx_mat_mul(mv, g_reflect_eye, was);
            g_cur_mv = mv;
            gfx_front_flip(1);
            draw_part_tex(part, part->tex, 1.0f, dc, 0, 0);
            gfx_front_flip(0);
            g_cur_mv = was;
        }
        draw_part_tex(part, part->tex, 1.0f, dc, 0, 0);
        g_cur_mv = g_room_mv;
    }
}

/* The showroom's shadow (spec_ombres 2.4): the car's casters seen from the scene's light, in the turntable's space (the
   car's parts sit at their own coordinates plus `off`; the light keeps its direction in the room while the table
   turns). The casters: the casting parts of the instance that holds the shadow and of its children that draw_pass
   draws now. 1 when the map is made. */
static int room_shadow_map(float lod_d2) {
    const SpinModelShadow *sh = &g_m->shadow;
    float off[3], centre[3], mv[16];
    const float *l = g_view.light_dir;
    int i;
    if (g_variant != VARIANT_SPINNER || !sh->valid) return 0;
    room_car_offset(off);
    for (i = 0; i < 3; i++) centre[i] = sh->c[i] + off[i];
    if (!shadows_room_begin(&sh->spec, centre, sh->r, l)) return 0;
    memcpy(mv, shadows_light_view(), sizeof(mv));
    /* Match turntable drawing: rotate car by yaw+180, then apply car offset. */
    gfx_mat_rotate(mv, g_yaw, 0, 1, 0);
    gfx_mat_rotate(mv, 180.0f, 0, 1, 0);
    gfx_mat_translate(mv, off[0], off[1], off[2]);
    gfx_basic_arrays_off(GFX_ARR_NRM | GFX_ARR_UV | GFX_ARR_COL);
    gfx_basic_arrays_on(GFX_ARR_POS);
    gfx_basic_modelview(mv);
    for (i = 0; i < g_m->shobj_count; i++) {
        const SpinShadowMesh *s = &g_m->shobj[i];
        if (s->instance != sh->inst && !(s->instance >= 0 && g_inst[s->instance].parent == sh->inst)) continue;
        if (lod_d2 < s->lod_in * s->lod_in || lod_d2 >= s->lod_out * s->lod_out) continue;
        gfx_bind_vertices(s->vbo);
        gfx_basic_pointers(12, 0, 3, -1, -1);
        gfx_bind_indices(s->ibo);
        gfx_draw_indexed(0, s->icount);
    }
    for (i = 0; i < g_part_count; i++) {
        const SpinPart *part = &g_parts[i];
        if (!part->cast || part->scene || !part->vbo || part->instance < 0 || part_hidden(part)) continue;
        if (part->instance != sh->inst && g_inst[part->instance].parent != sh->inst) continue;
        if (lod_d2 < part->lod_in * part->lod_in || lod_d2 >= part->lod_out * part->lod_out) continue;
        {
            /* A tyre casts as it is drawn, turned (spec_objets_etat 5). */
            float tilt[16];
            memcpy(tilt, mv, sizeof(tilt));
            gfx_basic_modelview(showroom_tilt(part, tilt) ? tilt : mv);
        }
        gfx_bind_vertices(part->vbo);
        gfx_basic_pointers(rvert_stride(part_rmat(part)), 0, 3, -1, -1);
        gfx_bind_indices(part->ibo);
        gfx_draw_indexed(0, part->icount);
    }
    shadows_room_end();
    return 1;
}

/* Its pass: the scene's and the car's receiving parts that draw_pass draws, whole (the showroom's floor is a
   Moveable instance: a moveable receiver; the car's own receiving parts take the map too, as in the game, when the
   car's shadow is written DYNAMIC; a fixed receiver of the scene, met in no installed showroom, is drawn whole too,
   without the game's per-triangle tests, spec_ombres 6.2). */
static void room_shadow_pass(float lod_d2) {
    static const float axes[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const SpinModelShadow *sh = &g_m->shadow;
    ShadowProj p;
    unsigned nd = 0, nt = 0;
    int i;
    if (!shadows_room_project(&sh->spec, g_room_mv, g_view.ambient, g_view.light_color, axes, &p)) return;
    if (!shader_shadow_bind(p.blot, p.blur, p.map, p.blot_tex, &p.sp)) return;
    gfx_depth_test(1);
    gfx_depth_write(0);
    gfx_depth_func(GFX_LEQUAL);
    gfx_blend(1);
    gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    gfx_cull(1);
    for (i = 0; i < g_part_count; i++) {
        const SpinPart *part = &g_parts[i];
        float mv[16];
        if (!part->recv || !part->vbo || part_hidden(part) || part_rmat(part)->bucket == 4) continue;
        /* The scene's moving receivers (the floor, the car's own receiving parts) take the car's shadow only when its
           line's word is DYNAMIC (sub_601420: the moving list is handed to a shadow with flag 0x10000000, set by that
           word alone in sub_5DFD30; the showroom's scene has the bits 0x40000 and 0x80000 it also asks for). */
        if (part->recv_mobile && !sh->spec.dynamic_mode) continue;
        if (part->overlay && part->overlay != g_showroom_state) continue;
        if (g_car_only && (part->scene || part->overlay)) continue;
        if (!part->scene && (lod_d2 < part->lod_in * part->lod_in || lod_d2 >= part->lod_out * part->lod_out)) continue;
        memcpy(mv, g_room_mv, sizeof(mv));
        if (!part->scene) {
            float off[3];
            room_car_offset(off);
            gfx_mat_translate(mv, off[0], off[1], off[2]);
            showroom_tilt(part, mv);
        }
        shader_modelview(mv);
        gfx_bind_vertices(part->vbo);
        shader_arrays(part_rmat(part), 0);
        gfx_bind_indices(part->ibo);
        gfx_draw_indexed(0, part->icount);
        nd++;
        nt += (unsigned)part->icount / 3;
    }
    shader_unbind();
    gfx_cull(0);
    gfx_bind_vertices(0);
    gfx_bind_indices(0);
    shadows_count(0, nd, nt);
}

/* The car's place in the turntable's frame: its own coordinates recentred on its tyres, set on the floor, plus the
   showroom's move of the car (Miscellaneous, both buttons dragged) brought into the frame the table turns. */
static void room_car_offset(float off[3]) {
    float a = -(g_yaw + 180.0f) * 0.017453293f, s = sinf(a), c = cosf(a);
    off[0] = -g_cx + g_room_move[0] * c + g_room_move[2] * s;
    off[1] = g_floor_lift;
    off[2] = -g_cz - g_room_move[0] * s + g_room_move[2] * c;
}

/* The sky's buckets of the showroom's view (spec_ciel 2.3). The showroom is drawn by the engine's own view drawing,
   as the race's view is (the spinner's widget sub_500C90 calls sub_5E91B0, then sub_5EAF70 and sub_5EAB50 for each
   view, which asks sub_6017A0 for the eight buckets): its parts whose material has 0x100 come first, bucket 0 then the
   blended bucket 1, without the depth test (D3DRS_ZENABLE 0, so writing no depth), between planes of 1 m and 10 000 m
   whatever the view's ClipPlanes; the view's planes and its depth test come back for bucket 2 on. SSTR's showroom
   (Shift_Street\Vview.scn, ClipPlanes 850 m) has its SKY dome 309 to 1,336 m away: cut at the view's far plane, the
   menu's picture showed through its horizon (Clear=False leaves the colour the page drew). Nothing without a sky
   part (the game's showroom has none). */
static void room_sky_buckets(DrawCache *dc, float lod_d2) {
    float far0 = glview_scene_far_plane(), proj[16];
    int i;
    for (i = 0; i < g_part_count && !part_rmat(&g_parts[i])->sky; i++) {
    }
    if (i == g_part_count) return;
    gfx_depth_test(0);
    gfx_depth_write(0);
    glview_scene_far(10000.0f);
    glview_projection_planes(1.0f, 10000.0f, proj);
    shader_projection(proj);
    draw_pass(1, 1, dc, lod_d2, 0);
    gfx_blend(1);
    draw_pass(0, 1, dc, lod_d2, 0);
    cache_end(dc);
    glview_scene_far(far0);
    glview_projection(proj);
    shader_projection(proj);
    gfx_depth_test(1);
    gfx_depth_write(1);
    gfx_blend(0);
    g_cur_mv = g_room_mv;
    g_ffp_loaded = 0;
    gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
}

static float g_test_yaw = -1.0f;

void spin_test_yaw(float deg) {
    g_test_yaw = deg;
}

/* The showroom (cv 0) or the menu themes' car (spin_car_view: the car alone over what the page drew, the camera the
   theme's). */
static int room_draw(float x, float y, float w, float h, const SpinCarView *cv) {
    float dist, elev, look;
    int shadow;
    use_player();
    /* "spinyaw=DEG" (test word, the showroom's pictures): the turntable held at that angle. */
    if (g_test_yaw >= 0.0f) g_yaw = g_test_yaw;
    else if (cv && !cv->auto_turn) g_yaw = cv->yaw;
    g_tick_show = ++g_tick;
    if (g_variant == VARIANT_RACE && g_tick - g_tick_car > SPIN_SWAP_TICKS) {
        switch_variant(VARIANT_SPINNER);
    }
    if (g_car_count <= 0 || w < 8.0f || h < 8.0f) {
        return 0;
    }
    /* The game's showroom camera (sub_4D5F70, spec_interface_restante 5.2): on a sphere of 5 m (flt_73C254, which
       Miscellaneous lets the right drag change) about the point 0.5 m above the car's origin, at the elevation the
       left drag gives (asin(-1/5) to start: 1.5 m up, 4.9 m off, 11.5 degrees down), the field and planes of the first
       view of vview.scn. */
    dist = cv && cv->dist > 0.0f ? cv->dist : g_room_dist;
    elev = cv && cv->has_elev ? cv->elev : g_turn.elev;
    look = cv ? cv->height : 0.5f;
    g_car_only = cv != 0;
    /* The car's shadow map first (a pass of its own, then back to the picture). */
    shadow = room_shadow_map(dist * dist);
    /* The showroom's view is the world's (~Tone Mapping: glview_world): over the page (2) unless its scene has a sky
       that fills it; the themes' car alone over the page keeps the page's picture under it, drawn as before. */
    if (!cv) {
        int i;
        for (i = 0; i < g_part_count && !part_rmat(&g_parts[i])->sky; i++) {
        }
        glview_world(i < g_part_count ? 1 : 2, x, y, w, h);
    }
    glview_begin_scene(x, y, w, h, &g_view);
    gfx_mat_identity(g_room_mv);
    gfx_mat_translate(g_room_mv, 0, 0, -dist);
    gfx_mat_rotate(g_room_mv, -elev * 57.29578f, 1, 0, 0);
    gfx_mat_translate(g_room_mv, 0, -(g_floor_lift + look), 0);
    /* gMotor data is left-handed (D3D); mirror Z so liveries and numbers read the right way. */
    gfx_mat_scale(g_room_mv, 1.0f, 1.0f, -1.0f);
    gfx_basic_light(g_view.light_dir, g_room_mv);
    {
        RFrame rf;
        /* The scene's light setter makes its direction a unit vector (sub_5EE5C0, called by the SCN's Light reader
           sub_5DEA20): the materials' block (c14, pixel c2) holds it so. SSTR's showroom writes Dir=(-0.326, -0.326,
           0.186), of length 0.50. */
        const float *l = g_view.light_dir;
        float n = sqrtf(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]);
        int k;
        memset(&rf, 0, sizeof(rf));
        memcpy(rf.view, g_room_mv, sizeof(rf.view));
        glview_projection(rf.proj);
        for (k = 0; k < 3; k++) {
            rf.sun_dir[k] = n > 1e-6f ? -l[k] / n : 0.0f;
            rf.ambient[k] = g_view.ambient[k];
            rf.sun_color[k] = g_view.light_color[k];
        }
        shader_frame(&rf);
    }
    gfx_mat_rotate(g_room_mv, g_yaw, 0, 1, 0);
    gfx_mat_rotate(g_room_mv, 180.0f, 0, 1, 0);
    g_cur_mv = g_room_mv;
    /* The showroom's plane: its spinner GEN's ReflectPlane (spec_scene_reflets 5.2: the car and the scene's Reflect
       meshes seen under the floor). */
    g_reflect_on = cv ? 0 : g_m->rplane_on;
    if (g_reflect_on) reflect_setup(g_room_mv, g_m->rplane);
    g_ffp_loaded = 0;
    gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
    gfx_blend(0);
    gfx_depth_write(1);
    {
        DrawCache dc;
        cache_reset(&dc);
        if (!cv) room_sky_buckets(&dc, dist * dist);
        /* Opaque parts with the game's "<" depth test: of two surfaces laid on the same vertices (the grey TEMP patch
           on the NSC hood over its body), the one drawn first stays (spec_shaders 6.3). */
        gfx_depth_func(GFX_LESS);
        draw_pass(1, 0, &dc, dist * dist, 0);
        /* The blended parts keep the game's "<" (spec_materiaux_textures 7); draw_pass sets the depth write of each. */
        gfx_blend(1);
        gfx_depth_write(0);
        /* The shadows come at the start of the last bucket (spec_ombres 6.6). */
        shadow = 0; /* showroom floor shadow disabled (desynced silhouette) */
        draw_pass(0, 0, &dc, dist * dist, shadow ? 1 : 0);
        if (shadow) {
            cache_end(&dc);
            room_shadow_pass(dist * dist);
            cache_reset(&dc);
            g_cur_mv = g_room_mv;
            g_ffp_loaded = 0;
            gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
            gfx_blend(1);
            gfx_depth_write(0);
            /* The blended parts keep the game's "<" (spec_materiaux_textures 7). */
            gfx_depth_func(GFX_LESS);
            draw_pass(0, 0, &dc, dist * dist, 2);
        }
        gfx_depth_func(GFX_LEQUAL);
        cache_end(&dc);
    }
    gfx_depth_write(1);
    gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    g_ffp_loaded = 0;
    glview_end_scene();
    if (!cv) glview_world(0, 0, 0, 0, 0);
    shadows_debug_overlay();
    g_reflect_on = 0;
    g_car_only = 0;
    if (cv && !cv->auto_turn) {
        g_turn.frame = 0;
        return 1;
    }
    {
        /* No pointer turned the showroom this frame (the Vita's touch gestures, ~Touch Gestures 1): the game's own turn
           with nothing held (spin_showroom_turn: 0.5 rad/s its way, the yaw kept from car to car), timed by the clock
           rather than by the frame, as the game times it. */
        static uint64_t clock_us;
        uint64_t now = thread_now_us();
        float dt = clock_us ? (float)(now - clock_us) / 1000000.0f : 0.0f;
        clock_us = now;
        if (!g_turn.frame) spin_showroom_turn(0, 0, 0, g_turn.last_x, g_room_last_y, dt);
    }
    g_turn.frame = 0;
    if (g_yaw > 360.0f) {
        g_yaw -= 360.0f;
    }
    if (g_yaw < 0.0f) {
        g_yaw += 360.0f;
    }
    return 1;
}

int spin_draw(float x, float y, float w, float h) {
    return room_draw(x, y, w, h, 0);
}

int spin_car_view(float x, float y, float w, float h, const SpinCarView *cv) {
    SpinCarView def;
    if (!cv) {
        memset(&def, 0, sizeof(def));
        def.auto_turn = 1;
        def.height = 0.5f;
        cv = &def;
    }
    return room_draw(x, y, w, h, cv);
}

float spin_car_yaw(void) {
    return g_yaw;
}

void spin_showroom_turn(int held, int right, int misc, int x, int y, float dt) {
    float turn = 0.0f;
    int dy = y - g_room_last_y;
    g_turn.game = 1;
    g_turn.frame = 1;
    /* The camera at each frame (sub_4D5F70), with the pointer's y since the last frame. With the player file's
       Miscellaneous (dword_75599C; 0 in the game's files, no widget sets it): both buttons held move the car 0.0075 per
       unit (x across, y away), the right one alone the camera's distance 0.025 per unit (dragged up: further), held
       between 0.5 and 20 m. Otherwise the left drag tilts the camera 0.0055 rad per unit, held between straight down
       and atan2(0.25, distance); with Miscellaneous it goes all the way round, kept within one turn either way. */
    if (right && held && misc) {
        g_room_move[0] += 0.0075f * (float)(x - g_turn.last_x);
        g_room_move[2] -= 0.0075f * (float)dy;
    } else if (right && !held && misc) {
        g_room_dist -= 0.025f * (float)dy;
        if (g_room_dist < 0.5f) g_room_dist = 0.5f;
        if (g_room_dist > 20.0f) g_room_dist = 20.0f;
    } else if (held) {
        g_turn.elev -= (float)dy * 0.0055f;
        if (misc) {
            while (g_turn.elev > 6.2831855f) g_turn.elev -= 6.2831855f;
            while (g_turn.elev < -6.2831855f) g_turn.elev += 6.2831855f;
        } else {
            float lim = atan2f(0.25f, g_room_dist);
            if (g_turn.elev < -1.5707964f) g_turn.elev = -1.5707964f;
            else if (g_turn.elev > lim) g_turn.elev = lim;
        }
    }
    g_room_last_y = y;
    g_turn.acc += dt;
    if (held) {
        /* Dragged: the speed of the pointer's x since its last sample, every 0.01 s at least. */
        if (g_turn.acc > 0.01f) {
            g_turn.vel = (float)(x - g_turn.last_x) / g_turn.acc * 0.5f;
            turn = g_turn.vel * 0.0003f;
        }
    } else {
        /* Let go: the speed fades with the frame's time, the car turning on at 0.5 rad/s its way. */
        float d = dt < 0.0f ? 0.0f : dt > 0.05f ? 0.05f : dt, old = g_turn.vel;
        g_turn.vel *= 1.0f - d;
        if (g_turn.vel == 0.0f && old != 0.0f) g_turn.vel = old;
        turn = 0.0003f * g_turn.vel;
        if (g_turn.vel > 0.0f) turn += 0.5f * d;
        else if (g_turn.vel < 0.0f) turn -= 0.5f * d;
    }
    if (g_turn.acc > 0.01f) {
        g_turn.acc = 0.0f;
        g_turn.last_x = x;
        g_turn.last_y = y;
    }
    /* The game's yaw goes down by turn (sub_4CD250): a drag to the right lowers it. Its orientation (sub_5C7EC0: local z
       to (sin yaw, 0, cos yaw)) then turns the side the camera sees to the right, with the pointer (spec_pc_video
       9.8.10); in the port's view (gfx_mat_rotate about y, then z mirrored) a lower g_yaw does the same: the port's
       angle (degrees) follows the game's. */
    g_yaw -= turn * 57.29578f;
}

float spin_ground_lift(void) {
    /* The AI is placed with the player's model under a twin (physics_body). */
    if (g_m->twin && g_models[0]) return g_models[0]->floor_lift;
    return g_floor_lift;
}

/* An opponent model of the player's GEN (twin) answers with the player's model, as the AI read it before. */
static int physics_body(int body) {
    return body >= 1 && body <= BODY_MODELS && g_models[body] && g_models[body]->twin ? 0 : body;
}

/* The model spin_use_body(id) would select, without selecting it: the steps read the bodies' geometry while the main
   thread draws with its current model (simthread.h). */
static const SpinModel *body_model(int id) {
    if (id < 1 || id > BODY_MODELS || !g_models[id] || g_models[id]->part_count <= 0) return g_models[0];
    return g_models[id];
}

float spin_front_z(int body) {
    return body_model(physics_body(body))->front_z;
}

/* The wheel's centre the physics reads: a race model's tyre instance's origin (wheel_centre), another model's measure. */
static void wheel_centre_of(const SpinModel *m, int c, float out[3]) {
    const float *g = m->variant == VARIANT_RACE ? m->wheel_centre[c] : m->wheel_geom[c];
    out[0] = g[0];
    out[1] = g[1];
    out[2] = g[2];
}

int spin_wheel_geom(int corner, float center[3], float *radius) {
    use_player();
    if (corner < 0 || corner > 3 || !g_wheel_found[corner]) {
        return 0;
    }
    wheel_centre_of(g_m, corner, center);
    *radius = g_wheel_geom[corner][3];
    return 1;
}

int spin_wheel_shape(int corner, float *half_width, float *nut) {
    use_player();
    if (corner < 0 || corner > 3 || !g_wheel_found[corner]) return 0;
    *half_width = g_m->wheel_hw[corner];
    *nut = g_m->wheel_nut[corner];
    return 1;
}

int spin_body_wheel_shape(int body, int corner, float *half_width, float *nut) {
    const SpinModel *m = body_model(physics_body(body));
    if (corner < 0 || corner > 3 || !m->wheel_found[corner]) return 0;
    *half_width = m->wheel_hw[corner];
    *nut = m->wheel_nut[corner];
    return 1;
}

static void wheel_transform(float m[16], const SpinWheels *wheels, int corner) {
    int c = (corner - 1) & 3;
    /* The game places the centred tyre instance, and its spindle, at the wheel (sub_588E20, sub_588D50): the wheel's
       centre (wheel_centre) and its move; the turn about that centre. */
    const float *g = g_m->wheel_centre[c];
    if (!wheels || !g_wheel_found[c]) {
        return;
    }
    gfx_mat_translate(m, g[0] + wheels->offset[c][0], g[1] + wheels->offset[c][1], g[2] + wheels->offset[c][2]);
    if (wheels->full) {
        /* The full physics' wheel (sub_588E20): the wheel body's orientation in the car (its axle, the carrier's up made
           square to it), camber, toe and steering together; the spindle the same without the spin. */
        const float *x = wheels->axle[c], *u = wheels->up[c];
        float ax[3], ay[3], az[3], n = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]), d;
        if (n > 1e-6f) {
            float r[16];
            int k;
            for (k = 0; k < 3; k++) ax[k] = x[k] / n;
            d = u[0] * ax[0] + u[1] * ax[1] + u[2] * ax[2];
            for (k = 0; k < 3; k++) ay[k] = u[k] - d * ax[k];
            n = sqrtf(ay[0] * ay[0] + ay[1] * ay[1] + ay[2] * ay[2]);
            if (n > 1e-6f) {
                for (k = 0; k < 3; k++) ay[k] /= n;
                az[0] = ax[1] * ay[2] - ax[2] * ay[1];
                az[1] = ax[2] * ay[0] - ax[0] * ay[2];
                az[2] = ax[0] * ay[1] - ax[1] * ay[0];
                r[0] = ax[0], r[1] = ax[1], r[2] = ax[2], r[3] = 0;
                r[4] = ay[0], r[5] = ay[1], r[6] = ay[2], r[7] = 0;
                r[8] = az[0], r[9] = az[1], r[10] = az[2], r[11] = 0;
                r[12] = 0, r[13] = 0, r[14] = 0, r[15] = 1;
                gfx_mat_mul(m, m, r);
            } else {
                gfx_mat_rotate(m, wheels->steer[c] * 57.2957795f, 0, 1, 0);
            }
        } else {
            gfx_mat_rotate(m, wheels->steer[c] * 57.2957795f, 0, 1, 0);
        }
    } else {
        gfx_mat_rotate(m, wheels->steer[c] * 57.2957795f, 0, 1, 0);
        /* ~Hub Damage (port choice): a moved hub's camber, on a car drawn without the full physics (its toe is in steer). */
        if (wheels->hub_fold && wheels->hub_cam[c] != 0.0f) gfx_mat_rotate(m, wheels->hub_cam[c] * 57.2957795f, 0, 0, 1);
    }
    if (corner <= 4) {
        gfx_mat_rotate(m, -wheels->roll[c] * 57.2957795f, 1, 0, 0);
    }
    /* (the part's layout to its instance's pose, SpinPart.lay, applied after) */
    gfx_mat_translate(m, -g[0], -g[1], -g[2]);
}

/* The image the game asks of a lamp (spec_phares 5.2, sub_58D890): head glows 1 lit, brake glows 2 braking, else 1
   with the headlights (the tail lights), reverse 1 in reverse, rain light 1 lit (its blinking: weather_fx.c). It sets
   the lamp's counter (sub_5D0950: an image past the playback order changes nothing) and the file shown is the entry
   of the order at the counter (spec_objets_etat 6). */
static int light_image(const SpinPart *part) {
    int head = g_draw_ghost ? g_ghost_head : g_state.headlights;
    switch (part->light) {
    case LIGHT_HEAD:
        return head ? 1 : 0;
    case LIGHT_BRAKE:
        return (g_draw_ghost ? g_ghost_brake : g_state.brake) > 0.025f ? 2 : head ? 1 : 0;
    case LIGHT_REVERSE:
        return (g_draw_ghost ? g_ghost_reverse : g_state.reverse) ? 1 : 0;
    case LIGHT_RAIN:
        return (g_draw_ghost ? g_ghost_rain : g_state.rain_light) ? 1 : 0;
    default:
        return 0;
    }
}

/* A lamp without a counter (no room for its clock): the file of its image, the one it has without the brake when the
   material lacks it. */
static int light_frame(const SpinPart *part) {
    int n = part->frame_count;
    int f = 0, head = g_draw_ghost ? g_ghost_head : g_state.headlights;
    if (g_draw_ghost) {
        if (part->light == LIGHT_BRAKE) f = g_ghost_brake > 0.025f ? 2 : head ? 1 : 0;
        else if (part->light == LIGHT_HEAD) f = head ? 1 : 0;
        else if (part->light == LIGHT_RAIN) f = g_ghost_rain ? 1 : 0;
        else if (part->light == LIGHT_REVERSE) f = g_ghost_reverse ? 1 : 0;
        else return 0;
        if (f >= n) f = part->light == LIGHT_BRAKE && head && n > 1 ? 1 : 0;
        return f;
    }
    switch (part->light) {
    case LIGHT_HEAD:
        f = head ? 1 : 0;
        break;
    case LIGHT_BRAKE:
        f = g_state.brake > 0.025f ? 2 : head ? 1 : 0;
        if (f >= n) f = head && n > 1 ? 1 : 0;
        break;
    case LIGHT_REVERSE:
        f = g_state.reverse ? 1 : 0;
        break;
    case LIGHT_RAIN:
        /* Image 1 lit, 0 off; the blinking is the caller's (weather_fx.c, spec_meteo 4.5). */
        f = g_state.rain_light ? 1 : 0;
        break;
    default:
        break;
    }
    if (f >= n) f = 0;
    return f < 0 ? 0 : f;
}

static float disc_glow(int corner) {
    float lo = g_glow_range[corner][0], hi = g_glow_range[corner][1];
    float t = g_draw_ghost ? g_ghost_brake_temp[corner] : g_state.brake_temp[corner];
    float a = (t - lo) / (hi > lo ? hi - lo : 1.0f);
    if (g_draw_ghost ? g_ghost_glow_on : g_state.glow_set) a = g_draw_ghost ? g_ghost_glow[corner] : g_state.glow[corner];
    return a < 0 ? 0 : a > 1 ? 1 : a;
}

/* ---- the headlights' beams on the cars (spec_phares 6.4; lights.c) ----
   The parts a view draws are kept, with their model-view, while a beam may light cars (Headlights On Cars and a Dyn
   projector on): the beams' pass draws again, with the projection, those of the other cars inside each beam. A
   receiver is a mesh the engine draws, as in the game; its car is never lit by its own beam. */
typedef struct Receiver {
    SpinModel *model;
    int part;
    unsigned tex;
    int car;
    float c[3], r;   /* world sphere of the mesh */
    PartRuns runs;
    float mv[16];
    int shadow;      /* a ShadowReceiver mesh (not of bucket 4): the shadows' pass draws it too (spin_shadow_receive) */
    unsigned vbo;    /* the buffer it was drawn from: the model's, or its car's (dented, pulled) */
    int own;         /* drawn as seen from its own cockpit (the view's car: its inside around the eye) */
} Receiver;
static Receiver *g_recv;
static int g_recv_n, g_recv_cap, g_recv_on;
static int g_draw_id;
static int g_draw_mirror_pass;
/* The world sphere of the part being sent (spin_draw_car), -1 radius: none. */
static float g_part_wc[3], g_part_wr = -1.0f;
/* The car being drawn (spin_draw_car): each wheel's image band (spec_objets_etat 2.1: 0 under 16 rad/s, 1 under 64,
   2 beyond; -1 leaves the images as they are) and each wheel's TREAD image. */
static int g_spin_band[4] = {-1, -1, -1, -1}, g_spin_tread[4];

void spin_set_draw_id(int id) {
    g_draw_id = id;
}

void spin_set_draw_mirror(int on) {
    g_draw_mirror_pass = on ? 1 : 0;
}

/* spec_circuits 11 (sub_5D1350, sub_5D0950): an animated part's state for the car being drawn, its copy made from the
   part's load state the first time that car is drawn with the model; the view it last stepped in and the warning state
   put on it (-1 none yet). 0 when no room. */
typedef struct CarAnim {
    TexAnim ta;
    unsigned view;
    int8_t applied;
} CarAnim;

static CarAnim *car_anim(const SpinPart *part) {
    SpinModel *m = g_m;
    int slot = g_draw_id + 2, s, p;
    if (part->anim_at < 0 || part->anim_at >= m->anim_parts) return 0;
    if (slot < 0) slot = 0;
    if (slot >= m->anim_slots) {
        int slots = slot + 1 > 2 * m->anim_slots ? slot + 1 : 2 * m->anim_slots;
        CarAnim *a = realloc(m->anim, (size_t)slots * (size_t)m->anim_parts * sizeof(CarAnim));
        if (!a) return 0;
        for (s = m->anim_slots; s < slots; s++) {
            for (p = 0; p < m->part_count; p++) {
                const SpinPart *q = &m->parts[p];
                CarAnim *c;
                if (q->anim_at < 0 || q->anim_at >= m->anim_parts) continue;
                c = &a[(size_t)s * (size_t)m->anim_parts + (size_t)q->anim_at];
                c->ta = q->ta;
                c->view = 0;
                c->applied = -1;
            }
        }
        m->anim = a;
        m->anim_slots = slots;
    }
    return &m->anim[(size_t)slot * (size_t)m->anim_parts + (size_t)part->anim_at];
}

void spin_receivers_begin(int on) {
    g_recv_n = 0;
    g_recv_on = on;
}

void spin_receivers_end(void) {
    g_recv_n = 0;
    g_recv_on = 0;
}

static void receiver_add(SpinPart *part, unsigned tex, const PartRuns *runs) {
    Receiver *it;
    if (!g_recv_on || g_part_wr < 0.0f) return;
    if (g_recv_n >= g_recv_cap) {
        int cap = g_recv_cap ? g_recv_cap * 2 : 256;
        Receiver *grown = realloc(g_recv, sizeof(Receiver) * (size_t)cap);
        if (!grown) return;
        g_recv = grown;
        g_recv_cap = cap;
    }
    it = &g_recv[g_recv_n++];
    it->model = g_m;
    it->part = (int)(part - g_parts);
    it->tex = tex;
    it->car = g_draw_id;
    it->vbo = part->vbo;
    memcpy(it->c, g_part_wc, sizeof(it->c));
    it->r = g_part_wr;
    it->runs = *runs;
    memcpy(it->mv, g_cur_mv, sizeof(it->mv));
    it->shadow = part->recv && part_rmat(part)->bucket != 4;
    it->own = g_view_mode == SPIN_VIEW_COCKPIT;
}

/* The cars' receivers of a shadow (spec_ombres 6.2: the moveable receivers, whole and without the fixed receivers'
   tests): the receiving parts drawn in this view whose sphere reaches the shadow's volume, with its program. */
void spin_shadow_receive(const ShadowProj *p) {
    SpinModel *was = g_m;
    GfxShadowParams sp = p->sp;
    unsigned nd = 0, nt = 0;
    int i, k, bound = 0;
    sp.dir[3] = 0.0f;
    for (i = 0; i < g_recv_n; i++) {
        const Receiver *it = &g_recv[i];
        SpinPart *part;
        if (!it->shadow || it->car == p->owner_car || shadows_sphere_out(p, it->c, it->r)) continue;
        g_m = it->model;
        part = &g_parts[it->part];
        if (!it->vbo) continue;
        if (!bound) {
            if (!shader_shadow_bind(p->blot, p->blur, p->map, p->blot_tex, &sp)) break;
            bound = 1;
        }
        shader_modelview(it->mv);
        gfx_bind_vertices(it->vbo);
        shader_arrays(part_rmat(part), 0);
        gfx_bind_indices(part->ibo);
        if (it->runs.n <= 0) {
            gfx_draw_indexed(0, part->icount);
            nd++;
            nt += (unsigned)part->icount / 3;
        } else {
            for (k = 0; k < it->runs.n; k++) {
                gfx_draw_indexed(it->runs.first[k], it->runs.count[k]);
                nd++;
                nt += (unsigned)it->runs.count[k] / 3;
            }
        }
    }
    g_m = was;
    shadows_count(0, nd, nt);
}

/* A body's shadow (body 0 or less: the player's model), as shadows.c takes it: its line's values with the blot's
   texture, its mesh's sphere in the car's space. */
int spin_body_shadow(int body, ShadowSpec *spec, float centre[3], float *radius) {
    const SpinModel *m = body <= 0 ? g_models[0] : body_model(body);
    if (!m || m->variant != VARIANT_RACE || !m->shadow.valid) return 0;
    *spec = m->shadow.spec;
    memcpy(centre, m->shadow.c, 3 * sizeof(float));
    *radius = m->shadow.r;
    return 1;
}

/* Whether a car's mesh is in a beam's list (spec_phares 6.4). The game makes a projector's list again every 0.1033 s
   at most, from the spheres of the meshes then; here the answer is taken for a mesh when the beam's lists are made
   again (lights.c, LightsBeam.epoch) or, for a mesh first drawn later in that stretch, against the volume the beam had
   then, and kept until the next time. A table by (beam, car, mesh), emptied when it fills. */
typedef struct RecvSeen {
    int beam, car, part;
    unsigned epoch;
    int in;
} RecvSeen;
#define RECV_SEEN 8192
static RecvSeen *g_recv_seen;
static int g_recv_seen_n;

static int receiver_listed(const LightsBeam *lb, const Receiver *it) {
    unsigned h = ((unsigned)(lb->car + 2) * 2654435761u) ^ ((unsigned)(it->car + 2) * 40503u) ^ ((unsigned)it->part * 2246822519u);
    int probes;
    if (!lb->epoch) return !lights_sphere_out_then(lb, it->c, it->r);
    if (!g_recv_seen) {
        g_recv_seen = malloc(sizeof(RecvSeen) * RECV_SEEN);
        if (!g_recv_seen) return !lights_sphere_out_then(lb, it->c, it->r);
        memset(g_recv_seen, 0, sizeof(RecvSeen) * RECV_SEEN);
        g_recv_seen_n = 0;
    }
    if (g_recv_seen_n > RECV_SEEN * 3 / 4) {
        memset(g_recv_seen, 0, sizeof(RecvSeen) * RECV_SEEN);
        g_recv_seen_n = 0;
    }
    for (probes = 0; probes < RECV_SEEN; probes++) {
        RecvSeen *e = &g_recv_seen[(h + (unsigned)probes) & (RECV_SEEN - 1)];
        if (!e->epoch) {
            g_recv_seen_n++;
            e->beam = lb->car;
            e->car = it->car;
            e->part = it->part;
        } else if (e->beam != lb->car || e->car != it->car || e->part != it->part) {
            continue;
        } else if (e->epoch == lb->epoch) {
            return e->in;
        }
        e->epoch = lb->epoch;
        e->in = !lights_sphere_out_then(lb, it->c, it->r);
        return e->in;
    }
    return !lights_sphere_out_then(lb, it->c, it->r);
}

void spin_project(const LightsBeam *lb, unsigned *draws, unsigned *tris) {
    SpinModel *was = g_m;
    unsigned nd = 0, nt = 0;
    int i, k;
    *draws = *tris = 0;
    for (i = 0; i < g_recv_n; i++) {
        const Receiver *it = &g_recv[i];
        SpinPart *part;
        const RMat *r;
        GfxProjParams pp;
        if (it->car == lb->car || !receiver_listed(lb, it)) continue;
        g_m = it->model;
        part = &g_parts[it->part];
        if (!it->vbo) continue;
        r = part_rmat(part);
        pp = lb->pp;
        pp.ref = r->test ? r->ref : 0.0f;
        pp.alpha = r->amb[3];
        /* a car's surface: the wet look's rule for a car under the beam as a light (~Rain Car Shelter) */
        pp.car = 1.0f;
        /* The part's specular map (the beam as a light's gloss, shader_proj_bind). The inside of a car takes no gloss:
           a cockpit's part (an instance shown in the cockpit view only), and every part of the car the view is in (its
           wheel, its dashboard, around the eye). Its body hides it from the lamps of the others, but the beams have no
           shadows: their light reaches it through the body, which the gloss would show as a sheen. */
        {
            const SpinInstance *in = part->instance >= 0 ? &g_inst[part->instance] : 0;
            int gloss = !it->own && (!in || (in->show & SHOW_OUTSIDE));
            if (!shader_proj_bind(r, it->tex, part->mat >= 0 ? g_mats[part->mat].tex[RS_SPEC] : 0, gloss, lb->tex, &pp)) continue;
        }
        gfx_cull(r->cull);
        lights_receiver_blend(lb, r->blend);
        shader_modelview(it->mv);
        gfx_bind_vertices(it->vbo);
        shader_arrays(r, 0);
        gfx_bind_indices(part->ibo);
        if (it->runs.n <= 0) {
            gfx_draw_indexed(0, part->icount);
            nd++;
            nt += (unsigned)part->icount / 3;
        } else {
            for (k = 0; k < it->runs.n; k++) {
                gfx_draw_indexed(it->runs.first[k], it->runs.count[k]);
                nd++;
                nt += (unsigned)it->runs.count[k] / 3;
            }
        }
    }
    g_m = was;
    *draws = nd;
    *tris = nt;
}

/* A body's HEADLIGHT projector (body 0 or less: the player's model), as the beams take it. */
int spin_body_projector(int body, LightsProjector *out) {
    const SpinModel *m = body <= 0 ? g_models[0] : body_model(body);
    const SpinProjector *p;
    memset(out, 0, sizeof(*out));
    if (!m) return 0;
    p = &m->proj;
    if (!p->valid || !p->tex) return 0;
    out->valid = 1;
    memcpy(out->pos, p->pos, sizeof(out->pos));
    memcpy(out->dir, p->dir, sizeof(out->dir));
    out->radius = p->radius;
    out->offset = p->offset;
    out->lod_out = p->lod_out;
    out->dyn = p->dyn;
    out->fixed = p->paired ? -1 : p->active;
    out->src = p->src_blend;
    out->dst = p->dst_blend;
    out->tex = p->tex;
    out->tex_w = p->tex_w;
    out->tex_h = p->tex_h;
    memcpy(out->head, p->head, sizeof(out->head));
    memcpy(out->tail, p->tail, sizeof(out->tail));
    out->head_mesh = p->head_mesh;
    out->tail_mesh = p->tail_mesh;
    out->stencil = p->stencil;
    memcpy(out->colour, p->colour, sizeof(out->colour));
    out->floor = -m->floor_lift;
    return 1;
}

/* g7: the wiper (0 left, 1 "fight", 2 rear; 3 on a wiper file's blade of the port's only) a part turns with, -1 for
   none. */
static int part_wiper(const SpinPart *part) {
    int k;
    if (part->instance < 0) return -1;
    dv_roles();
    for (k = 0; k < WSLOTS; k++) {
        if (g_m->disp_role[DR_WIPER0 + k] == part->instance) return g_m->wiper_pivot_ok[k] ? k : -1;
    }
    return -1;
}

/* A wiper's placement now (car space, column-major): its turn about its axis through its pivot, after its piece's own
   move (the wiper file's Move=, Turn=). */
static void wiper_matrix(int w, float m[16]) {
    const float *pv = g_m->wiper_pivot[w];
    gfx_mat_identity(m);
    gfx_mat_translate(m, pv[0], pv[1], pv[2]);
    gfx_mat_rotate(m, g_m->wiper[w].cur * 57.2957795f, g_m->wiper_axis[w][0], g_m->wiper_axis[w][1], g_m->wiper_axis[w][2]);
    gfx_mat_translate(m, -pv[0], -pv[1], -pv[2]);
    if (g_m->wiper_pm_on[w]) {
        float t[16];
        gfx_mat_mul(t, m, g_m->wiper_pm[w]);
        memcpy(m, t, sizeof(t));
    }
}

/* Scale on the LOD distances of the next car drawn (Garage Detail for a car parked at its garage). */
static float g_lod_scale = 1.0f;

void spin_set_lod_scale(float scale) {
    g_lod_scale = scale > 0.01f ? scale : 1.0f;
}

/* The pit crew holds or put down one of the car's wheels (SpinWheels.carry). */
static int wheels_carried(const SpinWheels *w) {
    return w->carry_n[0] > 0 || w->carry_n[1] > 0 || w->carry_n[2] > 0 || w->carry_n[3] > 0;
}

void spin_draw_car(const float pos[3], const float rot[9], const SpinWheels *wheels, int ghost) {
    static const SpinWheels parked;
    float m[16], car_mv[16], part_mv[16];
    int lit;
    DrawCache dc;
    float steer_deg;
    /* LOD (spec_perf 3.2): each mesh is drawn when LODIn m < d <= LODOut m, d from the camera to the centre of
       the mesh's bounding sphere, m the view's multiplier (track_lod_bias) times the car's scale. eye_l is the
       camera in the car's frame; lod_on 0 keeps the near meshes (the driver's own cockpit). */
    float eye_l[3] = {0, 0, 0}, lod_bias = 1.0f;
    int lod_on = 0;
    int no_wheel, car_visible;
    float car_c[3];
    int saved_view;
    int i, k, pass, lit_on;
    uint64_t cp_t0 = prof_now(), cp_ts;
    if (!ghost) use_player();
    if (!wheels) {
        wheels = &parked;
    }
    if (g_car_count <= 0) {
        return;
    }
    if (ghost && (glview_compat_flags() & GLVIEW_TEST_NOCARS)) {
        g_cam_valid = 0;
        return;
    }
    saved_view = g_view_mode;
    g_draw_ghost = ghost;
    g_ref_kind = (!ghost || g_focus_cockpit) && g_piece_only < 0 ? OCCL_OWN : OCCL_CAR;
    if (g_piece_only >= 0) {
        /* A piece knocked off, seen as any object on the track. */
        g_view_mode = SPIN_VIEW_OUTSIDE;
    } else if (ghost && !g_focus_cockpit) {
        g_view_mode = SPIN_VIEW_OUTSIDE;
    } else if (ghost) {
        g_view_mode = SPIN_VIEW_COCKPIT;
    } else {
        g_tick_car = ++g_tick;
        if (g_variant != VARIANT_RACE && g_tick - g_tick_show > SPIN_SWAP_TICKS) {
            switch_variant(VARIANT_RACE);
        }
    }
    {
        /* Steering wheel: s * R / 2 degrees, R the local controller's "Steering Wheel Range" for every car, s the
           driver's steering (the player's input, an AI's steering command). PLR "Steering Wheel": 1 holds it straight
           and 2 hides it, only for the player's own car seen from its cockpit (spec_vue 5.1). */
        int mode = ghost || g_state.ai_driven ? 0 : (int)settings_value("Steering Wheel", 0.0f);
        float range = ghost ? settings_value("Steering Wheel Range", 270.0f) : g_state.wheel_range;
        float s = ghost ? g_ghost_steer : g_state.steer;
        /* The frame's animated parts (wheel, arms, suspension) of a car 400 m or more from the camera on the ground are
           left as they were (sub_58D890, spec_cameras 5.1.4): its wheel keeps its last angle. */
        {
            static float kept[136];
            int slot = g_draw_id + 2;
            if (slot >= 0 && slot < (int)(sizeof(kept) / sizeof(kept[0]))) {
                float dx = g_cam_eye[0] - pos[0], dz = g_cam_eye[2] - pos[2];
                if (g_cam_valid && g_piece_only < 0 && dx * dx + dz * dz >= 160000.0f) s = kept[slot];
                else if (g_piece_only < 0) kept[slot] = s;
            }
        }
        /* g7: the player's car in its cockpit mode, in the rear view too (the game's rule runs once a frame). */
        int in_cockpit = g_view_mode == SPIN_VIEW_COCKPIT || (!ghost && g_dv_mode == 1);
        if (!(range > 0)) range = 270.0f;
        steer_deg = in_cockpit && mode == 1 ? 0.0f : s * range * 0.5f;
        no_wheel = in_cockpit && mode == 2;
    }
    {
        /* spec_objets_etat 2 (sub_588A70): each wheel's band of spin. An AI car changes it only within 400 m of the
           camera on the ground; a piece knocked off, or a car without spins given, keeps its images. */
        float dx = g_cam_eye[0] - pos[0], dz = g_cam_eye[2] - pos[2];
        int keep = !wheels->spin_set || g_piece_only >= 0 ||
                   (wheels->spin_gate && g_cam_valid && dx * dx + dz * dz >= 160000.0f);
        for (i = 0; i < 4; i++) {
            float w = fabsf(wheels->spin[i]);
            g_spin_band[i] = keep ? -1 : w >= 64.0f ? 2 : w >= 16.0f ? 1 : 0;
        }
        memcpy(g_spin_tread, wheels->tread, sizeof(g_spin_tread));
    }
    /* g7: the watched car's display mode and view (spec_retros_cockpit 3). */
    if (g_dv_mode >= 0) dv_compute(g_dv_mode, g_dv_rear);
    lit = gfx_basic_lit();
    {
        float c[3];
        rot_apply(rot, (const float[3]){g_cx, g_cy, g_cz}, c);
        for (i = 0; i < 3; i++) c[i] += pos[i];
        /* The beam is the scene's (lights.c), not the car's: the car itself is tested as any other. */
        car_visible = sphere_visible(c, g_radius + 0.5f);
        /* The cars' cover map (~Rain Car Shelter): only the main view reads it, at what it shows; an opponent (or a piece)
           neither in its sight nor over anything in it gives it nothing (track_car_cover_seen). */
        if (g_caster == 2 && car_visible && (ghost || g_piece_only >= 0) && !track_car_cover_seen(c, g_radius + 0.5f)) car_visible = 0;
        /* Its panels come off lie where they fell, maybe far from it (~Soft Pieces, soft_detach). */
        if (!car_visible && soft_loose_visible()) car_visible = 1;
        /* only its wheels in its pit crew's hands (an AI car not among the cars drawn, ~AI Pit Crews) */
        if (wheels && wheels->carry_only) car_visible = 0;
        memcpy(car_c, c, sizeof(car_c));
        /* The driver's own cockpit stays on the near LOD. A chase camera can sit past LODOut of those meshes. */
        if (g_cam_valid && (ghost || g_view_mode != SPIN_VIEW_COCKPIT)) {
            float dx = g_cam_eye[0] - pos[0], dy = g_cam_eye[1] - pos[1], dz = g_cam_eye[2] - pos[2];
            eye_l[0] = rot[0] * dx + rot[1] * dy + rot[2] * dz;
            eye_l[1] = rot[3] * dx + rot[4] * dy + rot[5] * dz;
            eye_l[2] = rot[6] * dx + rot[7] * dy + rot[8] * dz;
            lod_bias = track_lod_bias() / (g_lod_scale * g_lod_scale);
            lod_on = 1;
        }
        g_lod_scale = 1.0f;
    }
    /* spec_circuits 11.4: whether its suspension is pulled in this draw. */
    susp_begin(pos, wheels);
    /* An opponent outside the camera frustum still walked every part. The mirror uses its own frustum. Its wheels in its
       pit crew's hands (SpinWheels.carry) are tested at their own places below. */
    if ((ghost || g_piece_only >= 0) && !car_visible && !(g_piece_only < 0 && wheels && wheels_carried(wheels))) {
        g_view_mode = saved_view;
        g_draw_ghost = 0;
        g_cam_valid = 0;
        g_dv_mode = -1;
        return;
    }
    m[0] = rot[0]; m[1] = rot[1]; m[2] = rot[2]; m[3] = 0;
    m[4] = rot[3]; m[5] = rot[4]; m[6] = rot[5]; m[7] = 0;
    m[8] = rot[6]; m[9] = rot[7]; m[10] = rot[8]; m[11] = 0;
    m[12] = pos[0]; m[13] = pos[1]; m[14] = pos[2]; m[15] = 1;
    /* The car's model-view: the scene's view (track.c) times its placement. */
    gfx_mat_mul(car_mv, track_view_mv(), m);
    g_cur_mv = car_mv;
    {
        /* The scene's plane (spec_scene_reflets 5.2): a car's GEN puts it in the track's scene. */
        const float *pl = race_reflect_plane();
        g_reflect_on = pl != 0;
        if (pl) reflect_setup(track_view_mv(), pl);
    }
    g_ffp_loaded = 0;
    g_car_drop = 0;
    g_car_tests = ~0u;
    if (ghost && occl_view_on() && car_box()) {
        /* Occlusion (port, occl.h): an opponent whose box cannot give a pixel. Its parts are then only counted (and
           handed to the emulator's reference picture). Else, what can still leave out one of its small parts (those of
           one piece): the view's test when the car is not wholly inside, the pixel centres' when it is far enough for
           a part 4 cm thick to fit in a pixel. Near and inside, such parts are drawn without a look. */
        OcclXf x;
        int inside = 0;
        occl_xf(&x, car_mv);
        g_car_drop = occl_test_box(&x, g_m->occ_c, g_m->occ_e, 0, &inside);
        g_car_tests = occl_piece_tests(&x, g_m->occ_c, g_m->occ_e, 0.02f, 0, inside);
    }
    gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
    cache_reset(&dc);
    if (omni_live() > 0 && g_light_pick_cap > g_inst_count && g_car_lights_cap > g_inst_count) {
        /* The scene's omni lights (spec_eclairage 2.2): each instance's list is made, in this view, from the sphere of
           the last of its meshes in view that asks for them (GMT flag 0x4000000), and all its meshes are drawn with it;
           the meshes in view are those the passes below draw (LOD, the view's planes). Parts outside an instance: one
           list for all of them (slot inst_count). */
        int *pick = g_light_pick;
        for (k = 0; k <= g_inst_count; k++) pick[k] = -1;
        for (i = 0; i < g_part_count; i++) {
            SpinPart *part = &g_parts[i];
            int slot = part->instance >= 0 && part->instance < g_inst_count ? part->instance : g_inst_count;
            if (!part->omni || part->scene || part->omni_r <= 0.0f) continue;
            if (g_piece_only >= 0 && (part->instance < 0 || !inst_in_piece(part->instance, g_piece_only))) continue;
            if (!car_visible || part_hidden(part)) continue;
            if (lod_on) {
                float bx = eye_l[0] - part->lod_c[0], by = eye_l[1] - part->lod_c[1], bz = eye_l[2] - part->lod_c[2];
                float d2 = (bx * bx + by * by + bz * bz) * lod_bias;
                if (d2 <= part->lod_in * part->lod_in || d2 > part->lod_out * part->lod_out) continue;
            } else if (part->lod_in > 0.0f) {
                continue;
            }
            {
                float wc[3];
                rot_apply(rot, part->omni_c, wc);
                for (k = 0; k < 3; k++) wc[k] += pos[k];
                if (!sphere_visible(wc, part->omni_r)) continue;
            }
            pick[slot] = i;
        }
        for (k = 0; k <= g_inst_count; k++) {
            float wc[3];
            int j;
            g_car_lights[k].n = 0;
            if (pick[k] < 0) continue;
            rot_apply(rot, g_parts[pick[k]].omni_c, wc);
            for (j = 0; j < 3; j++) wc[j] += pos[j];
            omni_list_for(wc, g_parts[pick[k]].omni_r, &g_car_lights[k]);
        }
        g_car_lit = 1;
    } else {
        g_car_lit = 0;
    }
    g_cp.calls++;
    g_cp.prep += prof_now() - cp_t0;
    /* ~Lit Instruments (lit_class): this car's instruments lit from behind while its headlights are on (the game's
       switch, or the steward's), as dark as the view's light is (shader_backlight). */
    lit_on = shader_backlight() > 0.0f && (g_draw_ghost ? g_ghost_head : g_state.headlights) && g_piece_only < 0;
    if (!ghost && g_piece_only < 0) {
        /* The log: the player's car's backlight when it comes on, goes off or moves by a tenth. */
        static float said = -1.0f;
        float now = lit_on ? shader_backlight() : 0.0f;
        if ((now > 0.0f) != (said > 0.0f) || fabsf(now - said) >= 0.1f) {
            char line[96];
            said = now;
            snprintf(line, sizeof(line), "lit instruments: backlight %.2f (headlights %d)", (double)now, g_state.headlights);
            glview_log(line);
        }
    }
    /* Its materials are a car's (~Rain Car Shelter: the rain on what its body covers, shader_car_draw); its own rain
       (~Rain Car Wetness). */
    shader_car_draw(1);
    rain_car_bind(pos, rot);
    for (pass = 1; pass >= 0; pass--) {
        /* Opaque parts with the game's "<" depth test: of two surfaces laid on the same vertices (the grey TEMP patch
           on the NSC hood over its body), the one drawn first stays (spec_shaders 6.3). The blended parts too
           (spec_materiaux_textures 7); they write the depth in bucket 4 only (part_out, spin_draw_blended). */
        if (pass) {
            gfx_blend(0);
            gfx_depth_write(1);
            gfx_depth_func(GFX_LESS);
        } else {
            gfx_blend(1);
            gfx_depth_write(0);
            gfx_depth_func(GFX_LESS);
        }
        for (i = 0; i < g_part_count; i++) {
            SpinPart *part = &g_parts[i];
            int steering = 0, wiper, pulled = 0;
            /* The port's animated pit crew (SpinWheels.carry): this tyre's places in the crew's hands or on the ground
               are culled and given their LOD at their own place, not the car's (the car may be far: the men carry the
               new wheels out before it comes); self_ok: the tyre on the car itself passes the car's tests. */
            int carry_part = g_piece_only < 0 && wheels && part->corner >= 1 && part->corner <= 4 && wheels->carry_n[(part->corner - 1) & 3] > 0;
            int self_ok = 1, carry_ok[2] = {0, 0};
            unsigned tex = part->tex, keep_vbo;
            float alpha = 1.0f;
            g_part_entry = -1;
            int bright = 0;
            if (part->scene || part_opaque(part) != pass) {
                continue;
            }
            /* "nocpt" (vita3k.txt, tests): an opponent's COCKPIT instance is not drawn. */
            if (ghost && part->instance >= 0 && (glview_compat_flags() & GLVIEW_TEST_NOCPT) &&
                strcasecmp(g_inst[part->instance].name, "COCKPIT") == 0) {
                continue;
            }
            if (g_piece_only >= 0) {
                /* A piece drawn alone: its instance's meshes and its children's, unmoved on it. */
                if (!car_visible || part->instance < 0 || !inst_in_piece(part->instance, g_piece_only) || part_hidden(part)) continue;
            } else if (part_hidden(part) || (!car_visible && !carry_part)) {
                continue;
            } else if (!car_visible) {
                self_ok = 0;
            } else if (part->instance >= 0 && g_inst[part->instance].steering) {
                if (no_wheel) continue;
                steering = g_steer_pivot_found && steer_deg != 0.0f;
            } else if (part->instance >= 0 && g_inst[part->instance].arms && !g_watched) {
                /* The game shows the driver's arms on the watched car only (their CATSTEER animation is not read). */
                continue;
            }
            /* As a receiver of the beams (spin_project): the world sphere of the mesh, else the car's. */
            g_part_wr = g_radius + 0.5f;
            memcpy(g_part_wc, car_c, sizeof(g_part_wc));
            /* GEN LODIn/LODOut, per mesh, from the centre of its mesh or of the mesh it continues (spec_perf 3.2). */
            {
                if (lod_on) {
                    float bx = eye_l[0] - part->lod_c[0], by = eye_l[1] - part->lod_c[1], bz = eye_l[2] - part->lod_c[2];
                    float d2 = (bx * bx + by * by + bz * bz) * lod_bias;
                    if (d2 <= part->lod_in * part->lod_in || d2 > part->lod_out * part->lod_out) {
                        if (!carry_part) continue;
                        self_ok = 0;
                    }
                } else if (part->lod_in > 0.0f) {
                    if (!carry_part) continue;
                    self_ok = 0;
                }
                /* Then the planes of the view, mesh by mesh, on its bounding sphere (spec_perf 3.2); a wheel, a
                   steering wheel or a dented panel may have moved a little from where the sphere was taken. */
                if (part->mesh_r > 0.0f) {
                    float wc[3], reach = part->mesh_r;
                    rot_apply(rot, part->mesh_c, wc);
                    for (k = 0; k < 3; k++) wc[k] += pos[k];
                    if (part->corner || steering) reach += 0.5f;
                    reach += part_dent_grow(part);
                    if (self_ok && !sphere_visible(wc, reach)) {
                        /* A Reflect part out of the view is still tested by its reflected sphere (sub_5D3750). */
                        const float *pl = g_reflect_on && part->reflect ? race_reflect_plane() : 0;
                        float rc[3], d = 0.0f;
                        if (pl) {
                            d = 2.0f * (pl[0] * wc[0] + pl[1] * wc[1] + pl[2] * wc[2] + pl[3]);
                            for (k = 0; k < 3; k++) rc[k] = wc[k] - d * pl[k];
                        }
                        if (!pl || !sphere_visible(rc, reach)) {
                            glview_count(GLC_CULLED, 1);
                            if (!carry_part) continue;
                            self_ok = 0;
                        }
                    }
                    memcpy(g_part_wc, wc, sizeof(g_part_wc));
                    g_part_wr = reach;
                }
                if (part->omni_r > 0.0f) {
                    /* For the beams, the mesh's own sphere, the file's (spec_phares 6.4, as the scene's). */
                    rot_apply(rot, part->omni_c, g_part_wc);
                    for (k = 0; k < 3; k++) g_part_wc[k] += pos[k];
                    /* A wheel or a steering wheel turns about its place: the sphere taken at rest, half a metre more. */
                    g_part_wr = part->omni_r + (part->corner || steering ? 0.5f : 0.0f);
                }
            }
            if (carry_part) {
                /* each place of the tyre: the GEN's LODIn / LODOut and the view's planes there */
                int cc = (part->corner - 1) & 3, k2, any = 0;
                for (k2 = 0; k2 < wheels->carry_n[cc] && k2 < 2; k2++) {
                    const float *o = wheels->carry[cc][k2];
                    float lc[3], mc[3];
                    for (k = 0; k < 3; k++) {
                        lc[k] = o[k] * part->lod_c[0] + o[4 + k] * part->lod_c[1] + o[8 + k] * part->lod_c[2] + o[12 + k];
                        mc[k] = o[k] * part->mesh_c[0] + o[4 + k] * part->mesh_c[1] + o[8 + k] * part->mesh_c[2] + o[12 + k];
                    }
                    if (lod_on) {
                        float bx = g_cam_eye[0] - lc[0], by = g_cam_eye[1] - lc[1], bz = g_cam_eye[2] - lc[2];
                        float d2 = (bx * bx + by * by + bz * bz) * lod_bias;
                        if (d2 <= part->lod_in * part->lod_in || d2 > part->lod_out * part->lod_out) continue;
                    } else if (part->lod_in > 0.0f) {
                        continue;
                    }
                    if (part->mesh_r > 0.0f && !sphere_visible(mc, part->mesh_r + 0.5f)) continue;
                    carry_ok[k2] = 1;
                    any = 1;
                }
                if (!self_ok && !any) continue;
            }
            cp_ts = prof_now();
            if (part->ta.clock >= 0 && part->frame_count > 0) {
                /* spec_circuits 11: WARNINGLIGHT (sub_58D890: on, image 1 then played; off, image 0 then stopped; the
                   car's warning byte, the safety car's "leading") and the animated maps; a step at each view, each car
                   with its own counter (car_anim; the model's own state when no copy could be made). */
                CarAnim *ca = car_anim(part);
                TexAnim *ta = ca ? &ca->ta : &part->ta;
                unsigned *seen = ca ? &ca->view : &part->ta_view;
                int8_t *applied = ca ? &ca->applied : &part->ta_applied;
                int f;
                if (part->light == LIGHT_WARN) {
                    int warn = g_draw_ghost ? g_ghost_warn : g_state.warning;
                    if (warn != *applied) {
                        *applied = (int8_t)warn;
                        texanim_image(ta, warn ? 1 : 0);
                        if (warn) texanim_play(ta);
                        else texanim_stop(ta);
                    }
                }
                if (part->light && part->light != LIGHT_WARN) {
                    int k = light_image(part);
                    if (k != *applied) {
                        *applied = (int8_t)k;
                        texanim_image(ta, k);
                    }
                }
                if (part->spin_img && part->corner >= 1 && part->corner <= 4 && g_spin_band[part->corner - 1] >= 0) {
                    /* spec_objets_etat 2.1: when its wheel's band (or the compound) changes, the image of the band, then
                       on a TREAD material that of the compound; an image past the playback order changes nothing. */
                    int band = g_spin_band[part->corner - 1], tread = g_spin_tread[part->corner - 1];
                    int want = part->spin_img == 2 ? band + 3 * (1 + (tread & 3)) : band;
                    if (want != *applied) {
                        *applied = (int8_t)want;
                        texanim_image(ta, band);
                        if (part->spin_img == 2) texanim_image(ta, tread);
                    }
                }
                if (*seen != track_view_serial()) {
                    *seen = track_view_serial();
                    texanim_drawn(ta);
                }
                if (ta->off) continue;
                f = texanim_file(ta);
                g_part_entry = texanim_entry(ta);
                if (f >= 0 && f < part->frame_count && *part_frame(part, f)) tex = *part_frame(part, f);
            } else if (part->light && part->frame_count > 0) {
                /* Only the image changes (spec_phares 5.1): the lamp keeps its material's own light (emissive 1 on the
                   installed glows), as the game draws it. */
                int f = light_frame(part);
                if (*part_frame(part, f)) tex = *part_frame(part, f);
            } else if (part->bf_n > 0) {
                /* BACKFIRE: the image of the car's animation (an image the material has, spec_effets 7.2). */
                int f = g_draw_ghost ? g_ghost_backfire : g_state.backfire;
                if (f >= 0 && f < part->bf_n && g_m->bf_tex[part->bf_at + f]) tex = g_m->bf_tex[part->bf_at + f];
            } else if (part->dash) {
                int f = cockpit_frame(part->dash);
                if (f >= 0) {
                    if (f >= 0 && f < part->frame_count && *part_frame(part, f)) tex = *part_frame(part, f);
                    bright = f > 0;
                } else {
                    unsigned own = cockpit_texture(part->dash, tex);
                    bright = own != tex && cockpit_is_mirror(part->dash);
                    tex = own;
                }
            }
            {
                int tex_set = 0;
                const char *tex_from = "base";
                if (ghost && g_ghost_on && g_ghost_set && part->generic >= 0 && !part->light && !part->dash &&
                    livery_on_base(g_ghost_set, part->generic)) {
                    int slot = part->generic;
                    if (!g_ghost_set->got[slot]) {
                        g_ghost_set->tex[slot] = livery_tex(g_ghost_set, slot);
                        g_ghost_set->got[slot] = 1;
                    }
                    if (g_ghost_set->tex[slot]) { tex = g_ghost_set->tex[slot]; tex_set = 1; tex_from = "set"; }
                    if (g_watched) {
                        unsigned hd = hd_livery_tex(slot);
                        if (hd) { tex = hd; tex_set = 1; tex_from = "hd"; }
                    }
                }
                if (ghost) {
                    static const void *bp_set[3000];
                    static int bp_inst[3000];
                    static int bp_generic[3000];
                    static int bp_set_count[256];
                    static const void *bp_set_ids[256];
                    static int bp_sets = 0;
                    static int bp_total = 0;
                    int bp_seen = 0;
                    int bp_k;
                    const void *bp_key = (const void *)g_ghost_set;
                    int bp_si = -1;
                    for (bp_k = 0; bp_k < bp_sets; bp_k++) {
                        if (bp_set_ids[bp_k] == bp_key) { bp_si = bp_k; break; }
                    }
                    if (bp_si < 0 && bp_sets < 256) { bp_si = bp_sets; bp_set_ids[bp_sets] = bp_key; bp_set_count[bp_sets] = 0; bp_sets++; }
                    for (bp_k = 0; bp_k < bp_total; bp_k++) {
                        if (bp_set[bp_k] == bp_key && bp_inst[bp_k] == part->instance && bp_generic[bp_k] == part->generic) { bp_seen = 1; break; }
                    }
                    if (!bp_seen && bp_total < 3000 && (bp_si < 0 || bp_set_count[bp_si] < 80)) {
                        const char *pname = "?";
                        const char *sig = (g_ghost_set && g_ghost_set->sig[0]) ? g_ghost_set->sig : "";
                        char _ll[384];
                        char _ul[256];
                        if (part->instance >= 0 && part->instance < g_inst_count && g_inst[part->instance].name[0])
                            pname = g_inst[part->instance].name;
                        snprintf(_ll, sizeof(_ll), "spin: part sig=%s inst=%d name=%s generic=%d light=%d dash=%d lod=%.2f mesh_r=%.3f tex_set=%d tex=%u tex_from=%s",
                                 sig, part->instance, pname, part->generic, part->light, part->dash, (double)part->lod_in, (double)part->mesh_r, tex_set, (unsigned)tex, tex_from);
                        glview_log(_ll);
                        if (part->uv4 && part->vcount > 0) {
                            float umin = part->uv4[0];
                            float umax = part->uv4[0];
                            float vmin = part->uv4[1];
                            float vmax = part->uv4[1];
                            int uv_outside = 0;
                            int vi;
                            for (vi = 0; vi < part->vcount; vi++) {
                                float uu = part->uv4[(size_t)vi * 8 + 0];
                                float vv = part->uv4[(size_t)vi * 8 + 1];
                                if (uu < umin) umin = uu;
                                if (uu > umax) umax = uu;
                                if (vv < vmin) vmin = vv;
                                if (vv > vmax) vmax = vv;
                                if (uu < 0.0f || uu > 1.0f || vv < 0.0f || vv > 1.0f) uv_outside = 1;
                            }
                            snprintf(_ul, sizeof(_ul), "spin: uv sig=%s inst=%d name=%s nv=%d u=%.3f..%.3f v=%.3f..%.3f outside=%d",
                                     sig, part->instance, pname, part->vcount, (double)umin, (double)umax, (double)vmin, (double)vmax, uv_outside);
                        } else {
                            snprintf(_ul, sizeof(_ul), "spin: uv sig=%s inst=%d name=%s nv=0 u=0.000..0.000 v=0.000..0.000 outside=-1",
                                     sig, part->instance, pname);
                        }
                        glview_log(_ul);
                        if (bp_si >= 0) bp_set_count[bp_si]++;
                        bp_set[bp_total] = bp_key;
                        bp_inst[bp_total] = part->instance;
                        bp_generic[bp_total] = part->generic;
                        bp_total++;
                    }
                }
            }
            if (part->disc > 0) {
                alpha = disc_glow(part->disc - 1);
                if (alpha <= 0.004f) {
                    continue;
                }
                bright = 1;
            }
            if (lit_on && part->lit && !bright) bright = part->lit;
            g_cp.state += prof_now() - cp_ts;
            if (!pass && !tex) {
                continue;
            }
            if (!pass) {
                cache_blend(&dc, part->src_blend, part->dst_blend);
            }
            if (lit) {
                cache_lighting(&dc, bright != SHADE_UNLIT);
            }
            /* Its instance's omni lights when its mesh asks for them (spec_eclairage 3.1). */
            g_part_lights = g_car_lit && part->omni ? &g_car_lights[part->instance >= 0 && part->instance < g_inst_count ? part->instance : g_inst_count] : 0;
            /* spec_circuits 11.4: a pulled suspension part is drawn from this car's block, made from its shape of now (its
               dents too); a part this car's dents moved (spec_deformation), from the car's own buffer. Its buffer is put
               back after the draw. */
            /* A half of a piece the air tore off (~Part Torn Off By The Air) shows its own panels, nothing else. */
            if (g_soft_which == SOFT_HALF && !(part->soft && soft_vbo(i))) continue;
            keep_vbo = part->vbo;
            if (part->susp && g_susp_live) {
                uint64_t t = prof_now();
                unsigned own = susp_vbo(part);
                if (own) {
                    part->vbo = own;
                    pulled = 1;
                }
                g_cp.susp += prof_now() - t;
            }
            if (!pulled && part->soft) {
                /* The port's soft piece (~Soft Pieces): from the car's own buffer of its lattice's shape. */
                unsigned own = soft_vbo(i);
                if (own) {
                    part->vbo = own;
                    pulled = 1;
                }
            }
            if (!pulled && part->dent) {
                unsigned own = dent_vbo(i);
                if (own) {
                    part->vbo = own;
                    pulled = 1;
                }
            }
            /* TEMP diagnostic: suspicious body/nose/wing parts selected for rendering (main+mirror). */
            {
                const char *pname2 = (part->instance >= 0 && part->instance < g_inst_count && g_inst[part->instance].name[0]) ? g_inst[part->instance].name : "?";
                int watch = 0;
                if (strstr(pname2, "NOSE") || strstr(pname2, "DEBRIS") || strstr(pname2, "FWING") || strstr(pname2, "RWING") || strstr(pname2, "BODY") || strstr(pname2, "SUSP")) watch = 1;
                if (watch) {
                    static int s_last_draw2 = -9999;
                    static int s_last_view2 = -1;
                    static int s_last_part2 = -1;
                    static int s_last_corner2 = -99;
                    if (g_draw_id != s_last_draw2 || g_draw_mirror_pass != s_last_view2 || i != s_last_part2 || part->corner != s_last_corner2) {
                        const char *xform2 = "car_mv";
                        int wiper_sel2 = part_wiper(part);
                        char _bl[512];
                        float bx2 = eye_l[0] - part->lod_c[0], by2 = eye_l[1] - part->lod_c[1], bz2 = eye_l[2] - part->lod_c[2];
                        float d2b = (bx2 * bx2 + by2 * by2 + bz2 * bz2) * lod_bias;
                        if (g_piece_only >= 0) xform2 = "piece_only/car_mv";
                        else if (wiper_sel2 >= 0) xform2 = "wiper";
                        else if (steering && part->steer_mesh) xform2 = "steer_rotate";
                        else if (steering && !part->steer_mesh) xform2 = "car_mv(steering_fixed)";
                        else if (part->corner) xform2 = "corner_branch";
                        s_last_draw2 = g_draw_id;
                        s_last_view2 = g_draw_mirror_pass;
                        s_last_part2 = i;
                        s_last_corner2 = part->corner;
                        {
                            unsigned _sv = (part->soft && soft_vbo(i)) ? soft_vbo(i) : 0;
                            unsigned _dv = (!part->soft && part->dent && dent_vbo(i)) ? dent_vbo(i) : 0;
                            const char *_vsrc = _sv ? "soft_vbo" : (_dv ? "dent_vbo" : "base_vbo");
                        {
                            int _gone = (part->instance >= 0) ? inst_gone(part->instance) : -1;
                            int _hidden = part_hidden(part) ? 1 : 0;
                            int _loose = (part->soft && soft_part_loose(part)) ? 1 : 0;
                            float _px=0,_py=0,_pz=0; int _posed=0;
                            if (part->instance >= 0 && part->instance < g_inst_count) { _posed=g_inst[part->instance].posed; _px=g_inst[part->instance].pivot[0]; _py=g_inst[part->instance].pivot[1]; _pz=g_inst[part->instance].pivot[2]; }
                        snprintf(_bl, sizeof(_bl),
                                 "spin: bodypart TEMP view=%s draw=%d model=%s gen=%s inst=%d name=%s mat=%d corner=%d is_wheel_mesh=%d steer_mesh=%d lod=%.2f..%.2f dist2=%.4f mesh_r=%.3f xform=%s susp=%d dent=%d soft=%d pulled=%d vsrc=%s partvbo=%u sv=%u dv=%u lay=%d posed=%d pivot=%.3f,%.3f,%.3f mesh_c=%.3f,%.3f,%.3f lod_c=%.3f,%.3f,%.3f mv_t=%.3f,%.3f,%.3f hidden=%d gone=%d loose=%d",
                                 g_draw_mirror_pass ? "mirror" : "main", g_draw_id,
                                 g_m->loaded[0] ? base_name_of(g_m->loaded) : (g_m->graphics[0] ? base_name_of(g_m->graphics) : "?"),
                                 g_m->genstring, part->instance, pname2, part->mat, part->corner, (int)part->is_wheel_mesh, (int)part->steer_mesh,
                                 (double)part->lod_in, (double)part->lod_out, (double)d2b, (double)part->mesh_r, xform2,
                                 (int)part->susp, (int)part->dent, (int)part->soft, pulled ? 1 : 0, _vsrc, (unsigned)part->vbo, _sv, _dv,
                                 (int)part->lay, _posed, (double)_px,(double)_py,(double)_pz,
                                 (double)part->mesh_c[0],(double)part->mesh_c[1],(double)part->mesh_c[2],
                                 (double)part->lod_c[0],(double)part->lod_c[1],(double)part->lod_c[2],
                                 (double)car_mv[12],(double)car_mv[13],(double)car_mv[14],
                                 _hidden, _gone, _loose);
                        }
                        }
                        glview_log(_bl);
                    }
                }
            }
            /* TEMP diagnostic: far-LOD non-corner parts actually selected for rendering (main+mirror). */
            if (part->corner == 0 && part->lod_in >= 25.0f) {
                static int s_last_draw = -9999;
                static int s_last_view = -1;
                static int s_last_part = -1;
                static int s_last_pulled = -1;
                int pulled_vbo = pulled ? 1 : 0;
                if (g_draw_id != s_last_draw || g_draw_mirror_pass != s_last_view || i != s_last_part || pulled_vbo != s_last_pulled) {
                    const char *pname = "?";
                    const char *xform = "car_mv";
                    int wiper_sel = part_wiper(part);
                    char _fl[512];
                    float bx = eye_l[0] - part->lod_c[0], by = eye_l[1] - part->lod_c[1], bz = eye_l[2] - part->lod_c[2];
                    float d2 = (bx * bx + by * by + bz * bz) * lod_bias;
                    if (g_piece_only >= 0) xform = "piece_only/car_mv";
                    else if (wiper_sel >= 0) xform = "wiper";
                    else if (steering && part->steer_mesh) xform = "steer_rotate";
                    else if (steering && !part->steer_mesh) xform = "car_mv(steering_fixed)";
                    s_last_draw = g_draw_id;
                    s_last_view = g_draw_mirror_pass;
                    s_last_part = i;
                    s_last_pulled = pulled_vbo;
                    if (part->instance >= 0 && part->instance < g_inst_count && g_inst[part->instance].name[0])
                        pname = g_inst[part->instance].name;
                    snprintf(_fl, sizeof(_fl),
                             "spin: farlod TEMP view=%s draw=%d model=%s gen=%s inst=%d name=%s mat=%d lod=%.2f..%.2f dist2=%.4f mesh_c=%.3f,%.3f,%.3f mesh_r=%.3f susp=%d dent=%d soft=%d vcount=%d pulled_vbo=%d xform=%s",
                             g_draw_mirror_pass ? "mirror" : "main", g_draw_id,
                             g_m->loaded[0] ? base_name_of(g_m->loaded) : (g_m->graphics[0] ? base_name_of(g_m->graphics) : "?"),
                             g_m->genstring, part->instance, pname, part->mat,
                             (double)part->lod_in, (double)part->lod_out, (double)d2,
                             (double)part->mesh_c[0], (double)part->mesh_c[1], (double)part->mesh_c[2], (double)part->mesh_r,
                             (int)part->susp, (int)part->dent, (int)part->soft, part->vcount, pulled_vbo, xform);
                    glview_log(_fl);
                }
            }
            if (g_piece_only >= 0) {
                part_out_r(part, tex, alpha, &dc, bright, pass);
            } else if ((wiper = part_wiper(part)) >= 0) {
                /* g7: a wiper at its angle, about its own y axis through its origin (spec_retros_cockpit 5); a wiper
                   file's piece moved or turned first (wiper_matrix's). */
                const float *pv = g_m->wiper_pivot[wiper];
                memcpy(part_mv, car_mv, sizeof(part_mv));
                gfx_mat_translate(part_mv, pv[0], pv[1], pv[2]);
                gfx_mat_rotate(part_mv, g_m->wiper[wiper].cur * 57.2957795f, g_m->wiper_axis[wiper][0], g_m->wiper_axis[wiper][1],
                               g_m->wiper_axis[wiper][2]);
                gfx_mat_translate(part_mv, -pv[0], -pv[1], -pv[2]);
                if (g_m->wiper_pm_on[wiper]) gfx_mat_mul(part_mv, part_mv, g_m->wiper_pm[wiper]);
                g_cur_mv = part_mv;
                part_out_r(part, tex, alpha, &dc, bright, pass);
                g_cur_mv = car_mv;
            } else if (steering) {
                /* Only the actual steering-wheel mesh turns about the pivot.  Wings, side skirts,
                   bodywork, or other meshes grouped under WHEEL stay fixed on the car. */
                if (!part->steer_mesh) {
                    if (part->lay) {
                        lay_mv(part_mv, car_mv, part);
                        g_cur_mv = part_mv;
                        part_out_r(part, tex, alpha, &dc, bright, pass);
                        g_cur_mv = car_mv;
                    } else {
                        g_cur_mv = car_mv;
                        part_out_r(part, tex, alpha, &dc, bright, pass);
                    }
                } else {
                    memcpy(part_mv, car_mv, sizeof(part_mv));
                    gfx_mat_translate(part_mv, g_steer_pivot[0], g_steer_pivot[1], g_steer_pivot[2]);
                    gfx_mat_rotate(part_mv, steer_deg, g_steer_axis[0], g_steer_axis[1], g_steer_axis[2]);
                    gfx_mat_translate(part_mv, -g_steer_pivot[0], -g_steer_pivot[1], -g_steer_pivot[2]);
                    lay_mv(part_mv, part_mv, part);
                    g_cur_mv = part_mv;
                    part_out_r(part, tex, alpha, &dc, bright, pass);
                    g_cur_mv = car_mv;
                }
            } else if (part->corner) {
                /* The port's animated pit crew (SpinWheels.carry: the player's car, an AI car with ~AI Pit Crews): a tyre
                   off its hub is not drawn there; it is drawn where the crew holds it or put it down, each place a
                   placement of the wheel's car-space vertices in the world (fixed in the world, not on the car that may
                   have left). */
                int cc = (part->corner - 1) & 3, k2;
                int carry = wheels && part->corner <= 4;
                if (self_ok && (!carry || !wheels->carry_hide[cc])) {
                    /* Only the wheel's own meshes (near its centre) take the wheel's move: a wing the model
                       groups under the WHEEL instance stays fixed on the car. A real F1 tyre/wheel/brake disc
                       has mesh_r <= 0.50f; anything else (or not a wheel mesh) must never rotate with the wheel,
                       at any LOD including mirrors. */
                    {
                        const float *wc = g_m->wheel_centre[cc];
                        float dx = part->mesh_c[0] - wc[0];
                        float dy = part->mesh_c[1] - wc[1];
                        float dz = part->mesh_c[2] - wc[2];
                        float d2 = dx * dx + dy * dy + dz * dz;
                        float limit2 = (part->lod_in > 0.0f) ? 0.16f : 0.49f;
                        int would_rotate = (part->is_wheel_mesh && part->mesh_r <= 0.50f && d2 <= limit2) ? 1 : 0;
                        /* TEMP diagnostic: any corner!=0 part (including misclassified is_wheel_mesh). */
                        if (part->corner != 0) {
                            static int s_last_draw = -9999;
                            static int s_last_view = -1;
                            static int s_last_part = -1;
                            static int s_last_applied = -1;
                            if (g_draw_id != s_last_draw || g_draw_mirror_pass != s_last_view || i != s_last_part || would_rotate != s_last_applied) {
                                const char *pname = "?";
                                char _wl[384];
                                s_last_draw = g_draw_id;
                                s_last_view = g_draw_mirror_pass;
                                s_last_part = i;
                                s_last_applied = would_rotate;
                                if (part->instance >= 0 && part->instance < g_inst_count && g_inst[part->instance].name[0])
                                    pname = g_inst[part->instance].name;
                                snprintf(_wl, sizeof(_wl),
                                         "spin: wheelpart TEMP view=%s draw=%d model=%s gen=%s inst=%d name=%s mat=%d corner=%d is_wheel_mesh=%d mesh_r=%.3f lod=%.2f..%.2f dist2=%.4f limit2=%.4f applied=%d",
                                         g_draw_mirror_pass ? "mirror" : "main", g_draw_id,
                                         g_m->loaded[0] ? base_name_of(g_m->loaded) : (g_m->graphics[0] ? base_name_of(g_m->graphics) : "?"),
                                         g_m->genstring, part->instance, pname, part->mat, part->corner, (int)part->is_wheel_mesh,
                                         (double)part->mesh_r, (double)part->lod_in, (double)part->lod_out, (double)d2, (double)limit2, would_rotate);
                                glview_log(_wl);
                            }
                        }
                        if (!would_rotate) {
                            g_cur_mv = car_mv;
                            part_out_r(part, tex, alpha, &dc, bright, pass);
                        } else {
                            memcpy(part_mv, car_mv, sizeof(part_mv));
                            wheel_transform(part_mv, wheels, part->corner);
                            lay_mv(part_mv, part_mv, part);
                            g_cur_mv = part_mv;
                            part_out_r(part, tex, alpha, &dc, bright, pass);
                            g_cur_mv = car_mv;
                        }
                    }
                }
                for (k2 = 0; carry && k2 < wheels->carry_n[cc] && k2 < 2; k2++) {
                    if (!carry_ok[k2]) continue;
                    gfx_mat_mul(part_mv, track_view_mv(), wheels->carry[cc][k2]);
                    g_cur_mv = part_mv;
                    part_out_r(part, tex, alpha, &dc, bright, pass);
                    g_cur_mv = car_mv;
                }
            } else if (part->lay) {
                lay_mv(part_mv, car_mv, part);
                g_cur_mv = part_mv;
                part_out_r(part, tex, alpha, &dc, bright, pass);
                g_cur_mv = car_mv;
            } else {
                part_out_r(part, tex, alpha, &dc, bright, pass);
            }
            if (pulled) part->vbo = keep_vbo;
        }
        /* ~Rain Wipers: the port's wipers with the opaque parts */
        if (pass && g_rain_bound && g_m->rg) rain_wipers_draw(car_mv, pos, &dc);
        /* the wiper tool's marks over the player's car (spin_wipers_marks) */
        if (pass && g_wt_marks_on) wt_marks_draw(car_mv, &dc);
    }
    g_part_lights = 0;
    g_part_entry = -1;
    if (g_rain_bound) rain_slot_bind(-1);
    shader_car_draw(0);
    /* With colour material on, a faded disc glow's colour would otherwise tint and fade the track's blended pass. */
    cache_end(&dc);
    g_part_wr = -1.0f;
    if (lit) {
        gfx_basic_lighting(1);
    }
    gfx_depth_write(1);
    gfx_blend(0);
    gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    gfx_basic_color(1, 1, 1, 1);
    g_view_mode = saved_view;
    g_dv_mode = -1;
    g_draw_ghost = 0;
    g_ref_kind = -1;
    g_car_drop = 0;
    g_car_tests = ~0u;
    g_cam_valid = 0;
    ffp_restore(track_view_mv());
    g_cur_mv = 0;
    g_reflect_on = 0;
    gfx_mark(0, -1);
}

/* A car's casters drawn into the shadow map opened by shadows.c (spec_ombres 1.4, 3.3), with the basic program, black:
   the shadow's own meshes, and the casting parts of the instance that holds the shadow and of its children that the
   main view draws now (same view mode, same LOD from the camera set as for spin_draw_car), each with its own
   placement (a wheel's). Both faces, no depth: the map's states are the caller's. */
void spin_shadow_draw_car(const float pos[3], const float rot[9], const SpinWheels *wheels, int ghost) {
    static const SpinWheels parked;
    const SpinModelShadow *sh;
    float m[16], car_mv[16], part_mv[16];
    float eye_l[3] = {0, 0, 0}, lod_bias = 1.0f;
    int lod_on = 0, saved_view, i;
    if (!ghost) use_player();
    if (!wheels) wheels = &parked;
    sh = &g_m->shadow;
    if (g_car_count <= 0 || !sh->valid) {
        g_cam_valid = 0;
        g_lod_scale = 1.0f;
        return;
    }
    saved_view = g_view_mode;
    g_draw_ghost = ghost;
    if (ghost && !g_focus_cockpit) g_view_mode = SPIN_VIEW_OUTSIDE;
    else if (ghost) g_view_mode = SPIN_VIEW_COCKPIT;
    if (g_cam_valid && (ghost || g_view_mode != SPIN_VIEW_COCKPIT)) {
        float dx = g_cam_eye[0] - pos[0], dy = g_cam_eye[1] - pos[1], dz = g_cam_eye[2] - pos[2];
        eye_l[0] = rot[0] * dx + rot[1] * dy + rot[2] * dz;
        eye_l[1] = rot[3] * dx + rot[4] * dy + rot[5] * dz;
        eye_l[2] = rot[6] * dx + rot[7] * dy + rot[8] * dz;
        lod_bias = track_lod_bias() / (g_lod_scale * g_lod_scale);
        lod_on = 1;
    }
    g_lod_scale = 1.0f;
    m[0] = rot[0]; m[1] = rot[1]; m[2] = rot[2]; m[3] = 0;
    m[4] = rot[3]; m[5] = rot[4]; m[6] = rot[5]; m[7] = 0;
    m[8] = rot[6]; m[9] = rot[7]; m[10] = rot[8]; m[11] = 0;
    m[12] = pos[0]; m[13] = pos[1]; m[14] = pos[2]; m[15] = 1;
    gfx_mat_mul(car_mv, shadows_light_view(), m);
    gfx_basic_arrays_off(GFX_ARR_NRM | GFX_ARR_UV | GFX_ARR_COL);
    gfx_basic_arrays_on(GFX_ARR_POS);
    gfx_basic_texture(0);
    gfx_basic_modelview(car_mv);
    for (i = 0; i < g_m->shobj_count; i++) {
        const SpinShadowMesh *s = &g_m->shobj[i];
        const SpinInstance *in = s->instance >= 0 ? &g_inst[s->instance] : 0;
        if (s->instance != sh->inst && !(in && in->parent == sh->inst)) continue;
        /* A child's shadow mesh goes with its instance (knocked off, not in this view); the top one's with the car. */
        if (in && s->instance != sh->inst && inst_off(s->instance)) continue;
        if (lod_on) {
            float bx = eye_l[0] - s->lod_c[0], by = eye_l[1] - s->lod_c[1], bz = eye_l[2] - s->lod_c[2];
            float d2 = (bx * bx + by * by + bz * bz) * lod_bias;
            if (d2 <= s->lod_in * s->lod_in || d2 > s->lod_out * s->lod_out) continue;
        } else if (s->lod_in > 0.0f) {
            continue;
        }
        gfx_bind_vertices(s->vbo);
        gfx_basic_pointers(12, 0, 3, -1, -1);
        gfx_bind_indices(s->ibo);
        gfx_draw_indexed(0, s->icount);
    }
    for (i = 0; i < g_part_count; i++) {
        SpinPart *part = &g_parts[i];
        const SpinInstance *in;
        if (!part->cast || part->scene || !part->vbo || part->instance < 0) continue;
        in = &g_inst[part->instance];
        if (part->instance != sh->inst && in->parent != sh->inst) continue;
        if (part_hidden(part) || (in->arms && !g_watched)) continue;
        if (lod_on) {
            float bx = eye_l[0] - part->lod_c[0], by = eye_l[1] - part->lod_c[1], bz = eye_l[2] - part->lod_c[2];
            float d2 = (bx * bx + by * by + bz * bz) * lod_bias;
            if (d2 <= part->lod_in * part->lod_in || d2 > part->lod_out * part->lod_out) continue;
        } else if (part->lod_in > 0.0f) {
            continue;
        }
        /* a wheel in the pit crew's hands (SpinWheels.carry) casts no shadow from its hub */
        if (wheels && part->corner >= 1 && part->corner <= 4 && wheels->carry_hide[part->corner - 1]) continue;
        if (part->corner) {
            const float *wc = g_m->wheel_centre[(part->corner - 1) & 3];
            float dx = part->mesh_c[0] - wc[0];
            float dy = part->mesh_c[1] - wc[1];
            float dz = part->mesh_c[2] - wc[2];
            float d2 = dx * dx + dy * dy + dz * dz;
            float limit2 = (part->lod_in > 0.0f) ? 0.16f : 0.49f;
            int would_rotate = (part->is_wheel_mesh && part->mesh_r <= 0.50f && d2 <= limit2) ? 1 : 0;
            /* TEMP diagnostic: any corner!=0 part in shadow path (including misclassified). */
            {
                static int s_last_draw = -9999;
                static int s_last_view = -1;
                static int s_last_part = -1;
                static int s_last_applied = -1;
                if (g_draw_id != s_last_draw || g_draw_mirror_pass != s_last_view || i != s_last_part || would_rotate != s_last_applied) {
                    const char *pname = "?";
                    char _wl[384];
                    s_last_draw = g_draw_id;
                    s_last_view = g_draw_mirror_pass;
                    s_last_part = i;
                    s_last_applied = would_rotate;
                    if (part->instance >= 0 && part->instance < g_inst_count && g_inst[part->instance].name[0])
                        pname = g_inst[part->instance].name;
                    snprintf(_wl, sizeof(_wl),
                             "spin: wheelpart TEMP shadow view=%s draw=%d model=%s gen=%s inst=%d name=%s mat=%d corner=%d is_wheel_mesh=%d mesh_r=%.3f lod=%.2f..%.2f dist2=%.4f limit2=%.4f applied=%d",
                             g_draw_mirror_pass ? "mirror" : "main", g_draw_id,
                             g_m->loaded[0] ? base_name_of(g_m->loaded) : (g_m->graphics[0] ? base_name_of(g_m->graphics) : "?"),
                             g_m->genstring, part->instance, pname, part->mat, part->corner, (int)part->is_wheel_mesh,
                             (double)part->mesh_r, (double)part->lod_in, (double)part->lod_out, (double)d2, (double)limit2, would_rotate);
                    glview_log(_wl);
                }
            }
            if (would_rotate) {
                memcpy(part_mv, car_mv, sizeof(part_mv));
                wheel_transform(part_mv, wheels, part->corner);
                lay_mv(part_mv, part_mv, part);
                gfx_basic_modelview(part_mv);
            } else {
                /* keep corner part fixed on car (same as main draw guard) */
                if (part->lay) {
                    lay_mv(part_mv, car_mv, part);
                    gfx_basic_modelview(part_mv);
                } else {
                    gfx_basic_modelview(car_mv);
                }
            }
        } else if (part->lay) {
            lay_mv(part_mv, car_mv, part);
            gfx_basic_modelview(part_mv);
        }
        /* A part this car's dents moved casts as it is (spec_deformation). */
        {
            unsigned _vb = part->vbo;
#define MIRROR_BASE_BODY_VBO 1
#define FAR_BASE_BODY_VBO 1
#if MIRROR_BASE_BODY_VBO || FAR_BASE_BODY_VBO
            /* Workaround: avoid soft/dent deformed VBO for non-wheel body parts in mirror/far cases. */
            if ((g_draw_mirror_pass || FAR_BASE_BODY_VBO) && part->corner == 0 && !part->steer_mesh && (part->soft || part->dent))
                _vb = part->vbo;
            else
#endif
                _vb = part->soft && soft_vbo(i) ? soft_vbo(i) : part->dent && dent_vbo(i) ? dent_vbo(i) : part->vbo;
            gfx_bind_vertices(_vb);
        }
        gfx_basic_pointers(rvert_stride(part_rmat(part)), 0, 3, -1, -1);
        gfx_bind_indices(part->ibo);
        gfx_draw_indexed(0, part->icount);
        if (part->corner || part->lay) gfx_basic_modelview(car_mv);
    }
    g_view_mode = saved_view;
    g_draw_ghost = 0;
    g_cam_valid = 0;
}

/* The frame a piece's object puts its instance's car-space vertices in: x -> pos + rot B (x - pivot) (its GMTs' own
   vertices turned by the object's axes, spec_circuits 4.9), as a car's pose (P, R). */
static int piece_frame(const SpinModel *m, int bit, const float pos[3], const float rot[9], float P[3], float R[9]) {
    const SpinInstance *in;
    int r, k, j;
    if (bit < 0 || bit >= PHYS_GONE_N || m->piece[bit].inst < 0) return 0;
    in = &m->inst[m->piece[bit].inst];
    for (k = 0; k < 3; k++) {
        for (r = 0; r < 3; r++) {
            float a = 0.0f;
            for (j = 0; j < 3; j++) a += rot[3 * j + r] * in->basis[3 * j + k];
            R[3 * k + r] = a;
        }
    }
    for (r = 0; r < 3; r++) P[r] = pos[r] - (R[r] * in->pivot[0] + R[3 + r] * in->pivot[1] + R[6 + r] * in->pivot[2]);
    return 1;
}

void spin_set_parts_gone(unsigned gone) {
    g_gone_mask = gone;
}

void spin_draw_piece(int bit, const float pos[3], const float rot[9], int ghost) {
    float P[3], R[9];
    if (!ghost) use_player();
    if (g_variant != VARIANT_RACE || g_car_count <= 0 || !piece_frame(g_m, bit, pos, rot, P, R)) {
        g_cam_valid = 0;
        return;
    }
    g_piece_only = bit;
    /* The port's soft piece (~Soft Pieces): its panels in its object's frame, once a frame. */
    soft_object_frame(bit, P, R, SOFT_OBJECT, 0);
    g_soft_which = SOFT_OBJECT;
    spin_draw_car(P, R, 0, ghost);
    g_soft_which = SOFT_CAR;
    g_piece_only = -1;
    if (g_m->sup_ok && !(g_m->sup_said >> bit & 1u)) {
        /* Port tool (log, once a model and piece): what rested only on the piece goes with its object. */
        char line[300];
        size_t n;
        int i, any = 0;
        n = (size_t)snprintf(line, sizeof(line), "supports: %s's object carries", g_inst[g_m->piece[bit].inst].name);
        for (i = 0; i < g_inst_count && n < sizeof(line); i++) {
            int half;
            if (inst_carrier_half(i, &half) != bit || half) continue;
            n += (size_t)snprintf(line + n, sizeof(line) - n, " %s", g_inst[i].name);
            any = 1;
        }
        if (any) {
            glview_log(line);
            g_m->sup_said |= 1u << bit;
        }
    }
}

/* ~Part Torn Off By The Air (port.h): a piece's half the air tore off (half 1 its low half along its length, 2 its high
   half, as physics.c cuts it) drawn where its own object is: the piece's frame about the half's middle (its object's
   origin, physics.c chunk_go), its own panels only. */
void spin_draw_chunk(int bit, int half, const float pos[3], const float rot[9], int ghost) {
    const SpinPiece *pc;
    SpinInstance *in;
    float P[3], R[9], keep[3];
    int k, ax;
    if (!ghost) use_player();
    if (g_variant != VARIANT_RACE || g_car_count <= 0 || bit < 4 || bit >= PHYS_GONE_N || (half != 1 && half != 2) || g_m->piece[bit].inst < 0) {
        g_cam_valid = 0;
        return;
    }
    pc = &g_m->piece[bit];
    in = &g_inst[pc->inst];
    /* The half's middle in the car's space at rest (the box of physics.c's halves: its pivot plus its box). */
    memcpy(keep, in->pivot, sizeof(keep));
    ax = pc->hi[0] - pc->lo[0] >= pc->hi[2] - pc->lo[2] ? 0 : 2;
    for (k = 0; k < 3; k++) {
        float lo = pc->lo[k], hi = pc->hi[k], mid = 0.5f * (lo + hi);
        if (k == ax) {
            if (half == 1) hi = mid;
            else lo = mid;
        }
        in->pivot[k] = keep[k] + 0.5f * (lo + hi);
    }
    k = piece_frame(g_m, bit, pos, rot, P, R);
    memcpy(in->pivot, keep, sizeof(keep));
    if (!k) {
        g_cam_valid = 0;
        return;
    }
    g_piece_only = bit;
    g_soft_which = SOFT_HALF;
    g_chunk_half = half;
    soft_object_frame(bit, P, R, SOFT_HALF, half);
    spin_draw_car(P, R, 0, ghost);
    g_chunk_half = 0;
    g_soft_which = SOFT_CAR;
    g_piece_only = -1;
}

int spin_piece_shadow(int body, int bit, ShadowSpec *spec, float centre[3], float *radius) {
    const SpinModel *m = body_model(body);
    const SpinPiece *pc;
    const SpinInstance *in;
    int k;
    if (bit < 0 || bit >= PHYS_GONE_N || m->variant != VARIANT_RACE || m->piece[bit].inst < 0) return 0;
    pc = &m->piece[bit];
    in = &m->inst[pc->inst];
    if (!in->has_cast) return 0;
    *spec = in->cast_spec;
    for (k = 0; k < 3; k++) centre[k] = 0.5f * (pc->lo[k] + pc->hi[k]);
    *radius = 0.5f * sqrtf((pc->hi[0] - pc->lo[0]) * (pc->hi[0] - pc->lo[0]) + (pc->hi[1] - pc->lo[1]) * (pc->hi[1] - pc->lo[1]) +
                           (pc->hi[2] - pc->lo[2]) * (pc->hi[2] - pc->lo[2]));
    return 1;
}

/* Its casters (the instance's casting parts and shadow meshes of LODIn 0) drawn into the map shadows.c has opened, at
   the piece's place. */
void spin_shadow_draw_piece(int body, int bit, const float pos[3], const float rot[9]) {
    SpinModel *was = g_m;
    float m[16], mv[16], P[3], R[9];
    int i, inst;
    g_m = (SpinModel *)body_model(body);
    if (g_m->variant != VARIANT_RACE || !piece_frame(g_m, bit, pos, rot, P, R)) {
        g_m = was;
        return;
    }
    inst = g_m->piece[bit].inst;
    m[0] = R[0]; m[1] = R[1]; m[2] = R[2]; m[3] = 0;
    m[4] = R[3]; m[5] = R[4]; m[6] = R[5]; m[7] = 0;
    m[8] = R[6]; m[9] = R[7]; m[10] = R[8]; m[11] = 0;
    m[12] = P[0]; m[13] = P[1]; m[14] = P[2]; m[15] = 1;
    gfx_mat_mul(mv, shadows_light_view(), m);
    gfx_basic_arrays_off(GFX_ARR_NRM | GFX_ARR_UV | GFX_ARR_COL);
    gfx_basic_arrays_on(GFX_ARR_POS);
    gfx_basic_texture(0);
    gfx_basic_modelview(mv);
    for (i = 0; i < g_m->shobj_count; i++) {
        const SpinShadowMesh *s = &g_m->shobj[i];
        if (s->instance != inst || s->lod_in > 0.0f) continue;
        gfx_bind_vertices(s->vbo);
        gfx_basic_pointers(12, 0, 3, -1, -1);
        gfx_bind_indices(s->ibo);
        gfx_draw_indexed(0, s->icount);
    }
    for (i = 0; i < g_part_count; i++) {
        const SpinPart *part = &g_parts[i];
        if (!part->cast || part->scene || !part->vbo || part->instance != inst || part->lod_in > 0.0f) continue;
        gfx_bind_vertices(part->vbo);
        gfx_basic_pointers(rvert_stride(part_rmat(part)), 0, 3, -1, -1);
        gfx_bind_indices(part->ibo);
        gfx_draw_indexed(0, part->icount);
    }
    g_m = was;
}

/* The pieces of a race model (physics.c, at a vehicle's load; sub_590CB0, sub_5A1630): those whose instance it has,
   each one's pivot, the DEBRIS each wheel's SuspIns names. The car's own model (an opponent twin of the player's
   included). */
int spin_part_model(int body, PhysPartModel *out) {
    const SpinModel *m = body_model(body);
    int i, b, n;
    memset(out, 0, sizeof(*out));
    for (b = 0; b < PHYS_GONE_N; b++) out->box[b][0][0] = 1.0f;
    if (m->variant != VARIANT_RACE || m->part_count <= 0) return 0;
    for (i = 0; i < m->inst_count; i++) {
        const SpinInstance *in = &m->inst[i];
        b = in->piece;
        if (b < 0 || b >= PHYS_GONE_N) continue;
        out->present |= 1u << b;
        /* The point the damage measures it from: its instance's origin, centred (spec_contact 18). */
        if (in->posed) memcpy(out->pivot[b], in->pivot, sizeof(out->pivot[b]));
        /* Its meshes' box, car space (the port's half torn off pieces). */
        if (b >= 4 && m->piece[b].inst == i && m->piece[b].hi[0] >= m->piece[b].lo[0]) {
            for (n = 0; n < 3; n++) {
                out->box[b][0][n] = in->pivot[n] + m->piece[b].lo[n];
                out->box[b][1][n] = in->pivot[n] + m->piece[b].hi[n];
            }
        }
    }
    for (i = 0; i < 4; i++) {
        for (n = 0; n < 12; n++) {
            char d[16];
            snprintf(d, sizeof(d), "DEBRIS%d", n);
            if ((out->present & (1u << (6 + n))) && strcasecmp(m->susp_ins[i], d) == 0) out->wheel_debris[i] |= 1u << n;
        }
    }
    if (m->sup_ok) memcpy(out->support, m->sup, sizeof(out->support));
    return 1;
}

int spin_piece_shape(int body, int bit, SpinPieceShape *out) {
    const SpinModel *m = body_model(body);
    const SpinPiece *pc;
    const SpinInstance *in;
    memset(out, 0, sizeof(*out));
    if (bit < 0 || bit >= PHYS_GONE_N || m->variant != VARIANT_RACE || m->piece[bit].inst < 0) return 0;
    pc = &m->piece[bit];
    in = &m->inst[pc->inst];
    out->name = in->name;
    out->first = pc->first;
    out->nfirst = pc->nfirst;
    out->pts = &pc->pts[0][0];
    out->npts = pc->npts;
    memcpy(out->lo, pc->lo, sizeof(out->lo));
    memcpy(out->hi, pc->hi, sizeof(out->hi));
    out->grid_r = pc->grid_r;
    memcpy(out->pivot, in->pivot, sizeof(out->pivot));
    out->has_cast = in->has_cast;
    return 1;
}

/* ~Part Torn Off By The Air: a half's object (half 1 low, 2 high), as spin_piece_shape gives the piece's. */
int spin_chunk_shape(int body, int bit, int half, SpinPieceShape *out) {
    const SpinModel *m = body_model(body);
    const SpinPiece *pc;
    const SpinInstance *in;
    int h = half - 1, k;
    memset(out, 0, sizeof(*out));
    if (bit < 4 || bit >= PHYS_GONE_N || (half != 1 && half != 2) || m->variant != VARIANT_RACE || m->piece[bit].inst < 0) return 0;
    pc = &m->piece[bit];
    if (!pc->hfirst[h] || pc->hn[h] <= 0) return 0;
    in = &m->inst[pc->inst];
    out->name = in->name;
    out->first = pc->hfirst[h];
    out->nfirst = pc->hn[h];
    out->pts = pc->hfirst[h];
    out->npts = pc->hn[h];
    memcpy(out->lo, pc->hlo[h], sizeof(out->lo));
    memcpy(out->hi, pc->hhi[h], sizeof(out->hi));
    out->grid_r = pc->hr[h];
    /* Its pivot on the car: the half's middle (the piece's pivot and box, as physics.c's halves). */
    for (k = 0; k < 3; k++) out->pivot[k] = in->pivot[k] + 0.5f * (pc->lo[k] + pc->hi[k]);
    k = pc->hi[0] - pc->lo[0] >= pc->hi[2] - pc->lo[2] ? 0 : 2;
    out->pivot[k] += (half == 1 ? -0.25f : 0.25f) * (pc->hi[k] - pc->lo[k]);
    out->has_cast = 0;
    return 1;
}

/* The distance of a point to the sides of a box (its four upright faces, x and z: where a wall or a car hits): to the
   nearest one inside, to the box outside. */
static float box_edge(const float p[3], const float lo[3], const float hi[3]) {
    float in = FLT_MAX, out = 0.0f, e;
    int k, inside = 1;
    for (k = 0; k < 3; k += 2) {
        if (p[k] < lo[k] || p[k] > hi[k]) inside = 0;
        e = p[k] < lo[k] ? lo[k] - p[k] : p[k] > hi[k] ? p[k] - hi[k] : 0.0f;
        out += e * e;
        if (p[k] - lo[k] < in) in = p[k] - lo[k];
        if (hi[k] - p[k] < in) in = hi[k] - p[k];
    }
    return inside ? in : sqrtf(out);
}

int spin_piece_info(int body, int bit, SpinPieceInfo *out) {
    const SpinModel *m = body_model(body);
    const SpinPiece *pc;
    const SpinInstance *in;
    memset(out, 0, sizeof(*out));
    if (bit < 0 || bit >= PHYS_GONE_N || m->variant != VARIANT_RACE || m->piece[bit].inst < 0) return 0;
    pc = &m->piece[bit];
    in = &m->inst[pc->inst];
    out->name = in->name;
    memcpy(out->pivot0, pc->pivot0, sizeof(out->pivot0));
    memcpy(out->origin, in->pivot, sizeof(out->origin));
    out->turned = pc->turned;
    out->reach0 = pc->grid_r0;
    out->reach = pc->grid_r;
    if (m->feel.ok) {
        memcpy(out->body_lo, m->feel.lo, sizeof(out->body_lo));
        memcpy(out->body_hi, m->feel.hi, sizeof(out->body_hi));
        out->edge0 = box_edge(pc->pivot0, m->feel.lo, m->feel.hi);
        out->edge = box_edge(out->origin, m->feel.lo, m->feel.hi);
    }
    return 1;
}

void spin_set_ghost_brake(float brake) {
    g_ghost_brake = brake > 0 ? brake : 0;
}

void spin_set_ghost_discs(const float temp[4]) {
    int i;
    for (i = 0; i < 4; i++) g_ghost_brake_temp[i] = temp ? temp[i] : 0.0f;
}

void spin_set_ghost_glow(const float glow[4]) {
    g_ghost_glow_on = glow != 0;
    if (glow) memcpy(g_ghost_glow, glow, sizeof(g_ghost_glow));
}

float spin_body_disc_glow(int body, int corner, float temp) {
    const SpinModel *m = body_model(body);
    float lo, hi, a;
    if (!m || corner < 0 || corner > 3) return 0.0f;
    lo = m->glow_range[corner][0];
    hi = m->glow_range[corner][1];
    a = (temp - lo) / (hi > lo ? hi - lo : 1.0f);
    return a < 0 ? 0 : a > 1 ? 1 : a;
}

void spin_set_ghost_lights(int headlights, int rain_light) {
    g_ghost_head = headlights != 0;
    g_ghost_rain = rain_light != 0;
}

void spin_set_ghost_warning(int on) {
    g_ghost_warn = on != 0;
}

void spin_set_ghost_reverse(int reverse) {
    g_ghost_reverse = reverse != 0;
}

void spin_set_ghost_driver(int present) {
    g_ghost_driver = present != 0;
}

void spin_set_ghost_backfire(int image) {
    g_ghost_backfire = image;
}

int spin_body_backfire_frames(int body) {
    const SpinModel *m = body_model(physics_body(body));
    int p;
    for (p = 0; p < m->part_count; p++) {
        if (m->parts[p].bf_n > 0) return m->parts[p].bf_n;
    }
    return 0;
}

float spin_body_tyre_half(int body, int corner) {
    const SpinModel *m = body_model(physics_body(body));
    if (corner < 0 || corner > 3 || !m->tyre_ok[corner]) return 0;
    return 0.3675f * (m->tyre_x[corner][1] - m->tyre_x[corner][0]);
}

void spin_set_ghost_slot(int vslot) {
    g_ghost_vslot1 = vslot >= 0 ? vslot + 1 : 0;
}

void spin_set_ghost_livery(const char *veh_dir, const char *livery) {
    g_ghost_on = 0;
    if (!veh_dir || !veh_dir[0] || !livery || !livery[0]) {
        g_ghost_sig[0] = 0;
        g_ghost_set = 0;
        return;
    }
    g_ghost_set = ghost_set(veh_dir, livery, g_ghost_vslot1);
    str_copy(g_ghost_sig, sizeof(g_ghost_sig), g_ghost_set->sig);
    g_ghost_on = 1;
}

void spin_set_skin(const char *skin) {
    str_copy(g_skin, sizeof(g_skin), skin ? skin : "");
}

/* The model drops one of its textures (the last holder deletes it). */
static void model_drop_tex(unsigned tex) {
    int t;
    for (t = 0; t < g_texture_count; t++) {
        if (g_textures[t] != tex) continue;
        release_tex(tex);
        g_texture_count--;
        g_textures[t] = g_textures[g_texture_count];
        str_copy(g_tex_name[t], sizeof(g_tex_name[0]), g_tex_name[g_texture_count]);
        g_tex_name[g_texture_count][0] = 0;
        return;
    }
}

static int part_uses_tex(unsigned tex) {
    int p, f;
    for (p = 0; p < g_part_count; p++) {
        if (g_parts[p].tex == tex) return 1;
        for (f = 0; f < g_parts[p].frame_count; f++) {
            if (*part_frame(&g_parts[p], f) == tex) return 1;
        }
    }
    return 0;
}

/* A new skin on the showroom car without loading the model again (sub_4C04F0, spec_modeles_voiture 6.4.2): its 22
   generic slots take the files of the current skin as the imposed name (the helmet: the profile's when its file is
   there); the pit box is not one of them. A slot with no file shows its material's own texture. The race car is not
   touched: its skin is the one it was loaded with. Livery maps no part uses any more are let go. */
void spin_skin_refresh(void) {
    unsigned slot_tex[GENERIC_SLOTS];
    unsigned char done[GENERIC_SLOTS];
    unsigned *old;
    int old_n = 0, p, t;
    use_player();
    if (g_variant != VARIANT_SPINNER || g_car_count <= 0 || str_eq(g_player_set.imposed, g_skin)) return;
    old = malloc((size_t)(g_texture_count > 0 ? g_texture_count : 1) * sizeof(*old));
    if (!old) return;
    str_copy(g_player_set.imposed, sizeof(g_player_set.imposed), g_skin);
    livery_name_norm(g_player_set.imposed, sizeof(g_player_set.imposed));
    g_player_set.body[0] = 0;
    for (t = 0; t < g_texture_count; t++) {
        if (g_tex_name[t][0] == 'g' && g_tex_name[t][1] == ':') old[old_n++] = g_textures[t];
    }
    g_tex_skip = settings_texture_skip();
    memset(done, 0, sizeof(done));
    for (p = 0; p < g_part_count; p++) {
        SpinPart *part = &g_parts[p];
        int s = part->generic;
        if (s < 0 || s >= GENERIC_CAR_SLOTS || part->light != LIGHT_NONE || !livery_on_base(&g_player_set, s)) continue;
        if (!done[s]) {
            slot_tex[s] = upload_generic(s);
            if (!slot_tex[s] && g_m->generic_own[s][0]) {
                slot_tex[s] = upload_named(g_m->generic_own[s], g_m->generic_own_frame[s], &g_m->generic_use[s], 0);
            }
            done[s] = 1;
        }
        part->tex = slot_tex[s];
    }
    g_tex_skip = 0;
    for (t = 0; t < old_n; t++) {
        if (!part_uses_tex(old[t])) model_drop_tex(old[t]);
    }
    free(old);
}

void spin_set_run_mask(unsigned mask) {
    g_run_mask = mask;
}

/* ---- pit boxes (spec_modeles_voiture 6.4.4) ---- */

/* Pit box maps, kept until spin_pitbox_release: the track draws them as long as it is loaded. One entry per car and
   pit (its answer, 0 when no file loads), one per file loaded (shared). */
typedef struct PitboxAsk {
    char key[480];
    unsigned tex;
    char file[112]; /* a lent map's file (lent_tex), "" none */
} PitboxAsk;
typedef struct PitboxFile {
    char key[72];
    unsigned tex;
} PitboxFile;
static PitboxAsk *g_pb_ask;
static int g_pb_ask_n, g_pb_ask_cap;
static PitboxFile *g_pb_file;
static int g_pb_file_n, g_pb_file_cap;
static unsigned g_pb_bytes;

/* The map of material PITBOXnn for a car whose imposed name is `body` (the body file it loaded): the livery chain of
   the "pitbox" slot (body, its Misc\, TrackLivery, DefaultLivery: three at most), each + "pitbox" + its extension,
   the rest filled with pitboxnn.dds; the first file that loads, sent as the track's textures are. 0 when none. */
static unsigned pitbox_tex(const LiverySet *ls, const char *body, int nn) {
    static LiverySet tmp;
    LiveryFile files[3];
    char key[480];
    unsigned tex = 0;
    int n, i;
    snprintf(key, sizeof(key), "%s|%s|%d", ls->dir, body, nn);
    for (i = 0; i < g_pb_ask_n; i++) {
        if (str_eq(g_pb_ask[i].key, key)) return g_pb_ask[i].tex;
    }
    tmp = *ls;
    tmp.has_imposed = 1;
    str_copy(tmp.imposed, sizeof(tmp.imposed), body);
    tmp.helmet[0] = 0;
    n = livery_files(&tmp, SLOT_PITBOX, files);
    for (; n < 3; n++) {
        files[n].dir = ls->dir;
        snprintf(files[n].stem, sizeof(files[n].stem), "pitbox%02d", nn);
        str_copy(files[n].ext, sizeof(files[n].ext), ".dds");
    }
    for (i = 0; i < 3 && !tex; i++) {
        char fkey[72], file[112];
        uint8_t *data = 0;
        size_t size = 0;
        int k;
        livery_key(&files[i], fkey, sizeof(fkey));
        for (k = 0; k < g_pb_file_n && !tex; k++) {
            if (str_eq(g_pb_file[k].key, fkey)) tex = g_pb_file[k].tex;
        }
        if (tex || !livery_read(&files[i], file, sizeof(file), &data, &size)) continue;
        {
            GlTex got = glview_upload_encoded(file, data, size, 1);
            if (got.tex) {
                if (g_pb_file_n >= g_pb_file_cap) {
                    g_pb_file_cap = g_pb_file_cap ? g_pb_file_cap * 2 : 16;
                    g_pb_file = xrealloc(g_pb_file, (size_t)g_pb_file_cap * sizeof(PitboxFile));
                }
                str_copy(g_pb_file[g_pb_file_n].key, sizeof(g_pb_file[0].key), fkey);
                g_pb_file[g_pb_file_n++].tex = got.tex;
                g_pb_bytes += gl_bytes(&got, image_dds_format(data, size), 0);
                tex = got.tex;
            }
        }
        free(data);
    }
    if (g_pb_ask_n >= g_pb_ask_cap) {
        g_pb_ask_cap = g_pb_ask_cap ? g_pb_ask_cap * 2 : 16;
        g_pb_ask = xrealloc(g_pb_ask, (size_t)g_pb_ask_cap * sizeof(PitboxAsk));
    }
    str_copy(g_pb_ask[g_pb_ask_n].key, sizeof(g_pb_ask[0].key), key);
    g_pb_ask[g_pb_ask_n].file[0] = 0;
    g_pb_ask[g_pb_ask_n++].tex = tex;
    return tex;
}

unsigned spin_pitbox_tex(const char *veh_dir, const char *livery, int nn) {
    LiverySet *ls;
    sim_exclusive("pit box");
    if (!veh_dir || !veh_dir[0] || !livery || !livery[0] || nn < 1) {
        return 0;
    }
    ls = ghost_set(veh_dir, livery, 0);
    if (!ls->body_known) {
        /* An opponent's imposed name is its body file (the game keeps the one that loaded). */
        livery_first_file(ls, 0, ls->body, sizeof(ls->body));
        ls->body_known = 1;
    }
    return pitbox_tex(ls, ls->body, nn);
}

unsigned spin_player_pitbox_tex(int nn) {
    sim_exclusive("pit box");
    if (!g_player_set.dir[0] || nn < 1) return 0;
    /* Its imposed name: the body file of the loaded car, the menu's skin before it is loaded. */
    return pitbox_tex(&g_player_set, g_player_set.body_known ? g_player_set.body : g_skin, nn);
}

/* A car's livery map of a generic slot lent to a model of the scene that is not the car (spec_modeles_voiture 6.7): the
   car's own candidates (livery_files: its imposed name, Misc\, TrackLivery, PitcrewLivery for 8 to 11, DefaultLivery,
   then <material>_nnn.dds), the first file that loads; kept with the pit boxes' maps (one per file, shared). One answer
   per car and slot (its file's name too), 0 when no file loads. */
static unsigned lent_tex(const LiverySet *ls, int slot, char *file_out, size_t fcap) {
    LiveryFile files[3];
    char key[480];
    unsigned tex = 0;
    int n, i;
    if (file_out && fcap) file_out[0] = 0;
    if (slot < 0 || slot >= GENERIC_CAR_SLOTS) return 0;
    snprintf(key, sizeof(key), "lent|%s|%s|%s|%d|%d", ls->dir, ls->has_imposed ? ls->imposed : "", ls->def, ls->vslot1, slot);
    for (i = 0; i < g_pb_ask_n; i++) {
        if (str_eq(g_pb_ask[i].key, key)) {
            if (file_out && fcap) str_copy(file_out, fcap, g_pb_ask[i].file);
            return g_pb_ask[i].tex;
        }
    }
    n = livery_files(ls, slot, files);
    for (i = 0; i < n && !tex; i++) {
        char fkey[72], file[112];
        uint8_t *data = 0;
        size_t size = 0;
        int k;
        livery_key(&files[i], fkey, sizeof(fkey));
        for (k = 0; k < g_pb_file_n && !tex; k++) {
            if (str_eq(g_pb_file[k].key, fkey)) tex = g_pb_file[k].tex;
        }
        if (tex) {
            if (file_out && fcap) str_copy(file_out, fcap, base_name_of(files[i].stem));
            break;
        }
        if (!livery_read(&files[i], file, sizeof(file), &data, &size)) continue;
        {
            GlTex got = glview_upload_encoded(file, data, size, 1);
            if (got.tex) {
                if (g_pb_file_n >= g_pb_file_cap) {
                    g_pb_file_cap = g_pb_file_cap ? g_pb_file_cap * 2 : 16;
                    g_pb_file = xrealloc(g_pb_file, (size_t)g_pb_file_cap * sizeof(PitboxFile));
                }
                str_copy(g_pb_file[g_pb_file_n].key, sizeof(g_pb_file[0].key), fkey);
                g_pb_file[g_pb_file_n++].tex = got.tex;
                g_pb_bytes += gl_bytes(&got, image_dds_format(data, size), 0);
                tex = got.tex;
                if (file_out && fcap) str_copy(file_out, fcap, file);
            }
        }
        free(data);
    }
    if (g_pb_ask_n >= g_pb_ask_cap) {
        g_pb_ask_cap = g_pb_ask_cap ? g_pb_ask_cap * 2 : 16;
        g_pb_ask = xrealloc(g_pb_ask, (size_t)g_pb_ask_cap * sizeof(PitboxAsk));
    }
    str_copy(g_pb_ask[g_pb_ask_n].key, sizeof(g_pb_ask[0].key), key);
    str_copy(g_pb_ask[g_pb_ask_n].file, sizeof(g_pb_ask[0].file), file_out ? file_out : "");
    g_pb_ask[g_pb_ask_n++].tex = tex;
    return tex;
}

int spin_generic_slot(const char *material) {
    return material ? generic_slot(material) : -1;
}

const char *spin_generic_name(int slot) {
    return slot >= 0 && slot < GENERIC_CAR_SLOTS ? k_generic[slot][0] : "";
}

unsigned spin_player_slot_tex(int slot, char *file, size_t cap) {
    sim_exclusive("lent livery");
    if (file && cap) file[0] = 0;
    if (!g_player_set.dir[0]) return 0;
    return lent_tex(&g_player_set, slot, file, cap);
}

unsigned spin_slot_tex(const char *veh_dir, const char *livery, int vslot, int slot) {
    sim_exclusive("lent livery");
    if (!veh_dir || !veh_dir[0] || !livery || !livery[0]) return 0;
    return lent_tex(ghost_set(veh_dir, livery, vslot >= 0 ? vslot + 1 : 0), slot, 0, 0);
}

/* A livery slot's file as lent_tex finds it (the same candidates, the same order), read into memory. */
static int lent_bytes(const LiverySet *ls, int slot, uint8_t **data, size_t *size, char *file, size_t fcap) {
    LiveryFile files[3];
    int n, i;
    *data = 0;
    *size = 0;
    if (file && fcap) file[0] = 0;
    if (!ls || slot < 0 || slot >= GENERIC_CAR_SLOTS) return 0;
    n = livery_files(ls, slot, files);
    for (i = 0; i < n; i++) {
        char name[112];
        if (!livery_read(&files[i], name, sizeof(name), data, size)) continue;
        if (file && fcap) str_copy(file, fcap, name);
        return 1;
    }
    return 0;
}

int spin_player_slot_bytes(int slot, uint8_t **data, size_t *size, char *file, size_t cap) {
    *data = 0;
    *size = 0;
    if (!g_player_set.dir[0]) return 0;
    return lent_bytes(&g_player_set, slot, data, size, file, cap);
}

int spin_slot_bytes(const char *veh_dir, const char *livery, int vslot, int slot, uint8_t **data, size_t *size, char *file, size_t cap) {
    *data = 0;
    *size = 0;
    sim_exclusive("lent livery");
    if (!veh_dir || !veh_dir[0] || !livery || !livery[0]) return 0;
    return lent_bytes(ghost_set(veh_dir, livery, vslot >= 0 ? vslot + 1 : 0), slot, data, size, file, cap);
}

unsigned spin_pitbox_bytes(void) {
    return g_pb_bytes;
}

void spin_pitbox_release(void) {
    int i;
    sim_exclusive("pit box");
    for (i = 0; i < g_pb_file_n; i++) {
        if (g_pb_file[i].tex) glview_free_tex(g_pb_file[i].tex);
    }
    free(g_pb_file);
    free(g_pb_ask);
    g_pb_file = 0;
    g_pb_ask = 0;
    g_pb_file_n = g_pb_file_cap = g_pb_ask_n = g_pb_ask_cap = 0;
    g_pb_bytes = 0;
}

void spin_focus_cockpit(int on) {
    g_focus_cockpit = on ? 1 : 0;
}

void spin_set_ghost_steer(float s) {
    g_ghost_steer = s < -1.0f ? -1.0f : s > 1.0f ? 1.0f : s;
}

void spin_set_watched(int on) {
    g_watched = on ? 1 : 0;
}

void spin_focus_release(void) {
    sim_exclusive("spin focus");
    hd_free();
}

void spin_set_camera(const float eye[3], const float target[3]) {
    int k;
    g_cam_valid = 0;
    if (!eye || !target) {
        return;
    }
    for (k = 0; k < 3; k++) g_cam_eye[k] = eye[k];
    g_cam_valid = 1;
}

void spin_set_view(int view) {
    g_view_mode = view == SPIN_VIEW_COCKPIT ? SPIN_VIEW_COCKPIT : SPIN_VIEW_OUTSIDE;
}

void spin_set_car_state(const SpinCarState *s) {
    if (s) {
        g_state = *s;
    } else {
        memset(&g_state, 0, sizeof(g_state));
    }
}

void spin_car_dent(int car, const DeformOp *op) {
    DentCar *dc;
    DeformPlan plan;
    sim_exclusive("spin dent");
    if (!op || !(dc = dent_car_of(car, 1))) return;
    /* The port's soft pieces the dent reaches (~Soft Pieces). */
    soft_dent(dc, op);
    if (!g_m->dent_ok) return;
    deform_list_put(&dc->list, op, &plan);
    dent_run(dc, &plan);
}

void spin_car_dent_time(int car, float t) {
    DentCar *dc = dent_car_of(car, 0);
    DeformPlan plan;
    if (!dc || dc->list.n <= 0) return;
    sim_exclusive("spin dent");
    deform_list_to(&dc->list, t, -1, &plan);
    dent_run(dc, &plan);
}

int spin_car_dent_ops(int car) {
    const DentCar *dc = dent_car_of(car, 0);
    return dc ? dc->list.n : 0;
}

int spin_car_dent_off(int car) {
    const DentCar *dc = dent_car_of(car, 0);
    int p, i, n = 0;
    if (!dc || !dc->v || dc->parts != g_part_count) return 0;
    for (p = 0; p < dc->parts; p++) {
        const float *v = dc->v[p], *r = g_parts[p].verts;
        if (!v) continue;
        for (i = 0; i < g_parts[p].vcount; i++) n += v[8 * i] != r[8 * i] || v[8 * i + 1] != r[8 * i + 1] || v[8 * i + 2] != r[8 * i + 2];
    }
    return n;
}

void spin_car_dent_clear(int car) {
    SpinModel *was = g_m;
    int slot, c;
    sim_exclusive("spin dent");
    for (slot = 0; slot <= BODY_MODELS; slot++) {
        SpinModel *m = g_models[slot];
        if (!m || (car >= -2 && m != was)) continue;
        for (c = 0; c < m->dcar_n; c++) {
            if (car >= -2 && c != car + 2) continue;
            g_m = m;
            dent_car_drop(&m->dcar[c]);
            deform_list_clear(&m->dcar[c].list);
        }
    }
    g_m = was;
}

void spin_dent_report(char *out, size_t cap) {
    SpinModel *was = g_m;
    unsigned cpu = 0, gpu = 0, tables = 0;
    int slot, c, p, cars = 0, parts = 0, models = 0;
    for (slot = 0; slot <= BODY_MODELS; slot++) {
        SpinModel *m = g_models[slot];
        if (!m) continue;
        g_m = m;
        if (m->dent_ok) models++;
        for (p = 0; p < m->part_count; p++) {
            const SpinPart *part = &m->parts[p];
            const DentPart *dp = part->dp;
            if (!dp) continue;
            tables += (unsigned)part->vcount * 32u;
            if (part->uv4) tables += (unsigned)part->vcount * 32u;
            if (part->colors) tables += (unsigned)part->vcount * 8u;
            if (part->bump) tables += (unsigned)part->vcount * 24u;
            if (part->indices) tables += (unsigned)part->icount * 2u;
            if (dp->lim2) tables += (unsigned)part->vcount * 4u;
            if (dp->fref) tables += (unsigned)part->vcount * FOLLOW_K * 8u;
            if (dp->adj_at) tables += (unsigned)(part->vcount + 1 + dp->adj_at[part->vcount]) * 4u;
        }
        for (c = 0; c < m->dcar_n; c++) {
            const DentCar *dc = &m->dcar[c];
            int any = 0;
            for (p = 0; dc->v && p < dc->parts; p++) {
                if (!dc->v[p]) continue;
                any = 1;
                parts++;
                cpu += (unsigned)m->parts[p].vcount * 32u;
                if (dc->vbo[p]) gpu += (unsigned)m->parts[p].vcount * (unsigned)rvert_stride(part_rmat(&m->parts[p]));
            }
            cars += any;
        }
    }
    g_m = was;
    snprintf(out, cap,
             "dents: %d models with tables (%u KiB of CPU meshes and tables), %d cars dented, %d parts copied (%u KiB CPU, %u KiB GPU); %u operations "
             "on parts, %u buffers written, %.2f ms",
             models, (tables + 1023u) / 1024u, cars, parts, (cpu + 1023u) / 1024u, (gpu + 1023u) / 1024u, g_dent_ops, g_dent_uploads,
             (double)g_dent_us / 1000.0);
}

/* Also the moment the race model is brought in when the showroom one is loaded (session start, reset). The body's
   deformation is not this: its list (spin_car_dent, spin_car_dent_clear). */
void spin_car_repair(void) {
    sim_exclusive("spin repair");
    use_player();
    if (g_variant != VARIANT_RACE) {
        switch_variant(VARIANT_RACE);
        return;
    }
    apply_activation();
}

const char *spin_status(void) {
    return g_status;
}

void spin_shutdown(void) {
    int slot;
    hd_free();
    for (slot = 0; slot <= BODY_MODELS; slot++) {
        if (!g_models[slot]) continue;
        g_m = g_models[slot];
        clear_model();
        g_m->graphics[0] = 0;
        dent_model_free(g_m, 1);
        if (slot > 0) {
            free(g_models[slot]);
            g_models[slot] = 0;
        }
    }
    use_player();
    g_loaded[0] = 0;
    g_status[0] = 0;
    g_veh_path[0] = 0;
    g_variant = VARIANT_SPINNER;
}

/* Wheel geometry of an opponent body (spin_load_body); 0 is the player's model. The physics of an AI car with
   its own vehicle takes its wheels from its own model. */
int spin_body_wheel_geom(int body, int corner, float center[3], float *radius) {
    const SpinModel *m = body_model(physics_body(body));
    if (corner >= 0 && corner <= 3 && m->wheel_found[corner]) {
        wheel_centre_of(m, corner, center);
        *radius = m->wheel_geom[corner][3];
        return 1;
    }
    return 0;
}

/* The feeler generation's shape of a body's race model (spin.h): an opponent model of the player's GEN reads the
   player's, as the wheels do, unless the player's is not a race model (the menu: the showroom's). */
int spin_body_feeler_shape(int body, SpinFeelShape *out) {
    const SpinModel *m = body_model(physics_body(body));
    if (!out) return 0;
    if (!m->feel.ok) m = body_model(body);
    *out = m->feel;
    return m->feel.ok;
}

/* The cockpit info's BodySparks of a body's model (spin.h), read as the feeler shape is. */
int spin_body_sparks(int body) {
    const SpinModel *m = body_model(physics_body(body));
    if (!m->feel.ok) m = body_model(body);
    return m->body_sparks;
}

/* The set of instruments of a body's model (cockpit.h): the model the car is drawn with (0 the player's). */
int spin_body_cockpit(int body) {
    return body_model(body)->ck_set;
}

/* The cockpit info's FlowCenter of a body's model (spin.h), read as BodySparks is. */
void spin_body_flow_center(int body, float out[3]) {
    const SpinModel *m = body_model(physics_body(body));
    if (!m->feel.ok) m = body_model(body);
    memcpy(out, m->flow_center, sizeof(m->flow_center));
}

/* The collision hull of a body's race model (spin.h), read as the feeler shape is. */
int spin_body_hull(int body, SpinHull *out) {
    const SpinModel *m = body_model(physics_body(body));
    if (!out) return 0;
    if (!m->feel.ok) m = body_model(body);
    out->verts = m->hull_v;
    out->vert_count = m->hull_vn;
    out->idx = m->hull_i;
    out->tri_count = m->hull_n;
    out->mesh_end = m->hull_mend;
    out->mesh_count = m->hull_meshes;
    return m->hull_n;
}

/* ---- The wiper tool (spin.h; wipertool.c; PORTING "The wiper tool (the port's own)") ---- */

void spin_wipers_tool(int on, const WiperFile *live) {
    int i;
    g_wt_keep = on != 0;
    g_wt_live = on ? live : 0;
    /* the meshes kept stay while the tool is on (its next load of the model takes them again) */
    if (on) return;
    for (i = 0; i < g_wt_mesh_n; i++) free(g_wt_mesh[i].plain);
    free(g_wt_mesh);
    g_wt_mesh = 0;
    g_wt_mesh_n = 0;
    free(g_wt_names);
    g_wt_names = 0;
    g_wt_names_n = 0;
}

int spin_wipers_reload(void) {
    int i, ok;
    SpinModel *was = g_m;
    use_player();
    if (!g_veh_path[0] || g_variant != VARIANT_RACE) {
        g_m = was;
        return 0;
    }
    for (i = 0; i < g_wt_mesh_n; i++) free(g_wt_mesh[i].plain);
    g_wt_mesh_n = 0;
    if (g_wt_names) memset(g_wt_names, 0, sizeof(g_wt_names[0]) * (size_t)g_wt_names_n);
    g_variant = VARIANT_SPINNER;
    switch_variant(VARIANT_RACE);
    ok = g_variant == VARIANT_RACE && g_part_count > 0;
    g_m = was;
    return ok;
}

const WiperFile *spin_wipers_loaded(int *on, int *src) {
    const SpinModel *m = g_models[0];
    if (on) *on = m->wf_on;
    if (src) *src = m->wf_src;
    return m->wf;
}

const char *spin_wipers_gen(void) {
    return g_models[0]->graphics;
}

void spin_wipers_gen_key(char *out, size_t cap) {
    SpinModel *was = g_m;
    use_player();
    wf_gen_key(g_m->graphics, out, cap);
    g_m = was;
}

const char *spin_wipers_cockpit(void) {
    return g_wt_cockpit;
}

const char *spin_wipers_veh(void) {
    return g_veh_path;
}

const char *spin_wipers_root(void) {
    return g_root;
}

int spin_wipers_meshes(const SpinWiperMesh **out) {
    *out = g_wt_mesh;
    return g_wt_mesh_n;
}

int spin_wipers_game_own(void) {
    SpinModel *was = g_m;
    int own;
    use_player();
    own = (dv_find(k_wiper_game_names[0]) >= 0 || dv_find(k_wiper_game_names[1]) >= 0) && (g_m->wiper[0].rate[1] > 0.0f || g_m->wiper[1].rate[1] > 0.0f) &&
          (!g_m->wf || g_m->wf_own);
    g_m = was;
    return own;
}

int spin_wipers_deduced(WiperBlade *out, int cap) {
    RainWiper w[RAIN_WIPERS];
    const SpinModel *m = g_models[0];
    int n = m && m->rg ? rainfx_glass_deduced(m->rg, w) : 0, k;
    if (n > RAIN_WIPERS) n = RAIN_WIPERS;
    for (k = 0; k < n && k < cap; k++) {
        WiperBlade *b = &out[k];
        wiper_blade_default(b);
        memcpy(b->pivot, w[k].pivot, sizeof(b->pivot));
        memcpy(b->axis, w[k].axis, sizeof(b->axis));
        memcpy(b->rest, w[k].ref, sizeof(b->rest));
        b->angle[0] = 0.0f;
        b->angle[1] = w[k].sweep * 57.29578f;
        b->rate = 0.0f;
        b->reach[0] = w[k].r0;
        b->reach[1] = w[k].r1;
        b->width = w[k].half;
    }
    return k;
}

int spin_wipers_instances(char (*names)[24], int cap) {
    SpinModel *was = g_m;
    int i, n = 0;
    use_player();
    for (i = 0; i < g_inst_count && n < cap; i++) {
        if (strncasecmp(g_inst[i].name, "WIPER", 5) == 0) str_copy(names[n++], sizeof(names[0]), g_inst[i].name);
    }
    g_m = was;
    return n;
}

int spin_wipers_now(int k, float pivot[3], float axis[3], float *cur) {
    SpinModel *was = g_m;
    int w;
    use_player();
    w = wf_slot(k);
    if (w < 0 || !g_m->wiper_pivot_ok[w]) {
        g_m = was;
        return 0;
    }
    memcpy(pivot, g_m->wiper_pivot[w], sizeof(g_m->wiper_pivot[w]));
    memcpy(axis, g_m->wiper_axis[w], sizeof(g_m->wiper_axis[w]));
    if (cur) *cur = g_m->wiper[w].cur;
    g_m = was;
    return 1;
}

void spin_wipers_live(const WiperFile *f) {
    SpinModel *was = g_m;
    int k;
    use_player();
    if (g_m->wf && f) memcpy(g_m->wf, f, sizeof(*f));
    if (g_m->wf && g_m->wf_on && f) {
        for (k = 0; k < f->count && k < WIPER_BLADES; k++) {
            int w = wf_slot(k);
            const WiperBlade *b = &f->blade[k];
            RvWiper *rw;
            if (w < 0) continue;
            rw = &g_m->wiper[w];
            rw->angle[0] = b->angle[0] * 0.017453293f;
            rw->angle[1] = b->angle[1] * 0.017453293f;
            rw->rate[0] = rw->rate[1] = b->rate * 0.017453293f;
            if (rw->cur < rw->angle[0] || rw->cur > rw->angle[1]) rw->cur = rw->angle[0];
            wf_place(w, b);
        }
    }
    /* the glass's wipers made again at the next frame (rain_own_wipers) */
    g_m->rg_own_done = 0;
    g_m->rg_own_n = 0;
    g_m = was;
}

void spin_wipers_pose(int k, float a) {
    SpinModel *was = g_m;
    int w;
    use_player();
    w = wf_slot(k);
    if (w >= 0) {
        g_m->wiper[w].cur = a;
        g_m->wiper[w].back = 0;
    }
    g_m = was;
}

void spin_wipers_restart(void) {
    SpinModel *was = g_m;
    int w;
    use_player();
    for (w = 0; w < WSLOTS; w++) {
        g_m->wiper[w].cur = g_m->wiper[w].angle[0];
        g_m->wiper[w].back = 0;
        g_m->wiper_wait[w] = g_m->wiper_delay[w];
    }
    g_m = was;
}

/* A part's point in the car (its layout's move, lay_mv). */
static void wt_lay_point(const SpinPart *part, const float *v, float out[3]) {
    int k;
    if (part->lay && part->lay <= g_m->lay_n) {
        const float *l = g_m->lay[part->lay - 1];
        for (k = 0; k < 3; k++) out[k] = v[0] * l[k] + v[1] * l[3 + k] + v[2] * l[6 + k] + l[9 + k];
    } else {
        memcpy(out, v, 3 * sizeof(float));
    }
}

/* Whether a part of the player's model is drawn at that distance in the view's mode (its LOD; dv_compute's switches). */
static int wt_part_seen(const SpinPart *part, float dist) {
    if (part->scene || !part->verts || !part->indices || part->icount < 3) return 0;
    if (dist < part->lod_in || (part->lod_out > 0.0f && dist >= part->lod_out)) return 0;
    /* (the view's own switches: its display mode, else the instances an outside or a cockpit view shows) */
    if (part_hidden(part)) return 0;
    return 1;
}

/* A part's point where it is drawn now (wt_lay_point, then its wiper's placement: wiper_matrix). */
static void wt_drawn_point(const SpinPart *part, const float *v, const float *wm, float out[3]) {
    float p[3];
    int k;
    wt_lay_point(part, v, p);
    if (!wm) {
        memcpy(out, p, sizeof(p));
        return;
    }
    for (k = 0; k < 3; k++) out[k] = wm[k] * p[0] + wm[4 + k] * p[1] + wm[8 + k] * p[2] + wm[12 + k];
}

/* The tool's hidden parts (spin_wipers_hide): by instance and by mesh (their load's rank). */
static unsigned char g_wt_hide_inst[512], g_wt_hide_mesh[1024];
static int g_wt_hide_any;

static int wt_hidden(const SpinPart *part) {
    if (!g_wt_hide_any || g_m != g_models[0]) return 0;
    if (part->instance >= 0 && part->instance < 512 && g_wt_hide_inst[part->instance]) return 1;
    return part->mesh_no >= 0 && part->mesh_no < 1024 && g_wt_hide_mesh[part->mesh_no];
}

int spin_wipers_pick(const float o[3], const float d[3], SpinPick *out) {
    SpinModel *was = g_m;
    float best = 1e30f;
    int p, t, hit = 0;
    use_player();
    memset(out, 0, sizeof(*out));
    if (g_dv_mode >= 0) dv_compute(g_dv_mode, 0);
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        float c[3], dist, wmat[16];
        const float *wm = 0;
        int k, w;
        wt_lay_point(part, part->lod_c, c);
        for (k = 0, dist = 0.0f; k < 3; k++) dist += (c[k] - o[k]) * (c[k] - o[k]);
        if (!wt_part_seen(part, sqrtf(dist)) || wt_hidden(part)) continue;
        if ((w = part_wiper(part)) >= 0) {
            wiper_matrix(w, wmat);
            wm = wmat;
        }
        for (t = 0; t + 2 < part->icount; t += 3) {
            float a[3], b[3], cc[3], e1[3], e2[3], pv[3], tv[3], qv[3], det, u, v, s;
            wt_drawn_point(part, part->verts + (size_t)part->indices[t] * 8, wm, a);
            wt_drawn_point(part, part->verts + (size_t)part->indices[t + 1] * 8, wm, b);
            wt_drawn_point(part, part->verts + (size_t)part->indices[t + 2] * 8, wm, cc);
            for (k = 0; k < 3; k++) {
                e1[k] = b[k] - a[k];
                e2[k] = cc[k] - a[k];
            }
            pv[0] = d[1] * e2[2] - d[2] * e2[1];
            pv[1] = d[2] * e2[0] - d[0] * e2[2];
            pv[2] = d[0] * e2[1] - d[1] * e2[0];
            det = e1[0] * pv[0] + e1[1] * pv[1] + e1[2] * pv[2];
            if (fabsf(det) < 1e-12f) continue;
            for (k = 0; k < 3; k++) tv[k] = o[k] - a[k];
            u = (tv[0] * pv[0] + tv[1] * pv[1] + tv[2] * pv[2]) / det;
            if (u < 0.0f || u > 1.0f) continue;
            qv[0] = tv[1] * e1[2] - tv[2] * e1[1];
            qv[1] = tv[2] * e1[0] - tv[0] * e1[2];
            qv[2] = tv[0] * e1[1] - tv[1] * e1[0];
            v = (d[0] * qv[0] + d[1] * qv[1] + d[2] * qv[2]) / det;
            if (v < 0.0f || u + v > 1.0f) continue;
            s = (e2[0] * qv[0] + e2[1] * qv[1] + e2[2] * qv[2]) / det;
            if (s <= 0.0f || s >= best) continue;
            best = s;
            hit = 1;
            out->t = s;
            for (k = 0; k < 3; k++) out->p[k] = o[k] + d[k] * s;
            out->n[0] = e1[1] * e2[2] - e1[2] * e2[1];
            out->n[1] = e1[2] * e2[0] - e1[0] * e2[2];
            out->n[2] = e1[0] * e2[1] - e1[1] * e2[0];
            memcpy(out->corner[0], a, sizeof(a));
            memcpy(out->corner[1], b, sizeof(b));
            memcpy(out->corner[2], cc, sizeof(cc));
            out->part = p;
            out->prim = part->prim_rank;
            out->tri = (int)WT_TRI(part, t / 3);
            out->blade = part->wt_blade ? part->wt_blade : w >= 0 ? 1 + wf_blade_of(w) : 0;
            out->slot = w;
            out->inst_no = part->instance;
            out->mesh_no = part->mesh_no;
            out->glass = part->rg_at != 0;
            str_copy(out->inst, sizeof(out->inst), part->instance >= 0 ? g_inst[part->instance].name : "");
            str_copy(out->mesh, sizeof(out->mesh), g_wt_names && part->mesh_no >= 0 && part->mesh_no < g_wt_names_n ? g_wt_names[part->mesh_no] : "");
        }
    }
    if (hit) {
        float l = sqrtf(out->n[0] * out->n[0] + out->n[1] * out->n[1] + out->n[2] * out->n[2]);
        int k;
        if (l > 0.0f)
            for (k = 0; k < 3; k++) out->n[k] /= l;
        /* the face's side the ray comes from */
        if (out->n[0] * d[0] + out->n[1] * d[1] + out->n[2] * d[2] > 0.0f)
            for (k = 0; k < 3; k++) out->n[k] = -out->n[k];
        out->hit = 1;
    }
    g_m = was;
    return hit;
}

/* The faces of the picked part's mesh joined to the picked one by shared corners (to the tenth of a millimetre): the
   piece it is part of (a blade is usually a piece of its own), sorted; their count (at most cap). */
int spin_wipers_piece(const SpinPick *seed, uint32_t *face, int cap) {
    SpinModel *was = g_m;
    const SpinPart *sp;
    int p, n = 0, grew = 1, i, k;
    unsigned char *in;
    int *fp, *ft, total = 0, at;
    use_player();
    if (!seed->hit || seed->part < 0 || seed->part >= g_part_count) {
        g_m = was;
        return 0;
    }
    sp = &g_parts[seed->part];
    /* every face of the same mesh (its parts: the same mesh_no) */
    for (p = 0; p < g_part_count; p++) {
        if (g_parts[p].mesh_no == sp->mesh_no && g_parts[p].verts && g_parts[p].indices && !g_parts[p].wt_blade) total += g_parts[p].icount / 3;
    }
    in = calloc((size_t)total + 1, 1);
    fp = malloc(sizeof(int) * ((size_t)total + 1));
    ft = malloc(sizeof(int) * ((size_t)total + 1));
    if (!in || !fp || !ft) {
        free(in);
        free(fp);
        free(ft);
        g_m = was;
        return 0;
    }
    for (p = 0, at = 0; p < g_part_count; p++) {
        int t;
        if (g_parts[p].mesh_no != sp->mesh_no || !g_parts[p].verts || !g_parts[p].indices || g_parts[p].wt_blade) continue;
        for (t = 0; t < g_parts[p].icount / 3; t++, at++) {
            fp[at] = p;
            ft[at] = t;
            if (p == seed->part && (int)WT_TRI(&g_parts[p], t) == seed->tri) in[at] = 1;
        }
    }
    /* grown by corners until nothing joins (a few passes: blades are small) */
    while (grew) {
        grew = 0;
        for (i = 0; i < total; i++) {
            const SpinPart *a;
            int ka;
            if (in[i]) continue;
            a = &g_parts[fp[i]];
            for (ka = 0; ka < 3 && !in[i]; ka++) {
                const float *va = a->verts + (size_t)a->indices[ft[i] * 3 + ka] * 8;
                int j;
                for (j = 0; j < total && !in[i]; j++) {
                    const SpinPart *b;
                    int kb;
                    if (!in[j]) continue;
                    b = &g_parts[fp[j]];
                    for (kb = 0; kb < 3; kb++) {
                        const float *vb = b->verts + (size_t)b->indices[ft[j] * 3 + kb] * 8;
                        if (fabsf(va[0] - vb[0]) < 1e-4f && fabsf(va[1] - vb[1]) < 1e-4f && fabsf(va[2] - vb[2]) < 1e-4f) {
                            in[i] = 1;
                            grew = 1;
                            break;
                        }
                    }
                }
            }
        }
    }
    for (i = 0; i < total && n < cap; i++) {
        if (in[i]) face[n++] = WIPER_FACE(g_parts[fp[i]].prim_rank, WT_TRI(&g_parts[fp[i]], ft[i]));
    }
    free(in);
    free(fp);
    free(ft);
    /* sorted (the parts of one mesh come in their primitives' order) */
    for (i = 1; i < n; i++) {
        uint32_t x = face[i];
        for (k = i; k > 0 && face[k - 1] > x; k--) face[k] = face[k - 1];
        face[k] = x;
    }
    g_m = was;
    return n;
}

/* The tool's parts list: each instance holding parts of the player's model (by its number, its depth under the root),
   then its meshes (by their load's rank). */
int spin_wipers_outline(SpinOutline *out, int cap) {
    SpinModel *was = g_m;
    int i, p, n = 0;
    use_player();
    for (i = 0; i < g_inst_count && n < cap; i++) {
        int tris = 0, depth = 0, up, guard = 0, at, w;
        for (p = 0; p < g_part_count; p++) {
            if (g_parts[p].instance == i && !g_parts[p].scene && g_parts[p].indices) tris += g_parts[p].icount / 3;
        }
        if (!tris) continue;
        for (up = g_inst[i].parent; up >= 0 && guard < g_inst_count; up = g_inst[up].parent, guard++) depth++;
        at = n;
        memset(&out[n], 0, sizeof(out[n]));
        out[n].kind = 1;
        out[n].id = i;
        out[n].parent = -1;
        out[n].depth = depth;
        str_copy(out[n].name, sizeof(out[n].name), g_inst[i].name);
        out[n].tris = tris;
        w = wslot_of_name(g_inst[i].name);
        out[n].blade = w >= 0 ? 1 + wf_blade_of(w) : 0;
        out[n].hidden = i < 512 && g_wt_hide_inst[i];
        n++;
        /* its meshes, each once */
        for (p = 0; p < g_part_count && n < cap; p++) {
            const SpinPart *part = &g_parts[p];
            int q, seen = 0, mt = 0, glass = 0;
            if (part->instance != i || part->scene || !part->indices) continue;
            for (q = at + 1; q < n && !seen; q++) seen = out[q].id == part->mesh_no;
            if (seen) continue;
            for (q = p; q < g_part_count; q++) {
                if (g_parts[q].instance == i && g_parts[q].mesh_no == part->mesh_no && g_parts[q].indices && !g_parts[q].scene) {
                    mt += g_parts[q].icount / 3;
                    glass |= g_parts[q].rg_at != 0;
                }
            }
            memset(&out[n], 0, sizeof(out[n]));
            out[n].kind = 2;
            out[n].id = part->mesh_no;
            out[n].parent = i;
            out[n].depth = depth + 1;
            str_copy(out[n].name, sizeof(out[n].name), g_wt_names && part->mesh_no >= 0 && part->mesh_no < g_wt_names_n ? g_wt_names[part->mesh_no] : "?");
            out[n].tris = mt;
            out[n].blade = out[at].blade ? out[at].blade : part->wt_blade;
            out[n].glass = glass;
            out[n].hidden = part->mesh_no >= 0 && part->mesh_no < 1024 && g_wt_hide_mesh[part->mesh_no];
            n++;
        }
    }
    g_m = was;
    return n;
}

/* Each part of the player's model: its row in the tool's last glass list (spin_wipers_glass_parts), -1 none; the parts
   it was made for (a load since: no row). */
static int *g_wt_glass_row;
static int g_wt_glass_rows;

int spin_wipers_glass_parts(SpinGlassPart *out, int cap) {
    SpinModel *was = g_m;
    float lo[3], hi[3], mid;
    int p, n = 0, k;
    use_player();
    free(g_wt_glass_row);
    g_wt_glass_row = g_part_count > 0 ? malloc(sizeof(int) * (size_t)g_part_count) : 0;
    g_wt_glass_rows = g_wt_glass_row ? g_part_count : 0;
    if (!g_wt_glass_row || !g_wt_names) {
        g_m = was;
        return 0;
    }
    rain_body_box(lo, hi);
    mid = 0.5f * (lo[1] + hi[1]);
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        const char *mesh;
        g_wt_glass_row[p] = -1;
        if (!glass_candidate(part) || part->mesh_no < 0 || part->mesh_no >= g_wt_names_n || !g_wt_names[part->mesh_no][0]) continue;
        mesh = g_wt_names[part->mesh_no];
        for (k = 0; k < n && !(out[k].prim == part->prim_rank && wf_mesh_eq(out[k].mesh, mesh)); k++) {
        }
        if (k == n) {
            if (n >= cap) continue;
            memset(&out[n], 0, sizeof(out[n]));
            str_copy(out[n].mesh, sizeof(out[n].mesh), mesh);
            out[n].prim = part->prim_rank;
            out[n].part = p;
            n++;
        }
        g_wt_glass_row[p] = k;
        out[k].tris += part->icount / 3;
        out[k].inside |= part->instance >= 0 && part->instance < g_inst_count && (g_inst[part->instance].show & SHOW_COCKPIT) != 0;
        out[k].autod |= glass_auto(part, mid);
    }
    g_m = was;
    return n;
}

void spin_wipers_hide(int kind, int id, int on) {
    int k;
    if (kind == 1 && id >= 0 && id < 512) g_wt_hide_inst[id] = (unsigned char)(on != 0);
    else if (kind == 2 && id >= 0 && id < 1024) g_wt_hide_mesh[id] = (unsigned char)(on != 0);
    else if (kind == 0) {
        memset(g_wt_hide_inst, 0, sizeof(g_wt_hide_inst));
        memset(g_wt_hide_mesh, 0, sizeof(g_wt_hide_mesh));
    }
    g_wt_hide_any = 0;
    for (k = 0; k < 512 && !g_wt_hide_any; k++) g_wt_hide_any = g_wt_hide_inst[k];
    for (k = 0; k < 1024 && !g_wt_hide_any; k++) g_wt_hide_any = g_wt_hide_mesh[k];
}

/* 1 when a part is the file's blade k's piece (an instance it renamed, a piece it detached). */
static int wt_blade_part(const SpinPart *part, int k) {
    int w = wf_slot(k);
    if (part->wt_blade == k + 1) return 1;
    return w >= 0 && part->instance >= 0 && part->instance == g_m->disp_role[DR_WIPER0 + w];
}

int spin_wipers_box(int kind, int id, float lo[3], float hi[3]) {
    SpinModel *was = g_m;
    int p, v, c, any = 0;
    use_player();
    dv_roles();
    for (c = 0; c < 3; c++) {
        lo[c] = 1e9f;
        hi[c] = -1e9f;
    }
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        if (part->scene || !part->verts || part->lod_in > 0.0f) continue;
        if (kind == 1 ? part->instance != id : kind == 2 ? part->mesh_no != id : kind == 3 ? !wt_blade_part(part, id) : 0) continue;
        /* the whole car: its markers and dummies of a triangle or two (often far from it) left out */
        if (!kind && part->icount < 12) continue;
        /* the vertices its triangles use: a piece detached from a mesh keeps the whole mesh's vertices */
        for (v = 0; v < (part->indices ? part->icount : part->vcount); v++) {
            float q[3];
            wt_lay_point(part, part->verts + (size_t)(part->indices ? part->indices[v] : v) * 8, q);
            for (c = 0; c < 3; c++) {
                if (q[c] < lo[c]) lo[c] = q[c];
                if (q[c] > hi[c]) hi[c] = q[c];
            }
            any = 1;
        }
    }
    g_m = was;
    return any;
}

/* The nearest of the cabin's glass (its parts with the windscreen's unwrap, ~Rain Windscreen) a ray meets, whatever
   the view: its distance in *t; 1 found. */
int spin_wipers_glass_ray(const float o[3], const float d[3], float *t) {
    SpinModel *was = g_m;
    float best = 1e30f;
    int p, i, k, hit = 0;
    use_player();
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        if (!part->rg_at || !part->verts || !part->indices || part->lod_in > 0.0f) continue;
        for (i = 0; i + 2 < part->icount; i += 3) {
            float a[3], b[3], c[3], e1[3], e2[3], pv[3], tv[3], qv[3], det, u, v, s;
            wt_lay_point(part, part->verts + (size_t)part->indices[i] * 8, a);
            wt_lay_point(part, part->verts + (size_t)part->indices[i + 1] * 8, b);
            wt_lay_point(part, part->verts + (size_t)part->indices[i + 2] * 8, c);
            for (k = 0; k < 3; k++) {
                e1[k] = b[k] - a[k];
                e2[k] = c[k] - a[k];
            }
            pv[0] = d[1] * e2[2] - d[2] * e2[1];
            pv[1] = d[2] * e2[0] - d[0] * e2[2];
            pv[2] = d[0] * e2[1] - d[1] * e2[0];
            det = e1[0] * pv[0] + e1[1] * pv[1] + e1[2] * pv[2];
            if (fabsf(det) < 1e-12f) continue;
            for (k = 0; k < 3; k++) tv[k] = o[k] - a[k];
            u = (tv[0] * pv[0] + tv[1] * pv[1] + tv[2] * pv[2]) / det;
            if (u < 0.0f || u > 1.0f) continue;
            qv[0] = tv[1] * e1[2] - tv[2] * e1[1];
            qv[1] = tv[2] * e1[0] - tv[0] * e1[2];
            qv[2] = tv[0] * e1[1] - tv[1] * e1[0];
            v = (d[0] * qv[0] + d[1] * qv[1] + d[2] * qv[2]) / det;
            if (v < 0.0f || u + v > 1.0f) continue;
            s = (e2[0] * qv[0] + e2[1] * qv[1] + e2[2] * qv[2]) / det;
            if (s < best) {
                best = s;
                hit = 1;
            }
        }
    }
    if (hit) *t = best;
    g_m = was;
    return hit;
}

/* The point of the triangle (a, b, c) nearest p: a corner, a point of an edge or of the face, by the region p projects
   into. */
static void wt_tri_nearest(const float p[3], const float a[3], const float b[3], const float c[3], float out[3]) {
    float ab[3], ac[3], ap[3], bp[3], cp[3], d1, d2, d3, d4, d5, d6, va, vb, vc, v, w;
    int k;
    for (k = 0; k < 3; k++) {
        ab[k] = b[k] - a[k];
        ac[k] = c[k] - a[k];
        ap[k] = p[k] - a[k];
        bp[k] = p[k] - b[k];
        cp[k] = p[k] - c[k];
    }
    d1 = ab[0] * ap[0] + ab[1] * ap[1] + ab[2] * ap[2];
    d2 = ac[0] * ap[0] + ac[1] * ap[1] + ac[2] * ap[2];
    d3 = ab[0] * bp[0] + ab[1] * bp[1] + ab[2] * bp[2];
    d4 = ac[0] * bp[0] + ac[1] * bp[1] + ac[2] * bp[2];
    d5 = ab[0] * cp[0] + ab[1] * cp[1] + ab[2] * cp[2];
    d6 = ac[0] * cp[0] + ac[1] * cp[1] + ac[2] * cp[2];
    vc = d1 * d4 - d3 * d2;
    vb = d5 * d2 - d1 * d6;
    va = d3 * d6 - d5 * d4;
    if (d1 <= 0.0f && d2 <= 0.0f) {
        memcpy(out, a, 3 * sizeof(float));
    } else if (d3 >= 0.0f && d4 <= d3) {
        memcpy(out, b, 3 * sizeof(float));
    } else if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        v = d1 / (d1 - d3);
        for (k = 0; k < 3; k++) out[k] = a[k] + ab[k] * v;
    } else if (d6 >= 0.0f && d5 <= d6) {
        memcpy(out, c, 3 * sizeof(float));
    } else if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        w = d2 / (d2 - d6);
        for (k = 0; k < 3; k++) out[k] = a[k] + ac[k] * w;
    } else if (va <= 0.0f && d4 - d3 >= 0.0f && d5 - d6 >= 0.0f) {
        w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        for (k = 0; k < 3; k++) out[k] = b[k] + (c[k] - b[k]) * w;
    } else {
        float s = va + vb + vc;
        v = s != 0.0f ? vb / s : 0.0f;
        w = s != 0.0f ? vc / s : 0.0f;
        for (k = 0; k < 3; k++) out[k] = a[k] + ab[k] * v + ac[k] * w;
    }
}

/* The glass of a kind nearest a point (spin.h): the cabin's glass (the parts with the windscreen's unwrap, nearest
   level of detail), each face's normal on the outward side, kept by its kind; a first pass finds the nearest point, a
   second one sums the normals of the faces within the radius of it. */
float spin_wipers_glass_near(int kind, const char *mesh, const float p[3], const float centre[3], float radius, float at[3], float n[3]) {
    SpinModel *was = g_m;
    float best = 1e30f, sum[3] = {0.0f, 0.0f, 0.0f}, cap = 3.14159265f * radius * radius, l;
    int pass, pi, i, k;
    use_player();
    for (pass = 0; pass < 2 && (pass == 0 || best < 1e29f); pass++) {
        for (pi = 0; pi < g_part_count; pi++) {
            const SpinPart *part = &g_parts[pi];
            if (!part->rg_at || !part->verts || !part->indices || part->lod_in > 0.0f) continue;
            if (kind == 2 && (!mesh || !g_wt_names || part->mesh_no < 0 || part->mesh_no >= g_wt_names_n || !wf_mesh_eq(g_wt_names[part->mesh_no], mesh)))
                continue;
            for (i = 0; i + 2 < part->icount; i += 3) {
                float a[3], b[3], c[3], e1[3], e2[3], fn[3], d[3], q[3], dist, area, wgt;
                wt_lay_point(part, part->verts + (size_t)part->indices[i] * 8, a);
                wt_lay_point(part, part->verts + (size_t)part->indices[i + 1] * 8, b);
                wt_lay_point(part, part->verts + (size_t)part->indices[i + 2] * 8, c);
                for (k = 0; k < 3; k++) {
                    e1[k] = b[k] - a[k];
                    e2[k] = c[k] - a[k];
                    d[k] = (a[k] + b[k] + c[k]) / 3.0f - centre[k];
                }
                fn[0] = e1[1] * e2[2] - e1[2] * e2[1];
                fn[1] = e1[2] * e2[0] - e1[0] * e2[2];
                fn[2] = e1[0] * e2[1] - e1[1] * e2[0];
                l = sqrtf(fn[0] * fn[0] + fn[1] * fn[1] + fn[2] * fn[2]);
                if (!(l > 1e-10f)) continue;
                area = 0.5f * l;
                for (k = 0; k < 3; k++) fn[k] /= l;
                /* the outward side: away from the car's middle (whatever the face's winding, a glass of two layers too) */
                if (fn[0] * d[0] + fn[1] * d[1] + fn[2] * d[2] < 0.0f)
                    for (k = 0; k < 3; k++) fn[k] = -fn[k];
                /* the windscreen faces ahead (the car's -z) more than aside, the rear window back, neither of them down */
                if (kind == 0 && (-fn[2] < 0.2f || -fn[2] < fabsf(fn[0]) || fn[1] < -0.2f)) continue;
                if (kind == 1 && (fn[2] < 0.2f || fn[2] < fabsf(fn[0]) || fn[1] < -0.2f)) continue;
                if (pass == 0) {
                    wt_tri_nearest(p, a, b, c, q);
                    for (k = 0; k < 3; k++) d[k] = q[k] - p[k];
                    dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    if (dist < best) {
                        best = dist;
                        memcpy(at, q, sizeof(q));
                    }
                    continue;
                }
                wt_tri_nearest(at, a, b, c, q);
                for (k = 0; k < 3; k++) d[k] = q[k] - at[k];
                dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                if (dist >= radius) continue;
                /* weighed by its area (at most the disc's: a large face counts as the disc it covers) and its nearness */
                wgt = (area < cap ? area : cap) * (1.0f - dist / radius);
                for (k = 0; k < 3; k++) sum[k] += fn[k] * wgt;
            }
        }
    }
    g_m = was;
    l = sqrtf(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
    if (best > 1e29f || !(l > 1e-12f)) return -1.0f;
    for (k = 0; k < 3; k++) n[k] = sum[k] / l;
    return best;
}

float spin_wipers_ground(void) {
    SpinModel *was = g_m;
    float g;
    use_player();
    g = -g_floor_lift;
    g_m = was;
    return g;
}

/* What the tool draws over the player's car (wt_marks_draw). */
static SpinWiperMarks g_wt_marks;

void spin_wipers_marks(const SpinWiperMarks *m) {
    g_wt_marks_on = m != 0;
    if (m) g_wt_marks = *m;
}

static void wt_tri(float *xyz, int *nv, const float a[3], const float b[3], const float c[3]) {
    memcpy(xyz + (size_t)*nv * 3, a, 3 * sizeof(float));
    memcpy(xyz + (size_t)(*nv + 1) * 3, b, 3 * sizeof(float));
    memcpy(xyz + (size_t)(*nv + 2) * 3, c, 3 * sizeof(float));
    *nv += 3;
}

static void wt_flush(float *xyz, float *uv, uint16_t *idx, int *nv) {
    int i;
    if (*nv <= 0) return;
    for (i = 0; i < *nv; i++) idx[i] = (uint16_t)i;
    gfx_basic_client(xyz, uv);
    gfx_draw_indexed_client(idx, *nv);
    *nv = 0;
}

/* A small box about a point (the pivot), and a thin one along a segment (the axis). */
static void wt_box(float *xyz, int *nv, const float a[3], const float b[3], float h) {
    float c[8][3];
    static const int f[12][3] = {{0, 1, 2}, {0, 2, 3}, {4, 6, 5}, {4, 7, 6}, {0, 4, 5}, {0, 5, 1}, {1, 5, 6}, {1, 6, 2}, {2, 6, 7}, {2, 7, 3}, {3, 7, 4}, {3, 4, 0}};
    int i;
    for (i = 0; i < 8; i++) {
        const float *e = i < 4 ? a : b;
        c[i][0] = e[0] + ((i & 3) == 1 || (i & 3) == 2 ? h : -h);
        c[i][1] = e[1] + ((i & 3) >= 2 ? h : -h);
        c[i][2] = e[2];
        c[i][2] += (i < 4 ? -h : h) * (a[0] == b[0] && a[1] == b[1] && a[2] == b[2] ? 1.0f : 0.0f);
    }
    for (i = 0; i < 12; i++) wt_tri(xyz, nv, c[f[i][0]], c[f[i][1]], c[f[i][2]]);
}

static void wt_turn(const float v[3], const float n[3], float a, float out[3]) {
    float c = cosf(a), s = sinf(a), d = v[0] * n[0] + v[1] * n[1] + v[2] * n[2], x[3];
    int k;
    x[0] = n[1] * v[2] - n[2] * v[1];
    x[1] = n[2] * v[0] - n[0] * v[2];
    x[2] = n[0] * v[1] - n[1] * v[0];
    for (k = 0; k < 3; k++) out[k] = v[k] * c + x[k] * s + n[k] * d * (1.0f - c);
}

/* The parts of a kind (SpinWiperMarks: 1 an instance, 2 a mesh, 3 the file's blade), drawn where they are now, in the
   colour set (the selection, the piece under the pointer). */
static void wt_tint(int kind, int id, float *xyz, float *uv, uint16_t *idx, int *nv) {
    int p, t;
    if (kind <= 0) return;
    for (p = 0; p < g_part_count; p++) {
        const SpinPart *part = &g_parts[p];
        float wmat[16];
        const float *wm = 0;
        int w;
        if (part->scene || !part->verts || !part->indices || wt_hidden(part)) continue;
        if (kind == 1 ? part->instance != id : kind == 2 ? part->mesh_no != id : !wt_blade_part(part, id)) continue;
        /* the nearest level of detail only (a mesh's levels lie over each other) */
        if (part->lod_in > 0.0f) continue;
        if ((w = part_wiper(part)) >= 0) {
            wiper_matrix(w, wmat);
            wm = wmat;
        }
        for (t = 0; t + 2 < part->icount; t += 3) {
            float a[3], b[3], c[3];
            wt_drawn_point(part, part->verts + (size_t)part->indices[t] * 8, wm, a);
            wt_drawn_point(part, part->verts + (size_t)part->indices[t + 1] * 8, wm, b);
            wt_drawn_point(part, part->verts + (size_t)part->indices[t + 2] * 8, wm, c);
            wt_tri(xyz, nv, a, b, c);
            if (*nv + 3 > 3 * 1024) wt_flush(xyz, uv, idx, nv);
        }
    }
    wt_flush(xyz, uv, idx, nv);
}

static void wt_marks_draw(const float *car_mv, DrawCache *dc) {
    static float xyz[3 * 3 * 1024], uv[2 * 3 * 1024];
    static uint16_t idx[3 * 1024];
    const SpinWiperMarks *m = &g_wt_marks;
    int nv = 0, p, k, b;
    if (!g_wt_marks_on || g_m != g_models[0] || g_draw_id != 0) return;
    cache_end(dc);
    gfx_rain_part(0, -1, 0);
    memset(uv, 0, sizeof(uv));
    g_cur_mv = car_mv;
    ffp_modelview();
    shader_unbind();
    gfx_basic_texture(0);
    gfx_basic_lighting(0);
    gfx_basic_alpha_test(0, 0.0f);
    gfx_cull(0);
    gfx_blend(1);
    gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    gfx_depth_write(0);
    gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_UV);
    gfx_depth_test(1);
    gfx_depth_func(GFX_LEQUAL);
    dv_roles();
    /* the piece under the pointer (white), then the selection (orange), over their surface */
    gfx_basic_color(1.0f, 1.0f, 1.0f, 0.28f);
    if (m->glow_kind && !(m->glow_kind == m->lit_kind && m->glow_id == m->lit_id)) wt_tint(m->glow_kind, m->glow_id, xyz, uv, idx, &nv);
    gfx_basic_color(1.0f, 0.55f, 0.05f, 0.45f);
    wt_tint(m->lit_kind, m->lit_id, xyz, uv, idx, &nv);
    /* the faces of the blade being chosen (orange), over the surface (depth tested, its own depth) */
    gfx_basic_color(1.0f, 0.55f, 0.05f, 0.65f);
    if (m->nfaces > 0 && m->mesh[0] && g_wt_names) {
        for (p = 0; p < g_part_count; p++) {
            const SpinPart *part = &g_parts[p];
            int t;
            if (!part->verts || !part->indices || part->wt_blade || part->mesh_no < 0 || part->mesh_no >= g_wt_names_n ||
                !wf_mesh_eq(g_wt_names[part->mesh_no], m->mesh))
                continue;
            for (t = 0; t < part->icount / 3; t++) {
                float a[3], bb[3], c[3];
                uint32_t f = WIPER_FACE(part->prim_rank, WT_TRI(part, t));
                int lo = 0, hi = m->nfaces - 1, in = 0;
                while (lo <= hi) {
                    int md = (lo + hi) / 2;
                    if (m->face[md] == f) {
                        in = 1;
                        break;
                    }
                    if (m->face[md] < f) lo = md + 1;
                    else hi = md - 1;
                }
                if (!in) continue;
                wt_lay_point(part, part->verts + (size_t)part->indices[t * 3] * 8, a);
                wt_lay_point(part, part->verts + (size_t)part->indices[t * 3 + 1] * 8, bb);
                wt_lay_point(part, part->verts + (size_t)part->indices[t * 3 + 2] * 8, c);
                wt_tri(xyz, &nv, a, bb, c);
                if (nv + 3 > 3 * 1024) wt_flush(xyz, uv, idx, &nv);
            }
        }
        wt_flush(xyz, uv, idx, &nv);
    }
    /* the Glass step: the transparent parts, given the rain (blue) or left dry (orange), the one under the pointer
       (white) */
    if (m->glass && m->glass_on && g_wt_glass_row && g_wt_glass_rows == g_part_count) {
        int pass;
        /* (glass 2: the rain shown, the one under the pointer only) */
        for (pass = m->glass == 2 ? 2 : 0; pass < 3; pass++) {
            if (pass == 0) gfx_basic_color(0.2f, 0.6f, 1.0f, 0.5f);
            else if (pass == 1) gfx_basic_color(1.0f, 0.45f, 0.1f, 0.5f);
            else gfx_basic_color(1.0f, 1.0f, 1.0f, 0.55f);
            for (p = 0; p < g_part_count; p++) {
                const SpinPart *part = &g_parts[p];
                int row = g_wt_glass_row[p], t, hot;
                if (row < 0 || row >= m->nglass || !part->verts || !part->indices || wt_hidden(part)) continue;
                hot = row == m->glass_hot;
                if (pass == 2 ? !hot : hot || (pass == 0) != (m->glass_on[row] != 0)) continue;
                for (t = 0; t + 2 < part->icount; t += 3) {
                    float a[3], bb[3], c[3];
                    wt_lay_point(part, part->verts + (size_t)part->indices[t] * 8, a);
                    wt_lay_point(part, part->verts + (size_t)part->indices[t + 1] * 8, bb);
                    wt_lay_point(part, part->verts + (size_t)part->indices[t + 2] * 8, c);
                    wt_tri(xyz, &nv, a, bb, c);
                    if (nv + 3 > 3 * 1024) wt_flush(xyz, uv, idx, &nv);
                }
            }
            wt_flush(xyz, uv, idx, &nv);
        }
    }
    /* the face under the pointer (white) */
    if (m->hover) {
        gfx_basic_color(1.0f, 1.0f, 1.0f, 0.5f);
        wt_tri(xyz, &nv, m->hover_tri[0], m->hover_tri[1], m->hover_tri[2]);
        wt_flush(xyz, uv, idx, &nv);
    }
    /* each blade's wiped surface on its glass (translucent, seen through the car), its pivot and its axis */
    gfx_depth_test(0);
    for (b = 0; b < m->blades && b < WIPER_BLADES; b++) {
        const float *pv = m->pivot[b], *n = m->axis[b];
        float e[3], s[3];
        int i;
        if (m->sector[b] && m->nsector[b] > 0) {
            gfx_basic_color(0.2f, 0.7f, 1.0f, b == m->active ? 0.38f : 0.18f);
            for (i = 0; i < m->nsector[b]; i++) {
                const float *q = m->sector[b] + (size_t)i * 9;
                wt_tri(xyz, &nv, q, q + 3, q + 6);
                if (nv + 3 > 3 * 1024) wt_flush(xyz, uv, idx, &nv);
            }
            wt_flush(xyz, uv, idx, &nv);
        }
        if (b != m->active) continue;
        for (k = 0; k < 3; k++) {
            e[k] = pv[k] + n[k] * 0.12f;
            s[k] = pv[k] - n[k] * 0.02f;
        }
        gfx_basic_color(1.0f, 0.15f, 0.15f, 0.9f);
        wt_box(xyz, &nv, pv, pv, 0.012f);
        wt_flush(xyz, uv, idx, &nv);
        gfx_basic_color(0.2f, 0.9f, 0.2f, 0.9f);
        {
            /* the axis: a thin quad pair along it */
            float side[3] = {n[1], n[2], n[0]}, q[4][3];
            float sd = side[0] * n[0] + side[1] * n[1] + side[2] * n[2], sl;
            for (k = 0; k < 3; k++) side[k] -= sd * n[k];
            sl = sqrtf(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
            if (sl > 0.0f)
                for (k = 0; k < 3; k++) side[k] *= 0.004f / sl;
            for (k = 0; k < 3; k++) {
                q[0][k] = s[k] - side[k];
                q[1][k] = s[k] + side[k];
                q[2][k] = e[k] + side[k];
                q[3][k] = e[k] - side[k];
            }
            wt_tri(xyz, &nv, q[0], q[1], q[2]);
            wt_tri(xyz, &nv, q[0], q[2], q[3]);
            wt_flush(xyz, uv, idx, &nv);
        }
    }
    gfx_basic_arrays_off(GFX_ARR_POS | GFX_ARR_UV);
    gfx_basic_color(1, 1, 1, 1);
    gfx_basic_texture(1);
    gfx_blend(0);
    gfx_depth_test(1);
    gfx_depth_write(1);
    /* the game's "<" of the car's parts (spec_materiaux_textures 7) */
    gfx_depth_func(GFX_LESS);
}
