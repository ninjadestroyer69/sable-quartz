/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "spotter.h"

#include "ai.h"
#include "audio.h"
#include "common.h"
#include "fsutil.h"
#include "mas.h"
#include "plat.h"
#include "prof.h"
#include "profile.h"
#include "rfm.h"
#include "settings.h"
#include "sndfmt.h"
#include "track.h"

#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---- the script (spec_son 10.1 to 10.4; CommMain.cpp) ---- */

enum { NODE_VARIABLE, NODE_VALUE, NODE_FILE, NODE_EVENT };

typedef struct Node {
    int type;
    char *text;            /* the variable's expression, the file's path (MAS "archive|name" or loose), the event */
    double lo, hi;         /* a Value's range */
    float volume;          /* a File's */
    struct Node *kids;
    int count, cap;
} Node;

typedef struct Event {
    char *name;
    int detail, repeat;
    float spacing, priority, probability, ttl, brk, duration;
    float last;            /* the session clock of its last play */
    Node *nodes;
    int count, cap;
    double in[3];          /* its inputs while it plays */
} Event;

#define MAS_MAX 8
#define QUEUE 16
#define CLIPS 64
#define LOG_CAP 8192

static char g_root[PATH_CAP];
static Event **g_events;
static int g_event_count, g_event_cap;
static char g_mas[MAS_MAX][PATH_CAP];
static char (*g_mas_names[MAS_MAX])[64];
static int g_mas_count[MAS_MAX];
static int g_mas_total;
/* The variable that failed (the game's -3.71288e-237). */
static const double k_bad = -3.71288e-237;

/* The queue (sub_54FC90): events by priority, with their inputs and the clock of their asking. */
typedef struct Entry {
    Event *ev;
    double in[3];
    float time;
} Entry;
static Entry g_queue[QUEUE];
static int g_queued;
static float g_busy_at, g_wait;
static double g_now;
static int g_session;

/* The voice stream's list of the files of the event played (the game's stream object takes them in a row). */
typedef struct Clip {
    char path[PATH_CAP];
    float volume;
} Clip;
static Clip g_clips[CLIPS];
static int g_clip_count, g_clip_next;

/* The spotter's own draws (the sound never draws in the simulation's generator). */
static unsigned g_seed = 0x9E3779B9u;

/* The trigger's state (sub_550B90's object): last look, last phrase, the interval before saying it again. */
static float g_look_at;
static char g_said[64];
static float g_again;

/* Each car's velocity at the last look (its acceleration for the prediction), by id. */
typedef struct Seen {
    float vel[3];
    double t;
    int on;
} Seen;
static Seen *g_seen;
static int g_seen_cap;

static int g_spotlog;
static char g_log[LOG_CAP];
static size_t g_log_len;

static void note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void note(const char *fmt, ...) {
    char line[384];
    va_list ap;
    size_t n;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    n = strlen(line);
    if (g_log_len + n + 2 > sizeof(g_log)) return;
    memcpy(g_log + g_log_len, line, n);
    g_log_len += n;
    g_log[g_log_len++] = '\n';
}

void spotter_test_log(int on) {
    g_spotlog = on;
}

void spotter_take_log(void (*emit)(const char *line)) {
    char *p = g_log, *nl;
    if (!g_log_len || !emit) return;
    g_log[g_log_len] = 0;
    while ((nl = strchr(p, '\n')) != 0) {
        *nl = 0;
        emit(p);
        p = nl + 1;
    }
    g_log_len = 0;
}

static float uniform(void) {
    g_seed = g_seed * 1664525u + 1013904223u;
    return (float)(g_seed >> 8) / 16777216.0f;
}

/* The game's normal table's draw (flt_B24054, spec_annexes 11.3). */
static float normal(void) {
    float a = uniform(), b = uniform();
    if (a < 1e-7f) a = 1e-7f;
    return sqrtf(-2.0f * logf(a)) * cosf(6.2831853f * b);
}

static char *dup_text(const char *s) {
    size_t n = strlen(s ? s : "");
    char *d = malloc(n + 1);
    if (d) memcpy(d, s ? s : "", n + 1);
    return d;
}

static Node *node_add(Node **list, int *count, int *cap) {
    if (*count == *cap) {
        int nc = *cap ? *cap * 2 : 4;
        Node *nl = realloc(*list, (size_t)nc * sizeof(Node));
        if (!nl) return 0;
        *list = nl;
        *cap = nc;
    }
    memset(&(*list)[*count], 0, sizeof(Node));
    return &(*list)[(*count)++];
}

static void node_free(Node *n) {
    int i;
    for (i = 0; i < n->count; i++) node_free(&n->kids[i]);
    free(n->kids);
    free(n->text);
}

static void event_free(Event *e) {
    int i;
    if (!e) return;
    for (i = 0; i < e->count; i++) node_free(&e->nodes[i]);
    free(e->nodes);
    free(e->name);
    free(e);
}

static void load_mas_names(int index) {
    int fd = plat_open(g_mas[index], PLAT_O_READ);
    uint8_t head[24];
    uint8_t rec[0x100];
    uint32_t count, i;
    if (fd < 0) return;
    if (plat_read(fd, head, 24) == 24) {
        count = (uint32_t)head[20] | ((uint32_t)head[21] << 8) | ((uint32_t)head[22] << 16) | ((uint32_t)head[23] << 24);
        if (count > 0 && count < 4096) {
            g_mas_names[index] = calloc(count, 64);
            plat_seek(fd, 0x20, PLAT_SEEK_SET);
            for (i = 0; g_mas_names[index] && i < count && plat_read(fd, rec, 0x100) == 0x100; i++) {
                /* The member's whole name (sub_547900 compares it with _stricmp, mas.h). */
                mas_member_name(rec, g_mas_names[index][i], 64, 0);
                g_mas_count[index]++;
            }
        }
    }
    plat_close(fd);
}

