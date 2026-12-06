/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* The wipers of one car model, a port's file (docs/MODDING_WIPERS.md; PORTING "The wiper tool (the port's own)"). A
   model is one GEN (every VEH that draws it). Written by the wiper tool (cartool +wipertool, wipertool.c) in the port's
   folder (plat_wipers_dir: <the GEN's path under GameData/Vehicles, '\' and '/' as '_'>.ini, wiper_file_name), or by a
   modder beside the GEN (<GEN name>.wipers.ini); the first found is read. A model whose own files declare the game's
   wipers (WIPERLEFT or WIPERFIGHT with WiperRates, spec_retros_cockpit 5) keeps them: the port's file is not read.
   Up to WIPER_BLADES blades ([Blade1] .. [Blade8]; a file of the first tool, two blades and no Game= key, reads as
   before). Each of two kinds (its Mode=, else the file's):
   - mesh: a piece of the car turned as the game turns WIPERLEFT and WIPERFIGHT (from the first angle to the second at
     an even speed and back, whatever the weather): an instance of the model, or faces detached from one of its meshes;
     about the blade's axis through its pivot; the piece can be moved and turned first (Move=, Turn= about Centre=);
   - shader: the port's drawn blade (~Rain Wipers), laid where the file says, moved by the port's rule (switched by
     the rain, its period the rain's unless the file gives a speed).
   Each lays the wiped surface on its glass: the sector between the reach's two radii swept by the blade. Only two
   blades can become the game's WIPERLEFT and WIPERFIGHT at a mod's export (Game=1, the first two so marked; the real
   game never turns WIPERREAR): the others turn in Open-rFactor only, through the file the export ships beside the GEN.
   A blade may wait Delay= seconds behind the others. A [Glass] section chooses the glass the rain falls on (~Rain
   Windscreen), a part at a time (WiperGlass): a file without it leaves the port's own finding as it is. Pure text
   functions: no file is opened here. */

#define WIPER_BLADES 8      /* blades a file holds */
#define WIPER_GAME_BLADES 2 /* of them, those the export makes the game's (WIPERLEFT, WIPERFIGHT) */
#define WIPER_FACES_MAX 4096 /* a blade's faces detached from one mesh */
#define WIPER_GLASS_MAX 64   /* the parts a file's [Glass] names */
#define WIPER_MODE_NONE 0
#define WIPER_MODE_MESH 1
#define WIPER_MODE_SHADER 2

/* A face of a mesh: its primitive (the rank of the mesh's primitives as gmt.c keeps them) and its triangle there. */
#define WIPER_FACE(prim, tri) (((uint32_t)(prim) << 20) | ((uint32_t)(tri) & 0xFFFFFu))
#define WIPER_FACE_PRIM(f) ((int)((f) >> 20))
#define WIPER_FACE_TRI(f) ((int)((f) & 0xFFFFFu))

typedef struct WiperBlade {
    char instance[32];  /* mesh: the model's instance turned as this blade ("" none) */
    char mesh[64];      /* mesh: the MeshFile its faces are detached from ("" none) */
    int nfaces;
    uint32_t face[WIPER_FACES_MAX]; /* WIPER_FACE, sorted */
    float pivot[3];     /* the turn's centre, car space (m) */
    float axis[3];      /* the turn's axis (unit; mesh: the game's y unless set) */
    float rest[3];      /* shader: the blade's way from the pivot at its first angle (unit, across the axis) */
    float angle[2];     /* degrees: from the first to the second and back (mesh: the game's WiperAngles about the axis;
                           shader: from rest) */
    float rate;         /* degrees a second (mesh: the game's WiperRates; shader: 0 the rain's period) */
    float reach[2];     /* the wiped surface along the arm: from, to (m) */
    float width;        /* the wiped band's width either side of the blade's line (m) */
    int kind;           /* WIPER_MODE_MESH or WIPER_MODE_SHADER (the file's Mode= unless the blade's own says) */
    int game;           /* 1: one of the two the export makes the game's (the first two so marked); 0 the port's only */
    char glass[64];     /* the glass it wipes: "" the windscreen, "rear" the rear window, else the glass mesh chosen */
    float delay;        /* seconds it waits behind the others when the wipers start */
    float move[3];      /* mesh: the piece moved (m, car space) */
    float turn[3];      /* mesh: the piece turned about its centre (degrees about x, then y, then z) */
    float centre[3];    /* mesh: the piece's centre as the model holds it (the turn's centre) */
} WiperBlade;

/* A part of the car's glass chosen by hand ([Glass], the wiper tool's Glass step): a primitive of a mesh, its faces of one
   material, the unit the rain's glass is found by (spin.c rain_glass_prepare: a part is taken or left whole), given the
   rain (on 1: On=) or left dry (0: Off=) whatever that finding says. The same numbers as a blade's Faces=. */
typedef struct WiperGlass {
    char mesh[64]; /* the MeshFile (every instance drawing it) */
    int prim;      /* its primitive's rank among the mesh's (WIPER_FACE_PRIM) */
    int on;
} WiperGlass;

typedef struct WiperFile {
    int mode;      /* WIPER_MODE_*: the blades' kind unless their own Mode= says */
    int count;     /* blades, 1 to WIPER_BLADES */
    WiperBlade blade[WIPER_BLADES];
    int exported;  /* 1: the launcher exported it into the mod's files (Mods\~Open-rFactor wipers.zip) */
    char gen[260];      /* the GEN under GameData/Vehicles it is for (the tool's file) */
    char vehicle[260];  /* one of its VEH (for the reader) */
    char name[160];
    char date[40];
    int nglass;    /* [Glass]: the parts chosen by hand, the others as the port finds them */
    WiperGlass glass[WIPER_GLASS_MAX];
} WiperFile;

/* The defaults of a blade (no faces, no instance, the game's y as its axis, 0 to 90 degrees at 90 a second). */
void wiper_blade_default(WiperBlade *b);
/* The rank among the game's two of blade k (0 WIPERLEFT, 1 WIPERFIGHT), -1 a blade of the port's only. */
int wiper_game_rank(const WiperFile *f, int k);
/* 1 when the blade's piece is moved or turned. */
int wiper_blade_moved(const WiperBlade *b);
/* The piece's placement (column-major 4 x 4, car space): its turn about its centre, then its move. */
void wiper_blade_matrix(const WiperBlade *b, float m[16]);
/* The port's name of the instance of a blade of the port's only (k from 0: "ORWBLADE<k+1>"). */
void wiper_port_name(int k, char *out, size_t cap);
/* The file's text (an INI: [Wipers], [Blade1] .. [Blade8], [Glass]; ';' or "//" comments) into f; 1 when it is one. */
int wiper_file_parse(const char *text, WiperFile *f);
/* The text of f (CRLF lines, with a comment on each key): the bytes written (0 when cap is too small). */
size_t wiper_file_text(const WiperFile *f, char *out, size_t cap);
/* The tool's file name for a GEN given under GameData/Vehicles ("Panoz\Esperante.gen" -> "Panoz_Esperante.ini"). */
void wiper_file_name(const char *gen_rel, char *out, size_t cap);
/* The modder's file beside the GEN: "<GEN name>.wipers.ini". */
void wiper_modder_name(const char *gen_name, char *out, size_t cap);
/* A face list's text ("3:120-140,3:200") and back (sorted, without repeats; the count read, at most cap). */
size_t wiper_faces_text(const uint32_t *face, int n, char *out, size_t cap);
int wiper_faces_parse(const char *text, uint32_t *face, int cap);
/* 1 when the face is in the blade's sorted list. */
int wiper_has_face(const WiperBlade *b, uint32_t face);
/* The [Glass] entry of a mesh's primitive (MeshFile names compared without case, a folder left out), -1 none. */
int wiper_glass_find(const WiperFile *f, const char *mesh, int prim);
/* That part given the rain (on 1), left dry (0) or back to the port's finding (-1: its entry taken out); 0 when the
   list is full. */
int wiper_glass_set(WiperFile *f, const char *mesh, int prim, int on);

/* ---- the export to a car's own files (the launcher, orf_wipers.c): text edits of the game's formats ---- */

/* The game's instances of the two blades (the second as the executable spells it, spec_retros_cockpit 5). */
extern const char *const k_wiper_game_names[WIPER_GAME_BLADES];
/* The cockpit info with the game's keys of the blades (WiperAngles and WiperRates, radians and radians a second, a pair
   per blade in the order left, "fight", rear: sub_5641F0): the lines that held them replaced, else added at the end; the
   rest of the text kept byte for byte. Returns a malloc'd text (its length in *len), 0 out of memory. */
char *wiper_cockpit_edit(const char *text, size_t n, const float angles[WIPER_GAME_BLADES][2], const float rates[WIPER_GAME_BLADES], int count,
                         size_t *len);
/* The GEN's instance `from` renamed `to` (its "Instance=" line: the first of that name, any case). Each of these edits
   returns the new text (malloc'd, its length in *len, the rest kept byte for byte), 0 when there is nothing to edit. */
char *wiper_gen_rename(const char *text, size_t n, const char *from, const char *to, size_t *len);
/* Every MeshFile=`from` of the GEN made MeshFile=`to` (names compared without case), or only those of the block of
   Instance=`inst` when it is given. */
char *wiper_gen_meshfile(const char *text, size_t n, const char *from, const char *to, const char *inst, size_t *len);
/* The block of Instance=`inst` put inside an instance `axis_name` (Moveable) posed by Orient=(pitch, heading, roll)
   (radians, gmt_pose_rows), so that the game turns it about that instance's y axis (spec_modeles_voiture 3.9: a child's
   world is its pose times its parent's; spec_retros_cockpit 5: the blade's own turn is its heading). */
char *wiper_gen_wrap(const char *text, size_t n, const char *inst, const char *axis_name, const float orient[3], size_t *len);
/* A blade added into the car's root (SLOT<ID>, where the game looks for its wipers), after the block below the root
   that holds MeshFile=`anchor` (after that line when the root holds it): an instance `name` (Moveable) holding
   MeshFile=`mesh` with the LOD range given; when `axis_name` is not 0, inside an instance of that name posed by
   Orient=(pitch, heading, roll) (wiper_gen_wrap's rule). */
char *wiper_gen_add(const char *text, size_t n, const char *anchor, const char *name, const char *mesh, float lod_in, float lod_out,
                    const char *axis_name, const float orient[3], size_t *len);
/* The game's three angles (pitch, heading, roll; gmt_pose_rows) of a turn whose y row is the unit axis a (no roll), its
   rows in rows (x, y, z rows, 9 floats). */
void wiper_axis_orient(const float a[3], float orient[3], float rows[9]);
