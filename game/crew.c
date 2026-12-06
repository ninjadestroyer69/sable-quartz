/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "crew.h"

#include "common.h"
#include "fsutil.h"
#include "glview.h"
#include "gmt.h"
#include "image.h"
#include "plat.h"
#include "png.h"
#include "port.h"
#include "prof.h"
#include "settings.h"
#include "shaders.h"
#include "third_party/cgltf.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * The animated pit crew (crew.h; docs/PORTING.md "Animated pit crew"). A function of the port: the game has
 * none (spec_stands 8.2: no actor, no animation, sub_55BE70 opens no file). Everything below reads the port's own crew
 * set and the CrewView race.c gives; nothing of the simulation is read or written here.
 *
 * The set (crew.ini; docs/PORTING.md gives its keys): its roles (a kind: Wheel, Lollipop or Fuel; the meshes drawn; the
 * clips of each step), the clips' reference car (its four hubs) and the side of its garage, and a model (glTF 2.0
 * binary: one skeleton of nodes, skinned meshes, an animation per clip). Every point of the set is in its glTF frame:
 * right-handed, Y up, metres, the stall's mark at the origin, the car's front +Z, its left +X.
 */

#define ROLES_MAX 8
#define MAN_CHUNKS 16  /* a role's chunks at most (its meshes in pieces of GFX_SKIN_BONES bones, then its props') */
#define SETS_MAX 4     /* the sets loaded: the first by name, and the first of each car kind (crew.ini [Set] Kind) */
#define STEP_CLIPS 6
#define NODES_MAX 256
#define BLEND 0.25f    /* s: a step's pose blended from the last one's */
#define STAGGER 0.35f  /* s: each role leaves the garage this much after the one before */
#define INF 1.0e30f
#define LEAVE_M 4.0f   /* m: the car's R this far from the stall's mark after the release has left; the men go back */
#define GARAGED_M 3.0f /* m: the car's R this near its garage spot is parked in the garage: the men do not go back into it */
#define SEGS 32        /* a man's steps at most (a stop's, then his walks home with its wheels: Inst.trip) */
#define TRIPS 4        /* a man's walks home with a wheel at most, after a stop that ended early */
#define TRIP_GAP 0.5f  /* s: in the garage between two walks (not drawn), then his garage idle (TRIP_IDLE), then out */
#define TRIP_IDLE 0.6f
#define WHEEL_UP 0.30f /* m: a wheel this far above where a step picked it up is up in his hands (the walk home from there) */
#define WHEEL_OFF 0.02f /* m: the step's wheel node this far from its start: the man has the wheel (it leaves its place) */
#define CLEAR_M 0.35f  /* m: a man's body around his joints (out of the car's box: man_clear; in front of a wall: front_turns) */

/* Kinds: a wheel man (one wheel, the F1 sets); the gun man and the wheel carrier of one side of the car, two wheels each in
   turn (Wheel=front,rear; the GT sets: the gun man unscrews and takes the old wheel off, the carrier puts the new one on;
   Partner names the other); the lollipop man; the fuel man. */
enum { K_WHEEL, K_LOLLIPOP, K_FUEL, K_GUN, K_CARRIER };
enum { S_GARAGE, S_OUT, S_READY, S_CLOSE, S_GUIDE, S_STEADY, S_WORK, S_SIGNAL, S_DONE, S_RELEASE, S_AWAIT, S_DEPARTED,
       S_GO, S_PLUG, S_FILL, S_UNPLUG, S_BACK, S_END, S_CANCEL,
       /* the two-wheel men's (Gun, Carrier) */
       S_HOLD, S_SCREW, S_MOVE, S_WORK2, S_HOLD2, S_SCREW2, S_SIGNAL2, S_MOUNT, S_AFTER, S_PICKUP, S_STEADY2, S_MOUNT2,
       S_PUTAWAY,
       /* the stock-car set's chief: his pit board taken back once the car is on its mark */
       S_MATCH, S_STEPS };
static const char *const k_step[S_STEPS] = {"Garage", "Out", "Ready", "Close", "Guide", "Steady", "Work", "Signal", "Done", "Release",
                                            "Await", "Departed", "Go", "Plug", "Fill", "Unplug", "Back", "End", "Cancel",
                                            "Hold", "Screw", "Move", "Work2", "Hold2", "Screw2", "Signal2", "Mount", "After", "Pickup",
                                            "Steady2", "Mount2", "Putaway", "Match"};
/* The steps that loop (a list: its clips one after the other, again and again); the others play once (a list: in turn). */
static const uint8_t k_loop[S_STEPS] = {1, 0, 1, 0, 0, 1, 0, 0, 1, 0, 1, 0, 0, 0, 1, 0, 0, 1, 0,
                                        1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 0, 0, 0};
/* The car kinds (CrewView.kind, crew.ini [Set] Kind): an open-wheeler, a closed car, a stock car (a closed car under the
   game's stock car rules, ~Pit Crew Stock Cars); -1 unknown. */
enum { CAR_CLOSED = 0, CAR_OPEN = 1, CAR_STOCK = 2 };
/* The car's wheels the crew handles (crew.ini Carry): 0..3 the old ones (FL FR RL RR, the set's frame), 4..7 the new. */
#define CARRY_MAX 10
#define OBJS 8
/* Anchors: the point of the car a role keeps its place to (the reference car's against the real one). */
/* Filler: the set's Filler point put on the real car's fuel tank (HDV FuelTankPos) along the car, at the side of its right
   wheels (Right's x); without a tank line or a Filler point, as Right. */
enum { A_FL, A_FR, A_RL, A_RR, A_FRONT, A_REAR, A_MIDDLE, A_LEFT, A_RIGHT, A_FILLER, A_NONE };
static const char *const k_anchor[A_NONE] = {"FL", "FR", "RL", "RR", "Front", "Rear", "Middle", "Left", "Right", "Filler"};

typedef struct Sampler {
    int n, comps;
    float dt;      /* > 0: the keys are dt apart from time 0 (most clips), else times[] */
    float *times;  /* n, or 0 */
    float *vals;   /* n x comps */
} Sampler;

typedef struct Clip {
    char name[64];
    float dur;
    int16_t *rot, *tra; /* per node: its sampler, -1 none (the rest pose) */
} Clip;

typedef struct Node {
    int parent;
    float t[3], r[4], s[3];
} Node;

typedef struct Chunk {
    int mat;
    int nb;
    int16_t node[GFX_SKIN_BONES];
    float ibm[GFX_SKIN_BONES][16]; /* column-major */
    int vcount, icount, stride;    /* stride: the material's layout (rvert_stride), + 8 with skin */
    unsigned vbo, ibo;             /* the GPU path: the vertex with its joints and weights */
    float *bind;                   /* the processor's path: position, normal, uv (8 floats) per vertex */
    uint8_t *jw;                   /* joints then weights, 8 bytes per vertex */
    float *scratch;                /* the processor's path: 8 floats per vertex */
    uint8_t *out;                  /* the processor's path: the layout's bytes */
    float sphere[4];               /* bind space */
    int prop;                      /* a mesh of its role's Props: drawn only in its PropsSteps */
} Chunk;

typedef struct Mat {
    RMat r;
    unsigned tex;
    char name[48]; /* the model's material name (crew.ini Livery= names it) */
    int lv;        /* crew.ini Livery=: 1 + the pit crew's livery slot whose car map it wears (CrewView.livery), 0 none */
} Mat;

/* A wheel in a man's hands (crew.ini Carry=obj,clipA@tA,clipB@tB): from clip A's time tA to clip B's time tB (clips of
   his steps), the wheel object follows his WheelNode. */
typedef struct CarryDef {
    int obj;
    int ca, cb;
    float ta, tb;
    int unused; /* crew.ini Unused=: a new wheel's span when its tyre is not changed (put away, carried back) */
} CarryDef;

typedef struct Role {
    char name[32];
    int kind, wheel, wheel2, anchor, anchor2, lite, stopgo;
    char partner_name[32];
    int partner;
    int clip[S_STEPS][STEP_CLIPS];
    int nclip[S_STEPS];
    char meshes[512];
    char props[512];     /* Props: meshes of Meshes shown only in the steps of prop_steps (the fuel rig, out of the garage) */
    uint64_t prop_steps; /* PropsSteps: a bit per step */
    /* ReleaseAt: the release's moment in his Release step at the clips' speed (the stock set's wheel man waving the car
       off: his clip's event); UnplugAt: the nozzle out of the filler in his Unplug step (the stock set's fuel man walks his
       hose back after it). < 0: the step's end (the other sets, made before these keys). */
    float release_at, unplug_at;
    int chunk0, nchunk;
    int hips;      /* a node near the man's middle (blob shadow, culling): "body_hips" or the first joint */
    /* The car's wheels in his hands (WheelNode, Carry, Appear): the node, the spans, the times a new wheel shows before
       his hands take it (resting where they will). */
    char wheel_name[64];
    int wheel_node;
    CarryDef carry[CARRY_MAX];
    int ncarry;
    CarryDef appear[4];
    int nappear;
    /* The tool he works the car with (crew.ini Tool=<moved node>,<tip node>: a wheel gun, moved whole; Hose=<tip
       node>,<fixed node>: a fuel hose, its chain bent from its nozzle to its fixed end), and where its tip met the clips'
       car (cref: per wheel slot, the wheel's and the rear one's, or the filler), each hand's distance to the tip then. */
    char tool_names[2][64];
    int tool_node, tool_tip;
    int hose[16], nhose;
    int has_cref[2];
    float cref[2][3], hold_ref[2][2];
    float room; /* the lowest of his body's joints above the ground in all his clips: how far he may be lowered */
    /* His farthest reach towards the clips' garage at his post: the farthest of his body's joints across, on the garage's
       side of the clips' car's centre line (reach), and that joint's place along (reach_z, the set's z: the car's front
       +Z), in the clips of his steps out of the garage's (all but Garage, Out, Back, End and Cancel); -INF without such
       a clip. A lollipop man's post is kept in front of the garage's front with it (front_turns). */
    float reach, reach_z;
} Role;

typedef struct Seg {
    int step;
    float a, b, rate;
    /* A walk home with a wheel after a stop that ended early (Inst.trip; else all 0): the step's own time at a (its
       clips played from there), the man moved whole in his data frame (x, z) by d0 at a, then towards d1, reached at rb
       (smoothly), its trip (1 + the trip's index, 0 none) and its part (1 the step that picks the wheel up, 2 the walk
       home), the clock the wheel leaves its place in his hands (< 0: in his hands from a). */
    float off, d0[2], d1[2], rb, lift;
    int trip, part;
} Seg;

/* A man's walk home with one of the car's wheels after a stop that ended early ("A stop that ends early", trips_plan):
   the wheel (the object), whether it was in his hands then; the step that picks it up from where it lies (-1: the walk
   home picks it up itself, or it is in his hands), from its own time pick_off (the span of the plan that took it there)
   to pick_carry (up in his hands), the wheel leaving its place at pick_lift; the walk home (Back, Cancel) from home_off
   (0, or its own carry time when the wheel is already in his hands), the wheel leaving its place at home_lift; the
   moves of the man for each (data frame x, z: from where he stands to the clip's place, then so that his hands meet the
   wheel), and, out again for it, the move his Out ends with (od: where that step begins). */
typedef struct Trip {
    int obj, held, pick, home;
    float pick_off, pick_lift, pick_carry, home_off, home_lift;
    float pd0[2], pd1[2], hd0[2], hd1[2], od[2];
} Trip;

typedef struct Man {
    int on;            /* drawn this frame */
    int props_on;      /* its role's Props drawn (the step is one of its PropsSteps) */
    int props_said;    /* the props' state the journal said last */
    int push_side;     /* man_clear: the side of the car's box he was moved out by (-1 none yet) */
    float push;        /* how far (m), the most this stop: he is never put back into the car */
    float push_w[2];   /* that move in the world (x, z): the wheel he carries goes with him */
    float model[16];   /* data frame -> world */
    int flip;          /* the model turns the faces over */
    float centre[3];   /* world, for the view's tests */
    float ground[3];   /* the blob shadow's centre */
    float *pal;        /* the palettes of its role's chunks, rows (12 floats a bone) */
    int pal_cap;
    /* the processor's path (~Pit Crew CPU Skinning): his role's chunks' vertices this frame, a buffer each */
    unsigned dvbo[MAN_CHUNKS], dframe[MAN_CHUNKS];
} Man;

typedef struct Inst {
    int live;
    int set;    /* its set (g_sets): its car's kind's, taken at the call */
    int posed;  /* its men were posed this frame (CrewView.near): its wheels in their hands are known */
    float pose_clock; /* the session's clock they were posed at */
    int paced;  /* ~Pit Crew Sets The Minimum Stop at the call: the gestures at the set's pace, the stop waits for them */
    float pace;
    int logged; /* the log's lines of this stop: 1 called, 2 the service's times */
    CrewView v;
    /* t_cut: the stop ended before its men were back (crew_set, "A stop that ends early"): each man's steps up to then,
       then his way back (seg_cut); 0 none. clock_off: added to the session's clock once a new session's clock went back
       during that walk (its steps keep their own clock). */
    float t_call, t_app, t_cut, t_left, clock_off;
    /* The service's windows as last seen during it: after the release the game's (or the AI's) jacks and fuel clocks are
       gone, but the men's steps (Done, Back) and the wheels put down still follow what was done. */
    int kept;
    float up[4], down[4], fuel0, fuel1, t0, release;
    int filler_said; /* the journal gave the fuel man's place on the filler */
    int hubs_said;   /* the journal gave the real car's hubs against the set's */
    int held_said;   /* the journal said the car is in its garage, the men held at their posts */
    unsigned back_said; /* the journal said the man back in the garage, gone (bit per role) */
    int tool_said[ROLES_MAX]; /* the journal gave the man's tool on the real car (bit per wheel slot) */
    float tool_best[ROLES_MAX][2], tool_best_t[ROLES_MAX][2], tool_res[ROLES_MAX][2][3]; /* the tool's tip nearest its contact,
                                                                                            when, its place against the real one then */
    /* port tool: before the service, how far each man's frame went from the stall's mark and the car from it (the men
       stay at the stall while the car comes: journal at the service's start) */
    float pre_man, pre_car;
    int pre_who, pre_said;
    /* The car's wheels the crew handles: each object's state this frame (0 none: on its hub or not there; 1 off the hub and
       drawn at place; 2 an old one taken away, 3 a new one on its hub), its hub's frame latched (the car's wheel centre in
       the world: an old one's until it leaves the hub, a new one's until it is on), the journal's last state. */
    int ostate[OBJS], osaid[OBJS], ohold[OBJS];
    float oplace[OBJS][16], ohub[OBJS][16];
    /* each place's ground (crew_wheel_carry): the clips' wheel's lowest point above the stall's ground, the weight of
       the real ground under it (1 resting, 0 at a hub or high in the hands) */
    float olift[OBJS], ogw[OBJS];
    /* this frame's real car in the set's frame (real_frame): each set wheel's real centre, the fuel man's filler */
    int rh_ok, rfill_ok;
    float rh[4][3], rfill[3];
    int stopgo, mirror;
    float t0_seen;
    float delta[ROLES_MAX][3];
    /* each man turned about the stall's mark at his post, radians (front_turns: a lollipop man whose post is inside the
       garage's front), the turns made for this call (turn_ok) */
    float turn[ROLES_MAX];
    int turn_ok;
    Man man[ROLES_MAX];
    /* crew_test_clock's moments: the clock last seen, the service's start and release, the crew gone, its call */
    float tc_now, tc_t0, tc_rel, tc_gone, tc_call;
    int tc_have;
    int men_out; /* its men not yet gone back into the garage (its roles shown), -1 not counted yet */
    /* A stop that ends early (trips_plan): each man's walks home with the car's wheels left out of their hubs; each
       wheel then (omode: 0 as it was when the stop ended, its state cut_state at its place orest; 1 as its steps
       carry it, a man already on his way home with it; 2 brought home by its trip otrip = role x TRIPS + k), the place a
       wheel was in when a walk home took it in his hands (olatch, olatch_seg its step, olatch_ok); omove: the snapshot's
       distance a wheel in a man's hands has moved since his span took it (trips_plan). */
    Trip trip[ROLES_MAX][TRIPS];
    int ntrip[ROLES_MAX];
    int omode[OBJS], otrip[OBJS], cut_state[OBJS], olatch_ok[OBJS], olatch_seg[OBJS];
    float orest[OBJS][16], olatch[OBJS][16], omove[OBJS];
} Inst;

/* ~Pit Crew Team Colours (crew_team_livery): a material the meshes crew.ini TeamSuit= / TeamHelmet= name are drawn
   with, its neutral map at the coloured maps' side (RGBA) and the motif's region of each texel (0 the map's own, 1 to 3
   the car's colours), each region's mean brightness in the neutral map */
#define TEAM_MATS 4
#define TEAM_PARTS 8
#define TEAM_SUIT 0
#define TEAM_HELMET 1
typedef struct TeamSet {
    int mat, w, h;
    uint8_t *reg, *rgba;
    float lref[4];
} TeamSet;

typedef struct Set {
    int loaded;
    char name[64], dir[PATH_CAP];
    int garage_right;
    float hub[4][3];
    int has_filler;
    float filler[3];
    /* [Set] Tyre=radius,half width: the clips' car's wheel (the wheel node at its centre, its axle the node's x) */
    int has_tyre;
    float tyre[2];
    /* [Set] ArmL / ArmR=<upper arm>,<forearm>,<hand>, Spine=<node>, Hips=<node>: the skeleton's arms (a two-bone reach
       to the real car's nut, wheel and filler), the node the upper body leans at, the man's middle; -1 none */
    char arm_names[2][3][48], spine_name[48], hips_name[48];
    int arm[2][3], spine, hips;
    /* each new wheel's node turn on its hub in the clips (the end of a Carry span that puts it on), column-major 3 x 3:
       the node's frame against the wheel's own (wheel_frame) */
    float hub_turn[4][9];
    int kind;             /* [Set] Kind: 1 Open (open-wheelers), 0 Closed, -1 any (~Pit Crew Car Kind picks the set) */
    int nodes;
    Node node[NODES_MAX];
    int order[NODES_MAX]; /* parents first */
    int nclips;
    Clip *clips;
    int nsamp;
    Sampler *samp;
    int nmats;
    Mat *mats;
    int nchunks;
    Chunk *chunks;
    int nroles;
    Role role[ROLES_MAX];
    int cpu;              /* the processor turns the vertices (~Pit Crew CPU Skinning, or a program refused) */
    unsigned lv_mask;     /* [Set] Livery=: the pit crew's livery slots its materials wear (bit k: CREW_LIVERY_FIRST + k) */
    int team_n;           /* the materials coloured (~Pit Crew Team Colours) */
    TeamSet team[TEAM_MATS];
    int team_parts;       /* [Set] TeamSuit=, TeamHelmet=: the meshes the motif colours, and their part (TEAM_SUIT...) */
    int team_named;       /* a TeamSuit= or TeamHelmet= line was read, even empty: no default meshes (team_build) */
    char team_mesh[TEAM_PARTS][48];
    int team_kind[TEAM_PARTS];
    int tris_role[ROLES_MAX];
    unsigned blob;        /* the men's blob shadow map */
} Set;

/* The sets loaded (crew_load), each shared by the instances of its kind; g_set is the one being worked with: every
   function below that reads the set reads the current one, set (set_use) by the instance it works for. */
static Set g_sets[SETS_MAX];
static int g_nsets;
static Set *g_cur = &g_sets[0];
#define g_set (*g_cur)
/* The instances: slot 0 the local player's car, CREW_SLOT_AI(i) AI car i's (grown as slots are fed). */
static Inst *g_inst;
static int g_ninst;
static int g_test_mirror; /* test word "crewmirror" */
static int g_journal_all; /* test word "crewlogall": every crew's detailed journal, not only the player's */
#define JOURNAL(slot) ((slot) == 0 || g_journal_all)

void crew_test_journal(int all) {
    g_journal_all = all != 0;
}

static void set_use(int k) {
    g_cur = &g_sets[k >= 0 && k < g_nsets ? k : 0];
}

void crew_test_mirror(int on) {
    g_test_mirror = on != 0;
}

/* An instance, made (zeroed) when the slot is fed the first time. */
static Inst *inst_of(int slot, int make) {
    if (slot < 0) return 0;
    if (slot >= g_ninst) {
        int n = slot + 1 > 2 * g_ninst ? slot + 1 : 2 * g_ninst;
        if (!make) return 0;
        g_inst = xrealloc(g_inst, (size_t)n * sizeof(Inst));
        memset(g_inst + g_ninst, 0, (size_t)(n - g_ninst) * sizeof(Inst));
        g_ninst = n;
    }
    return &g_inst[slot];
}

int crew_test_clock(int slot, float t[5]) {
    const Inst *in = inst_of(slot, 0);
    if (!in) return 0;
    t[4] = in->tc_call;
    t[0] = in->tc_now;
    t[1] = in->tc_t0;
    t[2] = in->tc_rel;
    t[3] = in->tc_gone;
    return in->tc_have;
}

int crew_idle(int slot) {
    const Inst *in = inst_of(slot, 0);
    return !in || !in->live || in->men_out == 0;
}
/* scratch of the poses (the largest skeleton: NODES_MAX): t r s a node, the last step's, the world of each node */
static float g_local[NODES_MAX * 10], g_prev[NODES_MAX * 10], g_world[NODES_MAX * 16];
/* "prof pitcrew:" counts (crew_prof_tail). */
static unsigned g_p_inst, g_p_men, g_p_tris, g_p_draws, g_p_posed;
static uint64_t g_p_pose_us, g_p_draw_us;

static int g_quiet; /* a snapshot of an instance's wheels (trips_plan): its journal held */
static int g_snap;  /* the same: how far each wheel in a man's hands has moved since his span took it (Inst.omove) */
static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
    char line[400];
    va_list ap;
    if (g_quiet) return;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    glview_log(line);
}

/* ---- matrices (column-major, as gfx.h) ---- */

static void m_trs(float m[16], const float t[3], const float q[4], const float s[3]) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    m[0] = (1 - 2 * (y * y + z * z)) * s[0];
    m[1] = (2 * (x * y + z * w)) * s[0];
    m[2] = (2 * (x * z - y * w)) * s[0];
    m[3] = 0;
    m[4] = (2 * (x * y - z * w)) * s[1];
    m[5] = (1 - 2 * (x * x + z * z)) * s[1];
    m[6] = (2 * (y * z + x * w)) * s[1];
    m[7] = 0;
    m[8] = (2 * (x * z + y * w)) * s[2];
    m[9] = (2 * (y * z - x * w)) * s[2];
    m[10] = (1 - 2 * (x * x + y * y)) * s[2];
    m[11] = 0;
    m[12] = t[0];
    m[13] = t[1];
    m[14] = t[2];
    m[15] = 1;
}

/* out = a x b, affine (the last rows 0 0 0 1). */
static void m_mul(float out[16], const float a[16], const float b[16]) {
    float r[16];
    int c, k;
    for (c = 0; c < 4; c++) {
        for (k = 0; k < 3; k++) r[c * 4 + k] = a[k] * b[c * 4] + a[4 + k] * b[c * 4 + 1] + a[8 + k] * b[c * 4 + 2] + (c == 3 ? a[12 + k] : 0.0f);
        r[c * 4 + 3] = c == 3 ? 1.0f : 0.0f;
    }
    memcpy(out, r, sizeof(r));
}

static void m_point(const float m[16], const float p[3], float out[3]) {
    int k;
    float r[3];
    for (k = 0; k < 3; k++) r[k] = m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k];
    memcpy(out, r, sizeof(r));
}

/* out = m^-1, affine (a mirror allowed). */
static void m_inv(float out[16], const float m[16]) {
    float a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10], det, r[16];
    int k;
    det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (fabsf(det) < 1e-12f) det = 1e-12f;
    det = 1.0f / det;
    r[0] = (e * i - f * h) * det;
    r[4] = (c * h - b * i) * det;
    r[8] = (b * f - c * e) * det;
    r[1] = (f * g - d * i) * det;
    r[5] = (a * i - c * g) * det;
    r[9] = (c * d - a * f) * det;
    r[2] = (d * h - e * g) * det;
    r[6] = (b * g - a * h) * det;
    r[10] = (a * e - b * d) * det;
    r[3] = r[7] = r[11] = 0;
    for (k = 0; k < 3; k++) r[12 + k] = -(r[k] * m[12] + r[4 + k] * m[13] + r[8 + k] * m[14]);
    r[15] = 1;
    memcpy(out, r, sizeof(r));
}

/* ---- the set's text (crew.ini) ---- */

static int anchor_of(const char *v) {
    int k;
    for (k = 0; k < A_NONE; k++) {
        if (strcasecmp(v, k_anchor[k]) == 0) return k;
    }
    return A_NONE;
}

/* crew.ini [Set] Kind: Open, Closed, Stock (the cars the set is for); anything else -1 (any car). */
static int kind_of(const char *v) {
    return strncasecmp(v, "Open", 4) == 0 ? CAR_OPEN : strncasecmp(v, "Closed", 6) == 0 ? CAR_CLOSED : strncasecmp(v, "Stock", 5) == 0 ? CAR_STOCK : -1;
}

static const char *kind_words(int kind) {
    return kind == CAR_OPEN ? "open wheels" : kind == CAR_CLOSED ? "closed wheels" : kind == CAR_STOCK ? "stock cars" : "any car";
}

static int wheel_of(const char *v) {
    static const char *const k[4] = {"FL", "FR", "RL", "RR"};
    int i;
    for (i = 0; i < 4; i++) {
        if (strcasecmp(v, k[i]) == 0) return i;
    }
    return -1;
}

static int clip_index(const char *name) {
    int i;
    for (i = 0; i < g_set.nclips; i++) {
        if (strcmp(g_set.clips[i].name, name) == 0) return i;
    }
    return -1;
}

/* A [Role]'s step: its clips by name, comma-separated. */
static void role_step(Role *ro, int step, const char *list) {
    char buf[1024], *p, *q;
    str_copy(buf, sizeof(buf), list);
    ro->nclip[step] = 0;
    for (p = buf; p && *p && ro->nclip[step] < STEP_CLIPS; p = q) {
        int c;
        q = strchr(p, ',');
        if (q) *q++ = 0;
        p = str_trim(p);
        c = clip_index(p);
        if (c < 0) {
            say("pitcrew: set %s: role %s, %s: no clip %s in the model", g_set.name, ro->name, k_step[step], p);
            continue;
        }
        ro->clip[step][ro->nclip[step]++] = c;
    }
}

/* A list of steps (PropsSteps): a bit per step named. */
static uint64_t steps_of(const char *list) {
    char buf[512], *p, *q;
    uint64_t bits = 0;
    int s;
    str_copy(buf, sizeof(buf), list);
    for (p = buf; p && *p; p = q) {
        q = strchr(p, ',');
        if (q) *q++ = 0;
        p = str_trim(p);
        for (s = 0; s < S_STEPS; s++) {
            if (strcasecmp(p, k_step[s]) == 0) bits |= 1ull << s;
        }
    }
    return bits;
}

/* "clip@t": the clip and a time in it. */
static int clip_at(const Role *ro, const char *key, const char *v, int *clip, float *t) {
    char buf[128], *at;
    str_copy(buf, sizeof(buf), v);
    at = strchr(buf, '@');
    if (at) *at++ = 0;
    *clip = clip_index(str_trim(buf));
    *t = at ? (float)atof(at) : 0.0f;
    if (*clip < 0) say("pitcrew: set %s: role %s, %s: no clip %s in the model", g_set.name, ro->name, key, buf);
    return *clip >= 0;
}

/* A wheel object's name: o or n (old, new), then FL FR RL RR. */
static int obj_of(const char *v) {
    int w;
    if ((v[0] != 'o' && v[0] != 'n') || (w = wheel_of(v + 1)) < 0) return -1;
    return w + (v[0] == 'n' ? 4 : 0);
}

/* Carry=obj,clipA@tA,clipB@tB / Appear=obj,clip@t */
static void carry_read(Role *ro, const char *key, const char *val, int appear) {
    char buf[256], *f[3] = {0, 0, 0}, *p;
    int k = 0;
    CarryDef d;
    memset(&d, 0, sizeof(d));
    str_copy(buf, sizeof(buf), val);
    for (p = buf; p && k < 3; k++) {
        f[k] = str_trim(p);
        p = strchr(p, ',');
        if (p) *p++ = 0;
    }
    if (!f[0] || !f[1] || (d.obj = obj_of(str_trim(f[0]))) < 0 || !clip_at(ro, key, f[1], &d.ca, &d.ta)) {
        say("pitcrew: set %s: role %s: %s=%s not read", g_set.name, ro->name, key, val);
        return;
    }
    if (appear) {
        if (ro->nappear < 4) ro->appear[ro->nappear++] = d;
        return;
    }
    if (!f[2] || !clip_at(ro, key, f[2], &d.cb, &d.tb)) return;
    d.unused = appear == 2;
    if (ro->ncarry < CARRY_MAX) ro->carry[ro->ncarry++] = d;
}

static int read_vec3(const char *v, float out[3]) {
    return sscanf(v, "%f , %f , %f", &out[0], &out[1], &out[2]) == 3;
}

/* crew.ini: [Set] (Name, Model, ModelLow, Garage, HubFL...) then each [Role]. pass 0: the [Set] only (the model's file),
   pass 1: the roles, the model read. */
/* The nodes the port reads besides the skins' joints, read at pass 0 (part of the skeleton the clips move): the roles'
   WheelNode, Tool and Hose nodes, the set's arms, spine and hips. */
#define EXTRA_NAMES 48
static char g_wheel_names[EXTRA_NAMES][64];
static int g_nwheel_names;

/* A comma-separated list of node names into the extra names. */
static void extra_names(const char *list) {
    char buf[256], *p, *q;
    str_copy(buf, sizeof(buf), list);
    for (p = buf; p && *p && g_nwheel_names < EXTRA_NAMES; p = q) {
        q = strchr(p, ',');
        if (q) *q++ = 0;
        p = str_trim(p);
        if (*p) str_copy(g_wheel_names[g_nwheel_names++], 64, p);
    }
}

/* "a,b" into two names (the second may be empty). */
static void two_names(const char *v, char *a, char *b, size_t cap) {
    char buf[160], *c;
    str_copy(buf, sizeof(buf), v);
    c = strchr(buf, ',');
    if (c) *c++ = 0;
    str_copy(a, cap, str_trim(buf));
    str_copy(b, cap, c ? str_trim(c) : "");
}

/* "a,b,c" into three names. */
static void three_names(const char *v, char out[3][48]) {
    char buf[200], *p = buf, *q;
    int k;
    str_copy(buf, sizeof(buf), v);
    for (k = 0; k < 3; k++) {
        q = p ? strchr(p, ',') : 0;
        if (q) *q++ = 0;
        str_copy(out[k], 48, p ? str_trim(p) : "");
        p = q;
    }
}

/* [Set] Livery=<slot>,<material>[,<material>...] (a port feature, as the whole set): the model's materials that wear the
   car's livery map of a pit crew's slot in place of their own map. The slot by the VEH's name (pitbody, pithelmet,
   lollipop, refueler) or the game's material's (wcpitbody...): the maps the game gives its crew's generic materials
   (spec_modeles_voiture 6.7). The car's map goes through the material's UVs as the game's does (spec_modeles_voiture
   6.3): a material listed here must be mapped for the maps of the cars the set serves. Read once the materials are made
   (the second pass); a name the model does not have is reported and skipped (the light model may have other names). */
static void livery_line(const char *val) {
    static const char *const k_lv[CREW_LIVERY_SLOTS] = {"pitbody", "pithelmet", "lollipop", "refueler"};
    char buf[512], *p, *q;
    int slot = -1, k;
    str_copy(buf, sizeof(buf), val);
    q = strchr(buf, ',');
    if (q) *q++ = 0;
    p = str_trim(buf);
    for (k = 0; k < CREW_LIVERY_SLOTS; k++) {
        if (strcasecmp(p, k_lv[k]) == 0 || (strncasecmp(p, "wc", 2) == 0 && strcasecmp(p + 2, k_lv[k]) == 0)) slot = k;
    }
    if (slot < 0) {
        say("pitcrew: set %s: Livery=%s: not a pit crew's livery slot (pitbody, pithelmet, lollipop, refueler): skipped", g_set.name, val);
        return;
    }
    for (p = q; p && *p; p = q) {
        int found = 0;
        q = strchr(p, ',');
        if (q) *q++ = 0;
        p = str_trim(p);
        if (!*p) continue;
        for (k = 0; k < g_set.nmats; k++) {
            if (strcasecmp(g_set.mats[k].name, p) != 0) continue;
            g_set.mats[k].lv = slot + 1;
            found = 1;
        }
        if (found) g_set.lv_mask |= 1u << slot;
        say("pitcrew: set %s: Livery: material %s %s the car's %s map", g_set.name, p, found ? "wears" : "is not in the model: nothing wears",
            k_lv[slot]);
    }
}

static void team_line(const char *val, int kind);

