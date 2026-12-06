/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "studio.h"

#include "common.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Behaviour notes: docs/specs/spec_replay.md section 9 (landmarks of the exe: sub_5430D0 / sub_545490 the block,
   sub_542510 / sub_544B70 a clip, sub_543150 / sub_5456A0 the undo images, sub_543810 the speeds, sub_545CF0 Split,
   sub_545D50 Copy, sub_545DE0 Delete, sub_545EB0 / sub_545FE0 Move, sub_5459A0 / sub_545A60 next / previous clip,
   sub_546110 to sub_5462E0 the bookmarks, sub_5429E0 the clip of a time, sub_542B70 / sub_542C00 the boundaries,
   sub_543CB0 / sub_543D60 / sub_543E30 placing, inserting, removing). Code written from the notes. */

typedef struct Bookmark {
    float t; /* from the clip's start */
    char name[64];
} Bookmark;

typedef struct Modifier {
    char name[256];
    uint32_t *param;
    int n;
} Modifier;

typedef struct Clip Clip;
struct Clip {
    int group, target;
    char cam_name[64];
    float in, out, src_in, src_out;
    Bookmark *bm;
    int bm_n;
    Modifier *mod;
    int mod_n;
    Clip *sub;
    int sub_n;
    int cam_id;
    uint8_t *cam_state;
    uint32_t cam_size;
    int dirty; /* +8: its thumbnail is to be made again */
    int thumb; /* the port's: its picture's place among the targets (race_studio_thumb), 0 none */
};

typedef struct Track {
    int type, layer;
    Clip *clip;
    int n;
} Track;

static struct {
    int active;
    double cur;
    float fps;
    int speed;
    int edited;
    Track *track;
    int ntrack;
    char **undo;
    int undo_n, undo_i;
} S = {0, 0, 0, STUDIO_PAUSE, 0, 0, 0, 0, 0, -1};

/* ---------- clips ---------- */

static void clip_free(Clip *c) {
    int i;
    for (i = 0; i < c->mod_n; i++) free(c->mod[i].param);
    for (i = 0; i < c->sub_n; i++) clip_free(&c->sub[i]);
    free(c->bm);
    free(c->mod);
    free(c->sub);
    free(c->cam_state);
    memset(c, 0, sizeof(*c));
}

/* A new clip (sub_5445A0, sub_544840): the active camera, no camera state. */
static void clip_init(Clip *c, const StudioCamera *cam) {
    memset(c, 0, sizeof(*c));
    if (cam) {
        c->group = cam->group;
        c->target = cam->target;
        str_copy(c->cam_name, sizeof(c->cam_name), cam->name);
    }
    c->cam_id = -1;
    c->dirty = 1;
}

/* A clip's copy (sub_5449F0): its times, camera group and target, effects, sub-clips and bookmarks; the camera's name is
   the active camera's (the constructor's), not the clip's. */
static void clip_clone(Clip *d, const Clip *s, const StudioCamera *cam) {
    int i;
    clip_init(d, cam);
    d->in = s->in;
    d->out = s->out;
    d->src_in = s->src_in;
    d->src_out = s->src_out;
    d->group = s->group;
    d->target = s->target;
    if (s->mod_n) {
        d->mod = xmalloc(sizeof(Modifier) * (size_t)s->mod_n);
        for (i = 0; i < s->mod_n; i++) {
            d->mod[i] = s->mod[i];
            d->mod[i].param = 0;
            if (s->mod[i].n) {
                d->mod[i].param = xmalloc(sizeof(uint32_t) * (size_t)s->mod[i].n);
                memcpy(d->mod[i].param, s->mod[i].param, sizeof(uint32_t) * (size_t)s->mod[i].n);
            }
        }
        d->mod_n = s->mod_n;
    }
    if (s->sub_n) {
        d->sub = xmalloc(sizeof(Clip) * (size_t)s->sub_n);
        for (i = 0; i < s->sub_n; i++) clip_clone(&d->sub[i], &s->sub[i], cam);
        d->sub_n = s->sub_n;
    }
    if (s->bm_n) {
        d->bm = xmalloc(sizeof(Bookmark) * (size_t)s->bm_n);
        memcpy(d->bm, s->bm, sizeof(Bookmark) * (size_t)s->bm_n);
        d->bm_n = s->bm_n;
    }
}

/* The whole clip moved by d (sub_542260): its times and its sub-clips'. */
static void clip_shift(Clip *c, float d) {
    int i;
    c->in += d;
    c->out += d;
    for (i = 0; i < c->sub_n; i++) clip_shift(&c->sub[i], d);
}

static int bm_at(const Clip *c, float t) {
    int i;
    for (i = 0; i < c->bm_n; i++) {
        if (fabsf(c->in + c->bm[i].t - t) < 0.1f) return i;
    }
    return -1;
}

/* A bookmark at t (sub_543510): named "n" (n = the clip's count + 1) when no name is given; none when one at that time
   has that name. */