/* A File of the script, found when the script is read (sub_548BB0): in the archives opened, in their order, then as a
   loose file from the game's root. */
static int clip_find(const char *file, char *out, size_t cap) {
    int m, i;
    for (m = 0; m < g_mas_total; m++) {
        for (i = 0; i < g_mas_count[m]; i++) {
            if (strcasecmp(g_mas_names[m][i], file) == 0) {
                snprintf(out, cap, "%s|%s", g_mas[m], g_mas_names[m][i]);
                return 1;
            }
        }
    }
    return resolve_from(g_root, file, out, cap);
}

/* A number of a Value: '0'..'9', '.', '-', '+', 'e', 'E' (sub_54F250). */
static int numeric(char c) {
    return (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+' || c == 'e' || c == 'E';
}

/* A Value's range (spec_son 10.2). 0 when the text has no number. */
static int value_range(const char *text, double *lo, double *hi) {
    const char *p = text, *after = 0, *s;
    int seen = 0;
    double v;
    for (s = text; *s; s++) {
        if (numeric(*s)) seen = 1;
        else if (seen) break;
    }
    if (!seen) return 0;
    after = s;
    if (*p == '(') p++;
    if (sscanf(p, " > %lf", &v) == 1) {
        /* The double strictly above. The game steps by |k x eps| and never ends for x = 0 (a script with "> 0" does not
           load); the port takes the next double. */
        *lo = nextafter(v, DBL_MAX);
    } else if (sscanf(p, " >= %lf", &v) == 1 || sscanf(p, " = %lf", &v) == 1 || sscanf(p, " %lf", &v) == 1) {
        *lo = v;
    } else {
        *lo = -DBL_MAX;
        note("Unknown minimum value \"%s\" in commentary script", text);
    }
    while (*after == ' ' || *after == '\t' || *after == ',') after++;
    if (sscanf(after, " < %lf", &v) == 1) *hi = nextafter(v, -DBL_MAX);
    else if (sscanf(after, " <= %lf", &v) == 1 || sscanf(after, " = %lf", &v) == 1 || sscanf(after, " %lf", &v) == 1) *hi = v;
    else *hi = *lo;
    return 1;
}

static double eval_variable(const Event *e, const char *expr);

/* One block of the script into list (sub_54F250): the event's properties, Volume for the files that follow in this
   block (a nested block starts from it, its changes stay inside), Variable, Value, File, PlayEvent. */
static void parse_block(Event *e, const ScriptNode *n, Node **list, int *count, int *cap, float volume) {
    for (; n; n = n->next) {
        const char *k = n->key ? n->key : "", *v = n->value ? n->value : "";
        if (strcasecmp(k, "Detail") == 0) e->detail = atoi(v);
        else if (strcasecmp(k, "Spacing") == 0) e->spacing = (float)atof(v);
        else if (strcasecmp(k, "Priority") == 0) e->priority = (float)atof(v);
        else if (strcasecmp(k, "Probability") == 0) e->probability = (float)atof(v);
        else if (strcasecmp(k, "TTL") == 0) e->ttl = (float)atof(v);
        else if (strcasecmp(k, "Break") == 0) e->brk = (float)atof(v);
        else if (strcasecmp(k, "Repeat") == 0) {
            e->repeat = !(strcasecmp(v, "off") == 0 || strcasecmp(v, "false") == 0 || strcasecmp(v, "no") == 0 || strcmp(v, "0") == 0);
        } else if (strcasecmp(k, "Duration") == 0) e->duration = (float)atof(v);
        else if (strcasecmp(k, "Volume") == 0) volume = (float)atof(v);
        else if (strcasecmp(k, "Variable") == 0) {
            Node *x = node_add(list, count, cap);
            if (!x) return;
            x->type = NODE_VARIABLE;
            x->text = dup_text(v);
            if (eval_variable(e, v) == k_bad) note("Unknown variable \"%s\" in commentary script", v);
            parse_block(e, n->child, &x->kids, &x->count, &x->cap, volume);
        } else if (strcasecmp(k, "Value") == 0) {
            double lo, hi;
            Node *x;
            if (!value_range(v, &lo, &hi)) {
                note("Couldn't find any numbers in \"Value=%s\" in commentary script", v);
                continue;
            }
            x = node_add(list, count, cap);
            if (!x) return;
            x->type = NODE_VALUE;
            x->lo = lo;
            x->hi = hi;
            parse_block(e, n->child, &x->kids, &x->count, &x->cap, volume);
        } else if (strcasecmp(k, "File") == 0) {
            char path[PATH_CAP];
            Node *x;
            if (!clip_find(v, path, sizeof(path))) {
                note("Could not find file \"%s\" from commentary script", v);
                continue;
            }
            x = node_add(list, count, cap);
            if (!x) return;
            x->type = NODE_FILE;
            x->text = dup_text(path);
            x->volume = volume;
        } else if (strcasecmp(k, "PlayEvent") == 0) {
            Node *x;
            if (!v[0]) {
                note("Could not find event \"%s\" from commentary script", v);
                continue;
            }
            x = node_add(list, count, cap);
            if (!x) return;
            x->type = NODE_EVENT;
            x->text = dup_text(v);
        } else {
            note("Unknown label \"%s\" in commentary script", k);
        }
    }
}

static int event_cmp(const void *a, const void *b) {
    return strcmp((*(Event *const *)a)->name, (*(Event *const *)b)->name);
}

/* By name: the events sorted with strcmp, searched by halves with a comparison that ignores case (sub_54EA50). */
static Event *event_find(const char *name) {
    int hi = g_event_count, lo = 0;
    while (lo < hi) {
        int mid = (lo + hi) >> 1, c = strcasecmp(name, g_events[mid]->name);
        if (c == 0) return g_events[mid];
        if (c > 0) lo = mid + 1;
        else hi = mid;
    }
    return 0;
}

/* One file of the order of spec_son 10.1 (sub_550010): 1 read. */
static int script_open(const char *path) {
    uint8_t *text = 0;
    size_t size = 0;
    ScriptNode *root;
    const ScriptNode *n;
    char dir[PATH_CAP];
    if (!path[0] || !read_file(path, &text, &size)) return 0;
    note("Opened commentary script \"%s\"", path);
    root = script_parse((const char *)text);
    free(text);
    parent_of(path, dir, sizeof(dir));
    for (n = root; n; n = n->next) {
        const char *k = n->key ? n->key : "", *v = n->value ? n->value : "";
        if (strcasecmp(k, "MAS") == 0) {
            if (g_mas_total < MAS_MAX && (resolve_from(g_root, v, g_mas[g_mas_total], sizeof(g_mas[0])) ||
                                          resolve_from(dir, v, g_mas[g_mas_total], sizeof(g_mas[0])))) {
                load_mas_names(g_mas_total++);
            } else {
                note("Could not find commentary MAS file \"%s\"", v);
            }
        } else if (strcasecmp(k, "Event") == 0) {
            Event *e = calloc(1, sizeof(Event));
            if (!e) break;
            e->detail = 1;
            e->spacing = 1.0f;
            e->priority = 1.0f;
            e->probability = 1.0f;
            e->ttl = 10.0f;
            e->brk = 0.25f;
            e->last = -1e18f;
            if (!v[0]) {
                note("Commentary event must have valid name");
                free(e);
                continue;
            }
            e->name = dup_text(v);
            parse_block(e, n->child, &e->nodes, &e->count, &e->cap, 1.0f);
            if (g_event_count == g_event_cap) {
                int nc = g_event_cap ? g_event_cap + g_event_cap / 8 + 4 : 32;
                Event **ne = realloc(g_events, (size_t)nc * sizeof(Event *));
                if (!ne) {
                    event_free(e);
                    break;
                }
                g_events = ne;
                g_event_cap = nc;
            }
            g_events[g_event_count++] = e;
        } else {
            note("Unknown root entry \"%s\" in commentary script", k);
        }
    }
    script_free(root);
    if (g_event_count > 1) qsort(g_events, (size_t)g_event_count, sizeof(Event *), event_cmp);
    return 1;
}

void spotter_free(void) {
    int i;
    for (i = 0; i < g_event_count; i++) event_free(g_events[i]);
    free(g_events);
    g_events = 0;
    g_event_count = g_event_cap = 0;
    for (i = 0; i < g_mas_total; i++) {
        free(g_mas_names[i]);
        g_mas_names[i] = 0;
        g_mas_count[i] = 0;
    }
    g_mas_total = 0;
    g_queued = 0;
    g_clip_count = g_clip_next = 0;
}

/* A folder of the Config (the mod's ConfigOverrides first) under the root, "" without the key. */
static void config_folder(const char *key, char *out, size_t cap) {
    char rel[PATH_CAP];
    size_t n;
    out[0] = 0;
    if (!rfm_config_value(g_root, key, "", rel, sizeof(rel)) || !rel[0]) return;
    n = strlen(rel);
    while (n > 0 && (rel[n - 1] == '\\' || rel[n - 1] == '/')) rel[--n] = 0;
    if (!resolve_from(g_root, rel, out, cap)) out[0] = 0;
}

static int try_in(const char *dir, const char *file) {
    char path[PATH_CAP];
    if (!dir[0] || !file[0] || !resolve_from(dir, file, path, sizeof(path))) return 0;
    if (!script_open(path)) return 0;
    note("Read commentary file successfully: \"%s\"", path);
    return 1;
}

void spotter_load(const char *root) {
    char series[PATH_CAP], dir[PATH_CAP], deflt[PATH_CAP], file[128];
    spotter_free();
    str_copy(g_root, sizeof(g_root), root);
    config_folder("CommentaryDir", dir, sizeof(dir));
    config_folder("CommentarySeries", series, sizeof(series));
    if (!series[0]) str_copy(series, sizeof(series), dir);
    if (!rfm_config_value(g_root, "CommentaryFile", "", file, sizeof(file))) file[0] = 0;
    if (!resolve_from(g_root, "GameData\\Commentary", deflt, sizeof(deflt))) deflt[0] = 0;
    if (try_in(series, file) || try_in(series, "Commentary.ini") || try_in(dir, file) || try_in(dir, "Commentary.ini") ||
        try_in(deflt, "CommentaryEnglish-USA.ini") || try_in(dir, "CommentaryEnglish-USA.ini")) {
        return;
    }
    note("Failed to find suitable commentary file");
}

static float g_path_pred = 1.0f;

/* "Path Prediction" of the profile's Multiplayer.ini (the network's options, sub_447130: 1 by default, 0 to 1): the
   weight of the AI path in the extrapolation the spotter looks with. */
static float path_prediction(void) {
    char dir[PATH_CAP], path[PATH_CAP];
    uint8_t *text = 0;
    size_t size = 0;
    float v = 1.0f;
    int idx = profile_find(profile_current());
    if (idx < 0 || !profile_path(idx)) return v;
    parent_of(profile_path(idx), dir, sizeof(dir));
    if (find_ci(dir, "Multiplayer.ini", path, sizeof(path)) && read_file(path, &text, &size)) {
        const char *line = (const char *)text;
        while (line && *line) {
            const char *end = strchr(line, '\n');
            while (*line == ' ' || *line == '\t') line++;
            if (strncasecmp(line, "Path Prediction", 15) == 0) {
                const char *q = line + 15;
                while (*q == ' ' || *q == '\t') q++;
                if (*q == '=') {
                    q++;
                    while (*q == ' ' || *q == '"') q++;
                    v = (float)atof(q);
                }
                break;
            }
            line = end ? end + 1 : 0;
        }
        free(text);
    }
    if (v < 0) v = 0;
    if (v > 1) v = 1;
    return v;
}

void spotter_restart(void) {
    int i;
    g_path_pred = path_prediction();
    for (i = 0; i < g_event_count; i++) g_events[i]->last = -1.0f;
    g_busy_at = -1.0f;
    g_wait = 0;
}

/* The stream's stop empties its list of files (sub_5485C0). Until 23 November 2026 the port kept the rest of the event
   being read: back at the monitor (or out of the track) during a phrase, its last files played at the monitor or at the
   next session's start, as if the spotter finished his sentence. */
void spotter_stream_stopped(void) {
    if (g_spotlog && g_clip_next < g_clip_count) note("spot: the stream stopped, %d file%s of the event dropped", g_clip_count - g_clip_next,
                                                     g_clip_count - g_clip_next == 1 ? "" : "s");
    g_clip_count = g_clip_next = 0;
}

/* Sound::Post (sub_54FE10): the stream deleted, the events and the queue emptied (count 0). The events' last plays and
   the waits are set again at the next session's start (spotter_restart, Sound::Restart). Until 23 November 2026 the
   port kept the queue from one track to the next: a phrase asked before leaving was said in the next race. */
void spotter_post(void) {
    if (g_spotlog && g_queued) note("spot: the track left, %d event%s of the queue dropped", g_queued, g_queued == 1 ? "" : "s");
    g_queued = 0;
    spotter_stream_stopped();
}

/* ---- playing an event (sub_54F040, sub_54ED80) ---- */

/* round(x) with halves to even (the FPU's fistp). */
static long round_even(double x) {
    return (long)rint(x);
}

/* A variable (spec_son 10.3, sub_54E630). */
static double eval_variable(const Event *e, const char *expr) {
    if (strncasecmp(expr, "INPUT", 5) == 0 && expr[5] >= '1' && expr[5] <= '3') {
        double in = e->in[expr[5] - '1'], x = 1, y = 0, z = 0;
        const char *f = expr + 6;
        if (strncasecmp(f, "INTFUNC", 7) == 0) {
            long v, iy, iz;
            sscanf(f + 7, " , %lf , %lf , %lf", &x, &y, &z);
            v = (long)(x * in);
            iy = (long)y;
            iz = (long)z;
            if (iy != 0) v /= iy;
            if (iz != 0) v %= iz;
            return (double)v;
        }
        if (strncasecmp(f, "ROUNDFUNC", 9) == 0) {
            long v, iy, iz;
            sscanf(f + 9, " , %lf , %lf , %lf", &x, &y, &z);
            v = round_even(x * in);
            iy = round_even(y);
            iz = round_even(z);
            if (iy != 0) v /= iy;
            if (iz != 0) v %= iz;
            return (double)v;
        }
        if (strncasecmp(f, "FLOATFUNC", 9) == 0) {
            double r;
            sscanf(f + 9, " , %lf , %lf , %lf", &x, &y, &z);
            r = x * in;
            if (y != 0) r /= y;
            if (z != 0) r = fmod(r, z);
            return r;
        }
        return in;
    }
    if (strcasecmp(expr, "RANDOM") == 0) return (double)uniform();
    if (strcasecmp(expr, "SESSION") == 0) return (double)g_session;
    {
        double v;
        if (sscanf(expr, "%lf", &v) == 1) return v;
    }
    return k_bad;
}

static void clip_push(const char *path, float volume) {
    if (g_clip_count >= CLIPS) return;
    str_copy(g_clips[g_clip_count].path, sizeof(g_clips[0].path), path);
    g_clips[g_clip_count].volume = volume;
    g_clip_count++;
}

static void play_nodes(Event *e, const Node *n, int count, double var, int depth);

static void play_event(Event *e, double in1, double in2, double in3, int depth) {
    double saved[3];
    memcpy(saved, e->in, sizeof(saved));
    e->in[0] = in1;
    e->in[1] = in2;
    e->in[2] = in3;
    play_nodes(e, e->nodes, e->count, in1, depth);
    memcpy(e->in, saved, sizeof(saved));
}

static void play_nodes(Event *e, const Node *n, int count, double var, int depth) {
    int i;
    for (i = 0; i < count; i++) {
        const Node *x = &n[i];
        if (x->type == NODE_VARIABLE) {
            play_nodes(e, x->kids, x->count, eval_variable(e, x->text), depth);
        } else if (x->type == NODE_VALUE) {
            if (var >= x->lo && var <= x->hi) play_nodes(e, x->kids, x->count, var, depth);
        } else if (x->type == NODE_FILE) {
            clip_push(x->text, x->volume);
        } else if (x->type == NODE_EVENT) {
            Event *o = event_find(x->text);
            /* (The port bounds the depth of events that play each other: the game would recurse without end.) */
            if (o && depth < 16) play_event(o, var, e->in[1], e->in[2], depth + 1);
            else if (!o) note("Could not find commentary event \"%s\" played by event \"%s\"", x->text, e->name);
        }
    }
}

/* ---- the queue (sub_54FC90, sub_54E980, sub_54F0C0) ---- */

static int stream_busy(void) {
    return audio_stream_busy(AUDIO_STREAM_VOICE) || g_clip_next < g_clip_count;
}

static void queue_purge(void) {
    int i, k = 0;
    for (i = 0; i < g_queued; i++) {
        if (!(g_now > (double)g_queue[i].ev->ttl + (double)g_queue[i].time)) g_queue[k++] = g_queue[i];
    }
    g_queued = k;
}

static void queue_play(void) {
    if (stream_busy()) {
        g_busy_at = (float)g_now;
        return;
    }
    if (g_queued <= 0 || fabs((double)g_busy_at - g_now) < (double)g_wait) return;
    queue_purge();
    while (g_queued > 0) {
        Entry e = g_queue[0];
        memmove(&g_queue[0], &g_queue[1], (size_t)(g_queued - 1) * sizeof(Entry));
        g_queued--;
        if (fabs(g_now - (double)e.ev->last) > (double)e.ev->spacing) {
            e.ev->last = (float)g_now;
            g_clip_count = g_clip_next = 0;
            play_event(e.ev, e.in[0], e.in[1], e.in[2], 0);
            g_wait = e.ev->brk;
            if (g_spotlog) note("spot: play %s (%d file%s)", e.ev->name, g_clip_count, g_clip_count == 1 ? "" : "s");
            return;
        }
    }
}

static void queue_ask(Event *ev, double in1, double in2, double in3, int forced) {
    int detail = (int)settings_value("Spotter Detail", 3), at, i;
    queue_purge();
    if (!(forced && detail > 0)) {
        if (ev->detail > detail) return;
        if (uniform() > ev->probability) return;
    }
    for (at = 0; at < g_queued; at++) {
        if (g_queue[at].ev->priority < ev->priority) break;
    }
    if (at >= QUEUE) return;
    if (g_queued < QUEUE) g_queued++;
    for (i = g_queued - 1; i > at; i--) g_queue[i] = g_queue[i - 1];
    g_queue[at].ev = ev;
    g_queue[at].in[0] = in1;
    g_queue[at].in[1] = in2;
    g_queue[at].in[2] = in3;
    g_queue[at].time = (float)g_now;
    queue_play();
}

void spotter_event(const char *name, double in1, double in2, double in3, int forced) {
    Event *ev;
    if (!name) return;
    ev = event_find(name);
    if (!ev) {
        if (g_event_count > 0) note("Could not find commentary event \"%s\"", name);
        return;
    }
    if (g_spotlog) note("spot: ask %s (%.3f)", name, in1);
    queue_ask(ev, in1, in2, in3, forced);
}

void spotter_player_lap(float laptime, int session) {
    int rule = (int)settings_value("Spotter Laptimes", 2);
    if (rule == 1 ? session == 7 : rule != 2) return;
    if (laptime > 0) spotter_event("PlayerLaptime", laptime, 0, 0, 0);
}

/* The voice stream takes the files of the event played one after the other. */
static void clips_feed(void) {
    if (g_clip_next >= g_clip_count || audio_stream_busy(AUDIO_STREAM_VOICE)) return;
    audio_stream_play(AUDIO_STREAM_VOICE, g_clips[g_clip_next].path, AUDIO_BUS_VOICE, g_clips[g_clip_next].volume, 0);
    if (g_spotlog) {
        const char *f = strrchr(g_clips[g_clip_next].path, '/'), *b = strrchr(g_clips[g_clip_next].path, '\\');
        if (b > f) f = b;
        note("spot: file %d of %d, %s", g_clip_next + 1, g_clip_count, f ? f + 1 : g_clips[g_clip_next].path);
    }
    g_clip_next++;
}

/* ---- the cars around (spec_son 10.7; CommTrigger.cpp, sub_550B90) ---- */

void spotter_box(const float lo[3], const float hi[3], const float cg[3], SpotCar *out) {
    out->front = -(lo[2] + cg[2]) + 0.05f;
    out->rear = hi[2] + cg[2] + 0.05f;
    out->left = (hi[0] + cg[0]) * 0.75f;
    out->right = -(lo[0] + cg[0]) * 0.75f;
}

static float dot3(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross3(const float a[3], const float b[3], float out[3]) {
    float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    out[0] = x;
    out[1] = y;
    out[2] = z;
}

static int unit3(float v[3]) {
    float n = sqrtf(dot3(v, v));
    if (!(n > 0)) return 0;
    v[0] /= n;
    v[1] /= n;
    v[2] /= n;
    return 1;
}

/* The compact state's steps (spec_replay 3.1): what the network's extrapolation starts from. */
static float quant(float v, float scale, float limit) {
    if (v > limit) v = limit;
    if (v < -limit) v = -limit;
    return rintf(v * scale) / scale;
}

/* A waypoint's line point, unit direction to the next one and length (+0xE0, +0xF0, +0x7C of the game's point). */
typedef struct PathPt {
    float p[3], dir[3], len, n[3];
    int next, prev;
} PathPt;

static int path_pt(int w, PathPt *out) {
    TrackPoint a, b;
    float d[3];
    if (!track_line(w, &a) || !track_line(a.next, &b)) return 0;
    out->p[0] = a.x;
    out->p[1] = a.y;
    out->p[2] = a.z;
    d[0] = b.x - a.x;
    d[1] = b.y - a.y;
    d[2] = b.z - a.z;
    out->len = sqrtf(dot3(d, d));
    memcpy(out->dir, d, sizeof(d));
    if (!unit3(out->dir)) out->dir[2] = -1.0f;
    out->n[0] = a.nx;
    out->n[1] = a.ny;
    out->n[2] = a.nz;
    out->next = a.next;
    out->prev = a.prev;
    return 1;
}

/* The reference profile's speed at a waypoint (+0xD4). */
static float path_speed(const PathPt *p) {
    AiTrackHere h;
    if (!ai_track_here(p->p, 0, &h)) return 0;
    return h.v_prof;
}

/* The path's velocity at a point (sub_5BFC60), from the waypoint start: back while the point projects before it,
   forward while past its segment; then the blend of the two central directions times the profile's speeds. */
static int path_velocity(int start, const float pt[3], float out[3]) {
    PathPt w, n, nn, pv;
    float s, t, d[3], d0[3], d1[3], v0, v1;
    int i, k, guard = 0;
    out[0] = out[1] = out[2] = 0;
    if (start < 0 || !path_pt(start, &w)) return 0;
    for (k = 0; k < 3; k++) d[k] = pt[k] - w.p[k];
    s = dot3(d, w.dir);
    while (s < 0 && guard++ < 4096) {
        PathPt b;
        if (w.prev == start || w.prev < 0 || !path_pt(w.prev, &b)) break;
        start = w.prev;
        w = b;
        for (k = 0; k < 3; k++) d[k] = pt[k] - w.p[k];
        s = dot3(d, w.dir);
    }
    if (s > w.len) {
        do {
            PathPt f;
            if (!path_pt(w.next, &f)) break;
            w = f;
            for (k = 0; k < 3; k++) d[k] = pt[k] - w.p[k];
            s = dot3(d, w.dir);
        } while (s > w.len && guard++ < 4096);
    }
    t = w.len > 0 ? s / w.len : 0;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    if (!path_pt(w.next, &n) || !path_pt(n.next, &nn) || !path_pt(w.prev, &pv)) return 0;
    for (i = 0; i < 3; i++) {
        d1[i] = nn.p[i] - w.p[i];
        d0[i] = n.p[i] - pv.p[i];
    }
    unit3(d1);
    unit3(d0);
    v0 = path_speed(&w);
    v1 = path_speed(&n);
    for (i = 0; i < 3; i++) out[i] = d0[i] * v0 + (d1[i] * v1 - d0[i] * v0) * t;
    return 1;
}

static int near_wp(const float p[3]) {
    AiTrackHere h;
    if (!ai_track_here(p, 0, &h)) return -1;
    return h.wp;
}

/* One car at one of the two moments (sub_550860): its predicted origin and the spotter's frame there (columns x, z). */
typedef struct Rec {
    const SpotCar *car;
    float pos[2][3], ax[2][3], az[2][3];
    float zraw[2], gz[2], xraw[2], gx[2];
    unsigned char inside[2], outside[2];
} Rec;

/* The network's extrapolation of the car's compact state by dt (sub_5C0B30, spec_son 10.7), then its frame. */
static void predict(const SpotCar *c, const float acc_in[3], int k, Rec *r) {
    static const float k_dt[2] = {0.3f, 1.8f};
    float dt = k_dt[k], adt = fabsf(dt);
    float v[3], a[3], w[3], h, rs, p1[3], d0[3], d1[3], dv[3], kk, sc, vn[3], up[3], wl[3], nrm, head[3], usum[3];
    float n[3], u[3], x[3], z[3], diff, vv;
    int i, wp;
    v[0] = quant(c->vel[0], 32.0f, 255.97f);
    v[1] = quant(c->vel[1], 20.0f, 102.35f);
    v[2] = quant(c->vel[2], 32.0f, 255.97f);
    a[0] = quant(acc_in[0], 32.0f, 63.96875f);
    a[1] = 0;
    a[2] = quant(acc_in[2], 32.0f, 63.96875f);
    w[0] = quant(c->spin[0], 64.0f, 0.984f);
    w[1] = quant(c->spin[1], 64.0f, 3.984f);
    w[2] = quant(c->spin[2], 64.0f, 1.984f);
    h = adt >= 0.4f ? (dt >= 0 ? 0.2f : -0.2f) : (2.0f - 2.5f * adt) * dt * 0.5f;
    rs = adt >= 0.1f ? (dt >= 0 ? 0.05f : -0.05f) : (2.0f - 10.0f * adt) * dt * 0.5f;
    for (i = 0; i < 3; i++) p1[i] = c->pos[i] + (v[i] + a[i] * h * 0.5f) * dt;
    p1[1] += -9.81f * h * 0.5f * dt;
    wp = near_wp(p1);
    path_velocity(wp, c->pos, d0);
    path_velocity(wp, p1, d1);
    for (i = 0; i < 3; i++) {
        dv[i] = (d1[i] - d0[i]) / dt;
        n[i] = v[i] - d0[i];
    }
    vv = dot3(v, v);
    diff = sqrtf(dot3(n, n) / (vv + 0.01f));
    kk = g_path_pred - diff;
    if (kk < 0) kk = 0;
    sc = kk * (dt - h);
    for (i = 0; i < 3; i++) {
        r->pos[k][i] = p1[i] + dv[i] * (sc * dt * 0.5f);
        vn[i] = v[i] + dv[i] * sc + a[i] * h;
    }
    /* The orientation turns by its spin over 0.05 s: only its up vector reaches the frame. */
    for (i = 0; i < 3; i++) {
        up[i] = c->rot[3 + i];
        wl[i] = (c->rot[i] * w[0] + c->rot[3 + i] * w[1] + c->rot[6 + i] * w[2]) * rs;
    }
    nrm = sqrtf(dot3(wl, wl));
    if (nrm > 0) {
        float ax[3], cr[3], cs = cosf(nrm), sn = sinf(nrm), d;
        for (i = 0; i < 3; i++) ax[i] = wl[i] / nrm;
        cross3(ax, up, cr);
        d = dot3(ax, up);
        for (i = 0; i < 3; i++) up[i] = up[i] * cs + cr[i] * sn + ax[i] * d * (1.0f - cs);
    }
    /* The frame (sub_5506A0): z back along twice the unit velocity plus the nearest point's direction, y the up plus the
       point's normal. */
    wp = near_wp(r->pos[k]);
    {
        PathPt pp;
        float wd[3] = {0, 0, 0}, wn[3] = {0, 0, 0};
        if (wp >= 0 && path_pt(wp, &pp)) {
            memcpy(wd, pp.dir, sizeof(wd));
            memcpy(wn, pp.n, sizeof(wn));
        }
        memcpy(head, vn, sizeof(head));
        if (unit3(head)) {
            for (i = 0; i < 3; i++) head[i] *= 2.0f;
        }
        for (i = 0; i < 3; i++) {
            head[i] += wd[i];
            usum[i] = up[i] + wn[i];
        }
    }
    for (i = 0; i < 3; i++) n[i] = -head[i];
    if (!unit3(n)) {
        n[0] = n[1] = 0;
        n[2] = -1.0f;
    }
    memcpy(u, usum, sizeof(u));
    if (!unit3(u)) {
        u[0] = u[2] = 0;
        u[1] = 1.0f;
    }
    cross3(u, n, x);
    unit3(x);
    cross3(x, u, z);
    memcpy(r->ax[k], x, sizeof(x));
    memcpy(r->az[k], z, sizeof(z));
}

/* The gaps of o seen from the player's record s at moment k (sub_550A60); returns the side gap. */
static float gaps(const Rec *s, Rec *o, int k, int keep) {
    float d[3], x, z, gz = 0, gx = 0, g;
    int i;
    for (i = 0; i < 3; i++) d[i] = o->pos[k][i] - s->pos[k][i];
    x = dot3(s->ax[k], d);
    z = dot3(s->az[k], d);
    if (z >= 0) {
        g = z - s->car->rear - o->car->front;
        if (g >= 0) gz = g;
    } else {
        g = z + s->car->front + o->car->rear;
        if (g <= 0) gz = g;
    }
    if (x >= 0) {
        g = x - s->car->left - o->car->right;
        if (g >= 0) gx = g;
    } else {
        g = x + s->car->right + o->car->left;
        if (g <= 0) gx = g;
    }
    if (keep) {
        o->zraw[k] = z;
        o->gz[k] = gz;
        o->xraw[k] = x;
        o->gx[k] = gx;
    }
    return gx;
}

static int alongside(const Rec *o, int k) {
    return o->gz[k] == 0.0f && o->gx[k] != 0.0f;
}

static void acceleration(const SpotCar *c, double clock, float out[3]) {
    Seen *s;
    out[0] = out[1] = out[2] = 0;
    if (c->id < 0) return;
    if (c->id >= g_seen_cap) {
        int nc = c->id + 16;
        Seen *ns = realloc(g_seen, (size_t)nc * sizeof(Seen));
        if (!ns) return;
        memset(ns + g_seen_cap, 0, (size_t)(nc - g_seen_cap) * sizeof(Seen));
        g_seen = ns;
        g_seen_cap = nc;
    }
    s = &g_seen[c->id];
    if (s->on && clock > s->t && clock - s->t < 1.0) {
        int i;
        for (i = 0; i < 3; i++) out[i] = (c->vel[i] - s->vel[i]) / (float)(clock - s->t);
    }
    memcpy(s->vel, c->vel, sizeof(s->vel));
    s->t = clock;
    s->on = 1;
}

static void say(const char *msg, const char *prev) {
    int same = strcasecmp(msg, prev) == 0;
    Event *ev = event_find(msg);
    if (ev && same && fabs(g_now - (double)ev->last) < (double)g_again) return;
    str_copy(g_said, sizeof(g_said), msg);
    g_again = (1.0f + 0.2f * normal()) * 3.5f;
    if (ev) {
        int again = same && fabs(g_now - (double)ev->last) < 7.0;
        if (g_spotlog) note("spot: say %s (%d)", msg, again);
        queue_ask(ev, again ? 1.0 : 0.0, 0, 0, 0);
    } else if (g_event_count > 0) {
        note("Could not find commentary event \"%s\"", msg);
    }
}

static Rec *g_recs;
static int g_rec_cap;

static void look(const SpotFrame *f) {
    const SpotCar *pl = f->player;
    float behind = settings_value("Spotter Behind", 10.0f), speed2, alig, acc[3], plv;
    char prev[64];
    Rec me;
    int i, kept = 0, near = 0, left[2] = {0, 0}, right[2] = {0, 0};
    if (fabs(f->clock - (double)g_look_at) < 0.25) return;
    g_look_at = (float)f->clock;
    if (settings_value("Spotter Detail", 3) == 0 || !f->oval || !pl) return;
    str_copy(prev, sizeof(prev), g_said);
    g_said[0] = 0;
    if (!pl->present || !f->racing) return;
    speed2 = dot3(pl->vel, pl->vel);
    if (speed2 < 225.0f) return;
    alig = -dot3(pl->vel, pl->rot + 6) / sqrtf(speed2);
    if (alig < 0.9f) return;
    memset(&me, 0, sizeof(me));
    me.car = pl;
    acceleration(pl, f->clock, acc);
    predict(pl, acc, 0, &me);
    predict(pl, acc, 1, &me);
    if (f->count > g_rec_cap) {
        Rec *nr = realloc(g_recs, (size_t)f->count * sizeof(Rec));
        if (!nr) return;
        g_recs = nr;
        g_rec_cap = f->count;
    }
    plv = sqrtf(speed2);
    for (i = 0; i < f->count; i++) {
        const SpotCar *c = &f->cars[i];
        Rec *o = &g_recs[kept];
        float l0, l1, gmax, gmin, d[3], rel[3];
        int k;
        acceleration(c, f->clock, acc);
        if (!c->present) continue;
        /* (The port skips the extrapolation of a car too far to be near: 0.3 s cannot bring it within the zone.) */
        for (k = 0; k < 3; k++) {
            d[k] = c->pos[k] - pl->pos[k];
            rel[k] = c->vel[k] - pl->vel[k];
        }
        if (sqrtf(dot3(d, d)) > behind + 30.0f + 0.5f * (sqrtf(dot3(rel, rel)) + plv)) continue;
        memset(o, 0, sizeof(*o));
        o->car = c;
        predict(c, acc, 0, o);
        predict(c, acc, 1, o);
        l0 = gaps(&me, o, 0, 1);
        l1 = gaps(&me, o, 1, 1);
        if (!((l0 > l1 ? l0 : l1) > -10.0f && (l0 < l1 ? l0 : l1) < 10.0f)) continue;
        gmax = o->gz[0] > o->gz[1] ? o->gz[0] : o->gz[1];
        gmin = o->gz[0] < o->gz[1] ? o->gz[0] : o->gz[1];
        if (!(behind > gmax && gmin > -0.4f * behind)) continue;
        near = 1;
        if (alongside(o, 0) || alongside(o, 1) || o->zraw[0] * o->zraw[1] <= 0.0f) kept++;
    }
    if (!near) return;
    for (i = 0; i < kept; i++) {
        Rec *o = &g_recs[i];
        int side = 0, k;
        for (k = 0; k < 2; k++) {
            int a = alongside(o, k), cross = k == 1 && o->zraw[0] * o->zraw[1] < 0.0f, j;
            if (!a && !cross) continue;
            if (side == 0) {
                float x = a ? o->gx[k] : o->zraw[0] / (o->zraw[0] - o->zraw[1]) * (o->xraw[1] - o->xraw[0]) + o->xraw[0];
                side = x > 0.0f ? 1 : -1;
            }
            if (side > 0) {
                o->inside[k] = 1;
                if (left[k] == 0) left[k] = 1;
                else if (left[k] == 1) {
                    for (j = 0; j < i; j++) {
                        if (g_recs[j].inside[k] && gaps(&me, &g_recs[j], k, 0) != 0.0f) {
                            left[k] = 2;
                            break;
                        }
                    }
                }
            } else {
                o->outside[k] = 1;
                if (right[k] == 0) right[k] = 1;
                else if (right[k] == 1) {
                    for (j = 0; j < i; j++) {
                        if (g_recs[j].outside[k] && gaps(&me, &g_recs[j], k, 0) != 0.0f) {
                            right[k] = 2;
                            break;
                        }
                    }
                }
            }
        }
    }
    /* A car alongside in 1.8 s but not in 0.3 s on a side: the last phrase is "Clear", nothing said. */
    if ((left[0] == 0 && left[1] > 0) || (right[0] == 0 && right[1] > 0)) {
        str_copy(g_said, sizeof(g_said), "Clear");
        return;
    }
    str_copy(g_said, sizeof(g_said), prev);
    if (left[0] > 0 && right[0] > 0) {
        say("Cars Both Sides", prev);
    } else if (left[0] > 0) {
        say(strcasecmp(prev, "Cars Both Sides") == 0 ? "Clear Outside" : left[0] <= 1 ? "Car Inside" : "Cars Inside", prev);
    } else if (right[0] > 0) {
        say(strcasecmp(prev, "Cars Both Sides") == 0 ? "Clear Inside" : right[0] <= 1 ? "Car Outside" : "Cars Outside", prev);
    } else {
        /* The game's choice of "Clear Inside" / "Clear Outside" here asks the last phrase to be both "Car Inside" and
           "Cars Inside" (likewise outside): it never passes. */
        if (!prev[0]) {
            Event *ev = event_find("Clear");
            if (ev && ev->last < (float)(f->clock - 5.25)) ev->last = (float)(f->clock - 5.25);
            str_copy(prev, sizeof(prev), "Clear");
            str_copy(g_said, sizeof(g_said), "Clear");
        }
        say("Clear", prev);
    }
}

void spotter_frame(const SpotFrame *f) {
    uint64_t t0 = prof_now();
    if (!f) return;
    g_now = f->clock;
    g_session = f->session;
    if (g_event_count > 0) look(f);
    queue_play();
    clips_feed();
    /* Counted with the sound's step (prof "sound"). */
    prof_add(PROF_SOUND, prof_now() - t0);
}