static int read_ini(const char *path, int pass, char *model, size_t model_cap) {
    uint8_t *text = 0;
    size_t size = 0;
    char *p, *line, *next;
    int section = 0, low = port_on(PORT_PIT_CREW_LOW_MODEL);
    Role *ro = 0;
    char model_hi[96] = "", model_lo[96] = "";
    if (!read_file(path, &text, &size) || !text) return 0;
    text = xrealloc(text, size + 1);
    text[size] = 0;
    for (p = (char *)text; p && *p; p = next) {
        char *eq, *key, *val;
        next = strchr(p, '\n');
        if (next) *next++ = 0;
        line = str_trim(p);
        if (!line[0] || line[0] == ';' || line[0] == '#') continue;
        if (line[0] == '[') {
            section = strncasecmp(line, "[Set]", 5) == 0 ? 1 : strncasecmp(line, "[Role]", 6) == 0 ? 2 : 0;
            if (section == 2 && pass == 1) {
                ro = g_set.nroles < ROLES_MAX ? &g_set.role[g_set.nroles++] : 0;
                if (ro) {
                    memset(ro, 0, sizeof(*ro));
                    ro->wheel = ro->wheel2 = -1;
                    ro->anchor = ro->anchor2 = A_NONE;
                    ro->hips = -1;
                    ro->wheel_node = ro->partner = -1;
                    ro->tool_node = ro->tool_tip = -1;
                    ro->release_at = ro->unplug_at = -1.0f;
                }
            }
            continue;
        }
        eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        key = str_trim(line);
        val = str_trim(eq + 1);
        if (section == 1) {
            if (strcasecmp(key, "Name") == 0) str_copy(g_set.name, sizeof(g_set.name), val);
            else if (strcasecmp(key, "Model") == 0) str_copy(model_hi, sizeof(model_hi), val);
            else if (strcasecmp(key, "ModelLow") == 0) str_copy(model_lo, sizeof(model_lo), val);
            else if (strcasecmp(key, "Garage") == 0) g_set.garage_right = strcasecmp(val, "Left") != 0;
            else if (strncasecmp(key, "Hub", 3) == 0 && wheel_of(key + 3) >= 0) read_vec3(val, g_set.hub[wheel_of(key + 3)]);
            else if (strcasecmp(key, "Filler") == 0) g_set.has_filler = read_vec3(val, g_set.filler);
            else if (strcasecmp(key, "Kind") == 0) g_set.kind = kind_of(val);
            else if (strcasecmp(key, "Tyre") == 0) g_set.has_tyre = sscanf(val, "%f , %f", &g_set.tyre[0], &g_set.tyre[1]) == 2 && g_set.tyre[0] > 0;
            else if (strcasecmp(key, "ArmL") == 0 || strcasecmp(key, "ArmR") == 0) {
                three_names(val, g_set.arm_names[toupper((unsigned char)key[3]) == 'R']);
                if (pass == 0) extra_names(val);
            } else if (strcasecmp(key, "Spine") == 0) {
                str_copy(g_set.spine_name, sizeof(g_set.spine_name), val);
                if (pass == 0) extra_names(val);
            } else if (strcasecmp(key, "Hips") == 0) {
                str_copy(g_set.hips_name, sizeof(g_set.hips_name), val);
                if (pass == 0) extra_names(val);
            } else if (strcasecmp(key, "Livery") == 0 && pass == 1) {
                livery_line(val);
            } else if ((strcasecmp(key, "TeamSuit") == 0 || strcasecmp(key, "TeamHelmet") == 0) && pass == 0) {
                g_set.team_named = 1;
                team_line(val, strcasecmp(key, "TeamSuit") == 0 ? TEAM_SUIT : TEAM_HELMET);
            }
        } else if (section == 2 && pass == 0) {
            if (strcasecmp(key, "WheelNode") == 0 || strcasecmp(key, "Tool") == 0 || strcasecmp(key, "Hose") == 0) extra_names(val);
        } else if (section == 2 && pass == 1 && ro) {
            int s;
            if (strcasecmp(key, "Name") == 0) str_copy(ro->name, sizeof(ro->name), val);
            else if (strcasecmp(key, "Kind") == 0)
                ro->kind = strcasecmp(val, "Wheel") == 0 ? K_WHEEL : strcasecmp(val, "Fuel") == 0 ? K_FUEL : strcasecmp(val, "Gun") == 0 ? K_GUN
                         : strcasecmp(val, "Carrier") == 0 ? K_CARRIER : K_LOLLIPOP;
            else if (strcasecmp(key, "Wheel") == 0) {
                char w2[16];
                const char *c = strchr(val, ',');
                ro->wheel = wheel_of(val);
                if (c) {
                    size_t n = (size_t)(c - val);
                    str_copy(w2, sizeof(w2), str_trim((char *)c + 1));
                    ro->wheel2 = wheel_of(w2);
                    if (n < sizeof(w2)) {
                        memcpy(w2, val, n);
                        w2[n] = 0;
                        ro->wheel = wheel_of(str_trim(w2));
                    }
                }
            } else if (strcasecmp(key, "Anchor") == 0) ro->anchor = anchor_of(val);
            else if (strcasecmp(key, "Anchor2") == 0) ro->anchor2 = anchor_of(val);
            else if (strcasecmp(key, "Partner") == 0) str_copy(ro->partner_name, sizeof(ro->partner_name), val);
            else if (strcasecmp(key, "Carry") == 0) carry_read(ro, key, val, 0);
            else if (strcasecmp(key, "Appear") == 0) carry_read(ro, key, val, 1);
            else if (strcasecmp(key, "Unused") == 0) carry_read(ro, key, val, 2);
            else if (strcasecmp(key, "Lite") == 0) ro->lite = atoi(val) != 0;
            else if (strcasecmp(key, "StopGo") == 0) ro->stopgo = atoi(val) != 0;
            else if (strcasecmp(key, "Meshes") == 0) str_copy(ro->meshes, sizeof(ro->meshes), val);
            else if (strcasecmp(key, "Props") == 0) str_copy(ro->props, sizeof(ro->props), val);
            else if (strcasecmp(key, "PropsSteps") == 0) ro->prop_steps = steps_of(val);
            else if (strcasecmp(key, "WheelNode") == 0) str_copy(ro->wheel_name, sizeof(ro->wheel_name), val);
            else if (strcasecmp(key, "ReleaseAt") == 0) ro->release_at = (float)atof(val);
            else if (strcasecmp(key, "UnplugAt") == 0) ro->unplug_at = (float)atof(val);
            else if (strcasecmp(key, "Tool") == 0 || strcasecmp(key, "Hose") == 0) {
                two_names(val, ro->tool_names[0], ro->tool_names[1], sizeof(ro->tool_names[0]));
                ro->nhose = strcasecmp(key, "Hose") == 0 ? -1 : 0; /* resolved into the chain at the load */
            }
            else if (strchr(val, '@')) {
                /* Dismount=clip@t, Mount=clip@t: the carried wheel's keys before Carry (older sets), skipped */
            } else {
                for (s = 0; s < S_STEPS; s++) {
                    if (strcasecmp(key, k_step[s]) == 0) role_step(ro, s, val);
                }
            }
        }
    }
    free(text);
    if (pass == 0) str_copy(model, model_cap, low && model_lo[0] ? model_lo : model_hi);
    return 1;
}

/* ---- the model (glTF 2.0 binary, cgltf) ---- */

static int node_index(const cgltf_data *d, const cgltf_node *n) {
    return n ? (int)(n - d->nodes) : -1;
}

/* A sampler of the model copied into the set's own arrays (the model's file is let go after the load). */
static int sampler_add(const cgltf_animation_sampler *s, int comps) {
    Sampler *o;
    cgltf_size n = s->input->count, k;
    float t0 = 0, t1 = 0;
    int uniform = 1;
    if (!n || s->output->count < n) return -1;
    g_set.samp = xrealloc(g_set.samp, (size_t)(g_set.nsamp + 1) * sizeof(Sampler));
    o = &g_set.samp[g_set.nsamp];
    memset(o, 0, sizeof(*o));
    o->n = (int)n;
    o->comps = comps;
    o->vals = xmalloc(n * (size_t)comps * sizeof(float));
    for (k = 0; k < n; k++) cgltf_accessor_read_float(s->output, k, o->vals + k * (size_t)comps, (cgltf_size)comps);
    cgltf_accessor_read_float(s->input, 0, &t0, 1);
    if (n > 1) cgltf_accessor_read_float(s->input, 1, &t1, 1);
    o->dt = n > 1 ? t1 - t0 : 0.0f;
    if (t0 != 0.0f || !(o->dt > 0.0f)) uniform = 0;
    for (k = 2; uniform && k < n; k++) {
        float t;
        cgltf_accessor_read_float(s->input, k, &t, 1);
        if (fabsf(t - (float)k * o->dt) > 1e-4f) uniform = 0;
    }
    if (!uniform) {
        o->dt = 0;
        o->times = xmalloc(n * sizeof(float));
        for (k = 0; k < n; k++) cgltf_accessor_read_float(s->input, k, &o->times[k], 1);
    }
    return g_set.nsamp++;
}

/* The value of a sampler at time u (linear; a rotation normalized, the shorter way). */
static void sample(const Sampler *s, float u, float *out) {
    int k, c, n = s->n;
    float a = 0;
    const float *v0, *v1;
    if (n == 1 || u <= 0) {
        memcpy(out, s->vals, (size_t)s->comps * sizeof(float));
        return;
    }
    if (s->dt > 0) {
        float f = u / s->dt;
        k = (int)f;
        if (k >= n - 1) {
            memcpy(out, s->vals + (size_t)(n - 1) * (size_t)s->comps, (size_t)s->comps * sizeof(float));
            return;
        }
        a = f - (float)k;
    } else {
        int lo = 0, hi = n - 1;
        if (u >= s->times[n - 1]) {
            memcpy(out, s->vals + (size_t)(n - 1) * (size_t)s->comps, (size_t)s->comps * sizeof(float));
            return;
        }
        while (hi - lo > 1) {
            int mid = (lo + hi) / 2;
            if (s->times[mid] <= u) lo = mid;
            else hi = mid;
        }
        k = lo;
        a = (u - s->times[k]) / (s->times[k + 1] - s->times[k] > 1e-9f ? s->times[k + 1] - s->times[k] : 1e-9f);
    }
    v0 = s->vals + (size_t)k * (size_t)s->comps;
    v1 = v0 + s->comps;
    if (s->comps == 4) {
        float d = v0[0] * v1[0] + v0[1] * v1[1] + v0[2] * v1[2] + v0[3] * v1[3], sg = d < 0 ? -1.0f : 1.0f, l;
        for (c = 0; c < 4; c++) out[c] = v0[c] + (sg * v1[c] - v0[c]) * a;
        l = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]);
        if (l > 1e-9f) {
            for (c = 0; c < 4; c++) out[c] /= l;
        }
    } else {
        for (c = 0; c < s->comps; c++) out[c] = v0[c] + (v1[c] - v0[c]) * a;
    }
}

/* "duration": the clip's own length in its extras, else its last key. */
static float extras_duration(const cgltf_extras *e) {
    const char *p;
    if (!e || !e->data) return 0;
    p = strstr(e->data, "\"duration\"");
    if (!p) return 0;
    p = strchr(p, ':');
    return p ? (float)atof(p + 1) : 0.0f;
}

/* A mesh named in a role's list (its node's name or the mesh's own). */
static int listed(const char *list, const char *name) {
    const char *p = list;
    size_t n = name ? strlen(name) : 0;
    if (!n) return 0;
    while (p && *p) {
        const char *q = strchr(p, ',');
        size_t m = q ? (size_t)(q - p) : strlen(p);
        while (m && (*p == ' ')) {
            p++;
            m--;
        }
        while (m && p[m - 1] == ' ') m--;
        if (m == n && strncasecmp(p, name, n) == 0) return 1;
        p = q ? q + 1 : 0;
    }
    return 0;
}

/* The material of the crew: the game's own families, so that the men are lit as the scene (spec_shaders: DX7 L0DiffuseT0,
   DX9 L2SpecularT0 at the level Config.ini's ShaderLevel keeps; a name the game does not make falls to the level below,
   the game's rule), one stage: the set's map. White ambient and diffuse, a faint specular. */
static void material_make(Mat *m, const char *name, const char *map) {
    static const char *const k_shader[3] = {"L0DiffuseT0", "L1DiffuseT0", "L2SpecularT0"};
    GmtMaterial *g = calloc(1, sizeof(GmtMaterial));
    int l, k;
    if (!g) return;
    snprintf(g->name, sizeof(g->name), "PITCREW_%s", name);
    str_copy(g->texture, sizeof(g->texture), map);
    g->frame = -1;
    g->frames = 1;
    for (k = 0; k < 4; k++) {
        g->ambient[k] = 1.0f;
        g->diffuse[k] = 1.0f;
        g->specular[k] = k < 3 ? 0.12f : 1.0f;
        g->emissive[k] = 0.0f;
    }
    g->power = 16.0f;
    g->stage_count = 3;
    for (l = 0; l < 3; l++) {
        g->levels[l].first = l;
        g->levels[l].count = 1;
        str_copy(g->levels[l].shader, sizeof(g->levels[l].shader), k_shader[l]);
        str_copy(g->stages[l].texture, sizeof(g->stages[l].texture), map);
        g->stages[l].type = 1;
        g->stages[l].index = 0;
        g->stages[l].factor = 1.0f;
        g->stages[l].w140 = 1.0f;
        g->stages[l].mip_levels = -1;
        g->stages[l].rest_frame = -1;
        g->stages[l].frames = 1;
    }
    g->level = shader_level_pick(g);
    g->base = g->levels[g->level].first;
    shader_resolve(g, &m->r);
    free(g);
}

/* The image a material's texture shows, in the .glb's own binary chunk: its MSFT_texture_dds source when it has one (a
   DDS), else its own source (glTF's formats: PNG, the exporters' default, or JPEG); 0 without one. *name: the name it is
   made under, its format's ("pitcrew.dds", "pitcrew.png", "pitcrew.jpg"; anything else "pitcrew.jpg", refused by its
   reader). */
static const cgltf_image *image_bytes(const cgltf_data *d, const cgltf_texture *t, const uint8_t **bytes, size_t *size, const char **name) {
    const cgltf_image *im = t ? t->image : 0;
    cgltf_size e;
    if (!t) return 0;
    for (e = 0; e < t->extensions_count; e++) {
        /* MSFT_texture_dds: {"source": n} */
        if (t->extensions[e].name && strcmp(t->extensions[e].name, "MSFT_texture_dds") == 0 && t->extensions[e].data) {
            const char *p = strstr(t->extensions[e].data, "\"source\"");
            if (p && (p = strchr(p, ':'))) {
                long s = strtol(p + 1, 0, 10);
                if (s >= 0 && (cgltf_size)s < d->images_count) im = &d->images[s];
            }
        }
    }
    if (!im || !im->buffer_view || !im->buffer_view->buffer->data) return 0;
    *bytes = (const uint8_t *)im->buffer_view->buffer->data + im->buffer_view->offset;
    *size = im->buffer_view->size;
    *name = *size >= 4 && memcmp(*bytes, "DDS ", 4) == 0 ? "pitcrew.dds" : png_is(*bytes, *size) ? "pitcrew.png" : "pitcrew.jpg";
    return im;
}

/* The material's map: an image of the model (image_bytes), made by the drawing's own texture path (repeated, its levels:
   a DDS its stored ones, a JPEG or a PNG its levels made from the picture). A PNG is decoded here (png.c: the game reads
   none, so the drawing's picture files do not know it) and made as the drawing makes a decoded picture (gfx_tex_rgba,
   as tex_file does for a JPEG). Port tool: the time of the maps (g_maps_us, the set's journal line). */
static uint64_t g_maps_us;

static unsigned image_make(const cgltf_data *d, const cgltf_texture *t) {
    const uint8_t *bytes;
    size_t size;
    const char *name;
    const cgltf_image *im = image_bytes(d, t, &bytes, &size, &name);
    uint64_t t0 = prof_now();
    GlTex tex;
    if (!im) return 0;
    tex.tex = 0;
    glview_upload_name(name);
    if (png_is(bytes, size)) {
        Image pic;
        if (png_decode(bytes, size, &pic)) {
            tex = gfx_tex_rgba(pic.rgba, pic.width, pic.height, 1);
            image_free(&pic);
        } else {
            say("pitcrew: set %s: a PNG image cannot be read (%s): left white", g_set.name, im->name ? im->name : "?");
        }
    } else if ((size >= 4 && memcmp(bytes, "DDS ", 4) == 0) || (size >= 2 && bytes[0] == 0xFF && bytes[1] == 0xD8)) {
        tex = gfx_tex_file(name, bytes, size, 1, 2, 0, 1, 0); /* a map of the crew set, never colour-keyed */
    } else {
        say("pitcrew: set %s: an image is neither DDS, PNG nor JPEG (%s): left white", g_set.name, im->mime_type ? im->mime_type : "?");
    }
    glview_upload_name(0);
    g_maps_us += prof_now() - t0;
    return tex.tex;
}

/* ---- the roles' geometry: their meshes in chunks of GFX_SKIN_BONES bones at most ---- */

typedef struct Build {
    int mat;
    int nb;
    int16_t node[GFX_SKIN_BONES];
    float ibm[GFX_SKIN_BONES][16];
    float *v;      /* 8 floats */
    uint8_t *jw;   /* 8 bytes */
    uint16_t *idx;
    int vcount, vcap, icount, icap;
} Build;

static int pal_slot(Build *b, int node, const float ibm[16], int add) {
    int i;
    for (i = 0; i < b->nb; i++) {
        if (b->node[i] == node && memcmp(b->ibm[i], ibm, 16 * sizeof(float)) == 0) return i;
    }
    if (!add || b->nb >= GFX_SKIN_BONES) return -1;
    b->node[b->nb] = (int16_t)node;
    memcpy(b->ibm[b->nb], ibm, 16 * sizeof(float));
    return b->nb++;
}

static void chunk_finish(Build *b, int role) {
    Chunk *c;
    Role *ro = &g_set.role[role];
    const RMat *r;
    int i, stride0;
    uint8_t *data;
    GmtPrim prim;
    if (!b->icount) return;
    g_set.chunks = xrealloc(g_set.chunks, (size_t)(g_set.nchunks + 1) * sizeof(Chunk));
    c = &g_set.chunks[g_set.nchunks++];
    memset(c, 0, sizeof(*c));
    ro->nchunk++;
    c->mat = b->mat;
    c->nb = b->nb;
    memcpy(c->node, b->node, sizeof(c->node));
    memcpy(c->ibm, b->ibm, sizeof(c->ibm));
    c->vcount = b->vcount;
    c->icount = b->icount;
    r = &g_set.mats[b->mat].r;
    stride0 = rvert_stride(r);
    /* the material's layout, written as for the game's meshes */
    memset(&prim, 0, sizeof(prim));
    prim.verts = b->v;
    prim.vcount = b->vcount;
    {
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, rr = 0;
        int k;
        for (i = 0; i < b->vcount; i++) {
            for (k = 0; k < 3; k++) {
                if (b->v[i * 8 + k] < lo[k]) lo[k] = b->v[i * 8 + k];
                if (b->v[i * 8 + k] > hi[k]) hi[k] = b->v[i * 8 + k];
            }
        }
        for (k = 0; k < 3; k++) c->sphere[k] = 0.5f * (lo[k] + hi[k]);
        for (i = 0; i < b->vcount; i++) {
            float dx = b->v[i * 8] - c->sphere[0], dy = b->v[i * 8 + 1] - c->sphere[1], dz = b->v[i * 8 + 2] - c->sphere[2];
            float d = dx * dx + dy * dy + dz * dz;
            if (d > rr) rr = d;
        }
        c->sphere[3] = sqrtf(rr);
    }
    if (!g_set.cpu) {
        uint8_t *tmp = xmalloc((size_t)b->vcount * (size_t)stride0);
        c->stride = stride0 + 8;
        data = xmalloc((size_t)b->vcount * (size_t)c->stride);
        rvert_write(&prim, r, 0, tmp);
        for (i = 0; i < b->vcount; i++) {
            memcpy(data + (size_t)i * (size_t)c->stride, tmp + (size_t)i * (size_t)stride0, (size_t)stride0);
            memcpy(data + (size_t)i * (size_t)c->stride + stride0, b->jw + (size_t)i * 8, 8);
        }
        free(tmp);
        c->vbo = gfx_buf_new();
        if (!gfx_buf_data(c->vbo, GFX_VERTICES, (size_t)b->vcount * (size_t)c->stride, data, 0, "pit crew")) gfx_buf_free(&c->vbo);
        free(data);
        free(b->v);
        free(b->jw);
    } else {
        /* the processor's path keeps the bind vertices; each instance's vertices go to a buffer of its own */
        c->stride = stride0;
        c->bind = b->v;
        c->jw = b->jw;
        c->scratch = xmalloc((size_t)b->vcount * 8 * sizeof(float));
        c->out = xmalloc((size_t)b->vcount * (size_t)stride0);
    }
    c->ibo = gfx_buf_new();
    if (!gfx_buf_data(c->ibo, GFX_INDICES, (size_t)b->icount * sizeof(uint16_t), b->idx, 0, "pit crew")) gfx_buf_free(&c->ibo);
    free(b->idx);
    memset(b, 0, sizeof(*b));
}

/* A triangle list of a skinned primitive into the role's chunks. */
static void role_primitive(const cgltf_data *d, const cgltf_node *nd, const cgltf_primitive *pr, int role, Build *b) {
    const cgltf_accessor *pos = 0, *nrm = 0, *uv = 0, *jnt = 0, *wgt = 0;
    const cgltf_skin *sk = nd->skin;
    cgltf_size a, nv, ni, t;
    int mat = pr->material ? (int)(pr->material - d->materials) : 0, *map = 0;
    float (*ibm)[16];
    for (a = 0; a < pr->attributes_count; a++) {
        const cgltf_attribute *at = &pr->attributes[a];
        if (at->type == cgltf_attribute_type_position) pos = at->data;
        else if (at->type == cgltf_attribute_type_normal) nrm = at->data;
        else if (at->type == cgltf_attribute_type_texcoord && at->index == 0) uv = at->data;
        else if (at->type == cgltf_attribute_type_joints && at->index == 0) jnt = at->data;
        else if (at->type == cgltf_attribute_type_weights && at->index == 0) wgt = at->data;
    }
    if (pr->type != cgltf_primitive_type_triangles || !pos || !nrm || !jnt || !wgt || !sk || mat < 0 || mat >= g_set.nmats) {
        say("pitcrew: set %s: mesh %s: a primitive is not a skinned triangle list with normals: left out", g_set.name, nd->name ? nd->name : "?");
        return;
    }
    nv = pos->count;
    ni = pr->indices ? pr->indices->count : nv;
    ibm = xmalloc(sk->joints_count * sizeof(*ibm));
    for (a = 0; a < sk->joints_count; a++) {
        static const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        if (sk->inverse_bind_matrices) cgltf_accessor_read_float(sk->inverse_bind_matrices, a, ibm[a], 16);
        else memcpy(ibm[a], id, sizeof(id));
    }
    if (b->icount && b->mat != mat) chunk_finish(b, role);
    map = xmalloc(nv * sizeof(int));
    for (a = 0; a < nv; a++) map[a] = -1;
    for (t = 0; t + 2 < ni; t += 3) {
        cgltf_size vi[3];
        int k, need = 0, slots[3][4];
        float w[3][4];
        cgltf_uint j[3][4];
        for (k = 0; k < 3; k++) {
            int c;
            vi[k] = pr->indices ? cgltf_accessor_read_index(pr->indices, t + (cgltf_size)k) : t + (cgltf_size)k;
            if (vi[k] >= nv) vi[k] = 0;
            cgltf_accessor_read_uint(jnt, vi[k], j[k], 4);
            cgltf_accessor_read_float(wgt, vi[k], w[k], 4);
            for (c = 0; c < 4; c++) {
                if (j[k][c] >= sk->joints_count) w[k][c] = 0;
            }
        }
        /* the triangle's bones must all fit in the chunk's palette */
        for (k = 0; k < 3 * 4; k++) {
            int v = k / 4, c = k % 4;
            if (w[v][c] <= 0) continue;
            if (pal_slot(b, node_index(d, sk->joints[j[v][c]]), ibm[j[v][c]], 0) < 0) need++;
        }
        if (b->icount && (b->nb + need > GFX_SKIN_BONES || b->vcount + 3 > 65535)) {
            chunk_finish(b, role);
            for (a = 0; a < nv; a++) map[a] = -1;
        }
        if (!b->icount) b->mat = mat;
        for (k = 0; k < 3; k++) {
            int c;
            for (c = 0; c < 4; c++) slots[k][c] = w[k][c] > 0 ? pal_slot(b, node_index(d, sk->joints[j[k][c]]), ibm[j[k][c]], 1) : 0;
            if (map[vi[k]] < 0) {
                float *o, s = 0;
                uint8_t *q;
                int wb[4], tot = 0, big = 0;
                if (b->vcount == b->vcap) {
                    b->vcap = b->vcap ? b->vcap * 2 : 1024;
                    b->v = xrealloc(b->v, (size_t)b->vcap * 8 * sizeof(float));
                    b->jw = xrealloc(b->jw, (size_t)b->vcap * 8);
                }
                o = b->v + (size_t)b->vcount * 8;
                cgltf_accessor_read_float(pos, vi[k], o, 3);
                cgltf_accessor_read_float(nrm, vi[k], o + 3, 3);
                o[6] = o[7] = 0;
                if (uv) cgltf_accessor_read_float(uv, vi[k], o + 6, 2);
                q = b->jw + (size_t)b->vcount * 8;
                for (c = 0; c < 4; c++) s += w[k][c] > 0 ? w[k][c] : 0;
                for (c = 0; c < 4; c++) {
                    float x = s > 0 && w[k][c] > 0 ? w[k][c] / s : (s > 0 ? 0.0f : (c == 0 ? 1.0f : 0.0f));
                    wb[c] = (int)(x * 255.0f + 0.5f);
                    tot += wb[c];
                    if (wb[c] > wb[big]) big = c;
                    q[c] = (uint8_t)(slots[k][c] < 0 ? 0 : slots[k][c]);
                }
                wb[big] += 255 - tot; /* the bytes sum to 255 */
                for (c = 0; c < 4; c++) q[4 + c] = (uint8_t)(wb[c] < 0 ? 0 : wb[c] > 255 ? 255 : wb[c]);
                map[vi[k]] = b->vcount++;
            }
        }
        if (b->icount + 3 > b->icap) {
            b->icap = b->icap ? b->icap * 2 : 3072;
            b->idx = xrealloc(b->idx, (size_t)b->icap * sizeof(uint16_t));
        }
        for (k = 0; k < 3; k++) b->idx[b->icount++] = (uint16_t)map[vi[k]];
    }
    free(map);
    free(ibm);
}

static void team_free_set(void);
static void team_free(void);

/* The current set's content given back (its GPU buffers and maps too), the set emptied. */
static void free_set(void) {
    int i;
    team_free_set();
    for (i = 0; i < g_set.nclips; i++) {
        free(g_set.clips[i].rot);
        free(g_set.clips[i].tra);
    }
    free(g_set.clips);
    for (i = 0; i < g_set.nsamp; i++) {
        free(g_set.samp[i].times);
        free(g_set.samp[i].vals);
    }
    free(g_set.samp);
    for (i = 0; i < g_set.nchunks; i++) {
        Chunk *c = &g_set.chunks[i];
        gfx_buf_free(&c->vbo);
        gfx_buf_free(&c->ibo);
        free(c->bind);
        free(c->jw);
        free(c->scratch);
        free(c->out);
    }
    free(g_set.chunks);
    for (i = 0; i < g_set.nmats; i++) {
        if (g_set.mats[i].tex) glview_free_tex(g_set.mats[i].tex);
    }
    free(g_set.mats);
    if (g_set.blob) glview_free_tex(g_set.blob);
    memset(&g_set, 0, sizeof(g_set));
}

/* Every instance given back (its palettes, its processor's buffers). */
static void free_insts(void) {
    int i, k, c;
    for (i = 0; i < g_ninst; i++) {
        for (k = 0; k < ROLES_MAX; k++) {
            free(g_inst[i].man[k].pal);
            for (c = 0; c < MAN_CHUNKS; c++) gfx_buf_free(&g_inst[i].man[k].dvbo[c]);
        }
    }
    free(g_inst);
    g_inst = 0;
    g_ninst = 0;
}

static void free_sets(void) {
    int k;
    free_insts();
    for (k = 0; k < SETS_MAX; k++) {
        set_use(k);
        g_cur = &g_sets[k];
        free_set();
    }
    g_nsets = 0;
    g_cur = &g_sets[0];
}

void crew_unload(void) {
    team_free();
    free_sets();
}

int crew_active(void) {
    return g_nsets > 0 && g_sets[0].loaded;
}

/* The set for a car's kind (1 open, 0 closed, 2 a stock car, -1 unknown): the first by name of that kind, else the first
   by name (the rule of find_set); a stock car without a stock-car set installed: the closed-wheel set (a stock car is a
   closed car). */
static int set_for(int kind) {
    int k;
    for (k = 0; kind >= 0 && k < g_nsets; k++) {
        if (g_sets[k].loaded && g_sets[k].kind == kind) return k;
    }
    if (kind == CAR_STOCK) return set_for(CAR_CLOSED);
    return 0;
}

const char *crew_set_name(int kind) {
    return crew_active() ? g_sets[set_for(kind)].name : "";
}

unsigned crew_livery_slots(void) {
    unsigned mask = 0;
    int k;
    for (k = 0; crew_active() && k < g_nsets; k++) {
        if (g_sets[k].loaded) mask |= g_sets[k].lv_mask;
    }
    return mask;
}

/* ---- ~Pit Crew Team Colours (port.h, crew.h crew_team_livery): the crew dressed in its car's colours ----

   A function of the port (the game's crew is one still mesh: spec_stands 8.2). The set's crew.ini names the materials
   that take the colours (TeamSuit=, TeamHelmet=: the coveralls, the helmet; the skin, the gloves and the shoes are never
   named by the pack and keep their own maps). One fixed motif for every car and every set, drawn on each named
   material's map from the model's own geometry at the set's load (team_build): each texel takes the body part its
   triangle covers there (the skin's weights and the bind pose):
   - the coveralls: the first colour on the body and the legs, the second on the sleeves (the arms' weights: the
     shoulders with them), the third in a band at the waist and at each cuff;
   - the helmet: the first colour on its shell, the second in a stripe over its top from front to back; its dark texels
     (the visor, the chin, the lining) keep their map.
   A car's colours are its livery's (its body map, the generic slot wccarbody, as the game finds it for the car), read
   once per car at its load at a reduced level: its two or three most present colours far enough apart (crew_colours).
   The coloured map multiplies each texel's colour by its brightness against its region's mean in the neutral map, so the
   folds, seams and shading stay. Made once per set and colours (two cars of a team share them), at the side ~Pit Crew
   Team Colours gives (0: off, the set's own maps). */

typedef struct TeamMap {
    int set, mat;
    uint8_t col[3][3];
    unsigned tex, bytes;
} TeamMap;

static TeamMap *g_tmaps;
static int g_ntmaps, g_tmaps_cap;
/* per slot (0 the player's car, CREW_SLOT_AI(i)): its colours (ok 1) and the set they were made for */
typedef struct TeamSlot {
    int ok, set;
    uint8_t col[3][3];
} TeamSlot;
static TeamSlot *g_tslot;
static int g_ntslot;
static uint64_t g_team_us;      /* the colours' and maps' time this track */
static unsigned g_team_bytes, g_team_cars;

/* crew.ini TeamSuit= / TeamHelmet=<mesh>[,<mesh>...]: the meshes (node or mesh names, as Meshes=) the motif colours, on
   whatever material each is drawn with (one material each in the full model, one shared map in the light one) */
static void team_line(const char *val, int kind) {
    char buf[256], *p, *q;
    str_copy(buf, sizeof(buf), val);
    for (p = buf; p && *p; p = q) {
        q = strchr(p, ',');
        if (q) *q++ = 0;
        p = str_trim(p);
        if (!*p || g_set.team_parts >= TEAM_PARTS) continue;
        str_copy(g_set.team_mesh[g_set.team_parts], sizeof(g_set.team_mesh[0]), p);
        g_set.team_kind[g_set.team_parts++] = kind;
    }
}

/* A map as RGBA at a side of max_side at most: a DDS at its first stored level that small (or its last), anything else
   decoded then halved. A PNG only for a map of the set (set_map: image_bytes'; a car's livery is read as the game
   reads it, and the game reads no PNG). */