static void bm_add(Clip *c, float t, const char *name) {
    char def[16];
    int at;
    if (!name || !name[0]) {
        snprintf(def, sizeof(def), "%d", c->bm_n + 1);
        name = def;
    }
    at = bm_at(c, t);
    if (at >= 0 && strcmp(c->bm[at].name, name) == 0) return;
    c->bm = xrealloc(c->bm, sizeof(Bookmark) * (size_t)(c->bm_n + 1));
    c->bm[c->bm_n].t = t - c->in;
    str_copy(c->bm[c->bm_n].name, sizeof(c->bm[c->bm_n].name), name);
    c->bm_n++;
    c->dirty = 1;
}

/* ---------- tracks ---------- */

static Track *type1(void) {
    int i;
    for (i = 0; i < S.ntrack; i++) {
        if (S.track[i].type == 1) return &S.track[i];
    }
    return 0;
}

static int clip_cmp(const void *a, const void *b) {
    const Clip *x = a, *y = b;
    return x->in < y->in ? -1 : x->in > y->in;
}

static float tr_start(const Track *tr) {
    return tr && tr->n ? tr->clip[0].in : 0.0f;
}

static float tr_end(const Track *tr) {
    return tr && tr->n ? tr->clip[tr->n - 1].out : 0.0f;
}

/* The clip of t (sub_5429E0): in <= t < out; with last, at the track's very end, the clip that ends last. */
static int clip_at(const Track *tr, float t, int last) {
    int i, best = -1;
    if (!tr) return -1;
    for (i = 0; i < tr->n; i++) {
        if (tr->clip[i].in <= t && tr->clip[i].out > t) return i;
    }
    if (last && fabsf(t - tr_end(tr)) == 0.0f) {
        for (i = 0; i < tr->n; i++) {
            if (best < 0 || tr->clip[best].out < tr->clip[i].out) best = i;
        }
        return best;
    }
    return -1;
}

/* The boundary after t (sub_542B70): the start of a clip after t, or the end of the clip of t; the track's end. */
static float next_boundary(const Track *tr, float t) {
    int i;
    for (i = 0; tr && i < tr->n; i++) {
        if (tr->clip[i].in > t) return tr->clip[i].in;
        if (tr->clip[i].out > t) return tr->clip[i].out;
    }
    return tr_end(tr);
}

/* The boundary before t (sub_542C00), from the last clip back. */
static float prev_boundary(const Track *tr, float t) {
    int i;
    for (i = tr ? tr->n - 1 : -1; i >= 0; i--) {
        if (tr->clip[i].out < t) return tr->clip[i].out;
        if (tr->clip[i].in < t) return tr->clip[i].in;
    }
    return tr_start(tr);
}

/* The clips that start at a or after move by d (sub_542DD0). */
static void tr_shift(Track *tr, float a, float d) {
    int i;
    for (i = 0; i < tr->n; i++) {
        if (tr->clip[i].in >= a) clip_shift(&tr->clip[i], d);
    }
}

/* [a ; b[ against a clip (sub_541930). */
static int overlaps(const Clip *c, float a, float b) {
    if (a >= c->in && a < c->out) return 1;
    if (b > c->in && b <= c->out) return 1;
    if (c->in >= a && b > c->in) return 1;
    return c->out > a && b >= c->out;
}

/* The clip placed at t (sub_543CB0): refused (and freed) when it would overlap another one. */
static int tr_place(Track *tr, float t, Clip *c) {
    float len = c->out - c->in;
    int i;
    for (i = 0; i < tr->n; i++) {
        if (overlaps(&tr->clip[i], t, t + len)) {
            clip_free(c);
            return 0;
        }
    }
    clip_shift(c, t - c->in);
    tr->clip = xrealloc(tr->clip, sizeof(Clip) * (size_t)(tr->n + 1));
    tr->clip[tr->n++] = *c;
    qsort(tr->clip, (size_t)tr->n, sizeof(Clip), clip_cmp);
    return 1;
}

/* The clip of t taken out (sub_543E30); the clips after it move back by its length. */
static int tr_remove(Track *tr, float t, Clip *out) {
    int i = clip_at(tr, t, 0);
    float in, len;
    if (i < 0) return 0;
    in = tr->clip[i].in;
    len = tr->clip[i].out - tr->clip[i].in;
    if (out) *out = tr->clip[i];
    else clip_free(&tr->clip[i]);
    memmove(&tr->clip[i], &tr->clip[i + 1], sizeof(Clip) * (size_t)(tr->n - i - 1));
    tr->n--;
    tr_shift(tr, in, -len);
    return 1;
}

/* A clip put in at t (sub_543D60): only at a boundary or out of every clip; the clips from t on move by its length. */
static int tr_insert(Track *tr, float t, Clip *c) {
    int i = clip_at(tr, t, 0);
    if (i >= 0 && tr->clip[i].in != t) {
        clip_free(c);
        return 0;
    }
    tr_shift(tr, t, c->out - c->in);
    return tr_place(tr, t, c);
}

