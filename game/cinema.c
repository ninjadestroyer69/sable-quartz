/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The game's cinematic scripts and its walk along the grid (cinema.h; spec_mods_seuls 1 to 4 and 6). Own code after the
   behaviour read in the exe. */
#include "cinema.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "common.h"
#include "fsutil.h"
#include "simmath.h"

static CinemaHost g_h;

/* ---------- The game's text tree (sub_60D110, sub_60D3E0, sub_60DA80, sub_60D920, sub_60D3A0) ----------
   Elements end at a line's end (its CR and LF swallowed) or at a brace outside a // comment; a brace met before anything
   visible is an element of its own. Each element is trimmed (leading blanks, from // on, trailing blanks) and an empty one
   skipped. "{" makes the next elements children of the node made last at this level, "}" goes back up; otherwise
   key=value (cut at the first =, both trimmed) or a key alone, added after the parent's last child. Elements are at
   most 511 characters (the game's buffer of 512). */
typedef struct CNode {
    char *name, *value;
    int child, last, next;
} CNode;

static CNode *g_node;
static int g_node_n, g_node_cap;
static char g_file[PATH_CAP];

static void tree_free(void) {
    int i;
    for (i = 0; i < g_node_n; i++) {
        free(g_node[i].name);
        free(g_node[i].value);
    }
    free(g_node);
    g_node = 0;
    g_node_n = g_node_cap = 0;
}

