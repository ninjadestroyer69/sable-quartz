/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "common.h"

/* No bound on a mesh's materials or primitives: the game reads its material library one material at a time (sub_5D92A0)
   and keeps the primitives in the file's own block (sub_5D4A10), as many as the file has; so does the port
   (spec_finitions_pc 4.1). The stages are bound: the game refuses more ("Too many textures stages"). */
#define GMT_MAX_STAGES 16

/* Texture stage flags the readers use (spec_modeles_voiture 4.4). */
#define GMT_STAGE_NO_REDUCE 0x1u   /* exempt from the detail mip skip */
#define GMT_STAGE_TARGET 0x2u      /* render target (gauges) */
#define GMT_STAGE_MIPS 0xCu        /* 0x4 / 0x8: mips wanted (with the MIP Mapping option), mip_levels levels */
#define GMT_STAGE_KEY 0x80u        /* colour key (key) and alpha test */
#define GMT_STAGE_ANIM 0x40000u    /* animation parameters without frames */

typedef struct GmtPrim {
    float *verts; /* x y z nx ny nz u v, already in object-parent space; uv is the set the base stage reads */
    int vcount;
    uint16_t *indices; /* triangle list */
    int icount;
    int material;
    uint32_t tag; /* stream flags: 0x1 positions, 0x4 bump vectors, 0x10 uv, 0x20 32-byte stream; 0x20000000 list */
    /* gmt_parse_full only (0 otherwise): the rest of each vertex, for the shaders (not drawn yet). */
    float *uv4;         /* four (u, v) sets per vertex, 8 floats */
    uint32_t *colors;   /* diffuse and specular ARGB per vertex, 2 words */
    float *bump;        /* tangent and binormal per vertex (tag 0x4), 6 floats, object space */
    /* gmt_need_geometry: the heap had no room for the three arrays above. The triangles are whole (collision), the
       primitive cannot be drawn. */
    int nodraw;
} GmtPrim;

/* A triangle of the mesh's own list (the file's, GmtMesh.tris): its primitive in prims[] and its three vertices there. */
typedef struct GmtTri {
    int16_t prim;
    uint16_t v[3];
} GmtTri;

typedef struct GmtStage {
    char texture[64];   /* file name, "MATH" for none */
    uint32_t flags;     /* GMT_STAGE_* */
    int mip_levels;     /* levels wanted with GMT_STAGE_MIPS, -1 = all */
    int frames;         /* > 1: animated <base>NN<ext> */
    int rest_frame;     /* first entry of the playback order, -1 without one */
    uint8_t seq[16];    /* playback order */
    int seq_count;
    int anim_type;
    float anim_rate;
    int type;           /* 1 diffuse, 2 specular map, 5 bump map, 11 cube map, 15 MATH... */
    int op;             /* stage combine operation */
    float factor;       /* blend percentage */
    int index;          /* stage number in its shader: also the uv set it reads */
    uint32_t key;       /* the key word "w120": with GMT_STAGE_KEY only its alpha byte counts (image_stage_key) */
    int alpha_ref;      /* alpha test reference: 1, 127, 191 */
    float mip_bias;
    float w140;         /* not understood; 1 when the file holds 0 */
} GmtStage;

typedef struct GmtLevel {
    int first;          /* first stage of this shader level in stages[] */
    int count;
    char shader[64];
} GmtLevel;

typedef struct GmtMaterial {
    char name[64];
    /* The base stage of the shader level the material is drawn with (level, spec_shaders 1.3: Config.ini ShaderLevel,
       UseVertexPixel / UseVertexOnly and unknown names fall to the level below). */
    char texture[64];
    uint32_t flags;
    int src_blend; /* D3DBLEND values */
    int dst_blend;
    int chroma; /* texture stage 0x80: texels of the key colour are not drawn */
    int uv_set;
    /* Animated stages ship as <base>NN<ext>; frame is the file shown at rest, -1 for a plain texture. */
    int frame;
    int frames;     /* texture files in the animation, 1 for a plain texture */
    uint8_t seq[16]; /* playback order of the files */
    int seq_count;
    /* Everything else of the material, read in file order (spec_modeles_voiture 4.3). */
    float ambient[4], diffuse[4], specular[4], emissive[4];
    float power;
    GmtLevel levels[3];
    GmtStage stages[GMT_MAX_STAGES];
    int stage_count;
    int base;       /* index of the base stage (the drawn level's first) in stages[], -1 without one */
    int level;      /* shader level drawn, 0..2 */
} GmtMaterial;

typedef struct GmtMesh {
    GmtPrim *prims; /* prim_count of them (the file's primitives kept), freed by gmt_free */
    int prim_count;
    GmtMaterial *materials; /* material_count of them (the file's library) */
    int material_count;
    float origin[3]; /* object pivot (matrix translation), already applied to the vertices */
    float basis[9];  /* the matrix's turn (rows, row vectors as the game), already applied too (spec_scene_reflets 2) */
    uint32_t flags;  /* header word at 4: 0x20 = primitives are triangle lists; 0x4000000 lit by the scene's omni lights */
    float sphere[4]; /* its sphere (centre where the vertices are, radius): the file's (spec_eclairage 2.1) */
    float lod_in, lod_out; /* the mesh's own LOD distances, used when the GEN line gives none */
    char name[64]; /* the header's (0x194), in capitals; its MeshFile's once gmt_mesh_name has named it */
    /* What the file holds against what was kept (port, track.c's collision check): the triangles of the file's valid
       primitives; the primitives left out because the heap had no room for their arrays, and those beyond
       a table (over: 0 since the tables follow the file, kept for the check's line); the primitives kept for their
       triangles only (GmtPrim.nodraw). */
    int file_tris;
    int lost, over, nodraw;
    /* Game geometry only (gmt_need_geometry): the mesh's own list of triangles (the file's, +0x17C and +0x180: the same
       triangles as the primitives', in another order). The game's ground takes a mesh's triangles from it, in this
       order (spec_sol_hat 2.1). 0 when the file has none that fits its primitives (the primitives' order then). */
    GmtTri *tris;
    int tri_count;
    int bad_verts;
    int total_verts;
} GmtMesh;