static void tracks_free(void) {
    int i, k;
    for (i = 0; i < S.ntrack; i++) {
        for (k = 0; k < S.track[i].n; k++) clip_free(&S.track[i].clip[k]);
        free(S.track[i].clip);
    }
    free(S.track);
    S.track = 0;
    S.ntrack = 0;
}

static Track *track_add(int type, int layer) {
    S.track = xrealloc(S.track, sizeof(Track) * (size_t)(S.ntrack + 1));
    memset(&S.track[S.ntrack], 0, sizeof(Track));
    S.track[S.ntrack].type = type;
    S.track[S.ntrack].layer = layer;
    return &S.track[S.ntrack++];
}

/* ---------- the timeline ---------- */

void studio_set_speed(int s) {
    if (s >= STUDIO_RR8 && s <= STUDIO_FRAME) S.speed = s;
}

int studio_speed(void) {
    return S.speed;
}

float studio_fps(void) {
    return S.fps;
}

/* sub_5455C0: paused, no track, time 0. */
static void timeline_reset(void) {
    S.speed = STUDIO_PAUSE;
    tracks_free();
    S.cur = 0;
}

void studio_clear(void) {
    int i;
    timeline_reset();
    S.fps = 0;
    for (i = 0; i < S.undo_n; i++) free(S.undo[i]);
    free(S.undo);
    S.undo = 0;
    S.undo_n = 0;
    S.undo_i = -1;
    S.edited = 0;
}

void studio_set_active(int on) {
    S.active = on;
}

int studio_active(void) {
    return S.active;
}

double studio_time(void) {
    return S.cur;
}

void studio_range(double *start, double *end) {
    Track *tr = type1();
    if (start) *start = tr_start(tr);
    if (end) *end = tr_end(tr);
}

static double map_clip(const Clip *c, double t) {
    int i;
    /* The deepest sub-clip of t (sub_5422B0). */
    for (i = 0; i < c->sub_n; i++) {
        if (t >= c->sub[i].in && t <= c->sub[i].out) return map_clip(&c->sub[i], t);
    }
    if (c->out == c->in) return c->src_in;
    return (t - c->in) / (c->out - c->in) * (c->src_out - c->src_in) + c->src_in;
}

double studio_source(double t) {
    Track *tr = type1();
    int i;
    if (!tr || !tr->n) return t;
    /* sub_5434A0: the clip of t, the first before the timeline, the last after it. */
    i = clip_at(tr, (float)t, 1);
    if (i < 0) i = t < tr->clip[0].in ? 0 : tr->n - 1;
    return map_clip(&tr->clip[i], t);
}

int studio_seek(double t) {
    Track *tr = type1();
    if (!(tr_start(tr) <= t && t <= tr_end(tr))) return 0;
    S.cur = t;
    return 1;
}

int studio_clip_count(void) {
    Track *tr = type1();
    return tr ? tr->n : 0;
}

int studio_clip(int i, float *in, float *out) {
    Track *tr = type1();
    if (!tr || i < 0 || i >= tr->n) return 0;
    if (in) *in = tr->clip[i].in;
    if (out) *out = tr->clip[i].out;
    return 1;
}

int studio_current_clip(void) {
    return clip_at(type1(), (float)S.cur, 1);
}

int studio_clip_thumb(int i) {
    Track *tr = type1();
    return tr && i >= 0 && i < tr->n ? tr->clip[i].thumb : 0;
}

void studio_clip_set_thumb(int i, int id) {
    Track *tr = type1();
    if (tr && i >= 0 && i < tr->n) tr->clip[i].thumb = id;
}

int studio_clip_cam(int i, StudioCamera *out) {
    Track *tr = type1();
    if (!tr || i < 0 || i >= tr->n || !out) return 0;
    memset(out, 0, sizeof(*out));
    out->group = tr->clip[i].group;
    out->target = tr->clip[i].target;
    str_copy(out->name, sizeof(out->name), tr->clip[i].cam_name);
    return 1;
}

int studio_clip_take_dirty(int i) {
    Track *tr = type1();
    int d;
    if (!tr || i < 0 || i >= tr->n) return 0;
    d = tr->clip[i].dirty;
    tr->clip[i].dirty = 0;
    return d;
}

int studio_clip_camera(StudioCamera *out) {
    Track *tr = type1();
    int i = clip_at(tr, (float)S.cur, 1);
    if (i < 0) return 0;
    out->group = tr->clip[i].group;
    out->target = tr->clip[i].target;
    str_copy(out->name, sizeof(out->name), tr->clip[i].cam_name);
    return 1;
}

int studio_edited(void) {
    return S.edited;
}

void studio_set_edited(int on) {
    S.edited = on;
}

