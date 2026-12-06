/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The wipers of one car model: the port's file and the text edits of its export (wiperfile.h). */
#include "wiperfile.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const k_wiper_game_names[WIPER_GAME_BLADES] = {"WIPERLEFT", "WIPERFIGHT"};

static void copy_str(char *out, size_t cap, const char *s, size_t n) {
    if (!cap) return;
    if (n >= cap) n = cap - 1;
    memcpy(out, s, n);
    out[n] = 0;
}

static int key_eq(const char *a, size_t n, const char *b) {
    size_t i;
    if (strlen(b) != n) return 0;
    for (i = 0; i < n; i++) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0;
    }
    return 1;
}

static int ieq_n(const char *a, const char *b, size_t n) {
    size_t i;
    for (i = 0; i < n; i++) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0;
        if (!a[i]) return 1;
    }
    return 1;
}

/* Up to n numbers of "(a, b, c)" or "a, b, c": how many were read. */
static int floats_of(const char *v, float *out, int n) {
    int k = 0;
    const char *s = v;
    while (*s == ' ' || *s == '(') s++;
    while (k < n && *s) {
        char *end;
        float x = strtof(s, &end);
        if (end == s) break;
        out[k++] = x;
        s = end;
        while (*s == ' ' || *s == ',' || *s == '\t') s++;
    }
    return k;
}

static void unit3(float *a) {
    float l = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    if (l > 1e-6f) {
        a[0] /= l;
        a[1] /= l;
        a[2] /= l;
    } else {
        a[0] = 0.0f;
        a[1] = 1.0f;
        a[2] = 0.0f;
    }
}

void wiper_blade_default(WiperBlade *b) {
    memset(b, 0, sizeof(*b));
    b->axis[1] = 1.0f;
    b->rest[0] = 1.0f;
    b->angle[0] = 0.0f;
    b->angle[1] = 90.0f;
    b->rate = 90.0f;
    b->reach[0] = 0.15f;
    b->reach[1] = 0.45f;
    b->width = 0.012f;
}

int wiper_game_rank(const WiperFile *f, int k) {
    int j, r = 0;
    if (k < 0 || k >= f->count || k >= WIPER_BLADES || !f->blade[k].game) return -1;
    for (j = 0; j < k; j++) r += f->blade[j].game != 0;
    return r < WIPER_GAME_BLADES ? r : -1;
}

int wiper_blade_moved(const WiperBlade *b) {
    int k;
    for (k = 0; k < 3; k++) {
        if (b->move[k] != 0.0f || b->turn[k] != 0.0f) return 1;
    }
    return 0;
}

/* column-major 4 x 4: a = a x b */
static void mat_mul4(float *a, const float *b) {
    float r[16];
    int i, j, k;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) {
            float v = 0.0f;
            for (k = 0; k < 4; k++) v += a[k * 4 + j] * b[i * 4 + k];
            r[i * 4 + j] = v;
        }
    memcpy(a, r, sizeof(r));
}

void wiper_blade_matrix(const WiperBlade *b, float m[16]) {
    static const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float t[16];
    int a, k;
    memcpy(m, id, sizeof(id));
    /* T(centre + move) Rz Ry Rx T(-centre): x first */
    for (k = 0; k < 3; k++) m[12 + k] = b->centre[k] + b->move[k];
    for (a = 2; a >= 0; a--) {
        float r = b->turn[a] * 0.017453293f, c = cosf(r), s = sinf(r);
        int i = (a + 1) % 3, j = (a + 2) % 3;
        if (b->turn[a] == 0.0f) continue;
        memcpy(t, id, sizeof(id));
        t[i * 4 + i] = c;
        t[i * 4 + j] = s;
        t[j * 4 + i] = -s;
        t[j * 4 + j] = c;
        mat_mul4(m, t);
    }
    memcpy(t, id, sizeof(id));
    for (k = 0; k < 3; k++) t[12 + k] = -b->centre[k];
    mat_mul4(m, t);
}

void wiper_port_name(int k, char *out, size_t cap) {
    snprintf(out, cap, "ORWBLADE%d", k + 1);
}

static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

int wiper_faces_parse(const char *text, uint32_t *face, int cap) {
    const char *s = text;
    int n = 0, i, o;
    while (s && *s && n < cap) {
        char *end;
        long prim, a, b;
        while (*s == ' ' || *s == ',') s++;
        prim = strtol(s, &end, 10);
        if (end == s || *end != ':') break;
        s = end + 1;
        a = strtol(s, &end, 10);
        if (end == s) break;
        s = end;
        b = a;
        if (*s == '-') {
            b = strtol(s + 1, &end, 10);
            if (end == s + 1) break;
            s = end;
        }
        if (prim < 0 || prim > 4095 || a < 0 || b < a || b > 0xFFFFF) break;
        for (; a <= b && n < cap; a++) face[n++] = WIPER_FACE(prim, a);
    }
    if (n > 1) qsort(face, (size_t)n, sizeof(uint32_t), cmp_u32);
    for (i = 0, o = 0; i < n; i++) {
        if (o && face[o - 1] == face[i]) continue;
        face[o++] = face[i];
    }
    return o;
}