static int team_decode(const char *name, const uint8_t *data, size_t size, int max_side, int set_map, Image *out) {
    int w, h, l = 0;
    memset(out, 0, sizeof(*out));
    if (image_dds_size(data, size, &w, &h)) {
        int mips = 1, block = 0;
        if (!image_dds_info(data, size, &w, &h, &mips, &block)) mips = 1;
        while (l + 1 < mips && ((w >> l) > max_side || (h >> l) > max_side)) l++;
        return image_dds_decode_level(data, size, l, 0, out) && out->rgba;
    }
    if (set_map && png_is(data, size)) {
        /* halved as image_decode_level halves a picture it decodes (image_reduce) */
        return png_decode(data, size, out) && image_reduce(out, 0, max_side) && out->rgba;
    }
    return image_decode_level(name, data, size, 1, 0, 0, max_side, out) && out->rgba;
}

static float lum_of(const uint8_t *px) {
    return (0.299f * (float)px[0] + 0.587f * (float)px[1] + 0.114f * (float)px[2]) / 255.0f;
}

/* A vertex of a material's triangle for the motif: its bind place, normal, map coordinates and the arms' weight. */
typedef struct TeamVert {
    float p[3], n[3], uv[2], arm;
} TeamVert;

/* The node is in the subtree of an arm (its upper arm, crew.ini ArmL / ArmR): a sleeve and a hand. */
static int in_arm(int node) {
    int a, guard = 0;
    for (; node >= 0 && guard++ < NODES_MAX; node = g_set.node[node].parent) {
        for (a = 0; a < 2; a++) {
            if (g_set.arm[a][0] >= 0 && node == g_set.arm[a][0]) return 1;
        }
    }
    return 0;
}

/* A joint's place in the bind pose: the translation of its inverse bind matrix's inverse. */
static int joint_bind(const cgltf_data *d, int node, float out[3]) {
    cgltf_size s, j;
    for (s = 0; node >= 0 && s < d->skins_count; s++) {
        const cgltf_skin *sk = &d->skins[s];
        for (j = 0; j < sk->joints_count; j++) {
            float ibm[16], inv[16];
            if (node_index(d, sk->joints[j]) != node || !sk->inverse_bind_matrices) continue;
            cgltf_accessor_read_float(sk->inverse_bind_matrices, j, ibm, 16);
            m_inv(inv, ibm);
            out[0] = inv[12];
            out[1] = inv[13];
            out[2] = inv[14];
            return 1;
        }
    }
    return 0;
}

typedef struct TeamFrame {
    int have_hips, have_hand[2];
    float hips[3], hand[2][3], head_mid;
} TeamFrame;

/* The motif's region of a point of the map (1 the first colour, 2 the second, 3 the third, 0 the map's own). */
static int team_region(int kind, const TeamFrame *f, const float p[3], const float n[3], float arm, float lum) {
    if (kind == TEAM_HELMET) {
        if (lum < 0.40f) return 0;
        if (f->have_hips && fabsf(p[0] - f->hips[0]) < 0.022f && p[1] > f->head_mid) return 2;
        return 1;
    }
    if (arm >= 0.5f) {
        int a;
        for (a = 0; a < 2; a++) {
            float dx, dy, dz;
            if (!f->have_hand[a]) continue;
            dx = p[0] - f->hand[a][0];
            dy = p[1] - f->hand[a][1];
            dz = p[2] - f->hand[a][2];
            if (dx * dx + dy * dy + dz * dz < 0.07f * 0.07f) return 3;
        }
        return 2;
    }
    (void)n;
    if (f->have_hips && fabsf(p[1] - (f->hips[1] + 0.02f)) < 0.035f) return 3;
    return 1;
}