/* ---------- undo images: the game's text blocks (spec_replay 9.5) ---------- */

typedef struct Text {
    char *p;
    size_t n, cap;
} Text;

static void tx(Text *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

static void tx(Text *t, const char *fmt, ...) {
    va_list ap;
    int k;
    if (t->cap - t->n < 512) {
        t->cap = t->cap ? t->cap * 2 : 4096;
        t->p = xrealloc(t->p, t->cap);
    }
    va_start(ap, fmt);
    k = vsnprintf(t->p + t->n, t->cap - t->n, fmt, ap);
    va_end(ap);
    if (k > 0) t->n += (size_t)k < t->cap - t->n ? (size_t)k : t->cap - t->n - 1;
}

static void tx_clip(Text *t, const Clip *c) {
    int i;
    tx(t, "RFREPLAYCLIP\n{\n");
    tx(t, "CameraGroup=(%d)\n", c->group);
    tx(t, "CameraName=%s\n", c->cam_name);
    tx(t, "CameraTarget=(%d)\n", c->target);
    tx(t, "InOutTime=(%f,%f)\n", c->in, c->out);
    tx(t, "SourceInOutTime=(%f,%f)\n", c->src_in, c->src_out);
    for (i = 0; i < c->bm_n; i++) {
        /* The time written absolute: the clip's start + the bookmark's. */
        tx(t, "RFBOOKMARK\n{\nTime=(%f)\nName=%s\n}\n", c->in + c->bm[i].t, c->bm[i].name);
    }
    for (i = 0; i < c->mod_n; i++) tx(t, "RFMODIFIER\n{\nFullName=%s\n}\n", c->mod[i].name);
    for (i = 0; i < c->sub_n; i++) tx_clip(t, &c->sub[i]);
    tx(t, "}\n");
}

static char *image_of(void) {
    Text t = {0, 0, 0};
    int i, k;
    tx(&t, "RFTIMELINE\n{\nCurrentTime=(%f)\nFramesPerSecond=(%f)\n", S.cur, S.fps);
    for (i = 0; i < S.ntrack; i++) {
        tx(&t, "RFTRACK\n{\n");
        for (k = 0; k < S.track[i].n; k++) tx_clip(&t, &S.track[i].clip[k]);
        tx(&t, "}\n");
    }
    tx(&t, "}\n");
    return t.p;
}

/* sub_53FDB0: the index moves on, the images after it go, this one is added. */
static void snapshot(void) {
    int i;
    S.undo_i++;
    for (i = S.undo_i; i < S.undo_n; i++) free(S.undo[i]);
    if (S.undo_n > S.undo_i) S.undo_n = S.undo_i;
    S.undo = xrealloc(S.undo, sizeof(char *) * (size_t)(S.undo_n + 1));
    S.undo[S.undo_n++] = image_of();
}

typedef struct Lines {
    const char *p;
} Lines;

static int next_line(Lines *l, char *out, size_t cap) {
    size_t n = 0;
    if (!l->p || !*l->p) return 0;
    while (*l->p && *l->p != '\n') {
        if (n + 1 < cap) out[n++] = *l->p;
        l->p++;
    }
    if (*l->p == '\n') l->p++;
    out[n] = 0;
    return 1;
}

static int key_floats(const char *line, const char *key, float *v, int n) {
    size_t k = strlen(key);
    const char *p;
    int i;
    if (strncasecmp(line, key, k) != 0 || line[k] != '=') return 0;
    p = strchr(line + k, '(');
    if (!p) return 0;
    p++;
    for (i = 0; i < n; i++) {
        char *e;
        v[i] = strtof(p, &e);
        if (e == p) return 0;
        p = e;
        while (*p == ',' || *p == ' ') p++;
    }
    return 1;
}

static int key_text(const char *line, const char *key, char *out, size_t cap) {
    size_t k = strlen(key);
    if (strncasecmp(line, key, k) != 0 || line[k] != '=') return 0;
    str_copy(out, cap, line + k + 1);
    return 1;
}

static void read_clip_text(Lines *l, Clip *c);

static void read_clip_text(Lines *l, Clip *c) {
    char line[768];
    while (next_line(l, line, sizeof(line))) {
        float v[2];
        if (strstr(line, "}")) break;
        if (strstr(line, "RFMODIFIER")) {
            while (next_line(l, line, sizeof(line))) {
                char name[256];
                if (strstr(line, "}")) break;
                if (key_text(line, "FullName", name, sizeof(name))) {
                    /* The effect made again by its name, with its default values (sub_53F280). */
                    c->mod = xrealloc(c->mod, sizeof(Modifier) * (size_t)(c->mod_n + 1));
                    memset(&c->mod[c->mod_n], 0, sizeof(Modifier));
                    str_copy(c->mod[c->mod_n].name, sizeof(c->mod[c->mod_n].name), name);
                    c->mod_n++;
                }
            }
        } else if (strstr(line, "RFBOOKMARK")) {
            float t = -1.0f;
            char name[64] = "";
            while (next_line(l, line, sizeof(line))) {
                if (strstr(line, "}")) break;
                key_floats(line, "Time", &t, 1);
                key_text(line, "Name", name, sizeof(name));
            }
            bm_add(c, t, name);
        } else if (strstr(line, "RFREPLAYCLIP")) {
            Clip sc;
            clip_init(&sc, 0);
            sc.group = c->group;
            sc.target = c->target;
            read_clip_text(l, &sc);
            c->sub = xrealloc(c->sub, sizeof(Clip) * (size_t)(c->sub_n + 1));
            c->sub[c->sub_n++] = sc;
        }
        if (key_floats(line, "CameraGroup", v, 1)) c->group = file_ftoi(v[0]);
        key_text(line, "CameraName", c->cam_name, sizeof(c->cam_name));
        if (key_floats(line, "CameraTarget", v, 1)) c->target = file_ftoi(v[0]);
        /* INOUTTIME looked for in capitals: the keys are compared without case. */
        if (key_floats(line, "INOUTTIME", v, 2)) {
            c->in = v[0];
            c->out = v[1];
        }
        if (key_floats(line, "SourceInOutTime", v, 2)) {
            c->src_in = v[0];
            c->src_out = v[1];
        }
    }
}

/* sub_53F4C0 / sub_5456A0: the image read back; every track is made again as type 1, layer 0. */
static void restore(const char *img, const StudioCamera *cam) {
    Lines l = {img};
    char line[768];
    timeline_reset();
    while (next_line(&l, line, sizeof(line))) {
        float v;
        if (strstr(line, "RFTRACK")) {
            Track *tr = track_add(1, 0);
            while (next_line(&l, line, sizeof(line))) {
                if (strstr(line, "}")) break;
                if (strstr(line, "RFREPLAYCLIP")) {
                    Clip c;
                    clip_init(&c, cam);
                    read_clip_text(&l, &c);
                    tr_place(tr, c.in, &c);
                }
            }
            continue;
        }
        if (key_floats(line, "CurrentTime", &v, 1)) S.cur = v;
        if (key_floats(line, "FramesPerSecond", &v, 1)) S.fps = v;
    }
}

int studio_undo(void) {
    if (S.undo_i <= 0) return 0;
    S.undo_i--;
    restore(S.undo[S.undo_i], 0);
    return 1;
}

int studio_redo(void) {
    if (S.undo_i + 1 >= S.undo_n) return 0;
    S.undo_i++;
    restore(S.undo[S.undo_i], 0);
    return 1;
}

/* ---------- the .Vcr block (spec_replay 9.4) ---------- */

static int rd_bytes(StudioIO *io, void *out, size_t n) {
    return io->read(io->ctx, out, n);
}

static uint32_t rd_u32(StudioIO *io, int *ok) {
    uint8_t b[4];
    if (!rd_bytes(io, b, 4)) {
        *ok = 0;
        return 0;
    }
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

static float rd_f(StudioIO *io, int *ok) {
    uint32_t u = rd_u32(io, ok);
    float f;
    memcpy(&f, &u, 4);
    return f;
}

static int rd_str(StudioIO *io, char *out, size_t cap, int *ok) {
    uint32_t n = rd_u32(io, ok), i;
    if (!*ok || n > 65536) {
        *ok = 0;
        return 0;
    }
    for (i = 0; i < n; i++) {
        char c;
        if (!rd_bytes(io, &c, 1)) {
            *ok = 0;
            return 0;
        }
        if (i + 1 < cap) out[i] = c;
    }
    if (cap) out[n < cap ? n : cap - 1] = 0;
    return 1;
}

static int read_clip_bin(StudioIO *io, Clip *c, int depth) {
    int ok = 1;
    uint32_t n, i;
    c->group = (int)rd_u32(io, &ok);
    rd_str(io, c->cam_name, sizeof(c->cam_name), &ok);
    c->target = (int)rd_u32(io, &ok);
    c->in = rd_f(io, &ok);
    c->out = rd_f(io, &ok);
    c->src_in = rd_f(io, &ok);
    c->src_out = rd_f(io, &ok);
    n = rd_u32(io, &ok);
    if (!ok || n > 100000) return 0;
    for (i = 0; i < n && ok; i++) {
        Bookmark b;
        b.t = rd_f(io, &ok);
        rd_str(io, b.name, sizeof(b.name), &ok);
        c->bm = xrealloc(c->bm, sizeof(Bookmark) * (size_t)(c->bm_n + 1));
        c->bm[c->bm_n++] = b;
    }
    n = rd_u32(io, &ok);
    if (!ok || n > 10000) return 0;
    for (i = 0; i < n && ok; i++) {
        Modifier m;
        uint32_t k, j;
        memset(&m, 0, sizeof(m));
        rd_str(io, m.name, sizeof(m.name), &ok);
        k = rd_u32(io, &ok);
        if (!ok || k > 65536) return 0;
        if (k) m.param = xmalloc(sizeof(uint32_t) * k);
        for (j = 0; j < k && ok; j++) m.param[j] = rd_u32(io, &ok);
        m.n = (int)k;
        c->mod = xrealloc(c->mod, sizeof(Modifier) * (size_t)(c->mod_n + 1));
        c->mod[c->mod_n++] = m;
    }
    n = rd_u32(io, &ok);
    if (!ok || n > 10000 || depth > 16) return 0;
    for (i = 0; i < n && ok; i++) {
        Clip s;
        clip_init(&s, 0);
        ok = read_clip_bin(io, &s, depth + 1);
        c->sub = xrealloc(c->sub, sizeof(Clip) * (size_t)(c->sub_n + 1));
        c->sub[c->sub_n++] = s;
    }
    c->cam_id = (int)rd_u32(io, &ok);
    c->cam_size = rd_u32(io, &ok);
    if (!ok || c->cam_size > (1u << 24)) return 0;
    if (c->cam_size) {
        c->cam_state = xmalloc(c->cam_size);
        ok = rd_bytes(io, c->cam_state, c->cam_size);
    }
    return ok;
}

int studio_read(StudioIO *io) {
    int ok = 1;
    uint32_t nt, i;
    studio_clear();
    S.cur = rd_f(io, &ok);
    S.fps = rd_f(io, &ok);
    nt = rd_u32(io, &ok);
    if (!ok || nt > 1000) return 0;
    for (i = 0; i < nt && ok; i++) {
        int type = (int)rd_u32(io, &ok), layer = (int)rd_u32(io, &ok);
        uint32_t n = rd_u32(io, &ok), k;
        Track *tr;
        if (!ok || n > 100000) return 0;
        tr = track_add(type, layer);
        for (k = 0; k < n && ok; k++) {
            Clip c;
            clip_init(&c, 0);
            ok = read_clip_bin(io, &c, 0);
            /* sub_545290: each clip placed at its start (refused when it overlaps). */
            if (ok) {
                tr_place(tr, c.in, &c);
                tr = &S.track[S.ntrack - 1];
            } else {
                clip_free(&c);
            }
        }
    }
    if (ok) snapshot();
    return ok;
}

static void wr_u32(StudioIO *io, uint32_t v) {
    uint8_t b[4];
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
    b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 24);
    io->write(io->ctx, b, 4);
}

static void wr_f(StudioIO *io, float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    wr_u32(io, u);
}

static void wr_str(StudioIO *io, const char *s) {
    wr_u32(io, (uint32_t)strlen(s));
    io->write(io->ctx, s, strlen(s));
}

static void write_clip_bin(StudioIO *io, const Clip *c) {
    int i, k;
    wr_u32(io, (uint32_t)c->group);
    wr_str(io, c->cam_name);
    wr_u32(io, (uint32_t)c->target);
    wr_f(io, c->in);
    wr_f(io, c->out);
    wr_f(io, c->src_in);
    wr_f(io, c->src_out);
    wr_u32(io, (uint32_t)c->bm_n);
    for (i = 0; i < c->bm_n; i++) {
        wr_f(io, c->bm[i].t);
        wr_str(io, c->bm[i].name);
    }
    wr_u32(io, (uint32_t)c->mod_n);
    for (i = 0; i < c->mod_n; i++) {
        wr_str(io, c->mod[i].name);
        wr_u32(io, (uint32_t)c->mod[i].n);
        for (k = 0; k < c->mod[i].n; k++) wr_u32(io, c->mod[i].param[k]);
    }
    wr_u32(io, (uint32_t)c->sub_n);
    for (i = 0; i < c->sub_n; i++) write_clip_bin(io, &c->sub[i]);
    wr_u32(io, (uint32_t)c->cam_id);
    wr_u32(io, c->cam_size);
    if (c->cam_size) io->write(io->ctx, c->cam_state, c->cam_size);
}

void studio_write(StudioIO *io) {
    int i, k;
    wr_f(io, (float)S.cur);
    wr_f(io, S.fps);
    wr_u32(io, (uint32_t)S.ntrack);
    for (i = 0; i < S.ntrack; i++) {
        wr_u32(io, (uint32_t)S.track[i].type);
        wr_u32(io, (uint32_t)S.track[i].layer);
        wr_u32(io, (uint32_t)S.track[i].n);
        for (k = 0; k < S.track[i].n; k++) write_clip_bin(io, &S.track[i].clip[k]);
    }
}

int studio_windows(float *win, int cap, float *min_src, float *max_src) {
    Track *tr = type1();
    int i, n = 0;
    if (!S.active || !tr || !tr->n) return 0;
    *min_src = 3.4028235e38f;
    *max_src = -3.4028235e38f;
    for (i = 0; i < tr->n; i++) {
        if (*min_src > tr->clip[i].src_in) *min_src = tr->clip[i].src_in;
        if (*max_src < tr->clip[i].src_out) *max_src = tr->clip[i].src_out;
        if (n < cap) {
            win[2 * n] = tr->clip[i].src_in - 3.0f;
            win[2 * n + 1] = tr->clip[i].src_out + 3.0f;
            n++;
        }
    }
    return n;
}

/* ---------- playback ---------- */

double studio_frame(double dt, double rec_start, double rec_end, const StudioCamera *cam, int wrap, int paused) {
    Track *tr = type1();
    double a, b;
    if (!tr) {
        /* sub_5455E0: a track of type 1 with one clip of the whole replay placed at 0, the active camera; at its start;
           an undo image. */
        Clip c;
        timeline_reset();
        tr = track_add(1, 0);
        clip_init(&c, cam);
        c.in = c.src_in = (float)rec_start;
        c.out = c.src_out = (float)rec_end;
        tr_place(tr, 0.0f, &c);
        S.cur = tr_start(type1());
        snapshot();
        tr = type1();
    }
    if (!paused) {
        static const double k_speed[9] = {-8.0, -4.0, -1.0, -0.125, 0.0, 1.0, 0.125, 4.0, 8.0};
        if (S.speed == STUDIO_FRAME) S.cur += S.fps > 0 ? 1.0 / S.fps : 0.0;
        else S.cur += k_speed[S.speed] * dt;
        a = tr_start(tr);
        b = tr_end(tr);
        if (S.cur < a) {
            if (wrap && S.active) S.cur = b;
            else {
                S.cur = a;
                S.speed = STUDIO_PAUSE;
            }
        }
        if (S.cur > b) {
            if (wrap && S.active) S.cur = a;
            else {
                S.cur = b;
                S.speed = STUDIO_PAUSE;
            }
        }
    }
    return studio_source(S.cur);
}

void studio_camera_changed(const StudioCamera *cam) {
    Track *tr = type1();
    int i = clip_at(tr, (float)S.cur, 1);
    Clip *c;
    if (i < 0 || !cam) return;
    c = &tr->clip[i];
    if (c->group == cam->group && strcmp(c->cam_name, cam->name) == 0 && c->target == cam->target) return;
    c->group = cam->group;
    str_copy(c->cam_name, sizeof(c->cam_name), cam->name);
    c->target = cam->target;
    c->dirty = 1;
    snapshot();
}

/* ---------- edits (spec_replay 9.7) ---------- */

int studio_split(const StudioCamera *cam) {
    Track *tr = type1();
    float t = (float)S.cur, rel;
    int i, k, out;
    Clip *c, cp;
    S.edited = 1;
    if (!tr) return 0;
    i = clip_at(tr, t, 0);
    if (i < 0 || tr->clip[i].in == t) return 0;
    c = &tr->clip[i];
    clip_clone(&cp, c, cam);
    rel = t - c->in;
    /* The bookmarks after t go to the second part, from its start; those up to t stay. */
    for (k = 0, out = 0; k < c->bm_n; k++) {
        if (rel >= c->bm[k].t) c->bm[out++] = c->bm[k];
    }
    c->bm_n = out;
    for (k = 0, out = 0; k < cp.bm_n; k++) {
        if (rel < cp.bm[k].t) {
            cp.bm[out] = cp.bm[k];
            cp.bm[out++].t -= rel;
        }
    }
    cp.bm_n = out;
    /* Literal: the source bounds take the timeline's time. */
    cp.in = t;
    cp.src_in = t;
    cp.out = c->out;
    cp.src_out = c->src_out;
    c->out = t;
    c->src_out = t;
    c->dirty = cp.dirty = 1;
    tr_place(tr, cp.in, &cp);
    snapshot();
    return 1;
}

int studio_copy(const StudioCamera *cam) {
    Track *tr = type1();
    float t = (float)S.cur;
    int i;
    Clip cp;
    S.edited = 1;
    if (!tr) return 0;
    i = clip_at(tr, t, 1);
    if (i < 0) return 0;
    clip_clone(&cp, &tr->clip[i], cam);
    tr_insert(tr, next_boundary(tr, t), &cp);
    snapshot();
    return 1;
}

int studio_delete(void) {
    Track *tr = type1();
    float t = (float)S.cur, len, b, nt;
    int i;
    S.edited = 1;
    if (!tr) return 0;
    i = clip_at(tr, t, 1);
    if (i < 0) return 0;
    len = tr->clip[i].out - tr->clip[i].in;
    b = tr_end(tr) - len;
    nt = t < b ? t : b;
    if (!tr_remove(tr, t, 0)) return 0;
    studio_seek(nt);
    snapshot();
    return 1;
}

int studio_move(int right) {
    Track *tr = type1();
    float t = (float)S.cur, off = 0, at;
    int i;
    Clip c;
    S.edited = 1;
    if (!tr) return 0;
    i = clip_at(tr, t, 1);
    if (i < 0) return 0;
    if (t != tr->clip[i].in) {
        off = t - tr->clip[i].in;
        studio_seek(prev_boundary(tr, t));
        t = (float)S.cur;
    }
    if (!tr_remove(tr, t, &c)) return 1;
    at = right ? next_boundary(tr, t) : prev_boundary(tr, t);
    tr_insert(tr, at, &c);
    studio_seek(at + off);
    snapshot();
    return 1;
}

void studio_next_clip(int forward) {
    Track *tr = type1();
    int times = 0, s = S.speed;
    if (!tr) return;
    if (forward) times = s == STUDIO_RR4 ? 2 : (s == STUDIO_PAUSE || s == STUDIO_PLAY || s == STUDIO_FF4) ? 1 : 0;
    else times = (s == STUDIO_RR4 || s == STUDIO_PAUSE) ? 1 : (s == STUDIO_PLAY || s == STUDIO_FF4) ? 2 : 0;
    while (times-- > 0) studio_seek(forward ? next_boundary(tr, (float)S.cur) : prev_boundary(tr, (float)S.cur));
}

void studio_bookmark_add(void) {
    Track *tr = type1();
    int i;
    S.edited = 1;
    if (!tr) return;
    i = clip_at(tr, (float)S.cur, 1);
    if (i < 0) return;
    bm_add(&tr->clip[i], (float)S.cur, 0);
    snapshot();
}

void studio_bookmark_remove(void) {
    Track *tr = type1();
    int i, k, out;
    Clip *c;
    S.edited = 1;
    if (!tr) return;
    i = clip_at(tr, (float)S.cur, 1);
    if (i < 0) return;
    c = &tr->clip[i];
    for (k = 0, out = 0; k < c->bm_n; k++) {
        if (fabsf(c->in + c->bm[k].t - (float)S.cur) >= 0.1f) c->bm[out++] = c->bm[k];
    }
    if (out != c->bm_n) c->dirty = 1;
    c->bm_n = out;
    snapshot();
}

void studio_bookmark_remove_all(void) {
    int i, k;
    S.edited = 1;
    for (i = 0; i < S.ntrack; i++) {
        if (S.track[i].type != 1) continue;
        for (k = 0; k < S.track[i].n; k++) {
            Clip *c = &S.track[i].clip[k];
            if (c->bm_n) c->dirty = 1;
            c->bm_n = 0;
            snapshot();
        }
    }
}

void studio_bookmark_next(int forward) {
    Track *tr = type1();
    float t = (float)S.cur, res;
    int i, k;
    if (forward) S.edited = 1;
    if (!tr || !tr->n) return;
    if (forward) {
        /* sub_542E30: the first bookmark past t + 0.1 in the clip of t and the clips after it; else the end. */
        i = clip_at(tr, t, 0);
        res = tr_end(tr);
        while (i >= 0) {
            float best = tr->clip[i].out;
            for (k = 0; k < tr->clip[i].bm_n; k++) {
                float bt = tr->clip[i].in + tr->clip[i].bm[k].t;
                if (t + 0.1f < bt && best > bt) best = bt;
            }
            if (best < tr->clip[i].out) {
                res = best;
                break;
            }
            i = clip_at(tr, tr->clip[i].out, 0);
        }
    } else {
        /* sub_542F10: the last bookmark before t - 0.1, from the clip of t (or the last) back; else the start. */
        i = clip_at(tr, t, 0);
        if (i < 0) i = tr->n - 1;
        res = tr_start(tr);
        while (i >= 0) {
            float best = -1.0f;
            for (k = 0; k < tr->clip[i].bm_n; k++) {
                float bt = tr->clip[i].in + tr->clip[i].bm[k].t;
                if (t - 0.1f > bt && best < bt) best = bt;
            }
            if (best > -1.0f) {
                res = best;
                break;
            }
            i = clip_at(tr, tr->clip[i].in - 0.001f, 0);
        }
    }
    studio_seek(res);
}

int studio_debug_line(char *out, size_t cap) {
    Track *tr = type1();
    int n = snprintf(out, cap, "studio: active %d t %.3f speed %d clips %d undo %d/%d edited %d", S.active, S.cur, S.speed,
                     tr ? tr->n : 0, S.undo_i, S.undo_n, S.edited);
    int i;
    for (i = 0; tr && i < tr->n && n > 0 && (size_t)n < cap; i++) {
        n += snprintf(out + n, cap - (size_t)n, " [%.2f %.2f > %.2f %.2f %d %s %d bm %d]", tr->clip[i].in, tr->clip[i].out,
                      tr->clip[i].src_in, tr->clip[i].src_out, tr->clip[i].group, tr->clip[i].cam_name, tr->clip[i].target,
                      tr->clip[i].bm_n);
    }
    return 1;
}