size_t wiper_faces_text(const uint32_t *face, int n, char *out, size_t cap) {
    size_t o = 0;
    int i = 0;
    if (!cap) return 0;
    out[0] = 0;
    while (i < n) {
        int j = i, w;
        while (j + 1 < n && face[j + 1] == face[j] + 1 && WIPER_FACE_PRIM(face[j + 1]) == WIPER_FACE_PRIM(face[i])) j++;
        if (j > i)
            w = snprintf(out + o, cap - o, "%s%d:%d-%d", o ? "," : "", WIPER_FACE_PRIM(face[i]), WIPER_FACE_TRI(face[i]), WIPER_FACE_TRI(face[j]));
        else
            w = snprintf(out + o, cap - o, "%s%d:%d", o ? "," : "", WIPER_FACE_PRIM(face[i]), WIPER_FACE_TRI(face[i]));
        if (w < 0 || (size_t)w >= cap - o) {
            out[o] = 0;
            return 0;
        }
        o += (size_t)w;
        i = j + 1;
    }
    return o;
}

int wiper_has_face(const WiperBlade *b, uint32_t face) {
    int lo = 0, hi = b->nfaces - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (b->face[m] == face) return 1;
        if (b->face[m] < face) lo = m + 1;
        else hi = m - 1;
    }
    return 0;
}

#define GLASS_SECT 100 /* the parse's [Glass] */