/* A triangle of the map: each texel whose centre it covers takes the region of its point (barycentric). */
static void team_tri(const TeamVert *v[3], int kind, const TeamFrame *f, int w, int h, const uint8_t *rgba, uint8_t *reg) {
    float x[3], y[3], area, minx, maxx, miny, maxy;
    int k, i0, i1, j0, j1, i, j;
    for (k = 0; k < 3; k++) {
        x[k] = v[k]->uv[0] * (float)w;
        y[k] = v[k]->uv[1] * (float)h;
    }
    area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
    if (fabsf(area) < 1e-9f) return;
    minx = fminf(x[0], fminf(x[1], x[2]));
    maxx = fmaxf(x[0], fmaxf(x[1], x[2]));
    miny = fminf(y[0], fminf(y[1], y[2]));
    maxy = fmaxf(y[0], fmaxf(y[1], y[2]));
    i0 = (int)floorf(minx);
    i1 = (int)ceilf(maxx);
    j0 = (int)floorf(miny);
    j1 = (int)ceilf(maxy);
    for (j = j0; j <= j1; j++) {
        for (i = i0; i <= i1; i++) {
            float cx = (float)i + 0.5f, cy = (float)j + 0.5f, b0, b1, b2, p[3], n[3], arm, l;
            int ti = ((i % w) + w) % w, tj = ((j % h) + h) % h, c;
            b1 = ((cx - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (cy - y[0])) / area;
            b2 = ((x[1] - x[0]) * (cy - y[0]) - (cx - x[0]) * (y[1] - y[0])) / area;
            b0 = 1.0f - b1 - b2;
            if (b0 < -1e-4f || b1 < -1e-4f || b2 < -1e-4f) continue;
            for (c = 0; c < 3; c++) {
                p[c] = b0 * v[0]->p[c] + b1 * v[1]->p[c] + b2 * v[2]->p[c];
                n[c] = b0 * v[0]->n[c] + b1 * v[1]->n[c] + b2 * v[2]->n[c];
            }
            l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (l > 1e-6f) {
                for (c = 0; c < 3; c++) n[c] /= l;
            }
            arm = b0 * v[0]->arm + b1 * v[1]->arm + b2 * v[2]->arm;
            reg[(size_t)tj * w + ti] = (uint8_t)(team_region(kind, f, p, n, arm, lum_of(rgba + ((size_t)tj * w + ti) * 4)) + 1);
        }
    }
}

/* A node is one of a part's meshes (crew.ini TeamSuit= / TeamHelmet=: its node's name or its mesh's). */
static int team_mesh_of(const cgltf_node *nd, int part) {
    return nd->mesh && ((nd->name && strcmp(nd->name, g_set.team_mesh[part]) == 0) ||
                        (nd->mesh->name && strcmp(nd->mesh->name, g_set.team_mesh[part]) == 0));
}

/* The triangles of a part's meshes drawn with a material (each mesh once) for the motif: pass 0 their height's range,
   pass 1 the regions. */
static void team_triangles(const cgltf_data *d, TeamSet *ts, int part, TeamFrame *f, int pass, float *ylo, float *yhi) {
    const cgltf_mesh *done[64];
    int ndone = 0, kind = g_set.team_kind[part];
    cgltf_size i, p;
    for (i = 0; i < d->nodes_count; i++) {
        const cgltf_node *nd = &d->nodes[i];
        int q, seen = 0;
        if (!team_mesh_of(nd, part)) continue;
        for (q = 0; q < ndone; q++) seen |= done[q] == nd->mesh;
        if (seen) continue;
        if (ndone < 64) done[ndone++] = nd->mesh;
        for (p = 0; p < nd->mesh->primitives_count; p++) {
            const cgltf_primitive *pr = &nd->mesh->primitives[p];
            const cgltf_accessor *pos = 0, *nrm = 0, *uv = 0, *jnt = 0, *wgt = 0;
            cgltf_size a, nv, ni, tri;
            if (!pr->material || (int)(pr->material - d->materials) != ts->mat || pr->type != cgltf_primitive_type_triangles) continue;
            for (a = 0; a < pr->attributes_count; a++) {
                const cgltf_attribute *at = &pr->attributes[a];
                if (at->type == cgltf_attribute_type_position) pos = at->data;
                else if (at->type == cgltf_attribute_type_normal) nrm = at->data;
                else if (at->type == cgltf_attribute_type_texcoord && at->index == 0) uv = at->data;
                else if (at->type == cgltf_attribute_type_joints && at->index == 0) jnt = at->data;
                else if (at->type == cgltf_attribute_type_weights && at->index == 0) wgt = at->data;
            }
            if (!pos || !nrm || !uv) continue;
            nv = pos->count;
            if (pass == 0) {
                for (a = 0; a < nv; a++) {
                    float q3[3];
                    cgltf_accessor_read_float(pos, a, q3, 3);
                    if (q3[1] < *ylo) *ylo = q3[1];
                    if (q3[1] > *yhi) *yhi = q3[1];
                }
                continue;
            }
            ni = pr->indices ? pr->indices->count : nv;
            for (tri = 0; tri + 2 < ni; tri += 3) {
                TeamVert tv[3];
                const TeamVert *vp[3];
                int k;
                for (k = 0; k < 3; k++) {
                    cgltf_size vi = pr->indices ? cgltf_accessor_read_index(pr->indices, tri + (cgltf_size)k) : tri + (cgltf_size)k;
                    cgltf_uint jj[4] = {0, 0, 0, 0};
                    float ww[4] = {0, 0, 0, 0};
                    int c;
                    if (vi >= nv) vi = 0;
                    cgltf_accessor_read_float(pos, vi, tv[k].p, 3);
                    cgltf_accessor_read_float(nrm, vi, tv[k].n, 3);
                    cgltf_accessor_read_float(uv, vi, tv[k].uv, 2);
                    tv[k].arm = 0;
                    if (jnt && wgt && nd->skin) {
                        cgltf_accessor_read_uint(jnt, vi, jj, 4);
                        cgltf_accessor_read_float(wgt, vi, ww, 4);
                        for (c = 0; c < 4; c++) {
                            if (ww[c] > 0 && jj[c] < nd->skin->joints_count && in_arm(node_index(d, nd->skin->joints[jj[c]]))) tv[k].arm += ww[c];
                        }
                    }
                    vp[k] = &tv[k];
                }
                team_tri(vp, kind, f, ts->w, ts->h, ts->rgba, ts->reg);
            }
        }
    }
}

/* At the set's load: the materials the named meshes are drawn with, each one's neutral map at the coloured maps' side,
   and the motif of every named mesh on it. */
static void team_build(const cgltf_data *d) {
    int side = (int)port_value(PORT_PIT_CREW_TEAM_COLOURS), t, part;
    TeamFrame f;
    memset(&f, 0, sizeof(f));
    g_set.team_n = 0;
    if (side > 0 && !g_set.team_named) {
        /* A set whose crew.ini has no TeamSuit= / TeamHelmet= line (a set made before 23 November 2026, a player's own
           copy of the pack): the MakeHuman mechanic's coveralls and helmet when its model has them, the meshes the pack's
           sets name, so that every set made from that mechanic wears its car's colours; another model needs the lines,
           and a line given empty (TeamSuit=) leaves its set's own maps. */
        static const char *const def[2] = {"mh_coveralls", "mh_helmet"};
        cgltf_size i;
        for (t = 0; t < 2; t++) {
            for (i = 0; i < d->nodes_count; i++) {
                const cgltf_node *nd = &d->nodes[i];
                if (nd->mesh && ((nd->name && strcmp(nd->name, def[t]) == 0) || (nd->mesh->name && strcmp(nd->mesh->name, def[t]) == 0))) break;
            }
            if (i < d->nodes_count) team_line(def[t], t == 0 ? TEAM_SUIT : TEAM_HELMET);
        }
        if (g_set.team_parts) say("pitcrew: set %s: no TeamSuit= / TeamHelmet= line: the MakeHuman mechanic's meshes take the colours (%d)", g_set.name, g_set.team_parts);
    }
    if (side <= 0 || !g_set.team_parts) return;
    f.have_hips = g_set.hips >= 0 && joint_bind(d, g_set.hips, f.hips);
    for (t = 0; t < 2; t++) f.have_hand[t] = g_set.arm[t][2] >= 0 && joint_bind(d, g_set.arm[t][2], f.hand[t]);
    /* the materials of the named meshes */
    for (part = 0; part < g_set.team_parts; part++) {
        cgltf_size i, p;
        int found = 0;
        for (i = 0; i < d->nodes_count; i++) {
            const cgltf_node *nd = &d->nodes[i];
            if (!team_mesh_of(nd, part)) continue;
            found = 1;
            for (p = 0; p < nd->mesh->primitives_count; p++) {
                const cgltf_primitive *pr = &nd->mesh->primitives[p];
                int mat = pr->material ? (int)(pr->material - d->materials) : -1, k, have = 0;
                if (mat < 0 || mat >= g_set.nmats) continue;
                for (k = 0; k < g_set.team_n; k++) have |= g_set.team[k].mat == mat;
                if (!have && g_set.team_n < TEAM_MATS) {
                    memset(&g_set.team[g_set.team_n], 0, sizeof(TeamSet));
                    g_set.team[g_set.team_n++].mat = mat;
                }
            }
        }
        if (!found)
            say("pitcrew: set %s: %s=%s: no such mesh in the model: skipped", g_set.name, g_set.team_kind[part] == TEAM_SUIT ? "TeamSuit" : "TeamHelmet",
                g_set.team_mesh[part]);
    }
    for (t = 0; t < g_set.team_n; t++) {
        TeamSet *ts = &g_set.team[t];
        const cgltf_material *m = &d->materials[ts->mat];
        const cgltf_texture *tx = m->has_pbr_metallic_roughness ? m->pbr_metallic_roughness.base_color_texture.texture : 0;
        const uint8_t *bytes;
        const char *name;
        size_t size, px, n;
        Image im;
        float sum[4] = {0, 0, 0, 0}, cnt[4] = {0, 0, 0, 0};
        int pass;
        if (!image_bytes(d, tx, &bytes, &size, &name) || !team_decode(name, bytes, size, side, 1, &im)) {
            say("pitcrew: set %s: material %s: its map cannot be read for the team colours: left as it is", g_set.name, g_set.mats[ts->mat].name);
            ts->w = 0;
            continue;
        }
        ts->w = im.width;
        ts->h = im.height;
        ts->rgba = im.rgba;
        n = (size_t)ts->w * (size_t)ts->h;
        ts->reg = calloc(n, 1);
        if (!ts->reg) {
            ts->w = 0;
            continue;
        }
        for (part = 0; part < g_set.team_parts; part++) {
            float ylo = 1e9f, yhi = -1e9f;
            team_triangles(d, ts, part, &f, 0, &ylo, &yhi);
            /* the helmet's middle height: its stripe goes over the part above it */
            f.head_mid = 0.5f * (ylo + yhi);
            team_triangles(d, ts, part, &f, 1, &ylo, &yhi);
        }
        /* the texels no triangle covers take a neighbour's region (the filtering and the levels read across an island's
           edge), four passes; the rest keep the map's own */
        for (pass = 0; pass < 4; pass++) {
            int x, y;
            for (y = 0; y < ts->h; y++) {
                for (x = 0; x < ts->w; x++) {
                    static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                    int k;
                    uint8_t *r0 = &ts->reg[(size_t)y * ts->w + x];
                    if (*r0) continue;
                    for (k = 0; k < 4; k++) {
                        int x2 = x + dx[k], y2 = y + dy[k];
                        uint8_t r2;
                        if (x2 < 0 || y2 < 0 || x2 >= ts->w || y2 >= ts->h) continue;
                        r2 = ts->reg[(size_t)y2 * ts->w + x2];
                        if (r2 && r2 < 0x80) {
                            *r0 = (uint8_t)(r2 | 0x80);
                            break;
                        }
                    }
                }
            }
            for (px = 0; px < n; px++) ts->reg[px] &= 0x7f;
        }
        for (px = 0; px < n; px++) {
            int r = ts->reg[px] ? ts->reg[px] - 1 : 0;
            ts->reg[px] = (uint8_t)r;
            sum[r] += lum_of(ts->rgba + px * 4);
            cnt[r] += 1.0f;
        }
        for (pass = 1; pass < 4; pass++) ts->lref[pass] = cnt[pass] > 0 && sum[pass] > 0 ? sum[pass] / cnt[pass] : 1.0f;
        say("pitcrew: set %s: team colours: material %s at %dx%d: the motif's regions %.0f%% / %.0f%% / %.0f%% of the map, the map's own %.0f%%",
            g_set.name, g_set.mats[ts->mat].name, ts->w, ts->h, 100.0f * cnt[1] / (float)n, 100.0f * cnt[2] / (float)n, 100.0f * cnt[3] / (float)n,
            100.0f * cnt[0] / (float)n);
    }
}

static void team_free_set(void) {
    int t;
    for (t = 0; t < g_set.team_n; t++) {
        free(g_set.team[t].reg);
        free(g_set.team[t].rgba);
    }
    g_set.team_n = 0;
}

/* Every coloured map and every car's colours given back (the track's unload). */
static void team_free(void) {
    int i;
    for (i = 0; i < g_ntmaps; i++) {
        if (g_tmaps[i].tex) glview_free_tex(g_tmaps[i].tex);
    }
    free(g_tmaps);
    g_tmaps = 0;
    g_ntmaps = g_tmaps_cap = 0;
    free(g_tslot);
    g_tslot = 0;
    g_ntslot = 0;
    g_team_us = 0;
    g_team_bytes = g_team_cars = 0;
}

/* A car's colours from its livery's body map (port feature): the map at a level of 64 texels a side at most, its
   transparent texels left out (all of them transparent: none left out), each texel in one of 512 boxes (3 bits a
   channel); the first colour the fullest box's mean, the second the box whose count times its distance to the first
   (up to 0.5, RGB 0..1) times 0.5 + its chroma is the largest, the third the same against both, each at least 0.3 from
   those before; then
   each colour the mean of the lit half of the texels nearest to it (one pass: deterministic). A colour not found: the first's shade
   (darker for a light colour, lighter for a dark one), then white or near-black. share: each colour's part of the map. */
static int crew_colours(const char *name, const uint8_t *data, size_t size, uint8_t out[3][3], float share[3]) {
    Image im;
    int n, i, k, c, b, best, any_opaque = 0, use_alpha, have[3] = {0, 0, 0};
    float (*sum)[3], *cnt, col[3][3], acc[3][3], num[3];
    if (!team_decode(name, data, size, 64, 0, &im)) return 0;
    sum = calloc(512, sizeof(*sum));
    cnt = calloc(512, sizeof(float));
    if (!sum || !cnt) {
        free(sum);
        free(cnt);
        image_free(&im);
        return 0;
    }
    n = im.width * im.height;
    for (i = 0; i < n; i++) any_opaque |= im.rgba[i * 4 + 3] >= 128;
    use_alpha = any_opaque;
    for (i = 0; i < n; i++) {
        const uint8_t *p = im.rgba + i * 4;
        if (use_alpha && p[3] < 128) continue;
        b = (p[0] >> 5) << 6 | (p[1] >> 5) << 3 | (p[2] >> 5);
        for (c = 0; c < 3; c++) sum[b][c] += (float)p[c] / 255.0f;
        cnt[b] += 1.0f;
    }
    for (k = 0; k < 3; k++) {
        float score = 0;
        best = -1;
        for (b = 0; b < 512; b++) {
            float s, dmin = 1e9f, m[3];
            if (cnt[b] <= 0) continue;
            for (c = 0; c < 3; c++) m[c] = sum[b][c] / cnt[b];
            for (i = 0; i < k; i++) {
                float d0, d1, d2, d;
                if (!have[i]) continue;
                d0 = m[0] - col[i][0];
                d1 = m[1] - col[i][1];
                d2 = m[2] - col[i][2];
                d = sqrtf(d0 * d0 + d1 * d1 + d2 * d2);
                if (d < dmin) dmin = d;
            }
            if (k > 0 && dmin < 0.3f) continue;
            s = cnt[b] * (k == 0 ? 1.0f : (dmin / 0.5f < 1.0f ? dmin / 0.5f : 1.0f));
            if (k > 0) {
                /* a team's colour rather than a grey: the box's chroma (its largest channel less its smallest) weighs in */
                float hi = fmaxf(m[0], fmaxf(m[1], m[2])), lo = fminf(m[0], fminf(m[1], m[2]));
                s *= 0.5f + (hi - lo);
            }
            if (s > score) {
                score = s;
                best = b;
            }
        }
        if (best >= 0) {
            for (c = 0; c < 3; c++) col[k][c] = sum[best][c] / cnt[best];
            have[k] = 1;
        }
    }
    free(sum);
    free(cnt);
    if (!have[0]) {
        image_free(&im);
        return 0;
    }
    /* each colour the mean of the texels nearest to it, of their lit half (at or above their mean brightness: the
       shading a livery's map carries left out, the crew's own map gives it again) */
    {
        uint8_t *who = malloc((size_t)n);
        float lsum[3] = {0, 0, 0};
        if (!who) {
            image_free(&im);
            return 0;
        }
        memset(num, 0, sizeof(num));
        for (i = 0; i < n; i++) {
            const uint8_t *p = im.rgba + i * 4;
            float q[3], dbest = 1e9f;
            int kb = 0;
            who[i] = 255;
            if (use_alpha && p[3] < 128) continue;
            for (c = 0; c < 3; c++) q[c] = (float)p[c] / 255.0f;
            for (k = 0; k < 3; k++) {
                float d = 0;
                if (!have[k]) continue;
                for (c = 0; c < 3; c++) d += (q[c] - col[k][c]) * (q[c] - col[k][c]);
                if (d < dbest) {
                    dbest = d;
                    kb = k;
                }
            }
            who[i] = (uint8_t)kb;
            lsum[kb] += lum_of(p);
            num[kb] += 1.0f;
        }
        for (k = 0; k < 3; k++) share[k] = num[k] / (float)(n > 0 ? n : 1);
        memset(acc, 0, sizeof(acc));
        memset(num, 0, sizeof(num));
        for (i = 0; i < n; i++) {
            const uint8_t *p = im.rgba + i * 4;
            int kb = who[i];
            if (kb > 2 || lum_of(p) * share[kb] * (float)n < lsum[kb]) continue;
            for (c = 0; c < 3; c++) acc[kb][c] += (float)p[c] / 255.0f;
            num[kb] += 1.0f;
        }
        for (k = 0; k < 3; k++) {
            if (have[k] && num[k] > 0) {
                for (c = 0; c < 3; c++) col[k][c] = acc[k][c] / num[k];
            }
        }
        free(who);
    }
    for (k = 1; k < 3; k++) {
        float l = 0.299f * col[0][0] + 0.587f * col[0][1] + 0.114f * col[0][2];
        if (have[k]) continue;
        share[k] = 0;
        for (c = 0; c < 3; c++) {
            if (k == 1) col[1][c] = l > 0.5f ? col[0][c] * 0.55f : col[0][c] + (1.0f - col[0][c]) * 0.6f;
            else col[2][c] = l > 0.5f ? 0.12f : 0.95f;
        }
    }
    for (k = 0; k < 3; k++) {
        for (c = 0; c < 3; c++) out[k][c] = (uint8_t)(col[k][c] * 255.0f + 0.5f);
    }
    image_free(&im);
    return 1;
}

/* The coloured map of a set's material for these colours, made once (shared by the cars that wear the same). */
static unsigned team_map(int set, int t, const uint8_t col[3][3]) {
    const TeamSet *ts = &g_sets[set].team[t];
    uint8_t *px;
    size_t i, n;
    GlTex got;
    TeamMap *m;
    for (i = 0; i < (size_t)g_ntmaps; i++) {
        if (g_tmaps[i].set == set && g_tmaps[i].mat == ts->mat && memcmp(g_tmaps[i].col, col, 9) == 0) return g_tmaps[i].tex;
    }
    if (!ts->w || !ts->rgba) return 0;
    n = (size_t)ts->w * ts->h;
    px = malloc(n * 4);
    if (!px) return 0;
    for (i = 0; i < n; i++) {
        const uint8_t *s = ts->rgba + i * 4;
        int r = ts->reg[i], c;
        float k;
        if (!r) {
            memcpy(px + i * 4, s, 4);
            continue;
        }
        k = lum_of(s) / ts->lref[r];
        for (c = 0; c < 3; c++) {
            float v = (float)col[r - 1][c] * k;
            px[i * 4 + c] = (uint8_t)(v > 255.0f ? 255 : v < 0 ? 0 : (int)(v + 0.5f));
        }
        px[i * 4 + 3] = s[3];
    }
    got = glview_upload_rgba_mips(px, ts->w, ts->h, 1, 1);
    free(px);
    if (g_ntmaps == g_tmaps_cap) {
        g_tmaps_cap = g_tmaps_cap ? g_tmaps_cap * 2 : 16;
        g_tmaps = xrealloc(g_tmaps, (size_t)g_tmaps_cap * sizeof(TeamMap));
    }
    m = &g_tmaps[g_ntmaps++];
    m->set = set;
    m->mat = ts->mat;
    memcpy(m->col, col, 9);
    m->tex = got.tex;
    m->bytes = (unsigned)(n * 4 + n * 4 / 3);
    g_team_bytes += m->bytes;
    return m->tex;
}

void crew_team_livery(int slot, int kind, const char *file, const uint8_t *data, size_t size) {
    uint64_t t0 = prof_now();
    TeamSlot *ts;
    uint8_t col[3][3];
    float share[3] = {0, 0, 0};
    int set, t, made = 0;
    if (!crew_active() || slot < 0 || port_value(PORT_PIT_CREW_TEAM_COLOURS) <= 0) return;
    if (slot >= g_ntslot) {
        int n = slot + 1 > 2 * g_ntslot ? slot + 1 : 2 * g_ntslot;
        g_tslot = xrealloc(g_tslot, (size_t)n * sizeof(TeamSlot));
        memset(g_tslot + g_ntslot, 0, (size_t)(n - g_ntslot) * sizeof(TeamSlot));
        g_ntslot = n;
    }
    ts = &g_tslot[slot];
    set = set_for(kind);
    ts->ok = 0;
    if (!data || !size || !g_sets[set].team_n || !crew_colours(file ? file : "", data, size, col, share)) {
        say("pitcrew: team colours: crew %d: %s: no colours (the set's own maps)", slot, file && file[0] ? file : "no livery map");
        return;
    }
    for (t = 0; t < g_sets[set].team_n; t++) made += team_map(set, t, col) != 0;
    ts->ok = made > 0;
    ts->set = set;
    memcpy(ts->col, col, sizeof(col));
    g_team_cars++;
    g_team_us += prof_now() - t0;
    say("pitcrew: team colours: crew %d (set %s): livery %s: #%02X%02X%02X %.0f%%, #%02X%02X%02X %.0f%%, #%02X%02X%02X %.0f%% of the map; %d maps, "
        "%.2f ms", slot, g_sets[set].name, file ? file : "", col[0][0], col[0][1], col[0][2], 100.0f * share[0], col[1][0], col[1][1], col[1][2],
        100.0f * share[1], col[2][0], col[2][1], col[2][2], 100.0f * share[2], made, (float)(prof_now() - t0) / 1000.0f);
}

/* The coloured map an instance's material wears: its car's colours made for its set, 0 none. */
static unsigned team_tex(int slot, int set, int mat) {
    int t;
    if (slot < 0 || slot >= g_ntslot || !g_tslot[slot].ok || g_tslot[slot].set != set) return 0;
    for (t = 0; t < g_sets[set].team_n; t++) {
        if (g_sets[set].team[t].mat == mat) return team_map(set, t, g_tslot[slot].col);
    }
    return 0;
}

/* A crew.ini's [Set] Kind (1 Open, 0 Closed, 2 Stock, -1 none): read before the set itself. */
static int ini_kind(const char *path) {
    uint8_t *text = 0;
    size_t size = 0;
    int kind = -1;
    char *p, *e;
    if (!read_file(path, &text, &size) || !text) return -1;
    text = xrealloc(text, size + 1);
    text[size] = 0;
    e = strstr((char *)text, "[Role]");
    if (e) *e = 0;
    for (p = (char *)text; (p = strstr(p, "Kind")) != 0; p += 4) {
        char *q = p + 4;
        if (p > (char *)text && p[-1] != '\n' && p[-1] != ' ' && p[-1] != '\t') continue;
        while (*q == ' ' || *q == '\t') q++;
        if (*q != '=') continue;
        q++;
        while (*q == ' ' || *q == '\t') q++;
        kind = kind_of(q);
        break;
    }
    free(text);
    return kind;
}

/* The set's folder: ~Pit Crew Folder (rfvita_options.ini), else the machine's (plat_pit_crew_dir: the PC's rfpc.ini
   PitCrewDir, the Vita's ux0:data/rfvita/pitcrew); the set: ~Pit Crew Set, else, of the folders in it that hold a
   crew.ini, the first (by name) whose [Set] Kind is the car's (want: 1 open-wheeler, 0 closed, ~Pit Crew Car Kind), else
   the first. */
static int find_set(char *dir, size_t cap, char *name, size_t name_cap, int want_kind) {
    const char *root = settings_string("~Pit Crew Folder", plat_pit_crew_dir());
    const char *want = settings_string("~Pit Crew Set", "");
    char *names = 0, best[128] = "", match[128] = "", path[PATH_CAP], sub[PATH_CAP];
    int n, i;
    const char *p;
    if (!root || !root[0]) return 0;
    if (want && want[0]) {
        if (!find_ci(root, want, dir, cap)) return 0;
        str_copy(name, name_cap, want);
        return find_ci(dir, "crew.ini", path, sizeof(path));
    }
    n = dir_list(root, &names);
    for (i = 0, p = names; i < n && p; i++, p += strlen(p) + 1) {
        if (p[0] == '.') continue;
        snprintf(sub, sizeof(sub), "%s/%s", root, p);
        if (!find_ci(sub, "crew.ini", path, sizeof(path))) continue;
        if (!best[0] || strcasecmp(p, best) < 0) str_copy(best, sizeof(best), p);
        if (want_kind >= 0 && ini_kind(path) == want_kind && (!match[0] || strcasecmp(p, match) < 0)) str_copy(match, sizeof(match), p);
    }
    free(names);
    if (match[0]) str_copy(best, sizeof(best), match);
    if (!best[0]) return 0;
    snprintf(dir, cap, "%s/%s", root, best);
    str_copy(name, name_cap, best);
    return 1;
}

/* A round soft spot for the men's shadows (the port's, as the game's crew carries its own SHADOW quad). */
static unsigned blob_make(void) {
    enum { N = 32 };
    uint8_t px[N * N * 4];
    int x, y;
    for (y = 0; y < N; y++) {
        for (x = 0; x < N; x++) {
            float dx = ((float)x + 0.5f) / N * 2 - 1, dy = ((float)y + 0.5f) / N * 2 - 1, d = sqrtf(dx * dx + dy * dy);
            float e = d >= 1 ? 0.0f : 1.0f - d, a = e * e * (3.0f - 2.0f * e);
            uint8_t *o = px + (y * N + x) * 4;
            o[0] = o[1] = o[2] = 0;
            o[3] = (uint8_t)(a > 1 ? 255 : a * 255);
        }
    }
    return gfx_tex_rgba(px, N, N, 0).tex;
}

/* A node's world (the set's frame) at time t of a clip, unblended: its chain from the root, each link from the clip's
   channels or its rest. */
static void node_world(int clip, float t, int node, float out[16]) {
    int chain[NODES_MAX], n = 0, i;
    float M[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const Clip *cl = clip >= 0 ? &g_set.clips[clip] : 0;
    while (node >= 0 && n < NODES_MAX) {
        chain[n++] = node;
        node = g_set.node[node].parent;
    }
    for (i = n - 1; i >= 0; i--) {
        const Node *nd = &g_set.node[chain[i]];
        float tr[3], q[4], L[16];
        memcpy(tr, nd->t, sizeof(tr));
        memcpy(q, nd->r, sizeof(q));
        if (cl && cl->tra[chain[i]] >= 0) sample(&g_set.samp[cl->tra[chain[i]]], t, tr);
        if (cl && cl->rot[chain[i]] >= 0) sample(&g_set.samp[cl->rot[chain[i]]], t, q);
        m_trs(L, tr, q, nd->s);
        m_mul(M, M, L);
    }
    memcpy(out, M, sizeof(M));
}

static int node_named(const cgltf_data *d, const char *name) {
    cgltf_size i;
    for (i = 0; name && name[0] && i < d->nodes_count; i++) {
        if (d->nodes[i].name && strcmp(d->nodes[i].name, name) == 0) return (int)i;
    }
    return -1;
}

static float dist3(const float a[3], const float b[3]) {
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}

/* Where each role's tool met the clips' car (Role.cref): the tool's tip nearest the clips' hub of its wheel in the clips
   of the wheel's work (Work, Screw; Work2, Screw2 for the rear wheel of a two-wheel man), or the hose's nozzle nearest
   the clips' filler in its Plug and Fill clips, sampled at 30 Hz; and each hand's distance to the tip then (a hand that
   holds the tool keeps it). Nothing nearer than 0.5 m: no contact, the tool is left as the clips move it. */
static void tool_contacts(void) {
    static const int k_steps[2][2] = {{S_WORK, S_SCREW}, {S_WORK2, S_SCREW2}};
    int r, k, s, j, a;
    float *W = xmalloc((size_t)g_set.nodes * 16 * sizeof(float));
    unsigned char *body = xmalloc((size_t)g_set.nodes);
    for (r = 0; r < g_set.nroles; r++) {
        Role *ro = &g_set.role[r];
        int tip = ro->nhose > 1 ? ro->hose[0] : ro->tool_tip, root = g_set.hips >= 0 ? g_set.hips : ro->hips, st, c, i;
        ro->room = 0;
        if (tip < 0) continue;
        /* his feet's room (Role.room): the lowest joint of his body (the Hips node and under) above the ground in every
           clip of his steps, sampled at 10 Hz, the whole skeleton posed */
        if (root >= 0) {
            float low = 1e30f, t;
            for (i = 0; i < g_set.nodes; i++) {
                int o = g_set.order[i], nd = o >= 0 ? o : -1 - o, p = g_set.node[nd].parent;
                body[nd] = nd == root || (p >= 0 && body[p]);
            }
            for (st = 0; st < S_STEPS; st++) {
                for (j = 0; j < ro->nclip[st]; j++) {
                    const Clip *cl = &g_set.clips[c = ro->clip[st][j]];
                    for (t = 0; t <= cl->dur + 1e-4f; t += 0.1f) {
                        for (i = 0; i < g_set.nodes; i++) {
                            int o = g_set.order[i], nd = o >= 0 ? o : -1 - o, p = g_set.node[nd].parent;
                            const Node *n0 = &g_set.node[nd];
                            float tr[3], q[4], L[16];
                            memcpy(tr, n0->t, sizeof(tr));
                            memcpy(q, n0->r, sizeof(q));
                            if (cl->tra[nd] >= 0) sample(&g_set.samp[cl->tra[nd]], t, tr);
                            if (cl->rot[nd] >= 0) sample(&g_set.samp[cl->rot[nd]], t, q);
                            m_trs(L, tr, q, n0->s);
                            if (p >= 0) m_mul(W + nd * 16, W + p * 16, L);
                            else memcpy(W + nd * 16, L, sizeof(L));
                            if (o >= 0 && body[nd] && W[nd * 16 + 13] < low) low = W[nd * 16 + 13];
                        }
                    }
                }
            }
            ro->room = low < 1e29f && low > 0 ? low : 0.0f;
        }
        for (k = 0; k < 2; k++) {
            const float *aim;
            float best = 0.5f, M[16];
            int w = k ? ro->wheel2 : ro->wheel;
            const int *steps = k_steps[k];
            ro->has_cref[k] = 0;
            if (ro->nhose > 1) {
                static const int k_fuel[2] = {S_PLUG, S_FILL};
                if (k || !g_set.has_filler) continue;
                aim = g_set.filler;
                steps = k_fuel;
            } else {
                if (w < 0) continue;
                aim = g_set.hub[w];
            }
            for (s = 0; s < 2; s++) {
                for (j = 0; j < ro->nclip[steps[s]]; j++) {
                    int c = ro->clip[steps[s]][j];
                    float t;
                    for (t = 0; t <= g_set.clips[c].dur + 1e-4f; t += 1.0f / 30.0f) {
                        float p[3], dd;
                        node_world(c, t, tip, M);
                        p[0] = M[12], p[1] = M[13], p[2] = M[14];
                        dd = dist3(p, aim);
                        if (dd >= best) continue;
                        best = dd;
                        memcpy(ro->cref[k], p, sizeof(p));
                        ro->has_cref[k] = 1;
                        for (a = 0; a < 2; a++) {
                            float h[3];
                            ro->hold_ref[k][a] = 1e9f;
                            if (g_set.arm[a][2] < 0) continue;
                            node_world(c, t, g_set.arm[a][2], M);
                            h[0] = M[12], h[1] = M[13], h[2] = M[14];
                            ro->hold_ref[k][a] = dist3(h, p);
                        }
                    }
                }
            }
            if (ro->has_cref[k])
                say("pitcrew: set %s: role %s: its %s meets the clips' car at %.3f %.3f %.3f (%.3f m from the %s), his feet's room %.3f m", g_set.name,
                    ro->name, ro->nhose > 1 ? "hose" : "tool", ro->cref[k][0], ro->cref[k][1], ro->cref[k][2], best, ro->nhose > 1 ? "filler" : "hub",
                    ro->room);
        }
    }
    free(W);
    free(body);
    {
        /* the new wheels' node turn when the clips put them on their hubs */
        int w, q;
        for (w = 0; w < 4; w++) {
            float *R = g_set.hub_turn[w];
            memset(R, 0, 9 * sizeof(float));
            R[0] = R[4] = R[8] = 1.0f;
            for (r = 0; r < g_set.nroles; r++) {
                const Role *ro = &g_set.role[r];
                for (q = 0; q < ro->ncarry; q++) {
                    const CarryDef *d = &ro->carry[q];
                    float M[16];
                    if (d->obj != w + 4 || d->unused || ro->wheel_node < 0) continue;
                    node_world(d->cb, d->tb, ro->wheel_node, M);
                    if (dist3(M + 12, g_set.hub[w]) > 0.15f) continue;
                    for (k = 0; k < 3; k++) {
                        R[k] = M[k];
                        R[3 + k] = M[4 + k];
                        R[6 + k] = M[8 + k];
                    }
                }
            }
        }
    }
}

/* Each role's reach towards the garage at his post (Role.reach): his body's joints (the Hips node and under) across, on
   the clips' garage's side (Garage=Right: -X), in every clip of his steps but the garage's and the walks to and from it,
   sampled at 10 Hz, the whole skeleton posed (as his feet's room). */
static void post_reach(void) {
    float *W = xmalloc((size_t)g_set.nodes * 16 * sizeof(float));
    unsigned char *body = xmalloc((size_t)g_set.nodes);
    float side = g_set.garage_right ? -1.0f : 1.0f;
    int r, i, st, j;
    for (r = 0; r < g_set.nroles; r++) {
        Role *ro = &g_set.role[r];
        int root = g_set.hips >= 0 ? g_set.hips : ro->hips;
        float most = -INF, most_z = 0, t;
        ro->reach = -INF;
        if (root < 0) continue;
        for (i = 0; i < g_set.nodes; i++) {
            int o = g_set.order[i], nd = o >= 0 ? o : -1 - o, p = g_set.node[nd].parent;
            body[nd] = nd == root || (p >= 0 && body[p]);
        }
        for (st = 0; st < S_STEPS; st++) {
            if (st == S_GARAGE || st == S_OUT || st == S_BACK || st == S_END || st == S_CANCEL) continue;
            for (j = 0; j < ro->nclip[st]; j++) {
                const Clip *cl = &g_set.clips[ro->clip[st][j]];
                for (t = 0; t <= cl->dur + 1e-4f; t += 0.1f) {
                    for (i = 0; i < g_set.nodes; i++) {
                        int o = g_set.order[i], nd = o >= 0 ? o : -1 - o, p = g_set.node[nd].parent;
                        const Node *n0 = &g_set.node[nd];
                        float tr[3], q[4], L[16];
                        memcpy(tr, n0->t, sizeof(tr));
                        memcpy(q, n0->r, sizeof(q));
                        if (cl->tra[nd] >= 0) sample(&g_set.samp[cl->tra[nd]], t, tr);
                        if (cl->rot[nd] >= 0) sample(&g_set.samp[cl->rot[nd]], t, q);
                        m_trs(L, tr, q, n0->s);
                        if (p >= 0) m_mul(W + nd * 16, W + p * 16, L);
                        else memcpy(W + nd * 16, L, sizeof(L));
                        if (o >= 0 && body[nd] && side * W[nd * 16 + 12] > most) {
                            most = side * W[nd * 16 + 12];
                            most_z = W[nd * 16 + 14];
                        }
                    }
                }
            }
        }
        ro->reach = most;
        ro->reach_z = most_z;
        if (most > -INF && ro->kind == K_LOLLIPOP)
            say("pitcrew: set %s: role %s: his post reaches %.2f m across towards the garage, %.2f m %s the mark", g_set.name, ro->name, most,
                fabsf(most_z), most_z < 0 ? "behind" : "ahead of");
    }
    free(W);
    free(body);
}

static int set_load(const char *dir, const char *set);

/* At the track's load: the first set by name (a car of unknown kind), then the first of each car kind (an open-wheeler's,
   a closed car's, a stock car's: find_set's rule), each loaded once, whatever cars the session has: an instance takes its
   car's kind's set at its call (set_for), with nothing to load during the session (the simulation reads their clip
   lengths, crew_min_stop). The same folder is loaded once. */
int crew_load(int start_box) {
    static const int k_kinds[SETS_MAX] = {-1, CAR_OPEN, CAR_CLOSED, CAR_STOCK};
    char dir[PATH_CAP], set[64];
    int mode = (int)port_value(PORT_ANIMATED_PIT_CREW), k, j, dup;
    team_free();
    free_sets();
    if (mode < 1) return 0;
    if (!start_box) {
        say("pitcrew: animated crew: none, the game's crew is not made (Pitcrew Detail under 2 or STARTBOX.GMT missing)");
        return 0;
    }
    for (k = 0; k < SETS_MAX && g_nsets < SETS_MAX; k++) {
        if (!find_set(dir, sizeof(dir), set, sizeof(set), k_kinds[k])) {
            if (k == 0) say("pitcrew: animated crew: no set (folder \"%s\"): the game's crew", plat_pit_crew_dir());
            if (k == 0) return 0;
            continue;
        }
        for (j = 0, dup = 0; j < g_nsets; j++) dup |= strcasecmp(g_sets[j].dir, dir) == 0;
        if (dup) continue;
        g_cur = &g_sets[g_nsets];
        if (set_load(dir, set)) g_nsets++;
    }
    g_cur = &g_sets[0];
    if (g_nsets > 1) {
        char line[200] = "";
        for (j = 0; j < g_nsets; j++) {
            size_t n = strlen(line);
            snprintf(line + n, sizeof(line) - n, "%s%s (%s)", j ? ", " : "", g_sets[j].name, kind_words(g_sets[j].kind));
        }
        say("pitcrew: animated crew: %d sets loaded, each car's crew by its kind: %s", g_nsets, line);
    }
    return g_nsets > 0;
}

/* One set into the current slot (g_cur, emptied). */
static int set_load(const char *dir, const char *set) {
    char ini[PATH_CAP + 16], model[96] = "", path[PATH_CAP + 128];
    uint8_t *data = 0;
    size_t size = 0;
    cgltf_options opt;
    cgltf_data *d = 0;
    cgltf_result res;
    cgltf_size i, k;
    int used[NODES_MAX], r, mode = (int)port_value(PORT_ANIMATED_PIT_CREW);
    uint64_t t_start = prof_now();
    g_maps_us = 0;
    free_set();
    str_copy(g_set.dir, sizeof(g_set.dir), dir);
    str_copy(g_set.name, sizeof(g_set.name), set);
    if (!find_ci(dir, "crew.ini", ini, sizeof(ini))) snprintf(ini, sizeof(ini), "%s/crew.ini", dir);
    g_set.garage_right = 1;
    g_set.kind = -1;
    g_nwheel_names = 0;
    if (!read_ini(ini, 0, model, sizeof(model)) || !model[0]) {
        say("pitcrew: set %s: crew.ini names no Model", set);
        free_set();
        return 0;
    }
    if (!find_ci(dir, model, path, sizeof(path))) snprintf(path, sizeof(path), "%s/%s", dir, model);
    if (!read_file(path, &data, &size) || !data) {
        say("pitcrew: set %s: %s cannot be read", set, path);
        free_set();
        return 0;
    }
    memset(&opt, 0, sizeof(opt));
    opt.type = cgltf_file_type_glb;
    res = cgltf_parse(&opt, data, size, &d);
    if (res == cgltf_result_success) {
        /* a .glb's own binary chunk only: a buffer elsewhere (uri) is not read */
        for (i = 0; i < d->buffers_count; i++) {
            if (d->buffers[i].uri) res = cgltf_result_file_not_found;
        }
        if (res == cgltf_result_success) res = cgltf_load_buffers(&opt, d, path);
        if (res == cgltf_result_success) res = cgltf_validate(d);
    }
    if (res != cgltf_result_success) {
        say("pitcrew: set %s: %s is not a glTF 2.0 binary the port reads (cgltf %d)", set, model, (int)res);
        if (d) cgltf_free(d);
        free(data);
        free_set();
        return 0;
    }
    g_set.cpu = (int)port_value(PORT_PIT_CREW_CPU_SKINNING) != 0;
    /* ---- the skeleton: every node a skin names, and its parents ---- */
    memset(used, 0, sizeof(used));
    if (d->nodes_count > NODES_MAX) {
        say("pitcrew: set %s: %u nodes, more than %d", set, (unsigned)d->nodes_count, NODES_MAX);
        cgltf_free(d);
        free(data);
        free_set();
        return 0;
    }
    for (i = 0; i < d->skins_count; i++) {
        for (k = 0; k < d->skins[i].joints_count; k++) {
            const cgltf_node *n = d->skins[i].joints[k];
            while (n) {
                used[node_index(d, n)] = 1;
                n = n->parent;
            }
        }
    }
    /* the nodes that carry the car's wheels (WheelNode) move with the clips too, skinned or not */
    for (r = 0; r < g_nwheel_names; r++) {
        for (i = 0; i < d->nodes_count; i++) {
            const cgltf_node *n = &d->nodes[i];
            if (!n->name || strcmp(n->name, g_wheel_names[r]) != 0) continue;
            for (; n; n = n->parent) used[node_index(d, n)] = 1;
            break;
        }
    }
    g_set.nodes = (int)d->nodes_count;
    for (i = 0; i < d->nodes_count; i++) {
        const cgltf_node *n = &d->nodes[i];
        Node *o = &g_set.node[i];
        o->parent = node_index(d, n->parent);
        o->t[0] = o->t[1] = o->t[2] = 0;
        o->r[0] = o->r[1] = o->r[2] = 0;
        o->r[3] = 1;
        o->s[0] = o->s[1] = o->s[2] = 1;
        if (n->has_translation) memcpy(o->t, n->translation, sizeof(o->t));
        if (n->has_rotation) memcpy(o->r, n->rotation, sizeof(o->r));
        if (n->has_scale) memcpy(o->s, n->scale, sizeof(o->s));
    }
    {
        /* parents first */
        int n = 0, done[NODES_MAX], pass;
        memset(done, 0, sizeof(done));
        for (pass = 0; pass < NODES_MAX && n < g_set.nodes; pass++) {
            for (r = 0; r < g_set.nodes; r++) {
                if (done[r] || (g_set.node[r].parent >= 0 && !done[g_set.node[r].parent])) continue;
                done[r] = 1;
                if (used[r]) g_set.order[n++] = r;
                else g_set.order[n++] = -1 - r;
            }
        }
    }
    /* ---- the clips ---- */
    g_set.nclips = (int)d->animations_count;
    g_set.clips = calloc(d->animations_count ? d->animations_count : 1, sizeof(Clip));
    for (i = 0; i < d->animations_count; i++) {
        const cgltf_animation *an = &d->animations[i];
        Clip *c = &g_set.clips[i];
        float last = 0;
        str_copy(c->name, sizeof(c->name), an->name ? an->name : "");
        c->rot = xmalloc((size_t)g_set.nodes * sizeof(int16_t));
        c->tra = xmalloc((size_t)g_set.nodes * sizeof(int16_t));
        for (r = 0; r < g_set.nodes; r++) c->rot[r] = c->tra[r] = -1;
        for (k = 0; k < an->channels_count; k++) {
            const cgltf_animation_channel *ch = &an->channels[k];
            int nd = node_index(d, ch->target_node), s;
            float tmax = 0;
            if (nd < 0 || !used[nd] || !ch->sampler) continue;
            if (ch->target_path != cgltf_animation_path_type_rotation && ch->target_path != cgltf_animation_path_type_translation) continue;
            s = sampler_add(ch->sampler, ch->target_path == cgltf_animation_path_type_rotation ? 4 : 3);
            if (s < 0) continue;
            if (ch->target_path == cgltf_animation_path_type_rotation) c->rot[nd] = (int16_t)s;
            else c->tra[nd] = (int16_t)s;
            cgltf_accessor_read_float(ch->sampler->input, ch->sampler->input->count - 1, &tmax, 1);
            if (tmax > last) last = tmax;
        }
        c->dur = extras_duration(&an->extras);
        if (c->dur < last) c->dur = last;
        if (c->dur < 0.05f) c->dur = 0.05f;
    }
    /* ---- materials and their maps ---- */
    g_set.nmats = d->materials_count ? (int)d->materials_count : 1;
    g_set.mats = calloc((size_t)g_set.nmats, sizeof(Mat));
    for (r = 0; r < g_set.nmats; r++) {
        const cgltf_material *m = d->materials_count ? &d->materials[r] : 0;
        const cgltf_texture *t = m && m->has_pbr_metallic_roughness ? m->pbr_metallic_roughness.base_color_texture.texture : 0;
        material_make(&g_set.mats[r], m && m->name ? m->name : "CREW", "pitcrew.dds");
        str_copy(g_set.mats[r].name, sizeof(g_set.mats[r].name), m && m->name ? m->name : "CREW");
        g_set.mats[r].tex = image_make(d, t);
        if (!g_set.cpu && !shader_skin_ready(&g_set.mats[r].r)) {
            say("pitcrew: set %s: material %d: no program with skin: the processor turns the vertices", set, r);
            g_set.cpu = 1;
        }
    }
    /* ---- roles ---- */
    read_ini(ini, 1, model, sizeof(model));
    for (r = 0; r < g_set.nroles; r++) {
        Role *ro = &g_set.role[r];
        Build b;
        memset(&b, 0, sizeof(b));
        int pp;
        ro->chunk0 = g_set.nchunks;
        ro->nchunk = 0;
        /* its meshes, then its Props in chunks of their own (drawn only in its PropsSteps) */
        if (ro->props[0] && !ro->prop_steps) ro->prop_steps = ~((1ull << S_GARAGE) | (1ull << S_END)) & (~0ull >> (64 - S_STEPS));
        for (pp = 0; pp < 2; pp++) {
            int first = g_set.nchunks;
            for (i = 0; i < d->nodes_count; i++) {
                const cgltf_node *nd = &d->nodes[i];
                cgltf_size p;
                int prop;
                if (!nd->mesh || !nd->skin) continue;
                if (!listed(ro->meshes, nd->name) && !listed(ro->meshes, nd->mesh->name)) continue;
                prop = ro->props[0] && (listed(ro->props, nd->name) || listed(ro->props, nd->mesh->name));
                if (prop != pp) continue;
                for (p = 0; p < nd->mesh->primitives_count; p++) role_primitive(d, nd, &nd->mesh->primitives[p], r, &b);
            }
            chunk_finish(&b, r);
            for (k = (cgltf_size)first; pp && k < (cgltf_size)g_set.nchunks; k++) g_set.chunks[k].prop = 1;
        }
        if (ro->wheel_name[0]) {
            for (i = 0; i < d->nodes_count; i++) {
                if (d->nodes[i].name && strcmp(d->nodes[i].name, ro->wheel_name) == 0) ro->wheel_node = (int)i;
            }
            if (ro->wheel_node < 0) say("pitcrew: set %s: role %s: no node %s in the model", set, ro->name, ro->wheel_name);
        }
        if (ro->ncarry && ro->wheel_node < 0) {
            say("pitcrew: set %s: role %s: Carry without a WheelNode: left out", set, ro->name);
            ro->ncarry = ro->nappear = 0;
        }
        for (k = 0; k < (cgltf_size)ro->nchunk; k++) g_set.tris_role[r] += g_set.chunks[ro->chunk0 + (int)k].icount / 3;
        for (i = 0; i < d->nodes_count; i++) {
            if (d->nodes[i].name && strcmp(d->nodes[i].name, g_set.hips_name[0] ? g_set.hips_name : "body_hips") == 0) ro->hips = (int)i;
        }
        if (ro->nhose < 0) {
            /* Hose=<tip>,<fixed>: the chain from the nozzle down to the fixed end */
            int tip = node_named(d, ro->tool_names[0]), n = node_named(d, ro->tool_names[1]), chain[16], c = 0, q;
            while (n >= 0 && c < 16) {
                chain[c++] = n;
                if (n == tip) break;
                n = g_set.node[n].parent;
            }
            ro->nhose = 0;
            if (tip >= 0 && c > 1 && chain[c - 1] == tip) {
                for (q = 0; q < c; q++) ro->hose[q] = chain[c - 1 - q];
                ro->nhose = c;
            } else {
                say("pitcrew: set %s: role %s: Hose=%s,%s is not a chain of the model", set, ro->name, ro->tool_names[0], ro->tool_names[1]);
            }
        } else if (ro->tool_names[0][0]) {
            ro->tool_node = node_named(d, ro->tool_names[0]);
            ro->tool_tip = node_named(d, ro->tool_names[1]);
            if (ro->tool_node < 0 || ro->tool_tip < 0) {
                say("pitcrew: set %s: role %s: Tool=%s,%s not in the model", set, ro->name, ro->tool_names[0], ro->tool_names[1]);
                ro->tool_node = ro->tool_tip = -1;
            }
        }
        if (ro->hips < 0 && ro->nchunk) ro->hips = g_set.chunks[ro->chunk0].node[0];
        if (!ro->nclip[S_GARAGE] && !ro->nclip[S_READY]) say("pitcrew: set %s: role %s has neither Garage nor Ready clips", set, ro->name);
        {
            int np = 0;
            for (k = 0; k < (cgltf_size)ro->nchunk; k++) np += g_set.chunks[ro->chunk0 + (int)k].prop;
            if (np || ro->ncarry)
                say("pitcrew: set %s: role %s: %d chunks (%d of props shown in %d steps), %d spans of the car's wheels in his hands", set, ro->name,
                    ro->nchunk, np, __builtin_popcountll(ro->prop_steps), ro->ncarry);
        }
    }
    {
        int a, k2;
        for (a = 0; a < 2; a++) {
            for (k2 = 0; k2 < 3; k2++) g_set.arm[a][k2] = g_set.arm_names[a][k2][0] ? node_named(d, g_set.arm_names[a][k2]) : -1;
            if (g_set.arm[a][0] < 0 || g_set.arm[a][1] < 0 || g_set.arm[a][2] < 0) g_set.arm[a][0] = g_set.arm[a][1] = g_set.arm[a][2] = -1;
        }
        g_set.spine = g_set.spine_name[0] ? node_named(d, g_set.spine_name) : -1;
        g_set.hips = g_set.hips_name[0] ? node_named(d, g_set.hips_name) : -1;
    }
    /* ~Pit Crew Team Colours: the motif on the materials crew.ini names */
    team_build(d);
    cgltf_free(d);
    free(data);
    tool_contacts();
    post_reach();
    g_set.blob = blob_make();
    g_set.loaded = g_set.nroles > 0 && g_set.nchunks > 0;
    for (r = 0; r < g_set.nroles; r++) {
        /* the other man of a two-wheel side */
        Role *ro = &g_set.role[r];
        int q;
        for (q = 0; ro->partner_name[0] && q < g_set.nroles; q++) {
            if (q != r && strcasecmp(g_set.role[q].name, ro->partner_name) == 0) ro->partner = q;
        }
    }
    {
        int bones = 0, tris = 0;
        for (r = 0; r < g_set.nodes; r++) bones += used[r];
        for (r = 0; r < g_set.nroles; r++) tris += g_set.tris_role[r];
        say("pitcrew: animated crew: set %s (%s, %s, for %s): %d roles, %d bones, %d clips, %d chunks, %d triangles for the whole crew, "
            "%s skinning, ~Animated Pit Crew %d, %u ms (its maps %u ms)",
            g_set.name, model, g_set.garage_right ? "garage right" : "garage left", kind_words(g_set.kind), g_set.nroles, bones, g_set.nclips,
            g_set.nchunks, tris,
            g_set.cpu ? "processor" : "GPU", mode, (unsigned)((prof_now() - t_start) / 1000u), (unsigned)(g_maps_us / 1000u));
    }
    if (!g_set.loaded) free_set();
    return g_set.loaded;
}

/* ---- the steps: a man's clips timed on the service ---- */

/* A step's clips' length in a given set (crew_min_stop reads the sets from the simulation's step: never g_set there). */
static float clip_dur_s(const Set *S, const Role *ro, int step) {
    int k;
    float s = 0;
    for (k = 0; ro && k < ro->nclip[step]; k++) s += S->clips[ro->clip[step][k]].dur;
    return s;
}

static float clip_dur(const Role *ro, int step) {
    return clip_dur_s(&g_set, ro, step);
}

static int seg_add(Seg *s, int n, const Role *ro, int step, float a, float b, float rate) {
    if (n >= SEGS || !ro->nclip[step]) return n;
    if (!(b > a) && b < INF) return n;
    memset(&s[n], 0, sizeof(s[n]));
    s[n].step = step;
    s[n].a = a;
    s[n].b = b;
    s[n].rate = rate > 0 ? rate : 1.0f;
    s[n].rb = a;
    s[n].lift = -1.0f;
    return n + 1;
}

/* A step that plays once: its end at rate. */
static float once_end(const Role *ro, int step, float a, float rate) {
    return ro->nclip[step] ? a + clip_dur(ro, step) / (rate > 0 ? rate : 1.0f) : a;
}

static float clampf(float x, float lo, float hi) {
    return x < lo ? lo : x > hi ? hi : x;
}

/* The way back: from b0, Back then End (looping). */
static int seg_back(Seg *s, int n, const Role *ro, float b0) {
    float e = once_end(ro, S_BACK, b0, 1.0f);
    n = seg_add(s, n, ro, S_BACK, b0, e, 1.0f);
    return seg_add(s, n, ro, S_END, e, INF, 1.0f);
}

/* The speed of an instance's service's gestures: with the minimum stop (Inst.paced: the stop waited for them,
   crew_min_stop) the set's pace for its car, else 1 (the clips' own speed, some squeezed into the game's windows). */
static float inst_pace(const Inst *in) {
    return in->paced ? in->pace : 1.0f;
}

/* ~Pit Crew Open-Wheel Pace, ~Pit Crew Closed-Wheel Pace and ~Pit Crew Stock-Car Pace (port.h): the open-wheel set on an
   open-wheeler, the closed-wheel set on a closed car (a stock car too, when no stock-car set is installed), the stock-car
   set on a stock car, play their service's gestures that much faster (at least 1); a set on another kind of car (no set
   of its kind installed) at the clips' own speed. */
static float set_pace(const Set *S, int car_kind) {
    float p = S->kind == CAR_OPEN && car_kind == CAR_OPEN                                   ? port_value(PORT_PIT_CREW_OPEN_PACE)
              : S->kind == CAR_CLOSED && (car_kind == CAR_CLOSED || car_kind == CAR_STOCK) ? port_value(PORT_PIT_CREW_CLOSED_PACE)
              : S->kind == CAR_STOCK && car_kind == CAR_STOCK                               ? port_value(PORT_PIT_CREW_STOCK_PACE)
                                                                                           : 1.0f;
    return p > 1.0f ? p : 1.0f;
}

/* A role's release in his Release step (ReleaseAt, else its end) and his nozzle out in his Unplug step (UnplugAt, else
   its end), at the clips' speed. */
static float release_at_s(const Set *S, const Role *ro) {
    float d = clip_dur_s(S, ro, S_RELEASE);
    return ro->release_at >= 0 && ro->release_at < d ? ro->release_at : d;
}

static float unplug_at_s(const Set *S, const Role *ro) {
    float d = clip_dur_s(S, ro, S_UNPLUG);
    return ro->unplug_at >= 0 && ro->unplug_at < d ? ro->unplug_at : d;
}

static float maxf(float a, float b) {
    return a > b ? a : b;
}

/* The two men of a side (Gun, Carrier: Wheel=front,rear), timed together on the service: each wheel's work (the gun
   man's unscrewing and dismount, the carrier's mount, the gun man's screwing) inside its jacks' window, faster when it
   is shorter (three times at most); the carrier mounts once the old wheel is off, the gun man screws once the new one
   is on; the rear wheel after the front one (the gun man walks there, the carrier picks the new rear wheel up and
   carries it there). A man without his partner does his part alone. */
typedef struct SideTimes {
    int f1, f2;                 /* the front, the rear tyre changed */
    float g_close0, g_close1, c_close0, c_close1;
    float u1, r1, gw1, cm0, cm1, gs1, gsig1;
    float gmv1, put1, cp1, cmv1, u2, r2, gw2, cm20, cm21, gs2, gsig2;
} SideTimes;

/* What the side's times read of a service: its start, the crew's call, the wheels' lifted windows, the set mirrored, and
   pace > 0 (the minimum stop: every gesture at that speed, the windows made long enough by crew_min_stop) or 0 (each
   wheel's work squeezed into its window, one to three times faster). */
typedef struct SideIn {
    float T, call;
    const float *up, *down;
    int mirror;
    float pace;
} SideIn;

static float dur_s(const Set *S, const Role *ro, int step) {
    return ro ? clip_dur_s(S, ro, step) : 0.0f;
}

static void side_times(const Set *S, const SideIn *x, const Role *g, int gi, const Role *c, int ci, SideTimes *t) {
    const Role *any = g ? g : c;
    int w1 = any->wheel < 0 ? 0 : any->wheel, w2 = any->wheel2 < 0 ? w1 : any->wheel2;
    int a1 = x->mirror ? (w1 ^ 1) : w1, a2 = x->mirror ? (w2 ^ 1) : w2;
    float T = x->T, D, end, sp = x->pace > 0 ? x->pace : 1.0f;
    float go = g ? x->call + STAGGER * (float)gi + dur_s(S, g, S_OUT) : T, co = c ? x->call + STAGGER * (float)ci + dur_s(S, c, S_OUT) : T;
    memset(t, 0, sizeof(*t));
    t->f1 = x->down[a1] > x->up[a1];
    t->f2 = any->wheel2 >= 0 && x->down[a2] > x->up[a2];
    t->g_close0 = maxf(T, go);
    t->g_close1 = t->g_close0 + dur_s(S, g, S_CLOSE) / sp;
    t->c_close0 = maxf(T, co);
    t->c_close1 = t->c_close0 + dur_s(S, c, S_CLOSE) / sp;
    t->r1 = t->r2 = sp;
    t->gsig1 = t->gs1 = t->g_close1;
    t->cm1 = t->c_close1;
    if (t->f1) {
        t->u1 = maxf(x->up[a1], t->g_close1);
        D = dur_s(S, g, S_WORK) + dur_s(S, c, S_MOUNT) + dur_s(S, g, S_SCREW);
        end = x->down[a1] - 0.1f;
        t->r1 = x->pace > 0 ? x->pace : end > t->u1 ? clampf(D / (end - t->u1), 1.0f, 3.0f) : 3.0f;
        t->gw1 = t->u1 + dur_s(S, g, S_WORK) / t->r1;
        t->cm0 = maxf(t->gw1, t->c_close1);
        t->cm1 = t->cm0 + dur_s(S, c, S_MOUNT) / t->r1;
        t->gs1 = t->cm1 + dur_s(S, g, S_SCREW) / t->r1;
        /* the front's signal only when the rear waits for no one */
        t->gsig1 = t->gs1 + (t->f2 ? 0.0f : dur_s(S, g, S_SIGNAL) / t->r1);
    }
    t->gsig2 = t->gsig1;
    t->cm21 = t->cm1;
    if (t->f2) {
        t->gmv1 = t->gsig1 + dur_s(S, g, S_MOVE) / sp;
        if (t->f1) {
            /* the front put on: from there he takes the new rear wheel and carries it to the rear (Move) */
            t->put1 = t->cp1 = t->cm1;
            t->cmv1 = t->cm1 + dur_s(S, c, S_MOVE) / sp;
        } else {
            /* the front not changed: he lays its new wheel down (Putaway), then takes the rear one from there (Pickup) */
            t->put1 = t->c_close1 + dur_s(S, c, S_PUTAWAY) / sp;
            t->cp1 = t->put1 + dur_s(S, c, S_PICKUP) / sp;
            t->cmv1 = t->cp1;
        }
        t->u2 = maxf(x->up[a2], t->gmv1);
        D = dur_s(S, g, S_WORK2) + dur_s(S, c, S_MOUNT2) + dur_s(S, g, S_SCREW2);
        end = x->down[a2] - 0.1f;
        t->r2 = x->pace > 0 ? x->pace : end > t->u2 ? clampf(D / (end - t->u2), 1.0f, 3.0f) : 3.0f;
        t->gw2 = t->u2 + dur_s(S, g, S_WORK2) / t->r2;
        t->cm20 = maxf(t->gw2, t->cmv1);
        t->cm21 = t->cm20 + dur_s(S, c, S_MOUNT2) / t->r2;
        t->gs2 = t->cm21 + dur_s(S, g, S_SCREW2) / t->r2;
        t->gsig2 = t->gs2 + dur_s(S, g, S_SIGNAL2) / t->r2;
    }
}

/* The gun man and the carrier of a role's side (either may be missing). */
static void side_pair(const Set *S, const Role *ro, int role, const Role **g, int *gi, const Role **c, int *ci) {
    const Role *pa = ro->partner >= 0 ? &S->role[ro->partner] : 0;
    *g = ro->kind == K_GUN ? ro : pa;
    *c = ro->kind == K_CARRIER ? ro : pa;
    *gi = ro->kind == K_GUN ? role : ro->partner;
    *ci = ro->kind == K_CARRIER ? role : ro->partner;
    if (*g && (*g)->kind != K_GUN) *g = 0;
    if (*c && (*c)->kind != K_CARRIER) *c = 0;
}

/* A two-wheel man's steps from his Ready on (the service started). */
static int side_segments(const Inst *in, const Role *ro, int role, Seg *s, int n, float out_end, float L) {
    const Role *g, *c;
    int gi, ci;
    float R = in->v.release, last, b0, sp = inst_pace(in);
    SideTimes t;
    SideIn x;
    side_pair(&g_set, ro, role, &g, &gi, &c, &ci);
    x.T = in->v.t0;
    x.call = in->t_call;
    x.up = in->v.up;
    x.down = in->v.down;
    x.mirror = in->mirror;
    x.pace = in->paced ? in->pace : 0.0f;
    side_times(&g_set, &x, g, gi, c, ci, &t);
    if (!t.f1 && !t.f2) {
        b0 = maxf(maxf(R + 0.5f, out_end), L);
        n = seg_add(s, n, ro, S_READY, out_end, b0, 1.0f);
        return seg_back(s, n, ro, b0);
    }
    if (ro->kind == K_GUN) {
        float p;
        n = seg_add(s, n, ro, S_READY, out_end, t.g_close0, 1.0f);
        n = seg_add(s, n, ro, S_CLOSE, t.g_close0, t.g_close1, sp);
        last = t.g_close1;
        if (t.f1) {
            n = seg_add(s, n, ro, S_STEADY, t.g_close1, t.u1, 1.0f);
            n = seg_add(s, n, ro, S_WORK, t.u1, t.gw1, t.r1);
            n = seg_add(s, n, ro, S_HOLD, t.gw1, t.cm1, 1.0f);
            n = seg_add(s, n, ro, S_SCREW, t.cm1, t.gs1, t.r1);
            last = t.gs1;
            if (!t.f2) {
                /* the front alone: his signal, its last pose held until he goes back */
                b0 = maxf(maxf(R + 0.5f, t.gsig1), L);
                n = seg_add(s, n, ro, S_SIGNAL, t.gs1, b0, t.r1);
                return seg_back(s, n, ro, b0);
            }
        }
        p = t.gsig1;
        n = seg_add(s, n, ro, S_MOVE, p, t.gmv1, sp);
        n = seg_add(s, n, ro, S_HOLD2, t.gmv1, t.u2, 1.0f);
        n = seg_add(s, n, ro, S_WORK2, t.u2, t.gw2, t.r2);
        n = seg_add(s, n, ro, S_HOLD2, t.gw2, t.cm21, 1.0f);
        n = seg_add(s, n, ro, S_SCREW2, t.cm21, t.gs2, t.r2);
        n = seg_add(s, n, ro, S_SIGNAL2, t.gs2, t.gsig2, t.r2);
        last = t.gsig2;
    } else {
        n = seg_add(s, n, ro, S_READY, out_end, t.c_close0, 1.0f);
        n = seg_add(s, n, ro, S_CLOSE, t.c_close0, t.c_close1, sp);
        last = t.c_close1;
        if (t.f1) {
            n = seg_add(s, n, ro, S_STEADY, t.c_close1, t.cm0, 1.0f);
            n = seg_add(s, n, ro, S_MOUNT, t.cm0, t.cm1, t.r1);
            last = t.cm1;
            if (!t.f2) {
                b0 = maxf(maxf(R + 0.5f, last), L);
                n = seg_add(s, n, ro, S_AFTER, last, b0, 1.0f);
                return seg_back(s, n, ro, b0);
            }
        }
        if (t.f1) {
            n = seg_add(s, n, ro, S_MOVE, t.cm1, t.cmv1, sp);
        } else {
            n = seg_add(s, n, ro, S_PUTAWAY, t.c_close1, t.put1, sp);
            n = seg_add(s, n, ro, S_PICKUP, t.put1, t.cp1, sp);
        }
        n = seg_add(s, n, ro, S_STEADY2, t.cmv1, t.cm20, 1.0f);
        n = seg_add(s, n, ro, S_MOUNT2, t.cm20, t.cm21, t.r2);
        last = t.cm21;
    }
    (void)last;
    b0 = maxf(maxf(R + 0.5f, last), L);
    n = seg_add(s, n, ro, S_DONE, last, b0, 1.0f);
    return seg_back(s, n, ro, b0);
}

/* The steps of a man of an instance as the stop goes (absolute times on the session's clock). */
static int segments_plan(const Inst *in, const Role *ro, int role, Seg *s) {
    const CrewView *v = &in->v;
    float tc = in->t_call + STAGGER * (float)role, out_end, T = v->t0, R = v->release, sp = inst_pace(in);
    /* L: the car has left the stall (LEAVE_M): no man goes back before; the car's place unknown, the release */
    float L = in->t_left > 0 ? in->t_left : v->away < 0 ? R : INF;
    int n = 0;
    n = seg_add(s, n, ro, S_GARAGE, in->t_call - 1.0f, tc, 1.0f);
    out_end = once_end(ro, S_OUT, tc, 1.0f);
    n = seg_add(s, n, ro, S_OUT, tc, out_end, 1.0f);
    if (!v->started) {
        if (ro->kind == K_LOLLIPOP && in->t_app > 0) {
            float g = in->t_app > out_end ? in->t_app : out_end, ge = once_end(ro, S_GUIDE, g, sp);
            n = seg_add(s, n, ro, S_READY, out_end, g, 1.0f);
            n = seg_add(s, n, ro, S_GUIDE, g, ge, sp);
            return seg_add(s, n, ro, S_STEADY, ge, INF, 1.0f);
        }
        return seg_add(s, n, ro, S_READY, out_end, INF, 1.0f);
    }
    if (ro->kind == K_GUN || ro->kind == K_CARRIER) return side_segments(in, ro, role, s, n, out_end, L);
    if (ro->kind == K_WHEEL) {
        /* its wheel: the data's, or the other side's when the crew is mirrored */
        int w = ro->wheel < 0 ? 0 : ro->wheel, aw = in->mirror ? (w ^ 1) : w;
        float c0, c1, w0, w1, D, rate, e, d0, b0;
        if (!(v->down[aw] > v->up[aw]) || !ro->nclip[S_WORK]) {
            if (ro->nclip[S_RELEASE]) {
                /* the departure is his (the stock-car set's front-left man, ReleaseAt): given from his post all the same */
                float r0 = maxf(R - release_at_s(&g_set, ro) / sp, out_end), r1 = once_end(ro, S_RELEASE, r0, sp);
                n = seg_add(s, n, ro, S_READY, out_end, r0, 1.0f);
                n = seg_add(s, n, ro, S_RELEASE, r0, r1, sp);
                b0 = maxf(maxf(R + 0.5f, r1), L);
                n = seg_add(s, n, ro, S_DONE, r1, b0, 1.0f);
                return seg_back(s, n, ro, b0);
            }
            /* its tyre is not changed: it stays where it waits */
            b0 = R + 0.5f > out_end ? R + 0.5f : out_end;
            if (L > b0) b0 = L;
            n = seg_add(s, n, ro, S_READY, out_end, b0, 1.0f);
            return seg_back(s, n, ro, b0);
        }
        c0 = T > out_end ? T : out_end;
        n = seg_add(s, n, ro, S_READY, out_end, c0, 1.0f);
        c1 = once_end(ro, S_CLOSE, c0, sp);
        n = seg_add(s, n, ro, S_CLOSE, c0, c1, sp);
        w0 = v->up[aw] > c1 ? v->up[aw] : c1;
        w1 = v->down[aw] - 0.1f;
        D = clip_dur(ro, S_WORK);
        /* the tyre's work fills the jacks' time: faster when it is shorter than the clips (three times at most); with the
           minimum stop at the set's pace, the jacks held up for it (crew_min_stop) */
        rate = in->paced ? sp : w1 > w0 ? clampf(D / (w1 - w0), 1.0f, 3.0f) : 3.0f;
        n = seg_add(s, n, ro, S_STEADY, c1, w0, 1.0f);
        e = once_end(ro, S_WORK, w0, rate);
        n = seg_add(s, n, ro, S_WORK, w0, e, rate);
        d0 = once_end(ro, S_SIGNAL, e, sp);
        n = seg_add(s, n, ro, S_SIGNAL, e, d0, sp);
        if (ro->nclip[S_RELEASE]) {
            /* the departure is his (the stock-car set's front-left man): his arm up (Await) until his wave's moment
               (ReleaseAt) is the release */
            float r0 = maxf(R - release_at_s(&g_set, ro) / sp, d0);
            n = seg_add(s, n, ro, S_AWAIT, d0, r0, 1.0f);
            d0 = once_end(ro, S_RELEASE, r0, sp);
            n = seg_add(s, n, ro, S_RELEASE, r0, d0, sp);
        }
        b0 = R + 0.5f > d0 ? R + 0.5f : d0;
        if (L > b0) b0 = L;
        n = seg_add(s, n, ro, S_DONE, d0, b0, 1.0f);
        return seg_back(s, n, ro, b0);
    }
    if (ro->kind == K_FUEL) {
        float g, rate, p0, f0, f1, u, ur, b0;
        if (!(v->fuel1 > v->fuel0 + 0.05f) || !ro->nclip[S_FILL]) {
            /* no fuel: the fuel man stays at his post */
            b0 = R + 0.5f > out_end ? R + 0.5f : out_end;
            if (L > b0) b0 = L;
            n = seg_add(s, n, ro, S_READY, out_end, b0, 1.0f);
            return seg_back(s, n, ro, b0);
        }
        g = T > out_end ? T : out_end;
        n = seg_add(s, n, ro, S_READY, out_end, g, 1.0f);
        /* to the filler and plugged when the fuel starts to flow (the minimum stop: at the set's pace, the flow waiting
           for the nozzle) */
        rate = in->paced ? sp : v->fuel0 > g + 0.05f ? clampf((clip_dur(ro, S_GO) + clip_dur(ro, S_PLUG)) / (v->fuel0 - g), 1.0f, 3.0f) : 3.0f;
        p0 = once_end(ro, S_GO, g, rate);
        n = seg_add(s, n, ro, S_GO, g, p0, rate);
        f0 = once_end(ro, S_PLUG, p0, rate);
        n = seg_add(s, n, ro, S_PLUG, p0, f0, rate);
        f1 = v->fuel1 > f0 ? v->fuel1 : f0;
        n = seg_add(s, n, ro, S_FILL, f0, f1, 1.0f);
        ur = in->paced ? sp : R > f1 + 0.3f ? clampf(unplug_at_s(&g_set, ro) / (R - f1), 1.0f, 3.0f) : 3.0f;
        u = once_end(ro, S_UNPLUG, f1, ur);
        n = seg_add(s, n, ro, S_UNPLUG, f1, u, ur);
        b0 = R + 0.5f > u ? R + 0.5f : u;
        if (L > b0) b0 = L;
        n = seg_add(s, n, ro, S_DONE, u, b0, 1.0f);
        return seg_back(s, n, ro, b0);
    }
    {
        /* the lollipop man: waves the car in, holds it, lifts the lollipop when the service ends */
        float g = in->t_app > 0 && in->t_app < T ? in->t_app : T, ge, gr = sp, rel0, a, dd, aw;
        if (g < out_end) g = out_end;
        if (!in->paced && g >= T && g + clip_dur(ro, S_GUIDE) > T + 1.5f) gr = clampf(clip_dur(ro, S_GUIDE) / 1.5f, 1.0f, 3.0f);
        n = seg_add(s, n, ro, S_READY, out_end, g, 1.0f);
        ge = once_end(ro, S_GUIDE, g, gr);
        n = seg_add(s, n, ro, S_GUIDE, g, ge, gr);
        rel0 = R - release_at_s(&g_set, ro) / sp;
        if (rel0 < ge) rel0 = ge;
        if (ro->nclip[S_MATCH]) {
            /* the stock-car set's chief: his pit board over the stall (Steady) until the car is on its mark, taken back
               then (Match), his idle (Await) through the release (a Release of his after it, if the set has one) */
            float m0 = maxf(T, ge), m1 = once_end(ro, S_MATCH, m0, 1.0f);
            n = seg_add(s, n, ro, S_STEADY, ge, m0, 1.0f);
            n = seg_add(s, n, ro, S_MATCH, m0, m1, 1.0f);
            if (rel0 < m1) rel0 = m1;
            if (ro->nclip[S_RELEASE]) n = seg_add(s, n, ro, S_AWAIT, m1, rel0, 1.0f);
            else rel0 = m1;
        } else {
            n = seg_add(s, n, ro, S_STEADY, ge, rel0, 1.0f);
        }
        a = once_end(ro, S_RELEASE, rel0, sp);
        n = seg_add(s, n, ro, S_RELEASE, rel0, a, sp);
        /* he waits for the car to leave, one second at least, then sees it off */
        aw = a + 1.0f > L ? a + 1.0f : L;
        n = seg_add(s, n, ro, S_AWAIT, a, aw, 1.0f);
        dd = once_end(ro, S_DEPARTED, aw, 1.0f);
        n = seg_add(s, n, ro, S_DEPARTED, aw, dd, 1.0f);
        return seg_back(s, n, ro, dd);
    }
}

/* A man's walks home with the car's wheels after a stop that ended early (Inst.trip, trips_plan), from t: each the step
   that picks the wheel up where it lies, if one (from its own time pick_off, until the wheel is up in his hands), and his
   walk home (Back, Cancel: from its start, where it picks the wheel up itself, or from its own carry time with the wheel
   already in his hands), at the clips' speed, moved as trips_plan found (Seg.d0, d1); between two walks he is in the
   garage a moment (End, not drawn), in his garage idle, then out again (Out); then End (gone once there). */
static int seg_trips(const Inst *in, const Role *ro, int r, Seg *s, int m, float t) {
    int k, j;
    float e;
    for (k = 0; k < in->ntrip[r]; k++) {
        const Trip *tp = &in->trip[r][k];
        if (k > 0) {
            m = seg_add(s, m, ro, S_END, t, t + TRIP_GAP, 1.0f);
            t += TRIP_GAP;
            m = seg_add(s, m, ro, S_GARAGE, t, t + TRIP_IDLE, 1.0f);
            t += TRIP_IDLE;
            e = once_end(ro, S_OUT, t, 1.0f);
            j = m;
            m = seg_add(s, m, ro, S_OUT, t, e, 1.0f);
            if (m > j) {
                /* out again: his walk out bent so that it ends where the step that takes the wheel begins */
                s[j].rb = e;
                memcpy(s[j].d1, tp->od, sizeof(tp->od));
                s[j].trip = k + 1;
                s[j].part = 3;
            }
            t = e;
        }
        if (tp->pick >= 0 && tp->pick_carry > tp->pick_off) {
            e = t + (tp->pick_carry - tp->pick_off);
            j = m;
            m = seg_add(s, m, ro, tp->pick, t, e, 1.0f);
            if (m > j) {
                s[j].off = tp->pick_off;
                s[j].lift = t + (tp->pick_lift - tp->pick_off);
                s[j].rb = s[j].lift;
                memcpy(s[j].d0, tp->pd0, sizeof(tp->pd0));
                memcpy(s[j].d1, tp->pd1, sizeof(tp->pd1));
                s[j].trip = k + 1;
                s[j].part = 1;
                t = e;
            }
        }
        e = t + (clip_dur(ro, tp->home) - tp->home_off);
        j = m;
        m = seg_add(s, m, ro, tp->home, t, e, 1.0f);
        if (m > j) {
            s[j].off = tp->home_off;
            s[j].lift = tp->home_lift >= 0 ? t + (tp->home_lift - tp->home_off) : -1.0f;
            s[j].rb = s[j].lift >= 0 ? s[j].lift : t;
            memcpy(s[j].d0, tp->hd0, sizeof(tp->hd0));
            memcpy(s[j].d1, tp->hd1, sizeof(tp->hd1));
            s[j].trip = k + 1;
            s[j].part = 2;
            t = e;
        }
    }
    return seg_add(s, m, ro, S_END, t, INF, 1.0f);
}

/* A stop that ends early (Inst.t_cut, crew_set): a man's steps up to the cut E, then his way to the garage, whatever
   the stop still had for him (the port's rule, as after a departure: "A stop that ends early"):
   - already on his way back (Back, End): as he goes;
   - still in his garage idle (not out yet, STAGGER): he stays in the garage, gone (End);
   - coming out (Out): his Out to its end, then back from his post (below);
   - with the car's wheels to bring home (trips_plan: one in his hands, others lying where his steps put them): his walks
     home with them, one at a time (seg_trips);
   - any other step (the lollipop man's guide or hold, a man at his wheel with nothing to carry, the fuel man at the
     filler, a man done): his Back from where he stands, blended from his pose at E (BLEND) like any step.
   Each then End (gone once there). out_end: the end of his Out. */
static int seg_cut(const Inst *in, const Role *ro, int r, Seg *s, int n, float E, float out_end) {
    int k, m = 0, cur = -1, step;
    float e;
    for (k = 0; k < n; k++) {
        if ((s[k].step == S_BACK || s[k].step == S_END) && s[k].a <= E) return n;
    }
    for (k = 0; k < n; k++) {
        if (s[k].a < E) cur = k;
    }
    if (cur < 0) return n;
    step = s[cur].step;
    if (step == S_GARAGE) {
        s[cur].b = E;
        return seg_add(s, cur + 1, ro, S_END, E, INF, 1.0f);
    }
    if (step == S_OUT) {
        m = cur + 1;
        E = out_end;
    } else {
        m = cur + 1;
        if (s[cur].b > E) s[cur].b = E;
    }
    if (in->ntrip[r] > 0) return seg_trips(in, ro, r, s, m, E);
    e = once_end(ro, S_BACK, E, 1.0f);
    m = seg_add(s, m, ro, S_BACK, E, e, 1.0f);
    return seg_add(s, m, ro, S_END, e, INF, 1.0f);
}

/* The steps of a man of an instance (absolute times on the session's clock): the stop's, cut where it ended early. */
static int segments(const Inst *in, const Role *ro, int role, Seg *s) {
    int n = segments_plan(in, ro, role, s);
    if (in->t_cut > 0) n = seg_cut(in, ro, role, s, n, in->t_cut, once_end(ro, S_OUT, in->t_call + STAGGER * (float)role, 1.0f));
    return n;
}

/* ~Pit Crew Sets The Minimum Stop (crew.h): the times the men's gestures need, at the set's pace, from the service's own
   times; the steps above then play every gesture at that pace (Inst.paced). The rules are the steps' own:
   - a wheel man (one wheel): out of the garage at his call (STAGGER apart, his Out), his close from the service's start
     or his arrival, his work from his wheel lifted (its window's start) or his close's end; the jacks held up until his
     work's end + 0.1 s (the steps end the work 0.1 s before the drop);
   - the two men of a side (Gun, Carrier): side_times at the pace, the windows open-ended: the front's jacks until the gun
     man's screwing of it + 0.1 s, the rear's until his screwing of it + 0.1 s;
   - the fuel man: plugged (Go, Plug) before the flow starts (the flow waits for him, its length kept), unplugged before
     the release;
   - the lollipop man: his guide from the car's approach (or the service's start, or his arrival), then his release's
     lift once every wheel's work and the fuel man's unplugging are done: the release at its end.
   Only the roles the stop shows (a stop/go: the StopGo roles; ~Animated Pit Crew 1: the Lite ones). Nothing is read but
   the sets' clip lengths and roles, fixed since the track's load (the simulation's step calls this). */
int crew_min_stop(CrewStop *s) {
    const Set *S;
    float p, T, R, work = -INF, need = -INF, fuel_end = -INF, down_need[4];
    int r, w, mode = (int)port_value(PORT_ANIMATED_PIT_CREW), mirror;
    s->until = s->release;
    s->fuel_t0 = s->fuel0;
    s->pace = 1.0f;
    s->set[0] = 0;
    for (w = 0; w < 4; w++) {
        s->hold[w] = s->down[w] > s->up[w] ? s->down[w] : 0.0f;
        down_need[w] = -INF;
    }
    if (!port_on(PORT_PIT_CREW_MIN_STOP) || !crew_active() || mode < 1) return 0;
    S = &g_sets[set_for(s->kind)];
    p = set_pace(S, s->kind);
    s->pace = p;
    str_copy(s->set, sizeof(s->set), S->name);
    mirror = (s->garage_left ? S->garage_right : !S->garage_right) ^ g_test_mirror;
    T = s->t0;
    R = s->release;
    for (r = 0; r < S->nroles; r++) {
        const Role *ro = &S->role[r];
        float call = s->call >= 0 ? s->call : T - 100.0f, out_end = call + STAGGER * (float)r + clip_dur_s(S, ro, S_OUT);
        if (!ro->nchunk || (s->stopgo ? !ro->stopgo : (mode < 2 && !ro->lite))) continue;
        if (ro->kind == K_WHEEL) {
            int ww = ro->wheel < 0 ? 0 : ro->wheel, aw = mirror ? (ww ^ 1) : ww;
            float c1, w0, e;
            if (!(s->down[aw] > s->up[aw]) || !ro->nclip[S_WORK]) continue;
            c1 = maxf(T, out_end) + clip_dur_s(S, ro, S_CLOSE) / p;
            w0 = maxf(s->up[aw], c1);
            e = w0 + clip_dur_s(S, ro, S_WORK) / p;
            down_need[aw] = maxf(down_need[aw], e + 0.1f);
            work = maxf(work, e);
        } else if (ro->kind == K_GUN || (ro->kind == K_CARRIER && (ro->partner < 0 || S->role[ro->partner].kind != K_GUN))) {
            /* a side, once (by its gun man, or a carrier alone) */
            const Role *g, *c;
            int gi, ci, w1, w2, a1, a2;
            float big[4];
            SideTimes t;
            SideIn x;
            side_pair(S, ro, r, &g, &gi, &c, &ci);
            for (w = 0; w < 4; w++) big[w] = s->down[w] > s->up[w] ? INF : s->down[w];
            x.T = T;
            x.call = call;
            x.up = s->up;
            x.down = big;
            x.mirror = mirror;
            x.pace = p;
            side_times(S, &x, g, gi, c, ci, &t);
            w1 = ro->wheel < 0 ? 0 : ro->wheel;
            w2 = ro->wheel2 < 0 ? w1 : ro->wheel2;
            a1 = mirror ? (w1 ^ 1) : w1;
            a2 = mirror ? (w2 ^ 1) : w2;
            if (t.f1) {
                down_need[a1] = maxf(down_need[a1], maxf(t.gs1, t.cm1) + 0.1f);
                work = maxf(work, maxf(t.gs1, t.cm1));
            }
            if (t.f2) {
                down_need[a2] = maxf(down_need[a2], maxf(t.gs2, t.cm21) + 0.1f);
                work = maxf(work, maxf(t.gs2, t.cm21));
            }
        } else if (ro->kind == K_FUEL) {
            float f0, sh;
            if (!(s->fuel1 > s->fuel0 + 0.05f) || !ro->nclip[S_FILL]) continue;
            f0 = maxf(T, out_end) + (clip_dur_s(S, ro, S_GO) + clip_dur_s(S, ro, S_PLUG)) / p;
            if (f0 > s->fuel_t0) s->fuel_t0 = f0;
            sh = s->fuel_t0 - s->fuel0;
            /* out once the nozzle is out (UnplugAt: the stock-car set's fuel man walks his hose back after it) */
            fuel_end = maxf(fuel_end, maxf(s->fuel1 + sh, f0) + unplug_at_s(S, ro) / p);
        }
    }
    work = maxf(work, fuel_end);
    for (r = 0; r < S->nroles; r++) {
        /* the lollipop man: his guide, then his lift once the work is done; a wheel man with a Release (the stock-car
           set's front-left man): his work, his own signal, then his wave once every work is done (ReleaseAt in it) */
        const Role *ro = &S->role[r];
        float call = s->call >= 0 ? s->call : T - 100.0f, out_end = call + STAGGER * (float)r + clip_dur_s(S, ro, S_OUT), g, ge;
        if (!ro->nchunk || (s->stopgo ? !ro->stopgo : (mode < 2 && !ro->lite))) continue;
        if (ro->kind == K_WHEEL && ro->nclip[S_RELEASE]) {
            int ww = ro->wheel < 0 ? 0 : ro->wheel, aw = mirror ? (ww ^ 1) : ww;
            float ready = out_end;
            if (s->down[aw] > s->up[aw] && ro->nclip[S_WORK]) {
                float c1 = maxf(T, out_end) + clip_dur_s(S, ro, S_CLOSE) / p, w0 = maxf(s->up[aw], c1);
                ready = w0 + (clip_dur_s(S, ro, S_WORK) + clip_dur_s(S, ro, S_SIGNAL)) / p;
            }
            need = maxf(need, maxf(ready, work) + release_at_s(S, ro) / p);
            continue;
        }
        if (ro->kind != K_LOLLIPOP) continue;
        g = s->app > 0 && s->app < T ? s->app : T;
        if (g < out_end) g = out_end;
        ge = g + clip_dur_s(S, ro, S_GUIDE) / p;
        need = maxf(need, maxf(ge, work) + release_at_s(S, ro) / p);
    }
    need = maxf(need, work);
    for (w = 0; w < 4; w++) {
        if (!(s->down[w] > s->up[w])) continue;
        if (down_need[w] > s->hold[w]) s->hold[w] = down_need[w];
        need = maxf(need, s->hold[w]);
    }
    if (need > R) s->until = need;
    return 1;
}

/* The clip and its time at local time u of a step (a list: once in turn, or looping). */
static int step_clip(const Role *ro, int step, float u, float *t) {
    int k, n = ro->nclip[step];
    float total = clip_dur(ro, step);
    if (n <= 0) return -1;
    if (u < 0) u = 0;
    if (k_loop[step] && total > 0) u = fmodf(u, total);
    for (k = 0; k < n - 1; k++) {
        float dd = g_set.clips[ro->clip[step][k]].dur;
        if (u < dd) break;
        u -= dd;
    }
    *t = u;
    return ro->clip[step][k];
}

/* The clip a step plays at time t and its own time in it (*ct), -1 none. */
static int seg_clip(const Role *ro, const Seg *sg, float t, float *ct) {
    float u = (t < sg->b ? t : (sg->b < INF ? sg->b : t)) - sg->a;
    int c = step_clip(ro, sg->step, sg->off + u * sg->rate, ct);
    if (c >= 0 && !k_loop[sg->step] && *ct > g_set.clips[c].dur) *ct = g_set.clips[c].dur;
    return c;
}

/* Every node's local pose of a step at time t into out (t r s, 10 floats a node). */
static void pose_at(const Role *ro, const Seg *sg, float t, float *out) {
    float ct = 0;
    int c = seg_clip(ro, sg, t, &ct), i;
    const Clip *cl = c >= 0 ? &g_set.clips[c] : 0;
    for (i = 0; i < g_set.nodes; i++) {
        float *o = out + i * 10;
        const Node *nd = &g_set.node[i];
        if (cl && cl->tra[i] >= 0) sample(&g_set.samp[cl->tra[i]], ct, o);
        else memcpy(o, nd->t, 3 * sizeof(float));
        if (cl && cl->rot[i] >= 0) sample(&g_set.samp[cl->rot[i]], ct, o + 3);
        else memcpy(o + 3, nd->r, 4 * sizeof(float));
        memcpy(o + 7, nd->s, 3 * sizeof(float));
    }
}

/* ---- an instance's frame ---- */

/* The four hubs of the car in the set's frame (glTF: x left, z front), each for the wheel of the data's side. */
static void real_hubs(const Inst *in, float hub[4][3]) {
    int w;
    for (w = 0; w < 4; w++) {
        int aw = in->mirror ? (w ^ 1) : w;
        hub[w][0] = (in->mirror ? -1.0f : 1.0f) * in->v.wheel[aw][0];
        hub[w][1] = in->v.wheel[aw][1];
        hub[w][2] = -in->v.wheel[aw][2];
    }
}

static void anchor_point(const float hub[4][3], int a, float out[3]) {
    static const uint8_t k_set[A_NONE] = {1, 2, 4, 8, 3, 12, 15, 5, 10, 10};
    int w, n = 0, k;
    out[0] = out[1] = out[2] = 0;
    if (a < 0 || a >= A_NONE) return;
    for (w = 0; w < 4; w++) {
        if (!((k_set[a] >> w) & 1)) continue;
        for (k = 0; k < 3; k++) out[k] += hub[w][k];
        n++;
    }
    for (k = 0; k < 3 && n; k++) out[k] /= (float)n;
}

/* The frame the crew stands in: the stall before the service, the car once it began (the game re-poses its crew on the
   car then, sub_562CA0), blended over half a second. rows: x left, y up, z back. */
static void base_frame(const Inst *in, float when, float rows[9], float place[3]) {
    const CrewView *v = &in->v;
    float k = v->started ? clampf((when - v->t0) / 0.5f, 0.0f, 1.0f) : 0.0f, ys, yc, fx, fz, l;
    int i;
    /* yaw only, on the stall's ground */
    fx = (1 - k) * v->stall[6] + k * v->car[6];
    fz = (1 - k) * v->stall[8] + k * v->car[8];
    l = sqrtf(fx * fx + fz * fz);
    if (l < 1e-6f) {
        fx = 0;
        fz = 1;
        l = 1;
    }
    fx /= l;
    fz /= l;
    ys = fx;
    yc = fz;
    rows[0] = yc;
    rows[1] = 0;
    rows[2] = -ys;
    rows[3] = 0;
    rows[4] = 1;
    rows[5] = 0;
    rows[6] = ys;
    rows[7] = 0;
    rows[8] = yc;
    for (i = 0; i < 3; i++) place[i] = (1 - k) * v->stall[9 + i] + k * v->car[9 + i];
    place[1] = v->stall[10];
}

/* A role's place on the real car for one anchor: the reference car's anchor on the real car's (the set's frame). Every
   place is the car's own (its physics' wheel centres from its point R, its model's measures), never where the car is in
   the world: before the service the crew stands in the stall's frame (manual "The animated crew's props, carried
   wheels, departure and filler", its paragraph "The men on the real car"). A man with a wheel gun: his gun's contact
   with the clips' car on the real nut; the fuel man: his nozzle's on the filler point; another wheel man: by his
   tyre's outer face. d[1]: the whole man lowered towards the real height, within his feet's
   room (Role.room), never raised; the height is known from the service's start. Journal once a stop. */
static void anchor_delta(Inst *in, const Role *ro, int anchor, const float hub[4][3], float d[3], int slot) {
    const CrewView *v = &in->v;
    float a_real[3], a_ref[3], want = 0;
    int nutted = 0;
    anchor_point(g_set.hub, anchor, a_ref);
    anchor_point(hub, anchor, a_real);
    if (anchor <= A_RR && ro->tool_tip >= 0 && v->tyre_ok) {
        int k = anchor == ro->wheel ? 0 : anchor == ro->wheel2 ? 1 : -1;
        if (k >= 0 && ro->has_cref[k]) {
            /* the clips' gun at its contact on the real nut: across at the nut (out of the wheel's centre), along at the
               real hub as the clips' was at theirs */
            float s = g_set.hub[anchor][0] < 0 ? -1.0f : 1.0f;
            a_ref[0] = ro->cref[k][0];
            a_ref[2] = ro->cref[k][2];
            a_real[0] = hub[anchor][0] + s * v->tyre_nut[in->mirror ? (anchor ^ 1) : anchor];
            a_real[2] = hub[anchor][2] + ro->cref[k][2] - g_set.hub[anchor][2];
            if (in->rh_ok) want = in->rh[anchor][1] - g_set.hub[anchor][1];
            nutted = 1;
        }
    }
    if (!nutted && anchor <= A_RR && g_set.has_tyre && v->tyre_ok) {
        /* a wheel's man by its tyre's outer face: the clips' room from the face kept on a wider or narrower wheel */
        float s = g_set.hub[anchor][0] < 0 ? -1.0f : 1.0f;
        a_real[0] += s * v->tyre_hw[in->mirror ? (anchor ^ 1) : anchor];
        a_ref[0] += s * g_set.tyre[1];
    }
    if (anchor == A_FILLER && g_set.has_filler && v->filler_ok) {
        /* ~Pit Crew Car Kind: the filler point on the real car's body (race.c crew_view_fill), from its front wheels: the
           clips' nozzle at the plug on it, on the side of the set's filler */
        float sd = g_set.filler[0] < 0 ? -1.0f : 1.0f;
        const float *c = ro->has_cref[0] ? ro->cref[0] : g_set.filler;
        a_ref[0] = c[0];
        a_ref[2] = c[2];
        a_real[0] = sd * v->filler_rel[0];
        a_real[2] = (hub[0][2] + hub[1][2]) * 0.5f - v->filler_rel[2];
        if (in->rfill_ok) want = in->rfill[1] - c[1];
        if (!in->filler_said && v->started && slot >= 0 && JOURNAL(slot)) {
            in->filler_said = 1;
            say("pitcrew: crew %d %s: the filler %s: at %.2f, %.2f, %.2f m high (set frame, x left z front; the clips' %.2f, %.2f, %.2f m high), "
                "moved %.2f m along the car, %.2f m across, the nozzle %.2f m %s",
                slot, ro->name, v->kind == 1 ? "behind the driver (open wheels)" : "over the rear wheel (closed wheels)", a_real[0], a_real[2],
                in->rfill_ok ? in->rfill[1] : -1.0f, c[0], c[2], c[1], a_real[2] - a_ref[2], a_real[0] - a_ref[0],
                fabsf(want), want < 0 ? "lower" : "higher");
        }
    } else if (anchor == A_FILLER && g_set.has_filler) {
        /* without the car's measure: on the tank (FuelTankPos from the middle of the rear axle, car axes: z back), across
           as Right */
        a_ref[0] = g_set.filler[0];
        a_ref[2] = g_set.filler[2];
        if (v->tank[0] != 0 || v->tank[1] != 0 || v->tank[2] != 0) {
            a_real[0] = g_set.filler[0] + (a_real[0] - (g_set.hub[1][0] + g_set.hub[3][0]) * 0.5f);
            a_real[2] = (hub[2][2] + hub[3][2]) * 0.5f - v->tank[2];
        } else {
            a_ref[0] = a_real[0] = a_ref[2] = a_real[2] = 0;
        }
    }
    d[0] = anchor < A_NONE ? a_real[0] - a_ref[0] : 0;
    /* down within his feet's room only, never up */
    d[1] = clampf(want, -ro->room, 0.0f);
    d[2] = anchor < A_NONE ? a_real[2] - a_ref[2] : 0;
}

static float smooth01(float x);

/* A walk home's move of the man at time t of its step (Seg.d0 to d1, reached at rb). */
static float delta_one(const Seg *sg, float t, int k) {
    float u = sg->rb > sg->a ? smooth01((t - sg->a) / (sg->rb - sg->a)) : 1.0f;
    return sg->d0[k] + (sg->d1[k] - sg->d0[k]) * u;
}

/* The man moved whole at time t by his walks home (data frame x, z), blended from his last step's over BLEND as his
   pose is (so that where he stands does not jump when a walk begins). */
static void seg_delta(const Seg *seg, int n, float t, float D[2]) {
    int k, cur = -1;
    D[0] = D[1] = 0;
    for (k = 0; k < n; k++) {
        if (seg[k].a <= t) cur = k;
    }
    if (cur < 0) return;
    for (k = 0; k < 2; k++) D[k] = seg[cur].trip ? delta_one(&seg[cur], t, k) : 0.0f;
    if (cur > 0 && t - seg[cur].a < BLEND && (seg[cur].trip || seg[cur - 1].trip)) {
        float w = (t - seg[cur].a) / BLEND;
        w = w * w * (3 - 2 * w);
        for (k = 0; k < 2; k++) {
            float p = seg[cur - 1].trip ? delta_one(&seg[cur - 1], seg[cur].a, k) : 0.0f;
            D[k] = p + (D[k] - p) * w;
        }
    }
}

/* How much of his post's turn (Inst.turn, front_turns) a man has at time t of his steps: none in the garage (Garage,
   End), growing over his walk out (Out), shrinking over his walk back (Back, Cancel), whole at his post. */
static float turn_weight(const Seg *seg, int n, float t) {
    int k, cur = -1;
    for (k = 0; k < n; k++) {
        if (seg[k].a <= t) cur = k;
    }
    if (cur < 0) return 0.0f;
    switch (seg[cur].step) {
    case S_GARAGE:
    case S_END:
        return 0.0f;
    case S_OUT:
        return seg[cur].b > seg[cur].a ? smooth01((t - seg[cur].a) / (seg[cur].b - seg[cur].a)) : 1.0f;
    case S_BACK:
    case S_CANCEL:
        return seg[cur].b > seg[cur].a ? 1.0f - smooth01((t - seg[cur].a) / (seg[cur].b - seg[cur].a)) : 0.0f;
    default:
        return 1.0f;
    }
}

/* A man's model (the set's frame to the world) at time t: the stall's or the car's frame, his anchor's place; a two-wheel
   man goes from his front anchor to his rear one (Anchor2) through his Move step; with walk, his walks home's moves
   (seg_delta: not in Inst.delta, which is his anchor's alone); a lollipop man turned about the mark at his post
   (Inst.turn: his clips' points turned about the set's origin, then on his anchor). */
static void model_walk(Inst *in, const Role *ro, int r, float t, const Seg *seg, int n, const float hub[4][3], float out[16], int slot,
                       int walk) {
    float rows[9], place[3], d[3], mx = in->mirror ? -1.0f : 1.0f, ph, pc = 1.0f, ps = 0;
    int i;
    base_frame(in, t, rows, place);
    anchor_delta(in, ro, ro->anchor, hub, d, slot);
    if (ro->anchor2 < A_NONE) {
        float d2[3], f = 0;
        int k;
        anchor_delta(in, ro, ro->anchor2, hub, d2, -1);
        for (k = 0; k < n; k++) {
            /* his walk from the front to the rear: Move, or Pickup (a carrier whose front was not changed) */
            if (seg[k].step != S_MOVE && seg[k].step != S_PICKUP) continue;
            f = t <= seg[k].a ? 0.0f : t >= seg[k].b ? 1.0f : (t - seg[k].a) / (seg[k].b - seg[k].a);
            break;
        }
        if (k == n) {
            /* no walk: at the rear when his front was not his (only the rear changed) and the service went on */
            for (k = 0; k < n; k++) {
                if (seg[k].step == S_WORK2 || seg[k].step == S_MOUNT2 || seg[k].step == S_STEADY2) {
                    if (t >= seg[k].a) f = 1.0f;
                    break;
                }
            }
        }
        for (i = 0; i < 3; i++) d[i] += (d2[i] - d[i]) * f;
    }
    in->delta[r][0] = d[0];
    in->delta[r][1] = d[1];
    in->delta[r][2] = d[2];
    if (walk) {
        float D[2];
        seg_delta(seg, n, t, D);
        d[0] += D[0];
        d[2] += D[1];
    }
    if (in->turn[r] != 0) {
        /* towards the car's front: the clips' garage side (Garage=Right: -X) turned towards +Z */
        ph = (g_set.garage_right ? 1.0f : -1.0f) * in->turn[r] * turn_weight(seg, n, t);
        pc = cosf(ph);
        ps = sinf(ph);
    }
    for (i = 0; i < 3; i++) {
        /* a point p of the set at (pc px + ps pz, py, pc pz - ps px) + d: x across (mirrored: mx), z the car's front */
        out[i] = in->turn[r] != 0 ? mx * pc * rows[i] + ps * rows[6 + i] : mx * rows[i];
        out[4 + i] = rows[3 + i];
        out[8 + i] = in->turn[r] != 0 ? mx * ps * rows[i] - pc * rows[6 + i] : -rows[6 + i];
        out[12 + i] = place[i] + mx * d[0] * rows[i] + d[1] * rows[3 + i] - d[2] * rows[6 + i];
    }
    out[3] = out[7] = out[11] = 0;
    out[15] = 1;
}

static void model_at(Inst *in, const Role *ro, int r, float t, const Seg *seg, int n, const float hub[4][3], float out[16], int slot) {
    model_walk(in, ro, r, t, seg, n, hub, out, slot, 1);
}

/* The garage's front at a place along the stall (the set's z: ahead of the mark > 0; CrewView.front): the nearest wall
   across among the rays within CLEAR_M of it; between two walls with no wall there (a door, the garage open between two
   pillars), the line from the last wall behind it to the first one ahead, when they are at most DOOR_M apart; -1 none
   (no wall there and none on one side within the rays, or a gap wider than a door: no garage's front). */
#define DOOR_M 8.0f /* m: the widest opening between two walls of a garage's front (the doors measured: 4.5 to 6 m) */
static float front_near(const CrewView *v, float z) {
    float best = -1.0f, za, zb, wa = -1.0f, wb = -1.0f;
    int k, ka, kb, k0 = (int)ceilf((CREW_FRONT_FROM - (z + CLEAR_M)) / CREW_FRONT_STEP), k1 = (int)floorf((CREW_FRONT_FROM - (z - CLEAR_M)) / CREW_FRONT_STEP);
    if (k1 < 0 || k0 > CREW_FRONT_N - 1) return -1.0f;
    if (k0 < 0) k0 = 0;
    if (k1 > CREW_FRONT_N - 1) k1 = CREW_FRONT_N - 1;
    for (k = k0; k <= k1; k++) {
        if (v->front[k] >= 0.0f && (best < 0.0f || v->front[k] < best)) best = v->front[k];
    }
    if (best >= 0.0f) return best;
    for (ka = k0 - 1; ka >= 0 && v->front[ka] < 0.0f; ka--) {
    }
    for (kb = k1 + 1; kb < CREW_FRONT_N && v->front[kb] < 0.0f; kb++) {
    }
    if (ka < 0 || kb >= CREW_FRONT_N) return -1.0f;
    za = CREW_FRONT_FROM - (float)ka * CREW_FRONT_STEP;
    zb = CREW_FRONT_FROM - (float)kb * CREW_FRONT_STEP;
    wa = v->front[ka];
    wb = v->front[kb];
    if (za - zb > DOOR_M) return -1.0f;
    return wb + (wa - wb) * clampf((z - zb) / (za - zb), 0.0f, 1.0f);
}

/* A lollipop man's post in front of the garage's front (the port's rule: manual "Animated pit crew (a port feature)",
   "A lollipop man in front of the garage"). His board, or his lollipop, is shown over the stall's mark; the clips place
   him for their own stall (the stock-car set's chief 5.4 m from the centre line, behind a pit wall), and on a stall
   whose garage's front is nearer he would stand inside it, in its door or its pillar. From the stall's own geometry:
   his post's reach (Role.reach, reach_z: his body's farthest joint towards the garage, CLEAR_M more for his body) on his
   anchor, against the garage's front where that joint stands (front_near: its walls, or the line across a door between
   them); inside it, he is turned about the stall's mark (his anchor's place) towards the car's front, by the smallest
   whole degree that puts him in front of the garage's front there, his reach never nearer the centre line than the
   car's way out (the car's half width, CLEAR_M more): his board keeps its place over the mark, his pose its clips'.
   Every other kind of man, and a post with room, keeps the clips' place. Once a call, in the stall's frame (the men's
   until the service starts) and with his anchor then. */
static void front_turns(Inst *in, const float hub[4][3], int slot) {
    const CrewView *v = &in->v;
    float side = g_set.garage_right ? -1.0f : 1.0f, hw = 0;
    int r, w;
    in->turn_ok = 1;
    for (r = 0; r < ROLES_MAX; r++) in->turn[r] = 0;
    if (!v->front_ok) return;
    /* the car's half width (its model's box, else its wheels' outer faces) */
    if (v->box_ok) {
        hw = maxf(fabsf(v->box_lo[0]), fabsf(v->box_hi[0]));
    } else {
        for (w = 0; w < 4; w++) hw = maxf(hw, fabsf(hub[w][0]) + (v->tyre_ok ? v->tyre_hw[w] : g_set.tyre[1]));
    }
    for (r = 0; r < g_set.nroles; r++) {
        const Role *ro = &g_set.role[r];
        float d[3], a0 = 0, wall0, a = 0, z = 0, wall = -1.0f;
        int deg, ok = 0, last = 0;
        if (ro->kind != K_LOLLIPOP || !(ro->reach > -INF) || !ro->nchunk) continue;
        anchor_delta(in, ro, ro->anchor, hub, d, -1);
        for (deg = 0; deg <= 90; deg++) {
            float ph = -side * (float)deg * 3.14159265f / 180.0f, x = side * ro->reach, za;
            float xr = cosf(ph) * x + sinf(ph) * ro->reach_z + d[0];
            za = cosf(ph) * ro->reach_z - sinf(ph) * x + d[2];
            if (deg && side * xr < hw + CLEAR_M) break; /* the car's way out: no farther */
            a = side * xr;
            z = za;
            last = deg;
            if (!deg) a0 = a;
            wall = front_near(v, z);
            if (wall < 0.0f || a + CLEAR_M <= wall) {
                ok = 1;
                break;
            }
        }
        wall0 = front_near(v, ro->reach_z + d[2]);
        in->turn[r] = (float)last * 3.14159265f / 180.0f;
        if (JOURNAL(slot)) {
            /* port tool (journal): the garage's front at his post, and his turn */
            char at[48] = "none";
            if (wall0 >= 0.0f) snprintf(at, sizeof(at), "%.2f m across", wall0);
            if (!last) {
                say("pitcrew: crew %d %s: the garage's front at his post %s, his reach %.2f m (+%.2f): %s", slot, ro->name, at, a0, CLEAR_M,
                    ok ? "in front of it, as the clips have him" : "no room to turn (the car's way out)");
            } else {
                say("pitcrew: crew %d %s: the garage's front at his post %s, his reach %.2f m (+%.2f): turned %d degrees about the mark towards the "
                    "car's front: his reach %.2f m across, %.2f m ahead of the mark, the garage's front there %.2f m%s",
                    slot, ro->name, at, a0, CLEAR_M, last, a, z, wall, ok ? "" : " (no more room: the car's way out)");
            }
        }
    }
}

/* ---- the men on the real car (the port's rule: the clips were made around one car, crew.ini's) ----

   Every distance of the clips is the clips' car's: its hubs 0.50 m high on its jacks, its wheels (Tyre), its filler. On
   another car each man is moved WHOLE, his clips' pose kept (the user, 22 November 2026: no arm bent to reach):
   - along and across the car by his anchor (anchor_delta): a man with a wheel gun so that his gun's tip, where it met
     the clips' car (Role.cref), meets the real wheel's nut (the outermost point of its meshes near the axle,
     spin_wheel_shape); the fuel man so that his nozzle meets the filler point on the real car's body; another wheel
     man by his tyre's outer face. Those places are the car's own (its physics' wheel centres from its point R, its
     model's filler), so they hold in the stall's frame before the service as the game's crew does;
   - down only as far as his feet and knees stay on the ground (Role.room: the lowest joint of his clips above the
     stall's ground), never up (his feet would leave it), towards the real hub's or filler's height, known from the
     service's start on (the car on its box, its height frozen at the release): what is left of the height is left;
   - the clips' wheel in his hands is moved onto the real hub near it (within FIX_NEAR of the clips' hub, fading out at
     FIX_FAR), so that the car's own wheel leaves and lands on its hub; away from it, the wheel is where the clips
     carry it.
   Every value comes from the set and the player's car; FIX_NEAR and FIX_FAR are the port's own. */
#define FIX_NEAR 0.45f /* m: within this of a clips' hub (along the ground), its whole correction */
#define FIX_FAR 1.0f   /* m: none beyond */

static float smooth01(float x) {
    x = clampf(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

/* 1 at a distance up to a, 0 from b on. */
static float near_w(float dd, float a, float b) {
    return smooth01((b - dd) / (b - a));
}

/* A world point in the set's frame of the instance (base_frame now, no man's anchor). */
static void world_to_set(const Inst *in, const float w[3], float out[3]) {
    float rows[9], place[3], q[3], mx = in->mirror ? -1.0f : 1.0f;
    int i;
    base_frame(in, in->v.now, rows, place);
    for (i = 0; i < 3; i++) q[i] = w[i] - place[i];
    out[0] = mx * (q[0] * rows[0] + q[1] * rows[1] + q[2] * rows[2]);
    out[1] = q[0] * rows[3] + q[1] * rows[4] + q[2] * rows[5];
    out[2] = -(q[0] * rows[6] + q[1] * rows[7] + q[2] * rows[8]);
}

/* The real car where the world gives it (its wheels as it draws them, its filler on its body), in the set's frame: only
   once the service has started (the crew on the car's frame, the car on its box), followed through the service (the
   jacks) and frozen at the release; nothing before (the car may be anywhere on the track: the regression of 22
   November 2026, the fuel man drawn by the moving car). */
static void real_frame(Inst *in) {
    int w;
    if (!in->v.started) {
        in->rh_ok = in->rfill_ok = 0;
        return;
    }
    /* frozen at the release, or where the stop ended early (the car taken off its stall: its wheels are no longer
       there, crew_set) */
    if (in->rh_ok && (in->v.now >= in->v.release || in->t_cut > 0)) return;
    in->rh_ok = in->v.hubw_ok;
    for (w = 0; w < 4 && in->rh_ok; w++) world_to_set(in, &in->v.hubw[in->mirror ? (w ^ 1) : w][12], in->rh[w]);
    in->rfill_ok = 0;
    if (in->v.filler_ok && g_set.has_filler) {
        /* the set's filler on the clips' car's right (x < 0) is on the real car's right unless the crew is mirrored */
        world_to_set(in, in->v.filler_w[(g_set.filler[0] < 0) ^ in->mirror], in->rfill);
        in->rfill_ok = 1;
    }
}

/* A wheel man's corrections at his hubs: the real hub (in his data frame: the anchor's d taken off) less the clips'. */
typedef struct Fix {
    int n, w[2], slot[2];
    float k[2][3];
} Fix;

static void man_fix(const Inst *in, const Role *ro, const float d[3], Fix *f) {
    int s, i;
    f->n = 0;
    if (!in->rh_ok || (ro->kind != K_WHEEL && ro->kind != K_GUN && ro->kind != K_CARRIER)) return;
    for (s = 0; s < 2; s++) {
        int w = s ? ro->wheel2 : ro->wheel;
        if (w < 0) continue;
        f->w[f->n] = w;
        f->slot[f->n] = s;
        for (i = 0; i < 3; i++) f->k[f->n][i] = in->rh[w][i] - d[i] - g_set.hub[w][i];
        f->n++;
    }
}

/* The correction at a point of his data frame: his nearest hub's, by its distance along the ground. */
static float fix_at(const Fix *f, const float p[3], float out[3]) {
    int s, best = -1, i;
    float bd = 1e30f, wgt;
    out[0] = out[1] = out[2] = 0;
    for (s = 0; s < f->n; s++) {
        const float *h = g_set.hub[f->w[s]];
        float dd = sqrtf((p[0] - h[0]) * (p[0] - h[0]) + (p[2] - h[2]) * (p[2] - h[2]));
        if (dd < bd) {
            bd = dd;
            best = s;
        }
    }
    if (best < 0) return 0.0f;
    wgt = near_w(bd, FIX_NEAR, FIX_FAR);
    for (i = 0; i < 3; i++) out[i] = f->k[best][i] * wgt;
    return wgt;
}

/* Port tool: the tool's tip at its nearest to its clips' contact this stop (journal once, when it moves away again);
   res: the tip's place against the real target then (across, up, along). */
static int tool_nearest(Inst *in, int r, int k, float dd, const float res[3]) {
    if (in->tool_said[r] & (1 << k)) return 0;
    if (dd < in->tool_best[r][k]) {
        in->tool_best[r][k] = dd;
        in->tool_best_t[r][k] = in->v.now;
        memcpy(in->tool_res[r][k], res, 3 * sizeof(float));
        return 0;
    }
    if (in->tool_best[r][k] < 0.05f && dd > in->tool_best[r][k] + 0.02f) {
        in->tool_said[r] |= 1 << k;
        return 1;
    }
    return 0;
}

/* Port tool (journal): a man's tool at its contact on the real car, from his posed tip (g_world) and his delta. */
static void tool_journal(Inst *in, const Role *ro, int r, const float hub[4][3], int slot) {
    static const char *const k_wn[4] = {"FL", "FR", "RL", "RR"};
    int tipn = ro->nhose > 1 ? ro->hose[0] : ro->tool_tip, ts, i;
    float tip[3], d[3], res[3];
    if (tipn < 0 || !in->v.started || (!ro->has_cref[0] && !ro->has_cref[1])) return;
    for (i = 0; i < 3; i++) {
        tip[i] = g_world[tipn * 16 + 12 + i];
        d[i] = in->delta[r][i];
    }
    ts = !ro->has_cref[0] ? 1 : !ro->has_cref[1] ? 0 : dist3(tip, ro->cref[0]) <= dist3(tip, ro->cref[1]) ? 0 : 1;
    if (ro->nhose > 1) {
        if (!in->v.filler_ok) return;
        /* his anchor puts the clips' nozzle at its contact on the filler: along the ground, the tip from that contact */
        res[0] = tip[0] - ro->cref[0][0];
        res[2] = tip[2] - ro->cref[0][2];
        res[1] = in->rfill_ok ? tip[1] + d[1] - in->rfill[1] : 0.0f;
        if (tool_nearest(in, r, 0, dist3(tip, ro->cref[0]), res))
            say("pitcrew: crew %d %s: the nozzle on the filler at %.2f s: %.3f m from it along the ground, %.3f m %s it (the filler %.2f m high, "
                "the clips' %.2f; the man %.3f m lower, his feet's room %.3f)", slot, ro->name, in->tool_best_t[r][0],
                sqrtf(in->tool_res[r][0][0] * in->tool_res[r][0][0] + in->tool_res[r][0][2] * in->tool_res[r][0][2]), fabsf(in->tool_res[r][0][1]),
                in->tool_res[r][0][1] >= 0 ? "above" : "under", in->rfill_ok ? in->rfill[1] : -1.0f, ro->cref[0][1], -d[1], ro->room);
        return;
    }
    {
        int w = ts ? ro->wheel2 : ro->wheel, aw;
        float s, nut[3];
        if (w < 0 || !in->v.tyre_ok) return;
        aw = in->mirror ? (w ^ 1) : w;
        s = g_set.hub[w][0] < 0 ? -1.0f : 1.0f;
        nut[0] = hub[w][0] + s * in->v.tyre_nut[aw];
        nut[2] = hub[w][2] + ro->cref[ts][2] - g_set.hub[w][2];
        nut[1] = in->rh_ok ? in->rh[w][1] + ro->cref[ts][1] - g_set.hub[w][1] : tip[1];
        for (i = 0; i < 3; i++) res[i] = tip[i] + d[i] - nut[i];
        if (tool_nearest(in, r, ts, dist3(tip, ro->cref[ts]), res))
            say("pitcrew: crew %d %s: the gun on the %s nut at %.2f s: %.3f m from it along the ground, %.3f m %s it (the hub %.3f m high, the "
                "clips' %.3f; the man %.3f m lower, his feet's room %.3f), the nut %.3f m out of its centre (wheel radius %.3f, half width %.3f)",
                slot, ro->name, k_wn[aw], in->tool_best_t[r][ts],
                sqrtf(in->tool_res[r][ts][0] * in->tool_res[r][ts][0] + in->tool_res[r][ts][2] * in->tool_res[r][ts][2]), fabsf(in->tool_res[r][ts][1]),
                in->tool_res[r][ts][1] >= 0 ? "above" : "under", in->rh_ok ? in->rh[w][1] : -1.0f, g_set.hub[w][1], -d[1], ro->room,
                in->v.tyre_nut[aw], in->v.tyre_r[aw], in->v.tyre_hw[aw]);
    }
}

/* The absolute time of clip@t in a man's steps (the first step that plays it), its step in *step; -1 when he does not
   play it in this stop. */
static float clip_abs(const Role *ro, const Seg *seg, int n, int clip, float t, int *step) {
    int k, j;
    for (k = 0; k < n; k++) {
        int st = seg[k].step;
        float off = 0;
        for (j = 0; j < ro->nclip[st]; j++) {
            if (ro->clip[st][j] == clip && off + t >= seg[k].off - 1e-4f) {
                float at = seg[k].a + (off + t - seg[k].off) / seg[k].rate;
                if (seg[k].b >= INF || at <= seg[k].b + 1e-3f) {
                    if (step) *step = st;
                    return at;
                }
            }
            off += g_set.clips[ro->clip[st][j]].dur;
        }
    }
    return -1.0f;
}

/* A man's WheelNode in the world at time t, moved onto the real car near his hubs (man_fix); on the clip his step plays
   then, or on the clip given (clip >= 0, at its own time ct: a span's end on its own clip, never the next clip of the
   same step that starts at that very time); data (optional): the node in his data frame before that move. Returns the
   move's weight (1 at a hub). */
static float man_world_ex(Inst *in, int r, float t, const Seg *seg, int n, const float hub[4][3], int clip, float ct, float out[16], float data[16],
                          int push);

static float man_world(Inst *in, int r, float t, const Seg *seg, int n, const float hub[4][3], int clip, float ct, float out[16], float data[16]) {
    return man_world_ex(in, r, t, seg, n, hub, clip, ct, out, data, 1);
}

/* The same without his move out of a parked car (man_clear): where his hands were at a span's start or end, which a
   later move must not carry along (the wheel he takes then goes with him; a wheel he left lying stays where it lies). */
static float man_world_still(Inst *in, int r, float t, const Seg *seg, int n, const float hub[4][3], int clip, float ct, float out[16],
                             float data[16]) {
    return man_world_ex(in, r, t, seg, n, hub, clip, ct, out, data, 0);
}

static float man_world_ex(Inst *in, int r, float t, const Seg *seg, int n, const float hub[4][3], int clip, float ct, float out[16], float data[16],
                          int push) {
    const Role *ro = &g_set.role[r];
    float M[16], N[16], d[3], fa[3], wgt;
    int k, cur = 0, c = clip;
    Fix f;
    if (c < 0) {
        for (k = 0; k < n; k++) {
            if (seg[k].a <= t) cur = k;
        }
        c = n > 0 ? seg_clip(ro, &seg[cur], t, &ct) : -1;
    }
    node_world(c, ct, ro->wheel_node, N);
    if (data) memcpy(data, N, sizeof(N));
    model_at(in, ro, r, t, seg, n, hub, M, -1);
    if (push && in->man[r].push > 0) {
        /* moved out of a parked car (man_clear) in the garage's steps: what he carries goes with him */
        for (k = 0, cur = 0; k < n; k++) {
            if (seg[k].a <= t) cur = k;
        }
        if (n > 0 && (seg[cur].step == S_GARAGE || seg[cur].step == S_BACK || seg[cur].step == S_CANCEL)) {
            M[12] += in->man[r].push_w[0];
            M[14] += in->man[r].push_w[1];
        }
    }
    d[0] = in->delta[r][0];
    d[1] = in->delta[r][1];
    d[2] = in->delta[r][2];
    man_fix(in, ro, d, &f);
    wgt = fix_at(&f, N + 12, fa);
    for (k = 0; k < 3; k++) N[12 + k] += fa[k];
    m_mul(out, M, N);
    return wgt;
}

/* The clips' wheel's lowest point above the stall's ground for the node's frame N (data frame: its axle its x). */
static float clip_lift(const float N[16]) {
    float l = sqrtf(N[0] * N[0] + N[1] * N[1] + N[2] * N[2]), ay = l > 1e-6f ? fabsf(N[1]) / l : 0.0f;
    if (!g_set.has_tyre) return N[13];
    return N[13] - (g_set.tyre[0] * sqrtf(maxf(0.0f, 1.0f - ay * ay)) + g_set.tyre[1] * ay);
}

/* A new wheel's own frame from its man's node in the world (P = the man's model x the node): the node's frame is the
   set's (glTF, right-handed), the man's model turns its z (and its x for a mirrored crew) into the game's frame, so P
   alone draws the car's tyre inside out on the clips' own garage side (a negative determinant: the user, 22 November
   2026, half transparent new wheels) and turned by the node's own turn on the other side. The wheel's frame is the
   node's at the clips' hub (Set.hub_turn) taken off, then the car's axes as the model maps them:
   P x hub_turn^-1 x diag(mx, 1, -1), the car's wheel frame on the hub, the clips' motion mirrored for a mirrored crew. */
static void wheel_frame(const Inst *in, int w, const float P[16], float out[16]) {
    const float *R = g_set.hub_turn[w];
    float K[16], mx = in->mirror ? -1.0f : 1.0f, d[3] = {mx, 1.0f, -1.0f};
    int i, j;
    /* K = R^T diag(d): column j of K is d[j] x row j of R */
    memset(K, 0, sizeof(K));
    for (j = 0; j < 3; j++) {
        for (i = 0; i < 3; i++) K[j * 4 + i] = R[i * 3 + j] * d[j];
    }
    K[15] = 1.0f;
    m_mul(out, P, K);
}

/* a + (b - a) s for two placements, the turn's columns made square again (a turn of a few degrees at most here). */
static void m_blend(float out[16], const float a[16], const float b[16], float s) {
    float x[3], y[3], z[3], l;
    int i;
    for (i = 0; i < 16; i++) out[i] = a[i] + (b[i] - a[i]) * s;
    for (i = 0; i < 3; i++) {
        x[i] = out[i];
        y[i] = out[4 + i];
    }
    l = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
    for (i = 0; i < 3 && l > 1e-9f; i++) x[i] /= l;
    z[0] = x[1] * y[2] - x[2] * y[1];
    z[1] = x[2] * y[0] - x[0] * y[2];
    z[2] = x[0] * y[1] - x[1] * y[0];
    l = sqrtf(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
    for (i = 0; i < 3 && l > 1e-9f; i++) z[i] /= l;
    y[0] = z[1] * x[2] - z[2] * x[1];
    y[1] = z[2] * x[0] - z[0] * x[2];
    y[2] = z[0] * x[1] - z[1] * x[0];
    for (i = 0; i < 3; i++) {
        out[i] = x[i];
        out[4 + i] = y[i];
        out[8 + i] = z[i];
    }
    out[3] = out[7] = out[11] = 0;
    out[15] = 1;
}

typedef struct Hold {
    int r;
    float a, b;
    int back, open;
    const CarryDef *d;
} Hold;

/* A wheel after a stop that ended early ("A stop that ends early", trips_plan): as it was then (Inst.omode 0: on its hub,
   put on it, taken away, or lying where it was); or brought home by its trip (2): lying where it was until the step of
   its trip takes it (then it follows his hands' motion from that moment: it leaves its place exactly), or, in his hands
   when his walk home begins (it was in them when the stop ended, or his pick-up step brought it up), from where it was
   to his hands over BLEND; taken into the garage with him at the walk's end. 0: its trip's walk not begun while it is
   in his hands (he finishes coming out with it): as his steps carry it (objects_frame). */
static int trip_object(Inst *in, int o, Seg segs[][SEGS], const int *nseg, const float hub[4][3], int *state, int *hold, float *lift, float *gw) {
    const CrewView *v = &in->v;
    int r, k, i, sp = -1, sh = -1, cur;
    float now = v->now, P[16], Nd[16], wh;
    const Seg *sg;
    const Trip *tp;
    *hold = -1;
    *lift = 0.0f;
    *gw = 1.0f;
    if (in->omode[o] == 0) {
        *state = in->cut_state[o];
        if (*state == 1) memcpy(in->oplace[o], in->orest[o], sizeof(in->orest[o]));
        return 1;
    }
    r = in->otrip[o] / TRIPS;
    k = in->otrip[o] % TRIPS;
    tp = &in->trip[r][k];
    sg = segs[r];
    for (i = 0; i < nseg[r]; i++) {
        if (sg[i].trip != k + 1) continue;
        if (sg[i].part == 1) sp = i;
        else sh = i;
    }
    *state = 1;
    if (sh < 0) {
        memcpy(in->oplace[o], in->orest[o], sizeof(in->orest[o]));
        return 1;
    }
    if (now > sg[sh].b) {
        *state = 2;
        return 1;
    }
    if (tp->held && now < sg[sh].a) return 0;
    if (now < sg[sp >= 0 ? sp : sh].a) {
        memcpy(in->oplace[o], in->orest[o], sizeof(in->orest[o]));
        return 1;
    }
    cur = sp >= 0 && now < sg[sh].a ? sp : sh;
    if (sg[cur].lift >= 0) {
        float PL[16], I[16], X[16];
        if (now < sg[cur].lift) {
            memcpy(in->oplace[o], in->orest[o], sizeof(in->orest[o]));
            return 1;
        }
        wh = man_world(in, r, now, sg, nseg[r], hub, -1, 0, P, Nd);
        man_world_still(in, r, sg[cur].lift, sg, nseg[r], hub, -1, 0, PL, 0);
        m_inv(I, PL);
        m_mul(X, P, I);
        m_mul(in->oplace[o], X, in->orest[o]);
    } else {
        float PW[16];
        wh = man_world(in, r, now, sg, nseg[r], hub, -1, 0, P, Nd);
        wheel_frame(in, o & 3, P, PW);
        if (!in->olatch_ok[o] || in->olatch_seg[o] != cur) {
            /* from where it is (the frame before: in his hands, or where it was when the stop ended) */
            memcpy(in->olatch[o], in->ostate[o] == 1 ? in->oplace[o] : PW, sizeof(PW));
            in->olatch_ok[o] = 1;
            in->olatch_seg[o] = cur;
        }
        m_blend(in->oplace[o], in->olatch[o], PW, smooth01((now - sg[cur].a) / BLEND));
    }
    *hold = r;
    *lift = clip_lift(Nd);
    *gw = (1.0f - wh) * near_w(*lift, 0.02f, 0.30f);
    return 1;
}

/* The car's wheels the crew handles (crew.ini Carry, Unused), for this frame, from the clips' own wheel node (the clips
   carry the old wheel and the new one with the same node, one after the other; an open-wheel set's wheel man holds the
   new wheel in his garage idle, carries it out, holds it standing by his hand in Ready, lays it down by Close at its
   own place; the dismount lays the old one at another place; the mount takes the new one there):
   - which tyres are changed: the service's jacks once it has started, before it the plan (CrewView.plan_mask: the pit
     menu as the stop will serve it, for the player or for the AI driving his car);
   - an old wheel (a changed tyre, the service started) stays on its hub until the first span that takes it, then
     follows each span's man by his node's motion from that span's start (it leaves the hub exactly), rests where a span
     leaves it, and is gone after a span that ends a Back step (taken into the garage);
   - a new wheel follows its man's node itself (in the stall's frame before the service: the men carry it out before the
     car is there), from its first span's start (his garage idle) on: in his hands during a span, resting where a span
     left it (its end evaluated on its own clip), the last span's end (the mount's event) on its hub; through that last
     span it is blended from the node to the hub's frame of the car's wheel (it lands on the hub exactly). A span whose end
     the man has not reached yet (a step not timed yet, before the service) holds on. A tyre not changed: its new wheel is
     shown by its Unused spans (put away, carried back) when its man works on another wheel, else not at all (the clips
     have no other way for it).
   Spans are only those the man plays in this stop (his steps timed, clip_abs). */
static void objects_frame(Inst *in, int slot, Seg segs[][SEGS], const int *nseg, const float hub[4][3]) {
    static const char *const k_wn[4] = {"FL", "FR", "RL", "RR"};
    const CrewView *v = &in->v;
    int o, r, k;
    for (o = 0; o < OBJS; o++) {
        int w = o & 3, aw = in->mirror ? (w ^ 1) : w, old = o < 4, nh = 0, state = 0, hold = -1, changed, cut_out = 0;
        float lift = 0.0f, gw = 1.0f; /* resting on the ground, unless a hand holds it (below) */
        Hold h[8];
        float T[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, now = v->now;
        changed = v->started ? in->down[aw] > in->up[aw] : (v->plan_ok ? (v->plan_mask >> aw) & 1 : 1);
        if (g_snap) in->omove[o] = 0;
        /* after a stop that ended early: as it was then, or brought home by its trip (trip_object) */
        if (in->t_cut > 0 && in->omode[o] != 1 && trip_object(in, o, segs, nseg, hub, &state, &hold, &lift, &gw)) goto settled;
        if (!old || (v->started && v->hubw_ok)) {
            for (r = 0; r < g_set.nroles; r++) {
                const Role *ro = &g_set.role[r];
                int works = 0;
                if (!in->man[r].on) continue;
                if (!changed && !old) {
                    /* a new wheel not put on: by its Unused spans, only if its man works on another wheel of his */
                    int q, ww;
                    for (q = 0; q < 2; q++) {
                        ww = q ? ro->wheel2 : ro->wheel;
                        if (ww < 0) continue;
                        ww = in->mirror ? (ww ^ 1) : ww;
                        if (v->started ? in->down[ww] > in->up[ww] : (v->plan_ok ? (v->plan_mask >> ww) & 1 : 1)) works = 1;
                    }
                }
                for (k = 0; k < ro->ncarry && nh < 8; k++) {
                    const CarryDef *d = &ro->carry[k];
                    int sb = -1;
                    float A, B;
                    if (d->obj != o || d->unused != (!changed && !old)) continue;
                    if (d->unused && !works) continue;
                    if (old && !changed) continue;
                    A = clip_abs(ro, segs[r], nseg[r], d->ca, d->ta, 0);
                    B = clip_abs(ro, segs[r], nseg[r], d->cb, d->tb, &sb);
                    if (A < 0) {
                        /* a span the stop's early end left out (the mount not made): the last span kept is not the
                           mount */
                        if (in->t_cut > 0) cut_out = 1;
                        continue;
                    }
                    h[nh].open = B < 0;
                    if (B < 0) B = INF;
                    if (B < A) continue;
                    h[nh].r = r;
                    h[nh].a = A;
                    h[nh].b = B;
                    h[nh].back = sb == S_BACK;
                    h[nh].d = d;
                    nh++;
                }
            }
        }
        for (k = 1; k < nh; k++) {
            Hold x = h[k];
            int j = k - 1;
            while (j >= 0 && h[j].a > x.a) {
                h[j + 1] = h[j];
                j--;
            }
            h[j + 1] = x;
        }
        if (old && nh && in->t_cut > 0 && h[0].a >= in->t_cut) {
            /* the stop ended before any man took this old wheel off: it stays on its hub, with the car (the walk back's
               span that would carry it away is for a wheel taken off) */
            nh = 0;
        }
        if (!nh && (in->ostate[o] == 2 || in->ostate[o] == 3)) {
            /* taken away, or put on its hub, by a man now gone into the garage: as it was */
            state = in->ostate[o];
        } else if (nh && old) {
            if (now < h[0].a) {
                memcpy(in->ohub[o], v->hubw[aw], sizeof(in->ohub[o]));
            } else {
                int i;
                if (in->ostate[o] == 0 && in->osaid[o] == 0) memcpy(in->ohub[o], v->hubw[aw], sizeof(in->ohub[o]));
                state = 1;
                for (i = 0; i < nh; i++) {
                    float PA[16], P[16], I[16], X[16], Nd[16], wh;
                    const Hold *e = &h[i];
                    if (now < e->a) break;
                    man_world_still(in, e->r, e->a, segs[e->r], nseg[e->r], hub, e->d->ca, e->d->ta, PA, 0);
                    m_inv(I, PA);
                    if (now <= e->b) wh = man_world(in, e->r, now, segs[e->r], nseg[e->r], hub, -1, 0, P, Nd);
                    else wh = man_world_still(in, e->r, e->b, segs[e->r], nseg[e->r], hub, e->d->cb, e->d->tb, P, Nd);
                    m_mul(X, P, I);
                    m_mul(T, X, T);
                    if (now <= e->b) {
                        hold = e->r;
                        lift = clip_lift(Nd);
                        gw = (1.0f - wh) * near_w(lift, 0.02f, 0.30f);
                        if (g_snap) in->omove[o] = dist3(P + 12, PA + 12);
                        break;
                    }
                    if (e->back && i == nh - 1) state = 2;
                }
                m_mul(in->oplace[o], T, in->ohub[o]);
            }
        } else if (nh) {
            int i = -1, last = nh - 1;
            for (k = 0; k < nh; k++) {
                if (h[k].a <= now) i = k;
            }
            if (i < 0) {
                state = 0;
            } else if (now > h[i].b && i == last && h[i].back) {
                state = 2;
            } else if (now > h[i].b && i == last && changed && v->started && !cut_out) {
                state = 3;
            } else {
                const Hold *e = &h[i];
                float P[16], PW[16], Nd[16], wh;
                state = 1;
                if (now <= e->b) {
                    wh = man_world(in, e->r, now, segs[e->r], nseg[e->r], hub, -1, 0, P, Nd);
                    hold = e->r;
                    lift = clip_lift(Nd);
                    gw = (1.0f - wh) * near_w(lift, 0.02f, 0.30f);
                    if (g_snap) {
                        /* (how far it has moved in his hands since the span took it) */
                        float PA[16];
                        man_world_still(in, e->r, e->a, segs[e->r], nseg[e->r], hub, e->d->ca, e->d->ta, PA, 0);
                        in->omove[o] = dist3(P + 12, PA + 12);
                    }
                    wheel_frame(in, w, P, PW);
                    if (i == last && !e->open && changed && v->started && v->hubw_ok) {
                        /* the mount: from the node to the car's wheel on its hub (its frame: hubw, the node's motion to
                           the span's end taken off), so that it lands there exactly */
                        float PB[16], I[16], X[16], R[16], s = (now - e->a) / maxf(e->b - e->a, 1e-3f);
                        man_world(in, e->r, e->b, segs[e->r], nseg[e->r], hub, e->d->cb, e->d->tb, PB, 0);
                        m_inv(I, PB);
                        m_mul(X, P, I);
                        m_mul(R, X, v->hubw[aw]);
                        m_blend(PW, PW, R, smooth01(s));
                    }
                } else {
                    man_world_still(in, e->r, e->b, segs[e->r], nseg[e->r], hub, e->d->cb, e->d->tb, P, 0);
                    wheel_frame(in, w, P, PW);
                }
                memcpy(in->oplace[o], PW, sizeof(PW));
            }
        }
    settled:
        if (state != in->ostate[o] || (state == 1 && hold != in->ohold[o])) {
            /* port tool: each wheel's moments (journal) */
            const char *what = state == 0 ? "on its hub" : state == 2 ? "taken away" : state == 3 ? "on its hub (mounted)" : 0;
            float at[3] = {0, 0, 0};
            if (state == 1) world_to_set(in, in->oplace[o] + 12, at);
            if ((what || state == 1) && JOURNAL(slot))
                say("pitcrew: crew %d: the %s %s wheel (car's %s) %s%s at t=%.2f (set frame %.2f %.2f %.2f)", slot, old ? "old" : "new", k_wn[w],
                    k_wn[aw], what ? (old || state != 0 ? what : "not shown") : hold >= 0 ? "in the hands of " : "resting",
                    what || hold < 0 ? "" : g_set.role[hold].name, now, at[0], at[1], at[2]);
            in->osaid[o] = 1;
        }
        in->ostate[o] = state;
        in->ohold[o] = hold;
        in->olift[o] = hold >= 0 ? maxf(0.0f, lift) : 0.0f;
        in->ogw[o] = hold < 0 ? 1.0f : g_set.has_tyre ? gw : 0.0f;
    }
}

/* ---- A stop that ends early: the car's wheels brought home (docs/PORTING.md "A stop that ends early") ----

   The port's rule (the game has no animated crew): every wheel of the car a man had taken off its hub or carried out
   when the stop ended goes back to the garage in a man's hands, none left lying or vanishing where it is:
   - a wheel in his hands then: he walks home with it (his walk home from where it is up in his hands, the wheel taken
     from his hands' place to the clip's over BLEND), after his Out if he was coming out with it;
   - a wheel lying where a step of his put it: the man whose next step would have taken it fetches it, with the clips'
     own gesture for that place: his walk home when it picks the wheel up there itself (an old wheel: Back, from where
     the dismount laid it; a new wheel: Cancel, from where his Close put it down), else that next step of his (the GT
     set's carrier's Pickup or Move of the new rear wheel the gun man brought) until the wheel is up, then his walk home;
   - each man carries one wheel at a time: with two (or more), he walks home with the first, comes out again (his Out,
     his hands empty) and fetches the next; no other man takes it, the clips giving each man the gestures of his own
     wheels at their places only;
   - his walk home is the clip's, the man moved whole so that it starts where he stands (no slide) and his hands meet the
     wheel where it lies (the move growing over the clip's approach), then kept to the garage, where he is gone.
   Each value is read in the set's clips (where a step's wheel node lies, when it leaves that place, when it is up),
   but WHEEL_OFF, WHEEL_UP, PICK_NEAR, TRIP_GAP and TRIP_IDLE, the port's own. */
#define PICK_NEAR 0.30f /* m: a walk home whose wheel node lies this near a wheel picks it up itself */

/* A node of the man (data frame) at time t of a step as it plays (its clip time, unblended). */
static void seg_node(const Role *ro, const Seg *sg, float t, int node, float out[3]) {
    float ct = 0, M[16];
    int c = seg_clip(ro, sg, t, &ct);
    node_world(c, ct, node, M);
    memcpy(out, M + 12, 3 * sizeof(float));
}

/* A node at a step's own time u (its clips in turn). */
static void step_node(const Role *ro, int step, float u, int node, float out[3]) {
    Seg sg;
    memset(&sg, 0, sizeof(sg));
    sg.step = step;
    sg.b = INF;
    sg.rate = 1.0f;
    sg.off = u;
    seg_node(ro, &sg, 0.0f, node, out);
}

/* A step's taking of a wheel that lies at its WheelNode from its own time u0: where (data frame), when the node leaves
   that place (WHEEL_OFF: his hands have it) and when it is up in his hands (WHEEL_UP above where it lay; the step's end
   if never), sampled at 30 Hz. 0: the node never leaves. */
static int step_take(const Role *ro, int step, float u0, float at[3], float *lift, float *carry) {
    float d = clip_dur(ro, step), u, p[3];
    *lift = *carry = -1.0f;
    if (ro->wheel_node < 0 || !ro->nclip[step]) return 0;
    step_node(ro, step, u0, ro->wheel_node, at);
    for (u = u0; u <= d; u += 1.0f / 30.0f) {
        step_node(ro, step, u, ro->wheel_node, p);
        if (*lift < 0 && dist3(p, at) > WHEEL_OFF) *lift = u;
        if (*lift >= 0 && p[1] - at[1] >= WHEEL_UP) {
            *carry = u;
            return 1;
        }
    }
    if (*lift < 0) return 0;
    *carry = d;
    return 1;
}

/* The clip's own time where a clip starts in a step (the clips before it). */
static float clip_in_step(const Role *ro, int step, int clip) {
    int j;
    float off = 0;
    for (j = 0; j < ro->nclip[step] && ro->clip[step][j] != clip; j++) off += g_set.clips[ro->clip[step][j]].dur;
    return off;
}

/* The span of the stop's plan that takes a wheel next (the one it is in and has not moved yet, or the first after now),
   and its man, step and the step's own time it begins at; else the man whose span last left it (*step -1). -1 none. */
static int wheel_taker(const Inst *in, int o, Seg segs[][SEGS], const int *nseg, float now, const int *going, int *step, float *u0,
                       float *at) {
    const CrewView *v = &in->v;
    int r, k, best = -1, last = -1, aw = in->mirror ? ((o & 3) ^ 1) : (o & 3), changed;
    /* (a step timed only once the car has gone stands at INF: still a later span than none) */
    float bt = 3.0e38f, lt = -INF;
    changed = v->started ? in->down[aw] > in->up[aw] : (v->plan_ok ? (v->plan_mask >> aw) & 1 : 1);
    *step = -1;
    *u0 = 0;
    for (r = 0; r < g_set.nroles; r++) {
        const Role *ro = &g_set.role[r];
        if (!nseg[r] || going[r] != 0) continue;
        for (k = 0; k < ro->ncarry; k++) {
            const CarryDef *d = &ro->carry[k];
            int sa = -1;
            float A, B;
            if (d->obj != o || d->unused != (!changed && o >= 4)) continue;
            A = clip_abs(ro, segs[r], nseg[r], d->ca, d->ta, &sa);
            B = clip_abs(ro, segs[r], nseg[r], d->cb, d->tb, 0);
            if (A < 0) continue;
            if ((B < 0 || B >= now) && A < bt) {
                bt = A;
                best = r;
                *step = sa;
                *u0 = clip_in_step(ro, sa, d->ca) + d->ta;
                if (d->ta > 0) {
                    /* from its clip's start when the wheel node already lies there (he walks to it in that clip) */
                    float p0[3], p1[3];
                    step_node(ro, sa, *u0 - d->ta, ro->wheel_node, p0);
                    step_node(ro, sa, *u0, ro->wheel_node, p1);
                    if (dist3(p0, p1) <= WHEEL_OFF) *u0 -= d->ta;
                }
            }
            if (B >= 0 && B < now && B > lt) {
                lt = B;
                last = r;
            }
        }
    }
    *at = best >= 0 ? bt : now;
    if (best >= 0) return best;
    *step = -1;
    return last;
}

/* At the cut E: the wheels as they are (a snapshot, objects_frame at the last frame's clock on the stop's own steps),
   then each man's walks home with them (Inst.trip), then the moves that make each walk start where he stands and his
   hands meet the wheel (Seg.d0, d1). Sets Inst.t_cut. */
static void trips_plan(Inst *in, int slot, int mode, float E) {
    static const char *const k_wn[4] = {"FL", "FR", "RL", "RR"};
    Seg segs[ROLES_MAX][SEGS];
    int nseg[ROLES_MAX], on[ROLES_MAX], going[ROLES_MAX], r, o, k, i;
    float hub[4][3], now = in->v.now, order[ROLES_MAX][TRIPS];
    for (r = 0; r < ROLES_MAX; r++) {
        nseg[r] = 0;
        on[r] = in->man[r].on;
        going[r] = 3;
        in->ntrip[r] = 0;
    }
    for (o = 0; o < OBJS; o++) {
        in->omode[o] = 0;
        in->otrip[o] = -1;
        in->olatch_ok[o] = 0;
    }
    /* each man where the stop's plan has him: 0 at the car (or coming out), 1 in his garage idle, 2 on his way home */
    for (r = 0; r < g_set.nroles; r++) {
        const Role *ro = &g_set.role[r];
        int n, cur = -1, st;
        in->man[r].on = 0;
        if (!ro->nchunk || (in->stopgo ? !ro->stopgo : (mode < 2 && !ro->lite))) continue;
        n = nseg[r] = segments(in, ro, r, segs[r]);
        for (k = 0; k < n; k++) {
            if (segs[r][k].a < E) cur = k;
        }
        if (cur < 0) continue;
        st = segs[r][cur].step;
        going[r] = st == S_GARAGE || (st == S_END && cur == 0) ? 1 : st == S_BACK || st == S_CANCEL || st == S_END ? 2 : 0;
        in->man[r].on = !(st == S_END && cur > 0);
    }
    real_hubs(in, hub);
    g_quiet = g_snap = 1;
    objects_frame(in, slot, segs, nseg, hub);
    g_quiet = g_snap = 0;
    for (r = 0; r < ROLES_MAX; r++) in->man[r].on = on[r];
    for (o = 0; o < OBJS; o++) {
        int h = in->ohold[o], who, held = 0, pstep = -1;
        float u0 = 0, at = now, hp[3], hl, hc;
        const Role *ro;
        Trip *tp;
        in->cut_state[o] = in->ostate[o];
        memcpy(in->orest[o], in->oplace[o], sizeof(in->orest[o]));
        if (in->ostate[o] != 1) continue;
        /* an old wheel not yet off its hub stays on it, with the car */
        if (o < 4 && dist3(in->oplace[o] + 12, in->ohub[o] + 12) < WHEEL_OFF) {
            in->cut_state[o] = 0;
            continue;
        }
        /* in the hands of a man in his garage idle, or already on his way home with it: as his steps carry it */
        if (h >= 0 && going[h] >= 1) {
            in->omode[o] = 1;
            continue;
        }
        if (h >= 0 && in->omove[o] > WHEEL_OFF) {
            who = h;
            held = 1;
            at = -INF;
        } else {
            who = wheel_taker(in, o, segs, nseg, now, going, &pstep, &u0, &at);
        }
        if (who < 0 || going[who] != 0 || in->ntrip[who] >= TRIPS) continue;
        ro = &g_set.role[who];
        tp = &in->trip[who][in->ntrip[who]];
        memset(tp, 0, sizeof(*tp));
        tp->obj = o;
        tp->held = held;
        tp->pick = -1;
        tp->home = o >= 4 && ro->nclip[S_CANCEL] ? S_CANCEL : S_BACK;
        if (!ro->nclip[tp->home]) continue;
        if (!step_take(ro, tp->home, 0, hp, &hl, &hc)) hl = hc = 0;
        if (held) {
            tp->home_off = hc;
            tp->home_lift = -1.0f;
        } else {
            /* where it lies in his data frame (his model now): his walk home picks it up itself there, or the step that
               would have taken it does, then he walks home with it */
            float M[16], I[16], wd[3], pp[3], pl, pc;
            model_walk(in, ro, who, now, segs[who], nseg[who], hub, M, -1, 0);
            m_inv(I, M);
            m_point(I, in->orest[o] + 12, wd);
            if (pstep >= 0 && pstep != tp->home && sqrtf((wd[0] - hp[0]) * (wd[0] - hp[0]) + (wd[2] - hp[2]) * (wd[2] - hp[2])) > PICK_NEAR &&
                step_take(ro, pstep, u0, pp, &pl, &pc)) {
                tp->pick = pstep;
                tp->pick_off = u0;
                tp->pick_lift = pl;
                tp->pick_carry = pc;
                tp->home_off = hc;
                tp->home_lift = -1.0f;
            } else {
                tp->home_off = 0;
                tp->home_lift = hl;
            }
        }
        order[who][in->ntrip[who]] = at;
        in->otrip[o] = who * TRIPS + in->ntrip[who];
        in->omode[o] = 2;
        in->ntrip[who]++;
    }
    /* each man's walks: the wheel in his hands first, then as his steps would have taken them */
    for (r = 0; r < g_set.nroles; r++) {
        for (k = 1; k < in->ntrip[r]; k++) {
            for (i = k; i > 0 && order[r][i] < order[r][i - 1]; i--) {
                Trip t = in->trip[r][i];
                float a = order[r][i];
                in->trip[r][i] = in->trip[r][i - 1];
                order[r][i] = order[r][i - 1];
                in->trip[r][i - 1] = t;
                order[r][i - 1] = a;
            }
        }
        for (k = 0; k < in->ntrip[r]; k++) in->otrip[in->trip[r][k].obj] = r * TRIPS + k;
    }
    /* the moves: each walk's step starts where he stands (his hips then, his last step's), and the step that picks a wheel
       up has his hands (its wheel node) where the wheel lies when it leaves its place */
    in->t_cut = E;
    for (r = 0; r < g_set.nroles; r++) {
        const Role *ro = &g_set.role[r];
        Seg sg[SEGS];
        int n;
        if (!in->ntrip[r]) continue;
        n = segments(in, ro, r, sg);
        for (i = 1; i < n; i++) {
            Trip *tp;
            float hp[3], hc[3], d0[2], d1[2];
            if (!sg[i].trip) continue;
            tp = &in->trip[r][sg[i].trip - 1];
            seg_node(ro, &sg[i - 1], sg[i].a, ro->hips, hp);
            if (sg[i - 1].trip) {
                hp[0] += delta_one(&sg[i - 1], sg[i].a, 0);
                hp[2] += delta_one(&sg[i - 1], sg[i].a, 1);
            }
            seg_node(ro, &sg[i], sg[i].a, ro->hips, hc);
            d0[0] = hp[0] - hc[0];
            d0[1] = hp[2] - hc[2];
            d1[0] = d0[0];
            d1[1] = d0[1];
            if (sg[i].part == 3 && i + 1 < n) {
                /* his walk out ends where the next step begins (its hips at its start) */
                float he[3], hn[3];
                seg_node(ro, &sg[i], sg[i].b, ro->hips, he);
                seg_node(ro, &sg[i + 1], sg[i + 1].a, ro->hips, hn);
                d1[0] = hn[0] - he[0];
                d1[1] = hn[2] - he[2];
            } else if (sg[i].lift >= 0) {
                float M[16], I[16], wd[3], np[3];
                model_walk(in, ro, r, sg[i].lift, sg, n, hub, M, -1, 0);
                m_inv(I, M);
                m_point(I, in->orest[tp->obj] + 12, wd);
                seg_node(ro, &sg[i], sg[i].lift, ro->wheel_node, np);
                d1[0] = wd[0] - np[0];
                d1[1] = wd[2] - np[2];
            }
            memcpy(sg[i].d0, d0, sizeof(d0));
            memcpy(sg[i].d1, d1, sizeof(d1));
            if (sg[i].part == 3) {
                memcpy(tp->od, d1, sizeof(d1));
            } else if (sg[i].part == 1) {
                memcpy(tp->pd0, d0, sizeof(d0));
                memcpy(tp->pd1, d1, sizeof(d1));
            } else {
                memcpy(tp->hd0, d0, sizeof(d0));
                memcpy(tp->hd1, d1, sizeof(d1));
            }
        }
        /* port tool: the walks (journal) */
        if (JOURNAL(slot)) {
            char line[700];
            size_t len;
            snprintf(line, sizeof(line), "pitcrew: crew %d %s: brings home", slot, ro->name);
            for (k = 0; k < in->ntrip[r]; k++) {
                const Trip *tp = &in->trip[r][k];
                int w = tp->obj & 3, aw = in->mirror ? (w ^ 1) : w;
                float m0 = sqrtf(tp->hd0[0] * tp->hd0[0] + tp->hd0[1] * tp->hd0[1]);
                float m1 = tp->pick >= 0 ? sqrtf(tp->pd1[0] * tp->pd1[0] + tp->pd1[1] * tp->pd1[1]) : sqrtf(tp->hd1[0] * tp->hd1[0] + tp->hd1[1] * tp->hd1[1]);
                char out[48] = "";
                if (k) snprintf(out, sizeof(out), "out again (his Out bent %.2f m), ", sqrtf(tp->od[0] * tp->od[0] + tp->od[1] * tp->od[1]));
                len = strlen(line);
                snprintf(line + len, sizeof(line) - len, "%s the %s %s wheel (car's %s) %s: %s%s%s%s from its %.2f s, moved %.2f m, %.2f m at the wheel",
                         k ? ";" : "", tp->obj < 4 ? "old" : "new", k_wn[w], k_wn[aw], tp->held ? "in his hands" : "from the ground", out,
                         tp->pick >= 0 ? k_step[tp->pick] : "", tp->pick >= 0 ? " then " : "", k_step[tp->home],
                         tp->held || tp->pick >= 0 ? tp->home_off : 0.0f, tp->pick >= 0 ? sqrtf(tp->pd0[0] * tp->pd0[0] + tp->pd0[1] * tp->pd0[1]) : m0, m1);
            }
            glview_log(line);
        }
    }
}

int crew_wheel_carry(int slot, int corner, float places[2][16], float ground[2][2], int *hidden) {
    const Inst *in = inst_of(slot, 0);
    int w, n = 0, k;
    *hidden = 0;
    if (!in || !in->live || !in->posed || corner < 0 || corner > 3) return 0;
    w = in->mirror ? (corner ^ 1) : corner;
    /* a car no longer on its stall (gone after its release, or taken off it before: "A stop that ends early") has every
       wheel: the one its men carry away is the old one */
    *hidden = in->ostate[w] >= 1 && in->ostate[w + 4] != 3 && !in->t_cut && !in->t_left;
    for (k = 0; k < 2; k++) {
        int o = w + 4 * k;
        if (in->ostate[o] != 1) continue;
        memcpy(places[n], in->oplace[o], sizeof(places[0]));
        ground[n][0] = in->olift[o];
        ground[n][1] = in->ogw[o];
        n++;
    }
    return n;
}


static void man_clear(Inst *in, Man *m, int slot, int r);

/* Port tool: the stop's moments as the crew takes them (the player's crew once drawn; an AI car's whether posed or not). */
static void journal_stop(Inst *in, int slot, int mode) {
    const CrewView *v = &in->v;
    if (in->logged < 1) {
        in->logged = 1;
        say("pitcrew: crew %d called at t=%.2f (state %d), %s, garage on the car's %s, %s, set %s (the car %s)%s", slot, in->t_call, v->state,
            in->stopgo ? "stop/go: its stop/go roles" : mode < 2 ? "its light roles" : "every role", v->garage_left ? "left" : "right",
            in->mirror ? "the set mirrored" : "the set as made", g_set.name,
            v->kind == CAR_OPEN ? "an open-wheeler" : v->kind == CAR_CLOSED ? "a closed car" : v->kind == CAR_STOCK ? "a stock car" : "of unknown kind",
            slot ? " (AI car's crew)" : "");
    }
    if (in->logged < 2 && v->started) {
        in->logged = 2;
        say("pitcrew: crew %d service t0=%.2f release=%.2f (%.2f s), jacks FL %.2f-%.2f FR %.2f-%.2f RL %.2f-%.2f RR %.2f-%.2f, fuel %.2f-%.2f, "
            "stop/go %d, car's R %.2f m from the stall's mark, gestures %s%.2fx%s",
            slot, v->t0, v->release, v->release - v->t0, v->up[0], v->down[0], v->up[1], v->down[1], v->up[2], v->down[2], v->up[3], v->down[3],
            v->fuel0, v->fuel1, v->stopgo,
            sqrtf((v->car[9] - v->stall[9]) * (v->car[9] - v->stall[9]) + (v->car[11] - v->stall[11]) * (v->car[11] - v->stall[11])),
            in->paced ? "at the set's pace " : "squeezed into the game's windows (", in->paced ? in->pace : 1.0f,
            in->paced ? ", the stop waiting for them" : " at least)");
        {
            /* each man's work on the car this stop: its steps' speeds and spans (port tool: the animation never cut, the
               work inside its wheel's lifted window) */
            int r, s, n, mode2 = mode;
            Seg seg[SEGS];
            for (r = 0; r < g_set.nroles; r++) {
                const Role *ro = &g_set.role[r];
                char line[400];
                size_t len;
                int bad = 0;
                if (!ro->nchunk || (in->stopgo ? !ro->stopgo : (mode2 < 2 && !ro->lite))) continue;
                n = segments(in, ro, r, seg);
                snprintf(line, sizeof(line), "pitcrew: crew %d %s:", slot, ro->name);
                for (s = 0; s < n; s++) {
                    int st = seg[s].step, w = -1;
                    if (st != S_CLOSE && st != S_WORK && st != S_WORK2 && st != S_MOUNT && st != S_MOUNT2 && st != S_SCREW && st != S_SCREW2 &&
                        st != S_GO && st != S_PLUG && st != S_UNPLUG && st != S_GUIDE && st != S_RELEASE && st != S_MATCH)
                        continue;
                    len = strlen(line);
                    snprintf(line + len, sizeof(line) - len, " %s %.2f-%.2f x%.2f", k_step[st], seg[s].a - v->t0, seg[s].b - v->t0, seg[s].rate);
                    /* a wheel's work past its jacks' drop */
                    if (st == S_WORK || st == S_SCREW || st == S_MOUNT) w = ro->wheel;
                    if (st == S_WORK2 || st == S_SCREW2 || st == S_MOUNT2) w = ro->wheel2;
                    if (w >= 0) {
                        int aw = in->mirror ? (w ^ 1) : w;
                        if (v->down[aw] > v->up[aw] && seg[s].b > v->down[aw] + 1e-3f) bad = 1;
                    }
                    /* the nozzle out, the wave given, before the car goes */
                    if (st == S_UNPLUG && seg[s].a + unplug_at_s(&g_set, ro) / seg[s].rate > v->release + 1e-3f) bad = 1;
                    if (st == S_RELEASE && seg[s].a + release_at_s(&g_set, ro) / seg[s].rate > v->release + 1e-3f) bad = 1;
                }
                len = strlen(line);
                snprintf(line + len, sizeof(line) - len, "%s", bad ? " (A GESTURE PAST ITS WINDOW)" : "");
                say("%s", line);
            }
        }
    }
}

/* A view's call is a new one for a live instance (race.c crew_show, ai.c crew_track: called again while its men are
   out), or a service that starts after its stop ended early (the player's car handed to the AI during its service, then
   served by it at the stall: its men come out again). */
static int new_call(const Inst *in, const CrewView *v) {
    return (v->call >= 0 && in->v.call >= 0 && v->call != in->v.call) || (in->t_cut > 0 && v->started && v->t0 > in->t_cut);
}

/* Port tool (journal, "A stop that ends early"): where each man shown was when the stop ended, and how he goes back. */
static void journal_cut(Inst *in, int slot, int mode, const char *why) {
    char line[600];
    size_t len;
    int r, n, k, cur, men = 0;
    Seg seg[SEGS];
    snprintf(line, sizeof(line), "pitcrew: crew %d: %s at t=%.2f: the men go back:", slot, why, in->t_cut);
    for (r = 0; r < g_set.nroles; r++) {
        const Role *ro = &g_set.role[r];
        if (!ro->nchunk || (in->stopgo ? !ro->stopgo : (mode < 2 && !ro->lite))) continue;
        n = segments(in, ro, r, seg);
        cur = -1;
        for (k = 0; k < n; k++) {
            if (seg[k].a < in->t_cut) cur = k;
        }
        len = strlen(line);
        if (cur < 0 || (seg[cur].step == S_END && cur > 0)) {
            snprintf(line + len, sizeof(line) - len, " %s already back,", ro->name);
            continue;
        }
        men++;
        /* his step at the cut, then the way he goes (the step after it that plays his walk) */
        k = cur + 1;
        while (k < n && seg[k].step != S_BACK && seg[k].step != S_CANCEL && seg[k].step != S_END) k++;
        snprintf(line + len, sizeof(line) - len, " %s %s then %s,", ro->name, k_step[seg[cur].step],
                 k < n && seg[k].step == S_END && seg[cur].step == S_GARAGE ? "stays in the garage" : k < n ? k_step[seg[k].step] : "?");
    }
    len = strlen(line);
    if (len && line[len - 1] == ',') line[len - 1] = 0;
    if (!men) str_copy(line + strlen(line), sizeof(line) - strlen(line), " none out");
    glview_log(line);
}

void crew_set(int slot, const CrewView *v) {
    Inst *in;
    CrewView vv;
    float hub[4][3];
    Seg segs[ROLES_MAX][SEGS];
    int nseg[ROLES_MAX];
    int r, mode = (int)port_value(PORT_ANIMATED_PIT_CREW);
    uint64_t t0;
    if (!crew_active() || slot < 0) return;
    in = inst_of(slot, v && v->shown);
    if (!in) return;
    if (v && v->shown && in->live && !new_call(in, v) && (v->ended || in->t_cut > 0 || v->now >= in->v.now - 1.0f)) {
        /* A stop that ends early (the user, 26 November 2026: the player's car put in its garage by Escape during its
           service, the men stayed at their posts until the stop's state 0 and vanished then): from then on each man
           still out goes back to the garage on foot (seg_cut), moved out of the car's box (man_clear) as after a
           departure:
           - before its service, the stop's state 4 (the car placed in its garage, Escape on the approach; the request
             given up, the stall missed; an AI car put away before its service);
           - during its service, the stop's state no longer 3 before its release (the car placed in its garage or on the
             grid, Escape; an AI car's stop ended before its time): the service is over, the car gone from its stall;
           - the view's ended (race.c): the game's crew hidden (the stop's state 0), or a new session.
           The game's still crew keeps its own rule (manual "The crew once the player's car is placed again in its
           garage (the game's rule)"): only the port's animated men walk back. Once cut, the men walk back on the stop's
           own view (its stall, its service as it went, the car as it was served and as the crew saw it there: its
           wheels, its filler), this frame's clock, drawing and car's place (where the men must not stand: man_clear)
           taken. A new session's clock starting again from 0 (CREW_ENDED_SESSION): the walk goes on on the instance's
           own clock (clock_off). */
        float now = v->now + in->clock_off;
        char what[240];
        const char *why = 0;
        if ((v->ended || in->t_cut > 0) && now < in->v.now - 1.0f) {
            in->clock_off = in->v.now - v->now;
            say("pitcrew: crew %d: the session's clock went back from %.2f to %.2f (a new session): the men's walk back goes on on its own clock", slot,
                in->v.now, v->now);
            now = in->v.now;
        }
        if (in->t_cut > 0) {
            /* cut already */
        } else if (v->ended) {
            why = v->ended == CREW_ENDED_SESSION ? "a new session (every car placed in its garage)" : "the stop over (the game's crew hidden: the stop's state 0)";
        } else if (!v->started && v->state == 4) {
            snprintf(what, sizeof(what), "the stop called off before its service (the stop's state 4, the car's R %.1f m from the stall's mark, %.1f m from its garage spot%s)",
                     v->away, v->garage_dist, v->garage_dist >= 0 && v->garage_dist < GARAGED_M ? ": in its garage" : "");
            why = what;
        } else if (in->v.started && in->release > in->t0 && now < in->release && v->state != 3) {
            snprintf(what, sizeof(what), "%s %.2f s before its release (the stop's state %d, the car's R %.1f m from the stall's mark, %.1f m from its garage spot%s)",
                     v->state == 2 ? "the service handed to the AI" : "the car taken off its stall", in->release - now, v->state, v->away, v->garage_dist,
                     v->garage_dist >= 0 && v->garage_dist < GARAGED_M ? ": in its garage" : "");
            why = what;
        }
        if (why) {
            /* the wheels then and each man's walks home with them (trips_plan sets t_cut) */
            set_use(in->set);
            trips_plan(in, slot, mode, now);
            journal_cut(in, slot, mode, why);
        }
        if (in->t_cut > 0) {
            vv = in->v;
            vv.now = now;
            vv.drawn = v->drawn;
            vv.near = v->near;
            vv.state = v->state;
            vv.ended = v->ended;
            vv.away = v->away;
            vv.garage_dist = v->garage_dist;
            vv.box_ok = v->box_ok;
            memcpy(vv.car_m, v->car_m, sizeof(vv.car_m));
            memcpy(vv.box_lo, v->box_lo, sizeof(vv.box_lo));
            memcpy(vv.box_hi, v->box_hi, sizeof(vv.box_hi));
            memcpy(vv.livery, v->livery, sizeof(vv.livery));
            v = &vv;
        }
    }
    /* the frame's second view of the same clock (the rear view's capture, then the main one's): its men as posed */
    if (v && v->shown && v->drawn && v->near && in->live && in->posed && v->now == in->pose_clock) return;
    if (in->live) set_use(in->set);
    if (v) {
        in->tc_now = v->now;
        in->tc_have |= 1;
    }
    in->posed = 0;
    if (!v || !v->shown) {
        int k;
        for (k = 0; k < ROLES_MAX; k++) in->man[k].on = 0;
        if (in->live) {
            /* (on the stop's own clock: a walk back across a new session counts on from the old one) */
            float at = v ? v->now + in->clock_off : 0.0f;
            say("pitcrew: crew %d gone at t=%.2f", slot, at);
            for (k = 0; k < g_set.nroles; k++) {
                /* port tool: the props go with the men (journal) */
                if (!g_set.role[k].props[0] || !in->man[k].props_said) continue;
                in->man[k].props_said = 0;
                say("pitcrew: crew %d %s: its props (%s) gone with the men at t=%.2f", slot, g_set.role[k].name, g_set.role[k].props, at);
            }
            in->tc_gone = at;
            in->tc_have |= 8;
        }
        in->live = 0;
        in->logged = 0;
        in->men_out = -1;
        return;
    }
    t0 = prof_now();
    if (!in->live || v->now < in->v.now - 1.0f || new_call(in, v)) {
        /* the crew called (or the clock went back: a session again; or called again while its men are out: a new stop,
           race.c crew_show): its steps start now, or at the call the simulation took (crew_min_stop's); the set of its
           car's kind (~Pit Crew Car Kind; unknown: the first set) */
        int again = in->live && in->t_cut > 0 && v->started && v->t0 > in->t_cut;
        in->live = 1;
        in->logged = 0;
        in->set = set_for(v->kind);
        set_use(in->set);
        /* (a service after its stop ended early: its men out from now on) */
        in->t_call = v->call >= 0 && v->call <= v->now && !again ? v->call : v->now;
        in->paced = port_on(PORT_PIT_CREW_MIN_STOP);
        in->pace = set_pace(&g_set, v->kind);
        in->men_out = -1;
        in->t_app = in->t_cut = in->t_left = in->clock_off = 0;
        in->kept = 0;
        memset(in->ntrip, 0, sizeof(in->ntrip));
        {
            int q;
            for (q = 0; q < OBJS; q++) {
                in->omode[q] = 0;
                in->otrip[q] = -1;
                in->olatch_ok[q] = 0;
            }
        }
        in->filler_said = 0;
        in->hubs_said = 0;
        in->held_said = 0;
        memset(in->tool_said, 0, sizeof(in->tool_said));
        in->back_said = 0;
        {
            int q;
            for (q = 0; q < ROLES_MAX; q++) {
                in->man[q].push_side = -1;
                in->man[q].push = 0;
                in->man[q].push_w[0] = in->man[q].push_w[1] = 0;
            }
        }
        in->pre_man = in->pre_car = 0;
        in->pre_who = in->pre_said = 0;
        in->turn_ok = 0;
        memset(in->turn, 0, sizeof(in->turn));
        in->rh_ok = in->rfill_ok = 0;
        {
            int q;
            for (q = 0; q < ROLES_MAX; q++) in->tool_best[q][0] = in->tool_best[q][1] = 1e9f;
        }
        memset(in->ostate, 0, sizeof(in->ostate));
        memset(in->osaid, 0, sizeof(in->osaid));
        memset(in->ohold, 0xff, sizeof(in->ohold));
        in->stopgo = v->stopgo;
        in->tc_have &= 1;
        in->tc_call = in->t_call;
        in->tc_have |= 16;
        /* the garage on the clips' side, or mirrored */
        in->mirror = (v->garage_left ? g_set.garage_right : !g_set.garage_right) ^ g_test_mirror;
    }
    /* the car's approach (the lollipop man's guide): as the simulation took it (crew_min_stop's), else this frame's */
    if (!in->t_app && v->app > 0 && v->app <= v->now) in->t_app = v->app;
    if (!in->t_app && v->app < 0 && v->state == 2 && v->approach >= 0 && v->approach < 30.0f) in->t_app = v->now;
    if (!in->t_left && !in->t_cut && v->started && v->now >= v->release && v->away > LEAVE_M) {
        /* The car has left the stall, out of the lane or into its garage (the AI's stop of the player's car ends there,
           the game's state 4; Escape): the men go back (the user, 22 November 2026: before, they stayed at their posts
           while the car stood in its garage). Their garage idles stand where a car parked in its garage is: each man is
           moved out of the car's box (man_clear). The game's still crew keeps its own rule (manual "The crew once the
           player's car is placed again in its garage (the game's rule)"). */
        in->t_left = v->now;
        say("pitcrew: crew %d: the car has left the stall at t=%.2f (%.1f m, %.1f m from its garage spot%s), %.2f s after the release: the men go back",
            slot, v->now, v->away, v->garage_dist, v->garage_dist >= 0 && v->garage_dist < GARAGED_M ? ": in its garage" : "", v->now - v->release);
    }
    if (v->started) in->stopgo = v->stopgo;
    in->v = *v;
    if (v->started) {
        int w;
        if (!in->kept) {
            in->kept = 1;
            for (w = 0; w < 4; w++) in->up[w] = in->down[w] = 0;
            in->fuel0 = 0;
            in->fuel1 = -1.0f;
        }
        for (w = 0; w < 4; w++) {
            if (v->down[w] > v->up[w]) {
                in->up[w] = v->up[w];
                in->down[w] = v->down[w];
            }
            in->v.up[w] = in->up[w];
            in->v.down[w] = in->down[w];
        }
        if (v->fuel1 > v->fuel0 + 0.05f) {
            in->fuel0 = v->fuel0;
            in->fuel1 = v->fuel1;
        }
        in->v.fuel0 = in->fuel0;
        in->v.fuel1 = in->fuel1;
        if (v->release > v->t0) {
            in->t0 = v->t0;
            in->release = v->release;
        }
        if (in->release > in->t0) {
            in->v.t0 = in->t0;
            in->v.release = in->release;
            in->tc_t0 = in->t0;
            in->tc_rel = in->release;
            in->tc_have |= 2 | 4;
        }
    }
    {
        /* its men still out (crew_idle): each role shown whose steps have not reached his End after his walk back */
        int k, out = 0;
        for (k = 0; k < ROLES_MAX; k++) nseg[k] = 0;
        for (k = 0; k < g_set.nroles; k++) {
            const Role *ro = &g_set.role[k];
            int n, s, cur = -1;
            if (!ro->nchunk || (in->stopgo ? !ro->stopgo : (mode < 2 && !ro->lite))) continue;
            n = nseg[k] = segments(in, ro, k, segs[k]);
            for (s = 0; s < n; s++) {
                if (v->now >= segs[k][s].a && v->now < segs[k][s].b) cur = s;
            }
            if (cur < 0) cur = n - 1;
            /* (an End between two walks home is not his last: Inst.trip) */
            if (cur >= 0 && !(segs[k][cur].step == S_END && cur > 0 && segs[k][cur].b >= INF)) out++;
        }
        in->men_out = out;
    }
    if (slot != 0) journal_stop(in, slot, mode);
    if (!v->drawn || !v->near) {
        /* the game's crew still shown, out of the views (the monitor, a replay), or an AI car's crew beyond the game's
           crew's LOD distance: its stop goes on, unseen, unposed */
        int k;
        for (k = 0; k < ROLES_MAX; k++) in->man[k].on = 0;
        g_p_pose_us += prof_now() - t0;
        return;
    }
    in->posed = 1;
    in->pose_clock = v->now;
    g_p_posed++;
    if (slot == 0) journal_stop(in, slot, mode);
    real_hubs(in, hub);
    real_frame(in);
    if (!in->turn_ok) front_turns(in, hub, slot);
    if (!in->hubs_said && v->started && JOURNAL(slot)) {
        /* port tool: the wheel men go to the real car's hubs (the physics' wheel centres), the set's own given beside */
        in->hubs_said = 1;
        say("pitcrew: crew %d hubs (set frame, x left z front) real/set: FL %.2f,%.2f / %.2f,%.2f  FR %.2f,%.2f / %.2f,%.2f  RL %.2f,%.2f / %.2f,%.2f  "
            "RR %.2f,%.2f / %.2f,%.2f", slot, hub[0][0], hub[0][2], g_set.hub[0][0], g_set.hub[0][2], hub[1][0], hub[1][2], g_set.hub[1][0],
            g_set.hub[1][2], hub[2][0], hub[2][2], g_set.hub[2][0], g_set.hub[2][2], hub[3][0], hub[3][2], g_set.hub[3][0], g_set.hub[3][2]);
    }
    for (r = 0; r < g_set.nroles; r++) {
        const Role *ro = &g_set.role[r];
        Man *m = &in->man[r];
        Seg *seg = segs[r];
        int n, s, cur = -1, c, i;
        float w = 1.0f;
        m->on = 0;
        if (!ro->nchunk) continue;
        if (in->stopgo ? !ro->stopgo : (mode < 2 && !ro->lite)) continue;
        n = nseg[r];
        for (s = 0; s < n; s++) {
            if (v->now >= seg[s].a && v->now < seg[s].b) cur = s;
        }
        if (cur < 0) cur = n - 1;
        if (cur < 0) continue;
        if (seg[cur].step == S_END && cur > 0) {
            /* Back in the garage after his walk back (End): he is gone, his tools and props with him (the user, 22
               November 2026: after a stop the men and all their objects disappear once back, whatever the car does,
               parked in its garage included; the game's still crew keeps its own rule). The End idle shown before
               his walk (the stop called off before he came out) is not reached that way: only after a step. */
            if (!(in->back_said & (1u << r))) {
                in->back_said |= 1u << r;
                say("pitcrew: crew %d %s: back in the garage at t=%.2f: gone%s", slot, ro->name, v->now, ro->props[0] ? ", his props with him" : "");
            }
            continue;
        }
        in->back_said &= ~(1u << r);
        pose_at(ro, &seg[cur], v->now, g_local);
        if (cur > 0 && v->now - seg[cur].a < BLEND) {
            /* from the last step's pose where it ended */
            w = (v->now - seg[cur].a) / BLEND;
            w = w * w * (3 - 2 * w);
            pose_at(ro, &seg[cur - 1], seg[cur].a, g_prev);
            for (i = 0; i < g_set.nodes; i++) {
                float *o = g_local + i * 10, *p = g_prev + i * 10, d, l;
                int k;
                for (k = 0; k < 3; k++) o[k] = p[k] + (o[k] - p[k]) * w;
                d = o[3] * p[3] + o[4] * p[4] + o[5] * p[5] + o[6] * p[6];
                for (k = 3; k < 7; k++) o[k] = p[k] + ((d < 0 ? -o[k] : o[k]) - p[k]) * w;
                l = sqrtf(o[3] * o[3] + o[4] * o[4] + o[5] * o[5] + o[6] * o[6]);
                for (k = 3; k < 7 && l > 1e-9f; k++) o[k] /= l;
            }
        }
        for (i = 0; i < g_set.nodes; i++) {
            int nd = g_set.order[i];
            float L[16];
            if (nd < 0) continue;
            m_trs(L, g_local + nd * 10, g_local + nd * 10 + 3, g_local + nd * 10 + 7);
            if (g_set.node[nd].parent >= 0) m_mul(g_world + nd * 16, g_world + g_set.node[nd].parent * 16, L);
            else memcpy(g_world + nd * 16, L, sizeof(L));
        }
        /* its place: the reference car's anchor on the real car's (x and z), mirrored for a garage on the left; the
           set's frame is glTF's (z front), the stall's z is back */
        model_at(in, ro, r, v->now, seg, n, hub, m->model, slot);
        /* port tool: his tool on the real car (journal) */
        if (JOURNAL(slot)) tool_journal(in, ro, r, hub, slot);
        /* the palettes of its chunks */
        {
            int need = 0;
            for (c = 0; c < ro->nchunk; c++) need += g_set.chunks[ro->chunk0 + c].nb * 12;
            if (need > m->pal_cap) {
                m->pal = xrealloc(m->pal, (size_t)need * sizeof(float));
                m->pal_cap = need;
            }
            need = 0;
            for (c = 0; c < ro->nchunk; c++) {
                const Chunk *ch = &g_set.chunks[ro->chunk0 + c];
                int b;
                for (b = 0; b < ch->nb; b++) {
                    float M[16], *o = m->pal + need + b * 12;
                    int k;
                    m_mul(M, g_world + ch->node[b] * 16, ch->ibm[b]);
                    for (k = 0; k < 3; k++) {
                        o[k * 4] = M[k];
                        o[k * 4 + 1] = M[4 + k];
                        o[k * 4 + 2] = M[8 + k];
                        o[k * 4 + 3] = M[12 + k];
                    }
                }
                need += ch->nb * 12;
            }
        }
        /* The set's glTF faces (counter-clockwise, right-handed) come out as the game's meshes' with z turned (checked in
           the picture: the men lit by the sun, seen from outside); a mirrored crew turns them over. */
        m->flip = in->mirror;
        {
            float hips[3] = {0, 0, 0};
            if (ro->hips >= 0) {
                hips[0] = g_world[ro->hips * 16 + 12];
                hips[1] = g_world[ro->hips * 16 + 13];
                hips[2] = g_world[ro->hips * 16 + 14];
            }
            m_point(m->model, hips, m->centre);
            hips[1] = 0.02f;
            m_point(m->model, hips, m->ground);
        }
        /* his garage idle and his walk back (Back, or Cancel from his post) never through the car: a car parked in its
           garage (he is gone once back) */
        if (seg[cur].step == S_GARAGE || seg[cur].step == S_BACK || seg[cur].step == S_CANCEL) {
            man_clear(in, m, slot, r);
        } else {
            /* out of the garage's steps (out to the car again): a later walk back starts afresh */
            m->push_side = -1;
            m->push = m->push_w[0] = m->push_w[1] = 0;
        }
        /* its props from the first of its PropsSteps on, until he is gone (back in the garage, or the crew's end): the
           fuel rig is put out when the fuel man first comes out and goes with him */
        m->props_on = !ro->props[0];
        for (s = 0; s <= cur && !m->props_on; s++) m->props_on = (int)((ro->prop_steps >> seg[s].step) & 1u);
        if (ro->props[0] && m->props_on != m->props_said && JOURNAL(slot)) {
            /* port tool: when a role's props show and go (journal) */
            m->props_said = m->props_on;
            say("pitcrew: crew %d %s: its props (%s) %s at t=%.2f (%s)", slot, ro->name, ro->props, m->props_on ? "shown" : "hidden", v->now,
                k_step[seg[cur].step]);
        }
        m->on = 1;
        if (!v->started) {
            /* port tool: before the service the men stand in the stall's frame, wherever the car is */
            float dx = m->model[12] - v->stall[9], dz = m->model[14] - v->stall[11], dm = sqrtf(dx * dx + dz * dz);
            if (dm > in->pre_man) {
                in->pre_man = dm;
                in->pre_who = r;
            }
            if (v->away > in->pre_car) in->pre_car = v->away;
        }
    }
    if (!v->started && !(in->pre_said & 2) && v->away > 50.0f && v->now > in->t_call + 5.0f && JOURNAL(slot)) {
        /* port tool: the crew out for 5 s while the car is far: where the men are (journal once a stop) */
        in->pre_said |= 2;
        say("pitcrew: crew %d called with the car %.1f m from the stall's mark: the men's frames at most %.2f m from the mark (%s): %s", slot, v->away,
            in->pre_man, g_set.role[in->pre_who].name, in->pre_man < 3.0f ? "the men stay at the stall" : "A MAN MOVED WITH THE CAR");
    }
    if (v->started && !(in->pre_said & 1) && JOURNAL(slot)) {
        in->pre_said |= 1;
        /* an anchor moves a man's frame by the car's own measures only (well under 3 m); more is the car's place leaking in */
        say("pitcrew: crew %d before the service: the men's frames at most %.2f m from the stall's mark (%s), the car up to %.1f m from it: %s", slot,
            in->pre_man, g_set.role[in->pre_who].name, in->pre_car, in->pre_man < 3.0f ? "the men stayed at the stall" : "A MAN MOVED WITH THE CAR");
    }
    objects_frame(in, slot, segs, nseg, hub);
    g_p_pose_us += prof_now() - t0;
}

/* The man out of the car's box (CrewView.box_lo, box_hi on car_m, the car as drawn, wheels included; CLEAR_M more for
   his body): moved whole, his pose kept, by the side of the box nearest to him the first time he is in it (latched: the
   side does not flip as he walks), as far as he is in it, the most of that walk. Only in his garage idle and his walk
   back (Garage, Back, Cancel; back in the garage he is gone): at the stall the men work at the car itself, and a man
   whose stop ended early (Inst.t_cut) while the car still stands at its stall (handed to the AI, which drives it away)
   walks back from his post at it, cleared once the car has left it (LEAVE_M). */
#define SPACE_M 0.55f /* m between two men moved out of the car */
static void man_clear(Inst *in, Man *m, int slot, int r) {
    const CrewView *v = &in->v;
    const float *M = v->car_m;
    float q[3], lx, lz, pen[4], dx[2], wx, wz;
    int s, best = 0, i;
    if (!v->box_ok || (in->t_cut > 0 && v->away >= 0 && v->away <= LEAVE_M)) return;
    for (i = 0; i < 3; i++) q[i] = m->centre[i] - M[12 + i];
    /* in the car's model axes (x left, z back) */
    lx = q[0] * M[0] + q[1] * M[1] + q[2] * M[2];
    lz = q[0] * M[8] + q[1] * M[9] + q[2] * M[10];
    pen[0] = v->box_hi[0] + CLEAR_M - lx; /* out by its left side */
    pen[1] = lx - (v->box_lo[0] - CLEAR_M); /* its right */
    pen[2] = lz - (v->box_lo[2] - CLEAR_M); /* its front (z back) */
    pen[3] = v->box_hi[2] + CLEAR_M - lz;  /* its rear */
    if (m->push_side < 0) {
        if (pen[0] <= 0 || pen[1] <= 0 || pen[2] <= 0 || pen[3] <= 0) return;
        for (s = 1; s < 4; s++) {
            if (pen[s] < pen[best]) best = s;
        }
        m->push_side = best;
        if (JOURNAL(slot)) say("pitcrew: crew %d %s: in the car's place in the garage at t=%.2f: moved out by its %s", slot, g_set.role[r].name, v->now,
            best == 0 ? "left" : best == 1 ? "right" : best == 2 ? "front" : "rear");
    }
    s = m->push_side;
    if (pen[0] > 0 && pen[1] > 0 && pen[2] > 0 && pen[3] > 0 && pen[s] > m->push) m->push = pen[s];
    if (m->push <= 0) return;
    {
        /* not into a man already moved out (the roles in order): further out by SPACE_M while he would stand within
           SPACE_M of one */
        int j, again = 1, tries = 0;
        while (again && tries++ < 8) {
            again = 0;
            for (j = 0; j < r; j++) {
                const Man *o = &in->man[j];
                float ex, ez, wx2, wz2, dd;
                if (!o->on || o->push <= 0) continue;
                ex = s == 0 ? 1.0f : s == 1 ? -1.0f : 0.0f;
                ez = s == 2 ? -1.0f : s == 3 ? 1.0f : 0.0f;
                wx2 = m->centre[0] + (ex * M[0] + ez * M[8]) * m->push - o->centre[0];
                wz2 = m->centre[2] + (ex * M[2] + ez * M[10]) * m->push - o->centre[2];
                dd = sqrtf(wx2 * wx2 + wz2 * wz2);
                if (dd < SPACE_M) {
                    m->push += SPACE_M - dd + 0.01f;
                    again = 1;
                }
            }
        }
    }
    /* the push along the side's direction in the world */
    dx[0] = s == 0 ? 1.0f : s == 1 ? -1.0f : 0.0f;
    dx[1] = s == 2 ? -1.0f : s == 3 ? 1.0f : 0.0f;
    wx = (dx[0] * M[0] + dx[1] * M[8]) * m->push;
    wz = (dx[0] * M[2] + dx[1] * M[10]) * m->push;
    m->push_w[0] = wx;
    m->push_w[1] = wz;
    m->model[12] += wx;
    m->model[14] += wz;
    m->centre[0] += wx;
    m->centre[2] += wz;
    m->ground[0] += wx;
    m->ground[2] += wz;
}

/* ---- drawing ---- */

/* The processor's skinning of a chunk for an instance: its vertices in the model's space, into its buffer (once a
   frame). */
static void cpu_skin(Chunk *c, Man *m, int mc, const float *pal) {
    unsigned frame = glview_frame_number();
    int i, k;
    GmtPrim prim;
    if (m->dvbo[mc] && m->dframe[mc] == frame) return;
    for (i = 0; i < c->vcount; i++) {
        const float *s = c->bind + (size_t)i * 8;
        const uint8_t *jw = c->jw + (size_t)i * 8;
        float *o = c->scratch + (size_t)i * 8;
        o[0] = o[1] = o[2] = o[3] = o[4] = o[5] = 0;
        for (k = 0; k < 4; k++) {
            const float *m = pal + jw[k] * 12;
            float wt = (float)jw[4 + k] * (1.0f / 255.0f);
            if (jw[4 + k] == 0) continue;
            o[0] += (m[0] * s[0] + m[1] * s[1] + m[2] * s[2] + m[3]) * wt;
            o[1] += (m[4] * s[0] + m[5] * s[1] + m[6] * s[2] + m[7]) * wt;
            o[2] += (m[8] * s[0] + m[9] * s[1] + m[10] * s[2] + m[11]) * wt;
            o[3] += (m[0] * s[3] + m[1] * s[4] + m[2] * s[5]) * wt;
            o[4] += (m[4] * s[3] + m[5] * s[4] + m[6] * s[5]) * wt;
            o[5] += (m[8] * s[3] + m[9] * s[4] + m[10] * s[5]) * wt;
        }
        o[6] = s[6];
        o[7] = s[7];
    }
    memset(&prim, 0, sizeof(prim));
    prim.verts = c->scratch;
    prim.vcount = c->vcount;
    rvert_write(&prim, &g_set.mats[c->mat].r, 0, c->out);
    if (!m->dvbo[mc]) m->dvbo[mc] = gfx_buf_new();
    if (gfx_buf_data(m->dvbo[mc], GFX_VERTICES, (size_t)c->vcount * (size_t)c->stride, c->out, 1, "pit crew (processor)")) m->dframe[mc] = frame;
}

static void draw_blobs(const CrewDrawCtx *ctx) {
    int s, r;
    gfx_basic_modelview(ctx->ffp_view);
    gfx_basic_bind(g_sets[0].blob);
    gfx_basic_texture(1);
    gfx_basic_lighting(0);
    gfx_basic_color(1, 1, 1, 0.55f);
    gfx_blend(1);
    gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    gfx_depth_write(0);
    gfx_depth_func(GFX_LEQUAL);
    gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_UV);
    gfx_basic_arrays_off(GFX_ARR_NRM | GFX_ARR_COL);
    for (s = 0; s < g_ninst; s++) {
        const Inst *in = &g_inst[s];
        if (!in->live || !in->posed) continue;
        set_use(in->set);
        for (r = 0; r < g_set.nroles; r++) {
            const Man *m = &in->man[r];
            static const uint16_t idx[6] = {0, 1, 2, 0, 2, 3};
            static const float uv[8] = {0, 0, 1, 0, 1, 1, 0, 1};
            float xyz[12], h = 0.45f;
            if (!m->on) continue;
            xyz[0] = m->ground[0] - h;
            xyz[1] = m->ground[1];
            xyz[2] = m->ground[2] - h;
            xyz[3] = m->ground[0] + h;
            xyz[4] = m->ground[1];
            xyz[5] = m->ground[2] - h;
            xyz[6] = m->ground[0] + h;
            xyz[7] = m->ground[1];
            xyz[8] = m->ground[2] + h;
            xyz[9] = m->ground[0] - h;
            xyz[10] = m->ground[1];
            xyz[11] = m->ground[2] + h;
            if (ctx->visible && !ctx->visible(m->ground, h * 1.5f)) continue;
            gfx_basic_client(xyz, uv);
            gfx_draw_indexed_client(idx, 6);
        }
    }
    gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
    gfx_basic_lighting(1);
    gfx_basic_color(1, 1, 1, 1);
    gfx_depth_write(1);
    gfx_depth_func(GFX_LESS);
    gfx_blend(0);
}

void crew_hold(int slot, int near) {
    Inst *in = inst_of(slot, 0);
    CrewView v;
    if (!crew_active() || !in || !in->live) return;
    /* its last view (the same clock: crew_set keeps a pose made at it, and nothing of the stop moves; the session's
       clock, without what a walk back across a new session added to it) */
    v = in->v;
    v.now -= in->clock_off;
    v.shown = 1;
    v.drawn = 1;
    v.near = near;
    crew_set(slot, &v);
}

void crew_draw(const CrewDrawCtx *ctx) {
    int s, r, c, any = 0, all = 0;
    uint64_t t0;
    if (!crew_active() || !ctx || !ctx->view_mv) return;
    t0 = prof_now();
    gfx_mark("animated pit crew", -1);
    for (s = 0; s < g_ninst; s++) {
        Inst *in = &g_inst[s];
        if (!in->live || !in->posed) continue;
        set_use(in->set);
        any = 0;
        for (r = 0; r < g_set.nroles; r++) {
            Man *m = &in->man[r];
            const Role *ro = &g_set.role[r];
            float mv[16];
            int base = 0;
            if (!m->on) continue;
            if (ctx->visible && !ctx->visible(m->centre, 1.8f)) continue;
            if (ctx->lod_ok && !ctx->lod_ok(m->centre)) continue;
            gfx_mat_mul(mv, ctx->view_mv, m->model);
            gfx_front_flip(m->flip);
            for (c = 0; c < ro->nchunk; c++) {
                Chunk *ch = &g_set.chunks[ro->chunk0 + c];
                Mat *mt = &g_set.mats[ch->mat];
                unsigned tex[RS_COUNT];
                static const float k_tint[4] = {1, 1, 1, 1};
                const float *pal = m->pal + base;
                base += ch->nb * 12;
                if (!ch->ibo || (ch->prop && !m->props_on)) continue;
                memset(tex, 0, sizeof(tex));
                /* crew.ini Livery=: the car's map of the material's slot when the car has one; else the material coloured
                   in its car's colours (~Pit Crew Team Colours, crew.ini TeamSuit= / TeamHelmet=); else the set's own */
                if (mt->lv && in->v.livery[mt->lv - 1]) tex[RS_T0] = in->v.livery[mt->lv - 1];
                else {
                    unsigned team = team_tex(s, in->set, ch->mat);
                    tex[RS_T0] = team ? team : mt->tex;
                }
                gfx_cull(mt->r.cull);
                if (!g_set.cpu) {
                    if (!ch->vbo) continue;
                    gfx_bind_vertices(ch->vbo);
                    gfx_bind_indices(ch->ibo);
                    if (!shader_bind_skin(&mt->r, tex, k_tint)) continue;
                    shader_modelview(mv);
                    shader_arrays_skin(&mt->r, 0);
                    shader_bones(pal, ch->nb);
                } else {
                    if (c >= MAN_CHUNKS) continue;
                    cpu_skin(ch, m, c, pal);
                    if (!m->dvbo[c]) continue;
                    gfx_bind_vertices(m->dvbo[c]);
                    gfx_bind_indices(ch->ibo);
                    if (!shader_bind(&mt->r, tex, k_tint, 0)) continue;
                    shader_modelview(mv);
                    shader_arrays(&mt->r, 0);
                }
                gfx_draw_indexed(0, ch->icount);
                glview_count_draw(ch->icount / 3, 0);
                g_p_tris += (unsigned)(ch->icount / 3);
                g_p_draws++;
            }
            g_p_men++;
            any = all = 1;
        }
        if (any) g_p_inst++;
    }
    gfx_front_flip(0);
    gfx_cull(0);
    shader_unbind();
    gfx_bind_vertices(0);
    gfx_bind_indices(0);
    if (all && g_sets[0].blob) draw_blobs(ctx);
    g_cur = &g_sets[0];
    g_p_draw_us += prof_now() - t0;
}

void crew_prof_tail(char *out, size_t cap, int frames) {
    float f = frames > 0 ? 1.0f / (float)frames : 0.0f;
    int bones = 0, i, live = 0;
    if (!crew_active()) {
        snprintf(out, cap, "; animated crew: none");
        return;
    }
    for (i = 0; i < g_sets[0].nodes; i++) bones += g_sets[0].order[i] >= 0;
    for (i = 0; i < g_ninst; i++) live += g_inst[i].live;
    snprintf(out, cap, "; animated crew %s%s: %d crews called, %.2f posed, %.2f instances %.2f men %.1f draws %.0f tris drawn, %d bones, poses %.3f ms, "
             "draws %.3f ms per frame (%s); team colours: %u cars, %d maps, %u KiB, %.1f ms this track",
             g_sets[0].name, g_nsets > 1 ? " and its other kinds" : "", live, (float)g_p_posed * f, (float)g_p_inst * f, (float)g_p_men * f,
             (float)g_p_draws * f, (float)g_p_tris * f, bones, (float)g_p_pose_us / 1000.0f * f, (float)g_p_draw_us / 1000.0f * f,
             g_sets[0].cpu ? "processor skinning" : "GPU skinning", g_team_cars, g_ntmaps, g_team_bytes / 1024u, (float)g_team_us / 1000.0f);
    g_p_inst = g_p_men = g_p_tris = g_p_draws = g_p_posed = 0;
    g_p_pose_us = g_p_draw_us = 0;
}