static char *dup_text(const char *s) {
    size_t n = strlen(s) + 1;
    char *d = malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

/* Node 0 is the root. */
static int node_add(int parent, const char *name, const char *value) {
    CNode *n;
    if (g_node_n == g_node_cap) {
        int cap = g_node_cap ? g_node_cap * 2 : 64;
        CNode *z = realloc(g_node, (size_t)cap * sizeof(CNode));
        if (!z) return -1;
        g_node = z;
        g_node_cap = cap;
    }
    n = &g_node[g_node_n];
    n->name = dup_text(name);
    n->value = value && value[0] ? dup_text(value) : 0;
    n->child = n->last = n->next = -1;
    if (parent >= 0) {
        CNode *p = &g_node[parent];
        if (p->last >= 0) g_node[p->last].next = g_node_n;
        else p->child = g_node_n;
        p->last = g_node_n;
    }
    return g_node_n++;
}

/* One element from the text at *pos; 0 at the end of the text with nothing read. */
static int tree_element(const char *s, size_t len, size_t *pos, char *out) {
    size_t n = 0;
    int comment = 0, seen = 0;
    while (*pos < len) {
        char c = s[*pos];
        if (c == '\n' || c == '\r') {
            while (*pos < len && (s[*pos] == '\n' || s[*pos] == '\r') && n < 511) out[n++] = s[(*pos)++];
            break;
        }
        if (c == '/' && *pos + 1 < len && s[*pos + 1] == '/') comment = 1;
        if ((c == '{' || c == '}') && !comment) {
            if (!seen) out[n++] = s[(*pos)++];
            break;
        }
        if (!comment && (unsigned char)c > 0x20) seen = 1;
        out[n++] = c;
        (*pos)++;
        if (n >= 511) break;
    }
    out[n] = 0;
    return n != 0;
}

static int trim_element(char *s) {
    char *p = s, *c;
    size_t n;
    while (*p && (unsigned char)*p <= 0x20) p++;
    memmove(s, p, strlen(p) + 1);
    c = strstr(s, "//");
    if (c) *c = 0;
    n = strlen(s);
    while (n > 0 && (unsigned char)s[n - 1] <= 0x20) s[--n] = 0;
    return n != 0;
}

static void tree_level(const char *s, size_t len, size_t *pos, int parent) {
    char el[512];
    int made = -1;
    while (tree_element(s, len, pos, el)) {
        if (!trim_element(el)) continue;
        if (el[0] == '{') {
            tree_level(s, len, pos, made >= 0 ? made : 0);
        } else if (el[0] == '}') {
            return;
        } else {
            char *eq = strchr(el, '=');
            if (eq) {
                *eq = 0;
                trim_element(el);
                trim_element(eq + 1);
                made = node_add(parent, el, eq + 1);
            } else {
                made = node_add(parent, el, 0);
            }
        }
    }
}

static int tree_read(const char *path) {
    uint8_t *data = 0;
    size_t size = 0, pos = 0;
    tree_free();
    if (node_add(-1, "", 0) != 0) return 0;
    if (!read_file(path, &data, &size) || !data) {
        free(data);
        return 0;
    }
    tree_level((const char *)data, size, &pos, 0);
    free(data);
    return 1;
}

static int child_named(int node, const char *name) {
    int c;
    if (node < 0 || node >= g_node_n) return -1;
    for (c = g_node[node].child; c >= 0; c = g_node[c].next) {
        if (strcasecmp(name, g_node[c].name) == 0) return c;
    }
    return -1;
}

static const char *value_of(int node) {
    return node >= 0 && g_node[node].value ? g_node[node].value : "";
}

/* ---------- The walk along the grid (sub_55B580 to sub_55BAF0; spec 6) ---------- */
#define WALK_POINTS 109
typedef struct Walk {
    int begun, fresh, ended, stage, saved_cam, cam, g, car, k, showing;
    float timer, clock, vmax, fov_a;
    /* The TrackingCam GRIDWALK_CAM: path (world), cumulative lengths, parameter, MovementRate, look, snap flag, Fov. */
    float pt[WALK_POINTS][3], len[WALK_POINTS];
    int npt;
    float t, rate, eye[3], look[2], fov[2];
    int snap;
} Walk;
static Walk g_walk;

/* sub_55B580: the walk's state back to its start, its camera gone. */
static void walk_reset(void) {
    g_walk.begun = 0;
    g_walk.fresh = 1;
    g_walk.ended = 0;
    g_walk.stage = 0;
    g_walk.saved_cam = 0;
    g_walk.cam = 0;
    g_walk.g = -1;
    g_walk.car = 0;
    g_walk.k = 0;
    g_walk.timer = 2.0f;
    g_walk.clock = 0;
    g_walk.vmax = 3.25f;
    g_walk.fov_a = 90.0f;
    g_walk.showing = 0;
}

static float dist3c(const float *a, const float *b) {
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}

/* The TrackingCam path (spec_cameras 3.4): from P1 (t = 0) to P(m-2) (t = length), chord i carrying the uniform
   Catmull-Rom piece on P_i .. P_i+3. */
static void walk_point(float t, float out[3]) {
    int m = g_walk.npt, i, k;
    float L = g_walk.len[m - 3];
    if (t < 0) {
        memcpy(out, g_walk.pt[1], sizeof(float) * 3);
        return;
    }
    if (t >= L) {
        memcpy(out, g_walk.pt[m - 2], sizeof(float) * 3);
        return;
    }
    for (i = 0; i <= m - 4; i++) {
        if ((t >= g_walk.len[i] && t < g_walk.len[i + 1]) || i == m - 4) {
            float seg = g_walk.len[i + 1] - g_walk.len[i];
            float u = seg > 1e-6f ? sim_fmaxf(0.0f, sim_fminf(1.0f, (t - g_walk.len[i]) / seg)) : 0, u2 = u * u, u3 = u2 * u;
            float w0 = -u3 + 2.0f * u2 - u, w1 = 3.0f * u3 - 5.0f * u2 + 2.0f, w2 = -3.0f * u3 + 4.0f * u2 + u, w3 = u3 - u2;
            for (k = 0; k < 3; k++) {
                out[k] = 0.5f * (w0 * g_walk.pt[i][k] + w1 * g_walk.pt[i + 1][k] + w2 * g_walk.pt[i + 2][k] + w3 * g_walk.pt[i + 3][k]);
            }
            return;
        }
    }
}

/* sub_55B070: n cars, n + 5 points; P(3 + i) the middle of grid slots i and i + 1, 0.65 m up; three points before them
   and three after at the same spacing; the first three raised 0.25, 0.75 and 2.25 m more. */
static int walk_path(void) {
    float slot[2][3], mid[106][3];
    int n = g_h.cars ? g_h.cars() : 0, i, k, m;
    for (i = 0; i < 103; i++) {
        if (!g_h.grid_slot || !g_h.grid_slot(i, slot[0]) || !g_h.grid_slot(i + 1, slot[1])) {
            if (i < 3) return 0;
            memcpy(mid[i], mid[i - 1], sizeof(mid[i]));
            continue;
        }
        for (k = 0; k < 3; k++) mid[i][k] = (slot[0][k] + slot[1][k]) * 0.5f;
    }
    for (i = 0; i < 103; i++) memcpy(g_walk.pt[3 + i], mid[i], sizeof(mid[i]));
    for (k = 0; k < 3; k++) {
        g_walk.pt[2][k] = 2.0f * g_walk.pt[3][k] - g_walk.pt[4][k];
        g_walk.pt[1][k] = 2.0f * g_walk.pt[2][k] - g_walk.pt[3][k];
        g_walk.pt[0][k] = 2.0f * g_walk.pt[1][k] - g_walk.pt[2][k];
        g_walk.pt[106][k] = 2.0f * g_walk.pt[105][k] - g_walk.pt[104][k];
        g_walk.pt[107][k] = 2.0f * g_walk.pt[106][k] - g_walk.pt[105][k];
        g_walk.pt[108][k] = 2.0f * g_walk.pt[107][k] - g_walk.pt[106][k];
    }
    for (i = 0; i < WALK_POINTS; i++) g_walk.pt[i][1] += 0.65f;
    g_walk.pt[2][1] += 0.25f;
    g_walk.pt[1][1] += 0.75f;
    g_walk.pt[0][1] += 2.25f;
    m = n + 5;
    if (m > WALK_POINTS) m = WALK_POINTS;
    if (m < 4) return 0;
    g_walk.npt = m;
    g_walk.len[0] = 0;
    for (i = 1; i < m; i++) g_walk.len[i] = g_walk.len[i - 1] + dist3c(g_walk.pt[i], g_walk.pt[i - 1]);
    return 1;
}

static void dir_of(float pitch, float head, float d[3]) {
    d[0] = -sim_cosf(pitch) * sim_sinf(head);
    d[1] = sim_sinf(pitch);
    d[2] = sim_cosf(pitch) * sim_cosf(head);
}

static void angles_of(const float d[3], float *pitch, float *head) {
    *pitch = sim_asinf(sim_fmaxf(-1.0f, sim_fminf(1.0f, d[1])));
    *head = (d[0] == 0 && d[2] == 0) ? 0 : 3.14159265f - sim_atan2f(-d[0], -d[2]);
}

/* The TrackingCam's frame (sub_440530; Flags1 0, no offset): the path moved by MovementRate |dt| (bounded), the aim at
   the target, the snap after an activation, TrackingRate 2's spherical blend over floor(512 |dt|) + 1 steps. */
static void walk_cam_update(const float target[3], float dt) {
    float d[3], dist, pitch, head, adt = fabsf(dt);
    int k;
    if (g_walk.npt >= 4) {
        float L = g_walk.len[g_walk.npt - 3];
        g_walk.t = sim_fmaxf(0.0f, sim_fminf(L, g_walk.t + g_walk.rate * adt));
        walk_point(g_walk.t, g_walk.eye);
    }
    for (k = 0; k < 3; k++) d[k] = target[k] - g_walk.eye[k];
    dist = sim_fmaxf(0.001f, sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
    for (k = 0; k < 3; k++) d[k] /= dist;
    angles_of(d, &pitch, &head);
    if (g_walk.snap) {
        g_walk.look[0] = pitch;
        g_walk.look[1] = head;
        g_walk.snap = 0;
    }
    {
        int n = (int)(512.0f * adt) + 1;
        float kk = 2.0f * adt / (float)n;
        if (kk >= 1.0f) {
            g_walk.look[0] = pitch;
            g_walk.look[1] = head;
        } else {
            float s = 1.0f - sim_powf(1.0f - kk, (float)n), a[3], th;
            dir_of(g_walk.look[0], g_walk.look[1], a);
            th = sim_acosf(sim_fmaxf(-1.0f, sim_fminf(1.0f, a[0] * d[0] + a[1] * d[1] + a[2] * d[2])));
            if (th > 1e-5f) {
                float sa = sim_sinf((1.0f - s) * th) / sim_sinf(th), sb = sim_sinf(s * th) / sim_sinf(th), r[3];
                for (k = 0; k < 3; k++) r[k] = sa * a[k] + sb * d[k];
                angles_of(r, &g_walk.look[0], &g_walk.look[1]);
            }
        }
    }
}

static const float *walk_node(int i) {
    return i >= 0 && i < g_walk.npt ? g_walk.pt[i] : 0;
}

/* sub_55B5E0: the target, the pace toward node k (1 m/s/s up, 1.5 down, 0 to 3.25), the TrackingCam's frame. */
static void walk_update(int move, float dt) {
    float target[3] = {0, 0, 0}, want = 0;
    const float *a = walk_node(g_walk.k - 1), *b = walk_node(g_walk.k), *c = walk_node(g_walk.k + 1);
    int n = g_h.cars ? g_h.cars() : 0;
    if (!g_walk.cam || g_walk.npt < 4) return;
    if (a && b && g_walk.len[g_walk.k] != g_walk.len[g_walk.k - 1])
        want = (g_walk.len[g_walk.k] - g_walk.t) / (g_walk.len[g_walk.k] - g_walk.len[g_walk.k - 1]) * g_walk.vmax;
    if (g_walk.car < 0 || g_walk.g < 0 || g_walk.car >= n || g_walk.stage == 5) {
        if (walk_node(4)) memcpy(target, walk_node(4), sizeof(target));
        else if (g_h.grid_slot) g_h.grid_slot(0, target);
    } else {
        if (c) memcpy(target, c, sizeof(target));
        if (g_walk.fov[0] < g_walk.fov_a) g_walk.fov[0] = sim_fminf(g_walk.fov_a, g_walk.fov[0] + dt * 20.0f);
    }
    walk_point(g_walk.t, g_walk.eye);
    if (g_walk.fresh) {
        float keep = g_walk.rate;
        g_walk.rate = 0;
        walk_cam_update(target, 1000.0f);
        g_walk.rate = keep;
        g_walk.fresh = 0;
    }
    if (!move) {
        walk_cam_update(target, 0);
        return;
    }
    {
        float r = g_walk.rate, v;
        if (want > r) v = want >= r + dt ? r + dt : want;
        else if (want < r) v = r - dt * 1.5f < want ? want : r - dt * 1.5f;
        else v = r;
        g_walk.rate = v < 0 ? 0 : v > g_walk.vmax ? g_walk.vmax : v;
    }
    walk_cam_update(target, dt);
}

/* sub_55B970: the camera made, its path laid, activated and aimed. 0 when it could not be made. */
static int walk_camera(void) {
    g_walk.cam = 0;
    if (!walk_path()) return 0;
    g_walk.cam = 1;
    g_walk.fov[0] = g_walk.fov_a;
    g_walk.fov[1] = 62.5f;
    g_walk.t = 0;
    walk_point(0, g_walk.eye);
    g_walk.rate = g_walk.vmax;
    g_walk.look[0] = g_walk.look[1] = 0;
    g_walk.snap = 1;
    walk_update(0, 0);
    return 1;
}

/* sub_55B030 (once): the TV channel emptied, module 1 posted at once, the camera kept at the start chosen again. */
static void walk_end(void) {
    if (g_walk.ended) return;
    if (g_h.tv_clear) g_h.tv_clear();
    if (g_h.tv_post) g_h.tv_post(1, 1);
    if (g_walk.saved_cam && g_h.cam_select) g_h.cam_select(g_walk.saved_cam);
    g_walk.ended = 1;
    g_walk.showing = 0;
}

/* sub_55BAF0: one frame of the walk; 1 when it is over. */
static int walk_step(float dt) {
    int done = 0, move = 0, n = g_h.cars ? g_h.cars() : 0;
    if (!g_walk.begun) {
        walk_reset();
        g_walk.saved_cam = g_h.cam_current ? g_h.cam_current() : 0;
        if (!walk_camera()) {
            done = 1;
        } else {
            if (g_h.cam_trackside) g_h.cam_trackside();
            g_walk.begun = 1;
        }
    } else if (g_walk.stage == 0) {
        if (g_h.tv_post) g_h.tv_post(2, 1);
        g_walk.clock = 0;
        g_walk.stage = 1;
        g_walk.timer = 3.0f;
    } else if (g_walk.stage == 1) {
        if (g_walk.timer <= 0) {
            g_walk.stage = 2;
            g_walk.timer = 2.0f;
        } else {
            g_walk.timer -= dt;
        }
        g_walk.clock += dt;
    } else {
        move = 1;
        if (g_walk.stage == 2) {
            g_walk.k = 1;
            g_walk.stage = 4;
            if (g_h.tv_post) g_h.tv_post(0, 1);
        } else if (g_walk.stage != 5) {
            g_walk.g++;
            g_walk.k = g_walk.g + 2;
            if (g_walk.g < n) {
                int i;
                for (i = 0; i < n; i++) {
                    g_walk.car = 0;
                    if (g_h.car_place && g_h.car_place(i) == g_walk.g + 1) {
                        g_walk.car = i;
                        break;
                    }
                }
                if (g_h.tv_next) g_h.tv_next();
            } else {
                g_walk.timer = 3.0f;
                g_walk.stage = 5;
                g_walk.g = n - 1;
            }
            g_walk.clock += dt;
        } else if (g_walk.timer <= 0) {
            done = 1;
        } else {
            g_walk.timer -= dt;
        }
    }
    if (g_walk.cam && g_walk.npt >= 4) {
        const float *node = walk_node(g_walk.k);
        if (node && g_walk.len[g_walk.k] > g_walk.t) walk_update(move, dt);
        g_walk.showing = 1;
    }
    return done;
}

/* ---------- The script (sub_55A330 to sub_55AFD0; spec 2, 3) ---------- */
enum { A_NONE = 0, A_ACQUIRE = 2, A_RELEASE = 3, A_CAMERA = 4, A_TARGET = 5, A_SET_LAST = 6, A_COMM_START = 7, A_COMM_STOP = 8,
       A_FLY_OVER = 9, A_GRIDWALK = 10, A_WAIT = 11, A_END = 12 };

typedef struct Action {
    int node, type, state, iter, wait, plus, arg;
    float prob, time;
} Action;

static Action g_act;
static int g_state = -1, g_event = -1, g_held, g_original, g_last, g_saved_watch, g_has_saved_watch;
static float g_t0, g_t1;
static char g_event_name[48];

static void action_clear(void) {
    memset(&g_act, 0, sizeof(g_act));
    g_act.node = -1;
    g_act.state = 1;
}

/* sub_55A410. */
static int camera_named(const char *name) {
    if (strcasecmp("<player>", name) == 0) return g_h.cam_player ? g_h.cam_player() : 0;
    if (strcasecmp("<original>", name) == 0) return g_original;
    if (strcasecmp("<last>", name) == 0) return g_last;
    if (strcasecmp("<any trackside>", name) == 0 || strcasecmp("<none>", name) == 0) return 0;
    return g_h.cam_find ? g_h.cam_find(name) : 0;
}

/* sub_55A660: 1 when the node gives an action (to run or to skip), 0 when the script cannot go on. */
static int action_read(int node) {
    static const char *const types[] = {"CAMERA_SELECT", "CAMERA_TARGET_SELECT", "CAMERA_ACQUIRE_CONTROL", "CAMERA_RELEASE_CONTROL",
                                        "CAMERA_SET_LAST", "COMMENTARY_START", "COMMENTARY_STOP", "FLY_OVER", "GRIDWALK", "WAIT", "SCRIPT_END"};
    static const int codes[] = {A_CAMERA, A_TARGET, A_ACQUIRE, A_RELEASE, A_SET_LAST, A_COMM_START, A_COMM_STOP, A_FLY_OVER, A_GRIDWALK, A_WAIT, A_END};
    int type, i, c;
    action_clear();
    g_act.state = -1;
    g_act.node = node;
    if (node < 0 || (type = child_named(node, "Type")) < 0) {
        action_clear();
        g_act.state = -1;
        return 0;
    }
    for (i = 0; i < 11 && strcasecmp(value_of(type), types[i]) != 0; i++) {
    }
    g_act.type = i < 11 ? codes[i] : A_NONE;
    if (g_act.type != A_NONE) {
        c = child_named(node, "Probability");
        g_act.prob = c >= 0 ? (float)atof(value_of(c)) : 1.0f;
        c = child_named(node, "Time");
        g_act.time = c >= 0 ? (float)atof(value_of(c)) : 0;
        g_act.plus = c < 0 || (g_node[c].value && g_node[c].value[0] == '+');
        c = child_named(node, "Iterations");
        g_act.iter = c >= 0 ? (int)atol(value_of(c)) : 1;
        if (g_act.iter < 1) g_act.iter = 1;
        c = child_named(node, "Wait");
        g_act.wait = c >= 0 ? strcasecmp(value_of(c), "no") != 0 : 1;
    }
    switch (g_act.type) {
    case A_CAMERA:
    case A_SET_LAST:
        g_act.arg = 0;
        c = child_named(node, "Camera");
        if (c >= 0) g_act.arg = camera_named(value_of(c));
        g_act.state = g_act.arg ? 2 : 4;
        break;
    case A_TARGET:
        g_act.state = 4;
        g_act.arg = -1;
        c = child_named(node, "Position");
        if (c >= 0) {
            int n = (int)atol(value_of(c)), cars = g_h.cars ? g_h.cars() : 0;
            if (n >= 1 && n <= cars) {
                for (i = 0; i < cars; i++) {
                    if (g_h.car_place && g_h.car_place(i) == n) {
                        g_act.arg = g_h.car_id ? g_h.car_id(i) : -1;
                        g_act.state = 2;
                        break;
                    }
                }
            }
        } else if ((c = child_named(node, "Driver")) >= 0 && strcasecmp(value_of(c), "<PLAYER>") == 0) {
            g_act.arg = g_h.car_player ? g_h.car_player() : -1;
            g_act.state = 2;
        }
        break;
    case A_COMM_START: {
        static const char *const comm[] = {"GREETING", "WELCOME_TO_COUNTRY", "TRACK_INFO", "WEATHER", "CROWD"};
        g_act.state = 4;
        g_act.arg = -1;
        c = child_named(node, "Commentary");
        if (c >= 0) {
            for (i = 0; i < 5; i++) {
                if (strcasecmp(value_of(c), comm[i]) == 0) g_act.arg = i;
            }
        }
        if (g_act.arg >= 0) g_act.state = 2;
        break;
    }
    case A_NONE:
        g_act.state = 4;
        break;
    default:
        g_act.state = 2;
        break;
    }
    if (g_act.state == 4) g_act.iter = 0;
    return 1;
}

/* sub_55AC90: the node after the current action's, whatever its name. */
static int action_next(void) {
    if (g_act.node < 0 || g_node[g_act.node].next < 0) return 0;
    return action_read(g_node[g_act.node].next);
}

/* sub_55ABC0. */
static void script_reset(void) {
    g_t0 = g_t1 = 0;
    g_state = 1;
    g_event = -1;
    if (g_held && g_h.cam_hold) g_h.cam_hold(0);
    g_held = 0;
    if (g_last && g_h.cam_select) g_h.cam_select(g_last);
    if (g_has_saved_watch && g_h.watch) g_h.watch(g_saved_watch);
    g_original = g_last = 0;
    g_has_saved_watch = 0;
    tree_free();
    action_clear();
}

void cinema_host(const CinemaHost *host) {
    g_h = *host;
    walk_reset();
}

int cinema_prepare(const char *gdb_path, const char *event) {
    char line[PATH_CAP + 96];
    char *dot;
    int ev;
    script_reset();
    walk_reset();
    /* sub_55A510: the GDB's path cut at its last dot (the first character never), ".cin" after it. */
    str_copy(g_file, sizeof(g_file) - 5, gdb_path ? gdb_path : "");
    dot = strrchr(g_file, '.');
    if (dot && dot > g_file) *dot = 0;
    strcat(g_file, ".cin");
    str_copy(g_event_name, sizeof(g_event_name), event);
    if (!tree_read(g_file)) {
        snprintf(line, sizeof(line), "cinema: %s absent: no script (phase 2 without one)", g_file);
        if (g_h.note) g_h.note(line);
        tree_free();
        return 0;
    }
    /* sub_55AFD0, sub_55ACC0. */
    ev = child_named(0, event);
    g_event = ev;
    if (ev < 0) {
        snprintf(line, sizeof(line), "cinema: %s read (%d nodes), no event %s", g_file, g_node_n - 1, event);
        if (g_h.note) g_h.note(line);
        return 0;
    }
    g_state = 2;
    if (!action_read(child_named(ev, "CinematicEvent"))) {
        g_state = -1;
        snprintf(line, sizeof(line), "cinema: %s, event %s: no first action (script off)", g_file, event);
        if (g_h.note) g_h.note(line);
        return 0;
    }
    g_t0 = g_t1 = 0;
    snprintf(line, sizeof(line), "cinema: %s read (%d nodes), event %s ready", g_file, g_node_n - 1, event);
    if (g_h.note) g_h.note(line);
    return 1;
}

int cinema_state(void) {
    return g_state;
}

int cinema_playing(void) {
    return g_state == 3 || g_state == 4;
}

float cinema_clock(void) {
    return g_t0;
}

void cinema_start(void) {
    if (g_state != 2 && g_state != 3) return;
    g_original = g_last = g_h.cam_current ? g_h.cam_current() : 0;
    g_saved_watch = g_h.watched ? g_h.watched() : -1;
    g_has_saved_watch = 1;
    g_state = 4;
}

void cinema_step(float dt) {
    int pass = 0;
    char line[160];
    if (g_state != 4) return;
    g_t1 += dt;
    g_t0 += dt;
    while (pass++ < 10) {
        if (g_act.state == 2) {
            if (g_act.iter > 0) {
                double u = (double)(g_h.rand ? g_h.rand() : 0) * 0.000030518509;
                if (u >= g_act.prob) {
                    g_act.state = 4;
                } else {
                    if (g_act.type == A_GRIDWALK) walk_reset();
                    g_act.state = 3;
                }
                if (--g_act.iter < 0) g_act.iter = 0;
            } else {
                g_act.state = 4;
            }
        } else if (g_act.state == 3) {
            if (g_act.time > g_t1) return;
            switch (g_act.type) {
            case A_ACQUIRE:
                if (g_h.cam_hold) g_h.cam_hold(1);
                g_held = 1;
                g_act.state = 4;
                break;
            case A_RELEASE:
                if (g_held && g_h.cam_hold) g_h.cam_hold(0);
                g_held = 0;
                g_act.state = 4;
                break;
            case A_CAMERA:
                if (g_h.cam_select) g_h.cam_select(g_act.arg);
                g_act.state = 4;
                break;
            case A_TARGET:
                if (g_h.watch) g_h.watch(g_act.arg);
                g_act.state = 4;
                break;
            case A_SET_LAST:
                g_last = g_act.arg;
                g_act.state = 4;
                break;
            case A_COMM_START:
            case A_FLY_OVER:
                g_act.state = 4;
                break;
            case A_GRIDWALK:
                if (!walk_step(dt)) return;
                g_act.state = 4;
                break;
            case A_WAIT:
                g_act.state = 4;
                return;
            case A_END:
                g_state = 5;
                g_act.state = 4;
                break;
            default:
                /* COMMENTARY_STOP and the rest: never handled, the script stays on it. */
                return;
            }
        } else if (g_act.state == 4) {
            if (g_act.type == A_GRIDWALK) walk_end();
            if (g_act.wait) g_t1 = 0;
            if (g_act.iter > 0) {
                g_act.state = 2;
            } else if (!action_next()) {
                g_state = -1;
                snprintf(line, sizeof(line), "cinema: %s over at %.2f s (no action after)", g_event_name, g_t0);
                if (g_h.note) g_h.note(line);
                return;
            }
        } else {
            return;
        }
        if (g_state != 4) return;
    }
}

void cinema_stop(void) {
    if (g_act.type == A_GRIDWALK) walk_end();
    script_reset();
    g_walk.showing = 0;
}

int cinema_walk_view(float eye[3], float look[2], float *vfov, float clip[2], float *lod) {
    if (!g_walk.showing || !g_walk.cam || g_walk.ended) return 0;
    memcpy(eye, g_walk.eye, sizeof(g_walk.eye));
    look[0] = g_walk.look[0];
    look[1] = g_walk.look[1];
    *vfov = g_walk.fov[1];
    clip[0] = 0.5f;
    clip[1] = 1500.0f;
    *lod = 1.25f;
    return 1;
}

void cinema_line(char *out, size_t cap) {
    snprintf(out, cap, "cinema: %s, state %d, action type %d state %d, t %.2f / %.2f, walk stage %d slot %d t %.2f rate %.2f", g_file[0] ? g_file : "-",
             g_state, g_act.type, g_act.state, g_t0, g_t1, g_walk.stage, g_walk.g, g_walk.t, g_walk.rate);
}

/* The game's 165 nationalities (off_69B408, the driver's index into it, sub_477790): a name matched with its case, else
   index 0. */
static const char *const k_nations[165] = {
    "Albanian", "Algerian", "Alien", "American", "Angolan", "Argentinean", "Armenian", "Australian", "Austrian",
    "Azerbaijani", "Belarusian", "Belgian", "Belizean", "Bhutanese", "Bolivian", "Bosnian", "Brazilian", "Bulgarian",
    "Burkinabe", "Canadian", "Central African", "Chadian", "Chilean", "Chinese", "Colombian", "Congolese",
    "Costa Rican", "Croatian", "Cuban", "Czech", "Danish", "Dominican", "Dutch", "Ecuadorian", "Egyptian", "Emirati",
    "English", "Equatorial Guinean", "Eritrean", "Estonian", "Ethiopian", "European", "Fijian", "Finnish", "French",
    "French Polynesian", "Gabonese", "Gambian", "German", "Georgian", "Ghanaian", "Greek", "Guadeloupe", "Guatemalan",
    "Guinean", "Guyanese", "Haitian", "Herzegovinian", "Honduran", "Hungarian", "Icelandic", "Indian", "Indonesian",
    "Iranian", "Iraqi", "Irish", "Israeli", "Italian", "Jamaican", "Japanese", "Jordanian", "Kazakhstani", "Kenyan",
    "Korean", "Kuwaiti", "Kyrgyzstani", "Laotian", "Latvian", "Lebanese", "Liberian", "Libyan", "Liechtensteiner",
    "Lithuanian", "Luxembourgian", "Macedonian", "Malagasy", "Malawian", "Malaysian", "Maldivian", "Malian",
    "Maltese", "Martiniquais", "Masotho", "Mauritanian", "Mauritian", "Mexican", "Moldovan", "Monacon", "Mongolian",
    "Montenegrin", "Mozambican", "Namibian", "Nepalese", "New Zealander", "Nicaraguan", "Nigerian", "Nigerien",
    "Norwegian", "Omani", "Pakastani", "Panamanian", "Papua New Guinean", "Palestinian", "Paraguayan", "Peruvian",
    "Philippino", "Polish", "Portuguese", "Puerto Rican", "Qatari", "Reunionese", "Romanian", "Russian", "Rwandan",
    "Sahrawi", "Salvadoran", "Saudi", "Scottish", "Senegalese", "Serbian", "Sierra Leonean", "Singaporean",
    "Slovakian", "Slovenian", "Somali", "South African", "Spanish", "Sri Lankan", "Sudanese", "Surinamese", "Swazi",
    "Swedish", "Swiss", "Syrian", "Taiwan", "Tajikistani", "Tanzanian", "Thai", "Tobagonian", "Togolese",
    "Trinidadian", "Tunisian", "Turkish", "Turkmen", "Ugandan", "Ukrainian", "Uruguayan", "Uzbekistani", "Venezuelan",
    "Vietnamese", "Virgin Islander", "Welsh", "Yemeni", "Zambian", "Zimbabwean",
};

const char *cinema_nationality(const char *text) {
    int i;
    for (i = 0; i < 165; i++) {
        if (text && strcmp(k_nations[i], text) == 0) return k_nations[i];
    }
    return k_nations[0];
}