int wiper_file_parse(const char *text, WiperFile *f) {
    const char *p = text;
    int sect = -1, any = 0, k, game_keys = 0, top = 0;
    memset(f, 0, sizeof(*f));
    for (k = 0; k < WIPER_BLADES; k++) wiper_blade_default(&f->blade[k]);
    f->count = 1;
    while (p && *p) {
        const char *e = p, *eq, *ke, *vs, *ve, *ks = p;
        while (*e && *e != '\n' && *e != '\r') e++;
        while (ks < e && (*ks == ' ' || *ks == '\t')) ks++;
        if (ks < e && *ks == '[') {
            if (ieq_n(ks, "[Wipers]", 8)) sect = 0, any = 1;
            else if (ieq_n(ks, "[Blade", 6) && ks + 7 < e && ks[6] >= '1' && ks[6] <= '0' + WIPER_BLADES && ks[7] == ']') {
                sect = ks[6] - '0';
                if (sect > top) top = sect;
            } else if (ieq_n(ks, "[Glass]", 7)) sect = GLASS_SECT;
            else sect = -1;
        } else if (sect >= 0 && (eq = memchr(ks, '=', (size_t)(e - ks))) != 0 && *ks != ';' && *ks != '/') {
            static char v[WIPER_FACES_MAX * 12];
            size_t n;
            ke = eq;
            while (ke > ks && (ke[-1] == ' ' || ke[-1] == '\t')) ke--;
            vs = eq + 1;
            while (vs < e && (*vs == ' ' || *vs == '\t' || *vs == '"')) vs++;
            ve = vs;
            while (ve < e && *ve != ';' && !(ve[0] == '/' && ve + 1 < e && ve[1] == '/')) ve++;
            while (ve > vs && (ve[-1] == ' ' || ve[-1] == '\t' || ve[-1] == '"')) ve--;
            copy_str(v, sizeof(v), vs, (size_t)(ve - vs));
            n = (size_t)(ke - ks);
            if (sect == 0) {
                if (key_eq(ks, n, "Mode")) f->mode = tolower((unsigned char)v[0]) == 's' ? WIPER_MODE_SHADER : tolower((unsigned char)v[0]) == 'm' ? WIPER_MODE_MESH : 0;
                else if (key_eq(ks, n, "Count")) f->count = atoi(v) < 1 ? 1 : atoi(v) > WIPER_BLADES ? WIPER_BLADES : atoi(v);
                else if (key_eq(ks, n, "Exported")) f->exported = atoi(v) != 0;
                else if (key_eq(ks, n, "GEN")) copy_str(f->gen, sizeof(f->gen), v, strlen(v));
                else if (key_eq(ks, n, "Vehicle")) copy_str(f->vehicle, sizeof(f->vehicle), v, strlen(v));
                else if (key_eq(ks, n, "Name")) copy_str(f->name, sizeof(f->name), v, strlen(v));
                else if (key_eq(ks, n, "Date")) copy_str(f->date, sizeof(f->date), v, strlen(v));
            } else if (sect == GLASS_SECT) {
                /* On= or Off=, a part each: MESH:PRIMITIVE */
                const char *colon = strrchr(v, ':');
                char mesh[64];
                if ((key_eq(ks, n, "On") || key_eq(ks, n, "Off")) && colon && colon > v && isdigit((unsigned char)colon[1])) {
                    copy_str(mesh, sizeof(mesh), v, (size_t)(colon - v));
                    wiper_glass_set(f, mesh, atoi(colon + 1), key_eq(ks, n, "On"));
                }
            } else {
                WiperBlade *b = &f->blade[sect - 1];
                float t[3];
                if (key_eq(ks, n, "Instance")) copy_str(b->instance, sizeof(b->instance), v, strlen(v));
                else if (key_eq(ks, n, "Mesh")) copy_str(b->mesh, sizeof(b->mesh), v, strlen(v));
                else if (key_eq(ks, n, "Faces")) b->nfaces = wiper_faces_parse(v, b->face, WIPER_FACES_MAX);
                else if (key_eq(ks, n, "Pivot") && floats_of(v, t, 3) == 3) memcpy(b->pivot, t, sizeof(b->pivot));
                else if (key_eq(ks, n, "Axis") && floats_of(v, t, 3) == 3) memcpy(b->axis, t, sizeof(b->axis));
                else if (key_eq(ks, n, "Rest") && floats_of(v, t, 3) == 3) memcpy(b->rest, t, sizeof(b->rest));
                else if (key_eq(ks, n, "Angles") && floats_of(v, t, 2) == 2) memcpy(b->angle, t, sizeof(b->angle));
                else if (key_eq(ks, n, "Rate") && floats_of(v, t, 1) == 1) b->rate = t[0];
                else if (key_eq(ks, n, "Reach") && floats_of(v, t, 2) == 2) memcpy(b->reach, t, sizeof(b->reach));
                else if (key_eq(ks, n, "Width") && floats_of(v, t, 1) == 1) b->width = t[0];
                else if (key_eq(ks, n, "Mode")) b->kind = tolower((unsigned char)v[0]) == 's' ? WIPER_MODE_SHADER : tolower((unsigned char)v[0]) == 'm' ? WIPER_MODE_MESH : 0;
                else if (key_eq(ks, n, "Game")) b->game = atoi(v) != 0, game_keys = 1;
                else if (key_eq(ks, n, "Glass")) copy_str(b->glass, sizeof(b->glass), v, strlen(v));
                else if (key_eq(ks, n, "Delay") && floats_of(v, t, 1) == 1) b->delay = t[0];
                else if (key_eq(ks, n, "Move") && floats_of(v, t, 3) == 3) memcpy(b->move, t, sizeof(b->move));
                else if (key_eq(ks, n, "Turn") && floats_of(v, t, 3) == 3) memcpy(b->turn, t, sizeof(b->turn));
                else if (key_eq(ks, n, "Centre") && floats_of(v, t, 3) == 3) memcpy(b->centre, t, sizeof(b->centre));
            }
        }
        p = e;
        while (*p == '\n' || *p == '\r') p++;
    }
    for (k = 0; k < WIPER_BLADES; k++) {
        WiperBlade *b = &f->blade[k];
        float d;
        unit3(b->axis);
        /* the rest's way across the axis */
        d = b->rest[0] * b->axis[0] + b->rest[1] * b->axis[1] + b->rest[2] * b->axis[2];
        b->rest[0] -= d * b->axis[0];
        b->rest[1] -= d * b->axis[1];
        b->rest[2] -= d * b->axis[2];
        unit3(b->rest);
        if (b->angle[1] < b->angle[0]) {
            float s = b->angle[0];
            b->angle[0] = b->angle[1];
            b->angle[1] = s;
        }
        if (b->angle[1] - b->angle[0] > 359.0f) b->angle[1] = b->angle[0] + 359.0f;
        if (!(b->rate >= 0.0f)) b->rate = 0.0f;
        if (b->rate > 3600.0f) b->rate = 3600.0f;
        if (!(b->reach[0] >= 0.0f)) b->reach[0] = 0.0f;
        if (!(b->reach[1] > b->reach[0])) b->reach[1] = b->reach[0] + 0.05f;
        if (b->reach[1] > 3.0f) b->reach[1] = 3.0f;
        if (!(b->width > 0.001f)) b->width = 0.001f;
        if (b->width > 0.2f) b->width = 0.2f;
        if (!b->kind) b->kind = f->mode;
        if (!(b->delay >= 0.0f)) b->delay = 0.0f;
        if (b->delay > 30.0f) b->delay = 30.0f;
        /* a file of the first tool (no Game= key): its blades 1 and 2 the game's two */
        if (!game_keys) b->game = k < WIPER_GAME_BLADES;
    }
    /* a section past Count= (a file written by hand): its blades counted */
    if (top > f->count) f->count = top;
    if (!f->mode) f->mode = f->blade[0].kind;
    return any && f->mode != WIPER_MODE_NONE;
}