int gmt_parse(const uint8_t *data, size_t size, GmtMesh *mesh);
/* Same, and every primitive also keeps its four uv sets, vertex colours and bump vectors (GmtPrim). */
int gmt_parse_full(const uint8_t *data, size_t size, GmtMesh *mesh);
/* gmt_parse_full on a buffer the caller owns and frees after: an encrypted file is decrypted in it rather than in a
   copy (load peak: one GMT less in memory). The bytes read are the same. */
int gmt_parse_full_owned(uint8_t *data, size_t size, GmtMesh *mesh);
/* gmt_parse_full_owned on a heap block (malloc's), which the parse of a big file may cut as it goes (realloc: the
   port's choice ~Mesh File Shrink, port.h); *data is then the block's address, for the caller's free. The mesh is the
   same one. */
int gmt_parse_full_heap(uint8_t **data, size_t size, GmtMesh *mesh);
/* Port, load peak: where the arrays of the meshes parsed next come from (0: the heap), and what releases the arrays
   of every mesh from then on (it must take a heap block too). A caller that takes arrays out of a mesh releases them
   with that same function. */
void gmt_set_allocator(void *(*alloc)(size_t), void (*release)(void *));
/* Port: the meshes parsed next are game geometry (a track's collision, ground, triggers, free objects). Their
   vertices and indices are asked with mem_must (common.h: before anything drawn, never given up for the heap's
   floor), and a primitive whose uv sets, colours or bump vectors find no room is kept without them (nodraw) instead
   of being left out. */
void gmt_need_geometry(int on);
void gmt_free(GmtMesh *mesh);
/* An instance's pose (rows: the turn's three rows, then the place; row vectors, v' = v R + P) from a place and the
   game's three angles (sub_5D2F00 -> sub_5C7EC0: yaw-pitch-roll, reduced modulo 2 pi; spec_scene_reflets 2). */
void gmt_pose_rows(const float pos[3], const float ori[3], float pose[12]);
/* The pose a GMT gives the instance that loads it (sub_5D4A10: its header's place at 0x13C and angles at 0x148, the
   last MeshFile of an instance's block wins), from the file's first bytes (`got` of them; `full` its whole size): a
   plain file needs 0x1E4 bytes, an encrypted one about 700 (its head is decrypted on a copy). 0 when it is not a GMT. */
int gmt_head_pose(const uint8_t *head, size_t got, size_t full, float pose[12]);
/* The move from where gmt.c laid the mesh out (its own matrix: origin, basis) to `pose`, where the game draws it in an
   instance of that pose (its vertices are in its GMT's own frame, spec_modeles_voiture 3.9): lay as rows (v_new = v
   A + t: A's three rows, then t). Returns the largest move of a vertex (m); 0 when the pose is the mesh's own. */
float gmt_layout(const GmtMesh *mesh, const float pose[12], float lay[12]);
/* The name the game gives a mesh that a scene's MeshFile line loaded (sub_5D4A10, spec_modeles_voiture 4.1): the line's
   value in capitals (the scene reader's _strupr, sub_5DDB10), cut at its last '.' (sub_5D78E0: the extension goes, a
   folder written before the name stays); when that differs from the header's name by more than the ASCII letters'
   case (_stricmp), it replaces it, its first 63 bytes (sub_5D26E0). The header's own name thus never survives. */
void gmt_mesh_name(GmtMesh *mesh, const char *mesh_file);

/* ---- The wiper tool's export (wipertool.c; PORTING "The wiper tool (the port's own)"): a GMT's own bytes edited in
   place, the file keeping its size and everything it does not name. A face is wiperfile.h's WIPER_FACE: the primitive's
   rank among those the parse keeps (gmt_parse's prims[]) and the triangle's in the list the parse makes of it (a strip's
   triangles without area skipped). ---- */

/* The faces listed (sorted) taken out of the plain file (keep_listed 0), or every other face (1): a list's triangle
   made of one vertex three times; a strip's (its indices make its neighbours too) by its vertices that only the faces
   taken out use, put on one point. Returns the faces taken out; *slivers: those a strip keeps with an area (two of
   their vertices are kept ones'). */
int gmt_edit_faces(uint8_t *plain, size_t size, const uint32_t *face, int n, int keep_listed, int *slivers);
/* The plain file's vertices put in a new frame: its place in the car (its object matrix) less pivot, turned by rows
   (x, y and z rows: v' = (w - pivot) rows^T), normals and bump vectors turned the same; its pose then the place
   pivot rows^T without a turn (0x13C, 0x148 and the matrix at 0xF8), its sphere's centre moved with it. 1 done. */
int gmt_edit_repivot(uint8_t *plain, size_t size, const float pivot[3], const float rows[9]);
/* The same, its vertices first placed in the car by pre (column-major 4 x 4, car space: the wiper file's piece moved and
   turned, wiperfile.h wiper_blade_matrix); 0 pre is gmt_edit_repivot. */
int gmt_edit_repivot_placed(uint8_t *plain, size_t size, const float pivot[3], const float rows[9], const float *pre);