static size_t put(char *out, size_t cap, size_t o, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static size_t put(char *out, size_t cap, size_t o, const char *fmt, ...) {
    va_list ap;
    int w;
    if (o >= cap) return cap;
    va_start(ap, fmt);
    w = vsnprintf(out + o, cap - o, fmt, ap);
    va_end(ap);
    if (w < 0 || (size_t)w >= cap - o) return cap;
    return o + (size_t)w;
}

size_t wiper_file_text(const WiperFile *f, char *out, size_t cap) {
    size_t o = 0;
    int k;
    static char faces[WIPER_FACES_MAX * 12];
    o = put(out, cap, o,
            "; Open-rFactor: the wipers of one car model (docs/MODDING_WIPERS.md). Written by the wiper tool; the port reads\r\n"
            "; it for the GEN below only; for a car whose own files turn the game's wipers, only its port-only blades and [Glass].\r\n"
            "[Wipers]\r\n"
            "GEN=%s\r\n"
            "Vehicle=%s\r\n"
            "Name=%s\r\n"
            "Mode=%s ; Mesh: the car's own blades turned as the game turns them; Shader: the port's drawn blades\r\n"
            "Count=%d ; blades, 1 to 8\r\n"
            "Exported=%d ; 1: exported into the mod's files by the launcher\r\n"
            "Date=%s\r\n",
            f->gen, f->vehicle, f->name, f->mode == WIPER_MODE_SHADER ? "Shader" : "Mesh", f->count < 1 ? 1 : f->count > WIPER_BLADES ? WIPER_BLADES : f->count,
            f->exported ? 1 : 0, f->date);
    for (k = 0; k < (f->count < 1 ? 1 : f->count > WIPER_BLADES ? WIPER_BLADES : f->count); k++) {
        const WiperBlade *b = &f->blade[k];
        int kind = b->kind ? b->kind : f->mode;
        o = put(out, cap, o, "[Blade%d]\r\n", k + 1);
        o = put(out, cap, o, "Mode=%s ; this blade: Mesh a piece of the car, Shader the port's drawn blade\r\n", kind == WIPER_MODE_SHADER ? "Shader" : "Mesh");
        o = put(out, cap, o, "Game=%d ; 1: one of the game's two (WIPERLEFT, WIPERFIGHT) at a mod's export; 0: Open-rFactor's only\r\n", b->game ? 1 : 0);
        if (b->glass[0]) o = put(out, cap, o, "Glass=%s ; the glass it wipes (rear: the rear window; else a glass mesh)\r\n", b->glass);
        if (b->delay > 0.0f) o = put(out, cap, o, "Delay=%.2f ; seconds it waits behind the others\r\n", b->delay);
        if (kind == WIPER_MODE_MESH) {
            if (b->instance[0]) o = put(out, cap, o, "Instance=%s ; the model's instance turned as this blade\r\n", b->instance);
            if (b->mesh[0] && b->nfaces > 0) {
                wiper_faces_text(b->face, b->nfaces, faces, sizeof(faces));
                o = put(out, cap, o, "Mesh=%s ; the mesh its faces are detached from\r\n", b->mesh);
                o = put(out, cap, o, "Faces=%s ; primitive:triangle of that mesh\r\n", faces);
            }
            if (wiper_blade_moved(b)) {
                o = put(out, cap, o, "Move=(%.4f, %.4f, %.4f) ; the piece moved (m, car space)\r\n", b->move[0], b->move[1], b->move[2]);
                o = put(out, cap, o, "Turn=(%.2f, %.2f, %.2f) ; the piece turned about its centre (degrees about x, y, z)\r\n", b->turn[0], b->turn[1], b->turn[2]);
                o = put(out, cap, o, "Centre=(%.4f, %.4f, %.4f) ; the piece's centre as the model holds it\r\n", b->centre[0], b->centre[1], b->centre[2]);
            }
        }
        o = put(out, cap, o, "Pivot=(%.4f, %.4f, %.4f) ; the turn's centre, car space (m: x left, y up, z back)\r\n", b->pivot[0], b->pivot[1], b->pivot[2]);
        o = put(out, cap, o, "Axis=(%.4f, %.4f, %.4f) ; the turn's axis\r\n", b->axis[0], b->axis[1], b->axis[2]);
        if (kind == WIPER_MODE_SHADER)
            o = put(out, cap, o, "Rest=(%.4f, %.4f, %.4f) ; the blade's way from the pivot at its first angle\r\n", b->rest[0], b->rest[1], b->rest[2]);
        o = put(out, cap, o, "Angles=(%.1f, %.1f) ; degrees: from the first to the second and back\r\n", b->angle[0], b->angle[1]);
        o = put(out, cap, o, "Rate=%.1f ; degrees a second%s\r\n", b->rate, kind == WIPER_MODE_SHADER ? " (0: the rain's period)" : "");
        o = put(out, cap, o, "Reach=(%.3f, %.3f) ; the wiped surface along the arm, from and to the pivot (m)\r\n", b->reach[0], b->reach[1]);
        o = put(out, cap, o, "Width=%.3f ; the wiped band either side of the blade's line (m)\r\n", b->width);
    }
    if (f->nglass > 0) {
        o = put(out, cap, o,
                "[Glass]\r\n"
                "; the glass the rain falls on, chosen a part at a time (MESH:PRIMITIVE: a mesh's faces of one material);\r\n"
                "; the parts not named here as the port finds them\r\n");
        for (k = 0; k < f->nglass && k < WIPER_GLASS_MAX; k++) {
            const WiperGlass *g = &f->glass[k];
            o = put(out, cap, o, "%s=%s:%d ; %s\r\n", g->on ? "On" : "Off", g->mesh, g->prim, g->on ? "given the rain" : "left dry");
        }
    }
    return o < cap ? o : 0;
}

/* (wf_mesh_eq's rule: no case; a folder written before one of them left out) */
static int glass_mesh_eq(const char *a, const char *b) {
    const char *x = a, *y = b, *s;
    for (s = a; *s; s++) {
        if (*s == '/' || *s == '\\') x = s + 1;
    }
    for (s = b; *s; s++) {
        if (*s == '/' || *s == '\\') y = s + 1;
    }
    if (strlen(x) != strlen(y)) return 0;
    return ieq_n(x, y, strlen(x));
}

int wiper_glass_find(const WiperFile *f, const char *mesh, int prim) {
    int k;
    if (!f || !mesh || !mesh[0]) return -1;
    for (k = 0; k < f->nglass && k < WIPER_GLASS_MAX; k++) {
        if (f->glass[k].prim == prim && glass_mesh_eq(f->glass[k].mesh, mesh)) return k;
    }
    return -1;
}

int wiper_glass_set(WiperFile *f, const char *mesh, int prim, int on) {
    int k = wiper_glass_find(f, mesh, prim);
    if (!mesh || !mesh[0] || prim < 0 || prim > 4095) return 0;
    if (on < 0) {
        if (k < 0) return 1;
        /* the entries after it moved up, the last cleared (a file compares whole: wipertool.c dirty) */
        memmove(&f->glass[k], &f->glass[k + 1], sizeof(WiperGlass) * (size_t)(f->nglass - k - 1));
        f->nglass--;
        memset(&f->glass[f->nglass], 0, sizeof(WiperGlass));
        return 1;
    }
    if (k < 0) {
        if (f->nglass >= WIPER_GLASS_MAX) return 0;
        k = f->nglass++;
        memset(&f->glass[k], 0, sizeof(WiperGlass));
        copy_str(f->glass[k].mesh, sizeof(f->glass[k].mesh), mesh, strlen(mesh));
        f->glass[k].prim = prim;
    }
    f->glass[k].on = on != 0;
    return 1;
}

void wiper_file_name(const char *gen_rel, char *out, size_t cap) {
    size_t o = 0;
    const char *s = gen_rel, *dot = strrchr(gen_rel, '.');
    while (*s == '\\' || *s == '/') s++;
    for (; *s && (!dot || s < dot) && o + 5 < cap; s++) {
        char c = *s;
        if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = '_';
        out[o++] = c;
    }
    if (cap) {
        out[o] = 0;
        if (o + 5 <= cap) memcpy(out + o, ".ini", 5);
    }
}

void wiper_modder_name(const char *gen_name, char *out, size_t cap) {
    const char *base = gen_name, *s, *dot;
    for (s = gen_name; *s; s++) {
        if (*s == '/' || *s == '\\') base = s + 1;
    }
    dot = strrchr(base, '.');
    snprintf(out, cap, "%.*s.wipers.ini", (int)(dot ? (size_t)(dot - base) : strlen(base)), base);
}

/* ---- the export's text edits ---- */

typedef struct TBuf {
    char *p;
    size_t n, cap;
    int bad;
} TBuf;

static void tb_put(TBuf *b, const char *s, size_t n) {
    /* a span whose end came before its start (a text the caller misread): refused, never copied */
    if (n > ((size_t)1 << 28)) b->bad = 1;
    if (b->bad) return;
    if (b->n + n + 1 > b->cap) {
        size_t c = b->cap ? b->cap : 4096;
        char *q;
        while (c < b->n + n + 1) c *= 2;
        q = realloc(b->p, c);
        if (!q) {
            b->bad = 1;
            return;
        }
        b->p = q;
        b->cap = c;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = 0;
}

static void tb_str(TBuf *b, const char *s) {
    tb_put(b, s, strlen(s));
}

static char *tb_end(TBuf *b, size_t *len) {
    if (b->bad) {
        free(b->p);
        return 0;
    }
    if (!b->p) tb_put(b, "", 0);
    if (len) *len = b->n;
    return b->p;
}

/* The line ending the text uses (CRLF when it has one). */
static const char *eol_of(const char *t, size_t n) {
    return memchr(t, '\r', n) ? "\r\n" : "\n";
}

/* A line's key (spaces skipped) is `key` (any case), followed by spaces and '='. */
static int line_key_is(const char *ls, const char *le, const char *key) {
    size_t k = strlen(key);
    while (ls < le && (*ls == ' ' || *ls == '\t')) ls++;
    if ((size_t)(le - ls) < k || !ieq_n(ls, key, k)) return 0;
    ls += k;
    while (ls < le && (*ls == ' ' || *ls == '\t')) ls++;
    return ls < le && *ls == '=';
}

char *wiper_cockpit_edit(const char *text, size_t n, const float angles[WIPER_GAME_BLADES][2], const float rates[WIPER_GAME_BLADES], int count,
                         size_t *len) {
    TBuf b = {0, 0, 0, 0};
    const char *p = text, *end = text + n, *eol = eol_of(text, n);
    char line[300];
    int done_a = 0, done_r = 0, k;
    char av[200] = "", rv[200] = "";
    size_t ao = 0, ro = 0;
    if (count < 1) count = 1;
    if (count > WIPER_GAME_BLADES) count = WIPER_GAME_BLADES;
    /* one pair per blade (left, "fight"): the rates' first value is never read (spec_retros_cockpit 5), given the same */
    for (k = 0; k < count; k++) {
        ao += (size_t)snprintf(av + ao, sizeof(av) - ao, "%s%.4f, %.4f", k ? ", " : "", angles[k][0], angles[k][1]);
        ro += (size_t)snprintf(rv + ro, sizeof(rv) - ro, "%s%.4f, %.4f", k ? ", " : "", rates[k], rates[k]);
    }
    while (p < end) {
        const char *le = p, *next;
        while (le < end && *le != '\n') le++;
        next = le < end ? le + 1 : le;
        if (line_key_is(p, le, "WiperAngles") && !done_a) {
            snprintf(line, sizeof(line), "WiperAngles=(%s) // Open-rFactor's wiper tool: radians, a pair per wiper (left, right)%s", av, eol);
            tb_str(&b, line);
            done_a = 1;
        } else if (line_key_is(p, le, "WiperRates") && !done_r) {
            snprintf(line, sizeof(line), "WiperRates=(%s) // Open-rFactor's wiper tool: radians a second, the second of each pair%s", rv, eol);
            tb_str(&b, line);
            done_r = 1;
        } else if (line_key_is(p, le, "WiperAngles") || line_key_is(p, le, "WiperRates")) {
            /* a second line of a key already written: left out */
        } else {
            tb_put(&b, p, (size_t)(next - p));
        }
        p = next;
    }
    if (!done_a || !done_r) {
        if (b.n && b.p[b.n - 1] != '\n') tb_str(&b, eol);
        tb_str(&b, eol);
        if (!done_a) {
            snprintf(line, sizeof(line), "WiperAngles=(%s) // Open-rFactor's wiper tool: radians, a pair per wiper (left, right)%s", av, eol);
            tb_str(&b, line);
        }
        if (!done_r) {
            snprintf(line, sizeof(line), "WiperRates=(%s) // Open-rFactor's wiper tool: radians a second, the second of each pair%s", rv, eol);
            tb_str(&b, line);
        }
    }
    return tb_end(&b, len);
}

/* The value of "Instance=NAME" on the line (spaces skipped; up to a space, a '{' or the end), 0 when not one. */
static int instance_line(const char *ls, const char *le, const char **vs, const char **ve) {
    while (ls < le && (*ls == ' ' || *ls == '\t')) ls++;
    if ((size_t)(le - ls) < 9 || !ieq_n(ls, "Instance", 8)) return 0;
    ls += 8;
    while (ls < le && (*ls == ' ' || *ls == '\t')) ls++;
    if (ls >= le || *ls != '=') return 0;
    ls++;
    while (ls < le && (*ls == ' ' || *ls == '\t')) ls++;
    *vs = ls;
    while (ls < le && *ls != ' ' && *ls != '\t' && *ls != '{' && *ls != '\r' && *ls != '\n') ls++;
    *ve = ls;
    return *ve > *vs;
}

char *wiper_gen_rename(const char *text, size_t n, const char *from, const char *to, size_t *len) {
    TBuf b = {0, 0, 0, 0};
    const char *p = text, *end = text + n;
    int done = 0;
    while (p < end) {
        const char *le = p, *next, *vs, *ve;
        while (le < end && *le != '\n') le++;
        next = le < end ? le + 1 : le;
        if (!done && instance_line(p, le, &vs, &ve) && (size_t)(ve - vs) == strlen(from) && ieq_n(vs, from, strlen(from))) {
            tb_put(&b, p, (size_t)(vs - p));
            tb_str(&b, to);
            tb_put(&b, ve, (size_t)(next - ve));
            done = 1;
        } else {
            tb_put(&b, p, (size_t)(next - p));
        }
        p = next;
    }
    if (!done) {
        free(b.p);
        return 0;
    }
    return tb_end(&b, len);
}

/* The value of "MeshFile=NAME" on the line: where it starts and ends. */
static int meshfile_at(const char *ls, const char *le, const char **vs, const char **ve) {
    const char *s;
    for (s = ls; s + 9 <= le; s++) {
        if (ieq_n(s, "MeshFile", 8) && (s == ls || s[-1] == ' ' || s[-1] == '\t')) {
            const char *q = s + 8;
            while (q < le && (*q == ' ' || *q == '\t')) q++;
            if (q >= le || *q != '=') continue;
            q++;
            while (q < le && (*q == ' ' || *q == '\t')) q++;
            *vs = q;
            while (q < le && *q != ' ' && *q != '\t' && *q != '\r' && *q != '\n') q++;
            *ve = q;
            return *ve > *vs;
        }
    }
    return 0;
}

/* The braces a line opens and closes (none after a "//"). */
static void line_braces(const char *ls, const char *le, int *open, int *close) {
    const char *s;
    *open = *close = 0;
    for (s = ls; s < le; s++) {
        if (s[0] == '/' && s + 1 < le && s[1] == '/') break;
        if (*s == '{') (*open)++;
        else if (*s == '}') (*close)++;
    }
}

/* The block of "Instance=name": from its line to past the line of the brace that closes it; 0 when there is none. */
static int block_span(const char *text, size_t n, const char *name, const char **from, const char **to) {
    const char *p = text, *end = text + n;
    int depth = 0, at = -1;
    *from = *to = 0;
    while (p < end) {
        const char *le = p, *next, *vs, *ve;
        int o, c;
        while (le < end && *le != '\n') le++;
        next = le < end ? le + 1 : le;
        if (at < 0 && instance_line(p, le, &vs, &ve) && (size_t)(ve - vs) == strlen(name) && ieq_n(vs, name, strlen(name))) {
            *from = p;
            at = depth;
        }
        line_braces(p, le, &o, &c);
        depth += o - c;
        if (at >= 0 && (o || c) && depth <= at && *from != p) {
            *to = next;
            return 1;
        }
        p = next;
    }
    return 0;
}

char *wiper_gen_meshfile(const char *text, size_t n, const char *from, const char *to, const char *inst, size_t *len) {
    TBuf b = {0, 0, 0, 0};
    const char *p = text, *end = text + n, *bs = text, *be = text + n;
    int done = 0;
    if (inst && inst[0] && !block_span(text, n, inst, &bs, &be)) return 0;
    while (p < end) {
        const char *le = p, *next, *vs, *ve;
        while (le < end && *le != '\n') le++;
        next = le < end ? le + 1 : le;
        if (p >= bs && p < be && meshfile_at(p, le, &vs, &ve) && (size_t)(ve - vs) == strlen(from) && ieq_n(vs, from, strlen(from))) {
            tb_put(&b, p, (size_t)(vs - p));
            tb_str(&b, to);
            tb_put(&b, ve, (size_t)(next - ve));
            done = 1;
        } else {
            tb_put(&b, p, (size_t)(next - p));
        }
        p = next;
    }
    if (!done) {
        free(b.p);
        return 0;
    }
    return tb_end(&b, len);
}

char *wiper_gen_wrap(const char *text, size_t n, const char *inst, const char *axis_name, const float orient[3], size_t *len) {
    TBuf b = {0, 0, 0, 0};
    const char *from, *to, *eol = eol_of(text, n);
    char head[400], tail[120];
    if (!block_span(text, n, inst, &from, &to)) return 0;
    snprintf(head, sizeof(head),
             "  // Open-rFactor's wiper tool: the game turns %s about the y axis of %s, posed along the wiper's axis%s"
             "  Instance=%s%s  {%s    Moveable=True%s    Orient=(%.5f, %.5f, %.5f)%s",
             inst, axis_name, eol, axis_name, eol, eol, eol, orient[0], orient[1], orient[2], eol);
    snprintf(tail, sizeof(tail), "%s  }%s", (to > text && to[-1] == '\n') ? "" : eol, eol);
    tb_put(&b, text, (size_t)(from - text));
    tb_str(&b, head);
    tb_put(&b, from, (size_t)(to - from));
    tb_str(&b, tail);
    tb_put(&b, to, (size_t)(text + n - to));
    return tb_end(&b, len);
}

char *wiper_gen_add(const char *text, size_t n, const char *anchor, const char *name, const char *mesh, float lod_in, float lod_out,
                    const char *axis_name, const float orient[3], size_t *len) {
    TBuf b = {0, 0, 0, 0};
    const char *p = text, *end = text + n, *eol = eol_of(text, n), *at = 0;
    char blk[1200];
    int depth = 0, found = 0;
    /* the anchor's MeshFile line; the blade goes into the car's root (SLOT<ID>, where the game looks for its wipers),
       after the block below the root that holds the anchor (after the anchor's line when the root holds it) */
    while (p < end && !at) {
        const char *le = p, *next, *vs, *ve;
        int o, c;
        while (le < end && *le != '\n') le++;
        next = le < end ? le + 1 : le;
        line_braces(p, le, &o, &c);
        if (!found && meshfile_at(p, le, &vs, &ve) && (size_t)(ve - vs) == strlen(anchor) && ieq_n(vs, anchor, strlen(anchor))) {
            found = 1;
            if (depth <= 1) at = next;
        }
        depth += o - c;
        if (found && !at && depth <= 1 && c) at = next;
        p = next;
    }
    if (!at) return 0;
    if (axis_name && axis_name[0])
        snprintf(blk, sizeof(blk),
                 "%s  // Open-rFactor's wiper tool: the blade %s, turned by the game about the y axis of %s%s"
                 "  Instance=%s%s  {%s    Moveable=True%s    Orient=(%.5f, %.5f, %.5f)%s"
                 "    Instance=%s%s    {%s      Moveable=True%s"
                 "      MeshFile=%s CollTarget=False HATTarget=False LODIn=(%.1f) LODOut=(%.1f) ShadowReceiver=True%s"
                 "    }%s  }%s",
                 (at > text && at[-1] == '\n') ? "" : eol, name, axis_name, eol, axis_name, eol, eol, eol, orient[0], orient[1], orient[2], eol,
                 name, eol, eol, eol, mesh, lod_in, lod_out, eol, eol, eol);
    else
        snprintf(blk, sizeof(blk),
                 "%s  // Open-rFactor's wiper tool: the blade %s%s"
                 "  Instance=%s%s  {%s    Moveable=True%s"
                 "    MeshFile=%s CollTarget=False HATTarget=False LODIn=(%.1f) LODOut=(%.1f) ShadowReceiver=True%s"
                 "  }%s",
                 (at > text && at[-1] == '\n') ? "" : eol, name, eol, name, eol, eol, eol, mesh, lod_in, lod_out, eol, eol);
    tb_put(&b, text, (size_t)(at - text));
    tb_str(&b, blk);
    tb_put(&b, at, (size_t)(end - at));
    return tb_end(&b, len);
}

void wiper_axis_orient(const float a[3], float orient[3], float rows[9]) {
    /* gmt_pose_rows with no roll: the y row (sx sy, cx, sx cy), the x row (cy, 0, -sy), the z row (sy cx, -sx, cy cx) */
    float n[3] = {a[0], a[1], a[2]}, h, cx, sx, cy, sy;
    unit3(n);
    h = sqrtf(n[0] * n[0] + n[2] * n[2]);
    cx = n[1];
    sx = h;
    if (h > 1e-6f) {
        sy = n[0] / h;
        cy = n[2] / h;
    } else {
        sy = 0.0f;
        cy = 1.0f;
    }
    orient[0] = atan2f(sx, cx);
    orient[1] = atan2f(sy, cy);
    orient[2] = 0.0f;
    rows[0] = cy, rows[1] = 0.0f, rows[2] = -sy;
    rows[3] = sx * sy, rows[4] = cx, rows[5] = sx * cy;
    rows[6] = sy * cx, rows[7] = -sx, rows[8] = cy * cx;
}
