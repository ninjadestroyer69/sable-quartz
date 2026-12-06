/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netreplay.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "netproto.h"
#include "netrpwin.h"
#include "physrp.h"
#include "physrp_keys.h"
#include "plat.h"
#include "port.h"
#include "settings.h"
#include "spin.h"
#include "track.h"
#include "water.h"

/* The re-simulation (netreplay.h; docs/MULTIPLAYER.md, "Cheating: the re-simulation"; manual, "Multiplayer: the
   re-simulation"). */

_Static_assert(PHYSRP_KEY_COUNT <= RPW_KEYS_MAX, "the window holds every key the physics reads");
_Static_assert(PHYSRP_PORT_COUNT <= RPW_PORTS_MAX, "the window holds every port choice the physics reads");
_Static_assert(NET_RP_REASONS == NETREPLAY_REASONS - 1, "the wire's refusals are the recorder's");

static void (*g_say)(const char *);

static void say(const char *fmt, ...) {
    char line[640];
    va_list ap;
    if (!g_say) return;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    g_say(line);
}

void netreplay_set_log(void (*s)(const char *line)) {
    g_say = s;
}

static uint64_t now_us(void) {
    return thread_now_us();
}

static uint64_t fnv64(const uint8_t *p, size_t n) {
    uint64_t h = 0xCBF29CE484222325ull;
    size_t i;
    for (i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}

static const char *const k_keys[PHYSRP_KEY_COUNT] = {PHYSRP_KEYS};
static const PortChoice k_ports[PHYSRP_PORT_COUNT] = {PHYSRP_PORTS};

static void read_keys(float keys[PHYSRP_KEY_COUNT], float ports[PHYSRP_PORT_COUNT]) {
    int k;
    /* NaN: the player file has no such key (the physics then takes its own default) */
    for (k = 0; k < PHYSRP_KEY_COUNT; k++) keys[k] = settings_value(k_keys[k], NAN);
    for (k = 0; k < PHYSRP_PORT_COUNT; k++) ports[k] = port_value(k_ports[k]);
}

const char *netreplay_reason_name(int reason) {
    static const char *const k[NETREPLAY_REASONS] = {"ok", "nothing recorded", "the car touched between two calls", "a contact",
                                                     "a draw of the game's tables", "a broken car", "the wet", "the pits",
                                                     "Brake Help", "too big", "a call's steps not all recorded"};
    return reason >= 0 && reason < NETREPLAY_REASONS ? k[reason] : "?";
}

/* ---- the session's track ---- */

static struct {
    int on;
    char gdb[PATH_CAP], veh[PATH_CAP];
    float tire_wear, fuel_mult;
    float draft[7];
    unsigned draft_mask;
    int has_draft, has_line;
    PhysLine line;
    PhysTrackQuery query;
} g_trk;
static unsigned g_trk_serial;

static void rec_free(void);
static void copy_forget(void);
static void judge_forget_all(void);
static void job_end(void);

void netreplay_track(const NetReplayTrack *t) {
    rec_free();
    job_end();
    copy_forget();
    judge_forget_all();
    memset(&g_trk, 0, sizeof(g_trk));
    g_trk_serial++;
    if (!t) return;
    str_copy(g_trk.gdb, sizeof(g_trk.gdb), t->gdb_path ? t->gdb_path : "");
    str_copy(g_trk.veh, sizeof(g_trk.veh), t->veh_path ? t->veh_path : "");
    g_trk.tire_wear = t->tire_wear;
    g_trk.fuel_mult = t->fuel_mult;
    if (t->draft) {
        memcpy(g_trk.draft, t->draft, sizeof(g_trk.draft));
        g_trk.has_draft = 1;
    }
    g_trk.draft_mask = t->draft_mask;
    if (t->line) {
        g_trk.line = *t->line;
        g_trk.has_line = 1;
    }
    g_trk.query = t->query;
    g_trk.on = 1;
}

/* The copy (physrp.c, physrp_mb.c) is built where RFV_RESIM_COPY is defined, the PC (cmake/sources.cmake,
   RFV_SOURCES_RESIM): its questions, its loading, the replay, the self-test and the server's judge. Elsewhere (the Vita,
   which never hosts) the recorder alone answers a server's asks; the judge does nothing. */
#ifdef RFV_RESIM_COPY

/* ---- the copy's questions (physrp.h): answered from the window being replayed ---- */

static const RpWindow *g_qw; /* the window the copy runs (its keys and choices) */
static int g_q_surface;      /* the call's ~Dry Line surface present (dry: its cells give 0) */

float rp_settings_value(const char *key, float fallback) {
    int k;
    if (g_qw) {
        for (k = 0; k < g_qw->nkeys && k < PHYSRP_KEY_COUNT; k++) {
            if (strcmp(key, k_keys[k]) == 0) return isnan(g_qw->keys[k]) ? fallback : g_qw->keys[k];
        }
    }
    return fallback;
}

float rp_port_value(PortChoice c) {
    int k;
    if (g_qw) {
        for (k = 0; k < g_qw->nports && k < PHYSRP_PORT_COUNT; k++) {
            if (k_ports[k] == c) return g_qw->ports[k];
        }
    }
    return port_fixed(c);
}

int rp_port_on(PortChoice c) {
    return rp_port_value(c) >= 0.5f;
}

/* No standing water (a window with some is not sent: NETREPLAY_WET); the surface present when the client's was, every
   cell dry. */
int rp_water_present(void) {
    return 0;
}

float rp_water_depth(float x, float z) {
    (void)x;
    (void)z;
    return 0.0f;
}

int rp_water_surface_present(void) {
    return g_q_surface;
}

float rp_water_surface_wet(float x, float z) {
    (void)x;
    (void)z;
    return g_q_surface ? 0.0f : -1.0f;
}

int rp_track_height(float x, float z, float y_hint, float *y, float normal[3]) {
    return track_height_draw(x, z, y_hint, y, normal);
}

/* The lines met are the session's (timing, the pit lane: the window's environment), never the car's dynamics. */
int rp_track_triggers(const float a[3], const float b[3]) {
    (void)a;
    (void)b;
    return 0;
}

int rp_track_trigger_cuts(const float s[3], const float (*ends)[3], int n, int want, TrackTriggerCut out[TRIGGER_N]) {
    (void)s;
    (void)ends;
    (void)n;
    (void)want;
    (void)out;
    return 0;
}

int rp_garage_vehicle_setup(const char *path) {
    (void)path;
    return 1;
}

void rp_garage_rules_vehicle(void) {
}

#endif /* RFV_RESIM_COPY */

/* ---- the recorder ---- */

#define NR_CALLS 4096
#define NR_SNAPS 48
#define NR_RUNS 16
#define NR_SNAP_EVERY 0.5

enum { F_CONTACT = 1, F_DRAW = 2, F_WET = 8, F_PIT = 16, F_AID = 32, F_STEPS = 64 };

typedef struct NrCall {
    uint32_t seq, run;
    double clock0, clock1;
    float dt;
    int8_t shift, select_gear;
    uint8_t passes, got, flags, open, after;
    unsigned draws0;
    PhysRpEnv env;
    float wake_end[2][3];
    float pos[3], vel[3];
    uint64_t hash_end;
    RpwPass pass[RPW_PASSES_MAX];
} NrCall;

typedef struct NrSnap {
    uint32_t seq, run; /* the call it comes before, its run */
    double clock0;
    int bytes;         /* 0: not taken (a ground of no scene's material) */
    uint8_t *data;
    uint64_t hash;
} NrSnap;

typedef struct NrRun {
    uint32_t run;
    uint64_t sig;
    float keys[PHYSRP_KEY_COUNT], ports[PHYSRP_PORT_COUNT];
    int nsettings;
    uint16_t settings[RPW_SETTINGS_MAX];
} NrRun;

static struct {
    int on;
    NrCall *call;
    NrSnap snap[NR_SNAPS];
    NrRun runs[NR_RUNS];
    uint32_t seq, run, runs_made;
    int nsnap, bytes, prev_ok;
    double snap_clock;
    uint64_t prev_hash;
    float keys[PHYSRP_KEY_COUNT], ports[PHYSRP_PORT_COUNT];
    NrCall *cur, *last; /* the call under way, the last one ended */
    uint64_t us;
    unsigned calls;
} R;

/* The window being sent (deflated) and its parts' progress. */
static struct {
    uint8_t *z;
    int total, sent, parts;
    uint16_t serial;
    int credit;
} g_out;
static int g_fake;

static void rec_free(void) {
    int k;
    if (R.call || R.nsnap) say("net: resim: the recorder ends (%u calls, %u runs, %.1f ms in all)", R.calls, R.runs_made, (double)R.us / 1000.0);
    free(R.call);
    for (k = 0; k < NR_SNAPS; k++) free(R.snap[k].data);
    memset(&R, 0, sizeof(R));
    free(g_out.z);
    memset(&g_out, 0, sizeof(g_out));
}

void netreplay_record(int on) {
    if (on && !R.on) {
        if (!R.call) {
            R.call = calloc(NR_CALLS, sizeof(NrCall));
            if (!R.call) return;
            say("net: resim: the recorder starts (%d calls, %d states of the car kept: %u KiB)", NR_CALLS, NR_SNAPS,
                (unsigned)(NR_CALLS * sizeof(NrCall) / 1024));
        }
        R.on = 1;
        R.prev_ok = 0;
    } else if (!on && R.on) {
        R.on = 0;
        R.prev_ok = 0;
        R.cur = R.last = 0;
        say("net: resim: the recorder stops (%u calls so far, %.1f ms in all, %.1f us a call)", R.calls, (double)R.us / 1000.0,
            R.calls ? (double)R.us / R.calls : 0.0);
    }
}

static int env_wet(const PhysRpEnv *e) {
    /* What the copy cannot answer: standing water under a wheel, a surface's wet cells (the weather itself is given) */
    return water_any() || (e->water_surface && !water_surface_dry());
}

static NrRun *run_of(uint32_t run) {
    NrRun *r = &R.runs[run % NR_RUNS];
    return r->run == run ? r : 0;
}

static void snap_take(NrCall *c) {
    NrSnap *s = &R.snap[R.nsnap % NR_SNAPS];
    int n;
    if (!s->data || s->bytes < R.bytes) {
        uint8_t *d = realloc(s->data, (size_t)R.bytes);
        if (!d) return;
        s->data = d;
    }
    n = phys_rp_take(s->data, R.bytes);
    s->seq = c->seq;
    s->run = c->run;
    s->clock0 = c->clock0;
    s->bytes = n == R.bytes ? n : 0;
    s->hash = s->bytes ? fnv64(s->data, (size_t)s->bytes) : 0;
    R.nsnap++;
    R.snap_clock = c->clock0;
}

static int g_self; /* the test word "mprpself" */
static double g_self_next;

void netreplay_call_begin(double clock0) {
    float keys[PHYSRP_KEY_COUNT], ports[PHYSRP_PORT_COUNT];
    uint64_t t0, h;
    NrCall *c;
    int bytes, fresh;
    R.cur = 0;
    if (!R.on || !R.call) return;
    t0 = now_us();
    bytes = phys_rp_bytes();
    if (bytes <= 0 || bytes > RPW_STATE_MAX) {
        R.prev_ok = 0;
        return;
    }
    h = phys_rp_car_hash();
    read_keys(keys, ports);
    fresh = !R.prev_ok || h != R.prev_hash || bytes != R.bytes || memcmp(keys, R.keys, sizeof(keys)) != 0 ||
            memcmp(ports, R.ports, sizeof(ports)) != 0;
    if (fresh) {
        /* a new run: the car touched since the last call (or the first call, a key or a choice changed) */
        NrRun *r;
        int n = phys_setting_count(), k;
        R.run = ++R.runs_made;
        r = &R.runs[R.run % NR_RUNS];
        memset(r, 0, sizeof(*r));
        r->run = R.run;
        r->sig = n <= RPW_SETTINGS_MAX ? phys_rp_sig() : 0;
        memcpy(r->keys, keys, sizeof(keys));
        memcpy(r->ports, ports, sizeof(ports));
        r->nsettings = n <= RPW_SETTINGS_MAX ? n : 0;
        for (k = 0; k < r->nsettings; k++) {
            const PhysSetting *s = phys_setting(k);
            r->settings[k] = (uint16_t)(s && s->setting > 0 ? s->setting : 0);
        }
        memcpy(R.keys, keys, sizeof(keys));
        memcpy(R.ports, ports, sizeof(ports));
        R.bytes = bytes;
    }
    c = &R.call[R.seq % NR_CALLS];
    memset(c, 0, offsetof(NrCall, pass));
    c->seq = R.seq;
    c->run = R.run;
    c->clock0 = c->clock1 = clock0;
    phys_rp_env_take(&c->env);
    c->draws0 = phys_rp_draws();
    if (env_wet(&c->env)) c->flags |= F_WET;
    if (c->env.pit_lane || c->env.ctx.pit_state != 0) c->flags |= F_PIT;
    if (settings_value("Brake Help", 0) > 0) c->flags |= F_AID;
    if (fresh || clock0 >= R.snap_clock + NR_SNAP_EVERY - 1e-9 || clock0 < R.snap_clock) snap_take(c);
    c->open = 1;
    R.cur = c;
    R.us += now_us() - t0;
}

void netreplay_pass(const PhysInput *in) {
    NrCall *c = R.cur;
    if (!c || !c->open) return;
    if (c->got < RPW_PASSES_MAX) rpw_pass_from(&c->pass[c->got], in);
    if (c->got < 255) c->got++;
}

void netreplay_call_end(const PhysInput *in, float dt) {
    NrCall *c = R.cur;
    PhysRpEnv e;
    float rot[9];
    uint64_t t0;
    int passes;
    if (!c || !c->open) return;
    t0 = now_us();
    c->open = 0;
    c->dt = dt;
    c->shift = (int8_t)(in->shift > 0 ? 1 : in->shift < 0 ? -1 : 0);
    c->select_gear = (int8_t)(in->select_gear == PHYS_NO_GEAR ? PHYS_NO_GEAR
                                                               : in->select_gear < -1 ? -1
                                                               : in->select_gear > PHYS_GEARS_MAX ? PHYS_GEARS_MAX
                                                                                                  : in->select_gear);
    passes = (int)(dt * 360.0f + 0.5f);
    if (passes < 1) passes = 1;
    c->passes = (uint8_t)(passes > 255 ? 255 : passes);
    if (!(dt > 0) || dt > 0.05f || passes > RPW_PASSES_MAX || c->got != passes || c->shift != in->shift) c->flags |= F_STEPS;
    if (phys_rp_draws() != c->draws0) c->flags |= F_DRAW;
    phys_rp_env_take(&e);
    memcpy(c->wake_end, e.wake, sizeof(c->wake_end));
    phys_rp_pose(c->pos, rot, c->vel);
    c->hash_end = phys_rp_car_hash();
    R.prev_hash = c->hash_end;
    R.prev_ok = 1;
    R.cur = 0;
    R.last = c;
    R.seq++;
    R.calls++;
    R.us += now_us() - t0;
}

void netreplay_call_after(double clock1) {
    if (R.last && !R.last->after && R.last->seq + 1 == R.seq) {
        R.last->clock1 = clock1;
        R.last->after = 1;
    }
}

void netreplay_contact(int rec_kind) {
    /* the track's own walls and ground, with grip or without (an immovable wall), are the copy's too; another car or an
       object is not replayed */
    if (R.last && R.last->seq + 1 == R.seq && rec_kind != PHYS_REC_TRACK && rec_kind != PHYS_REC_IMMOVABLE)
        R.last->flags |= F_CONTACT;
}

static int reason_of(unsigned flags) {
    if (flags & F_CONTACT) return NETREPLAY_CONTACT;
    if (flags & F_DRAW) return NETREPLAY_DRAW;
    if (flags & F_WET) return NETREPLAY_WET;
    if (flags & F_PIT) return NETREPLAY_PIT;
    if (flags & F_AID) return NETREPLAY_AID;
    if (flags & F_STEPS) return NETREPLAY_STEPS;
    return NETREPLAY_OK;
}

static const NrCall *call_at(uint32_t seq) {
    const NrCall *c;
    if (!R.call || seq >= R.seq || R.seq - seq > NR_CALLS) return 0;
    c = &R.call[seq % NR_CALLS];
    return c->seq == seq ? c : 0;
}

/* The window over [t0, t1]: from the first state kept at or after t0 to the last one at or before t1 of the same run,
   RPW_CALLS_MIN to RPW_CALLS_MAX calls between them. 0 none (*status: why). */
static int window_find(double t0, double t1, const NrSnap **a_out, const NrSnap **b_out, int *status) {
    int k, m, any = 0;
    *status = NETREPLAY_NODATA;
    for (k = R.nsnap > NR_SNAPS ? R.nsnap - NR_SNAPS : 0; k < R.nsnap; k++) {
        const NrSnap *a = &R.snap[k % NR_SNAPS];
        if (!a->bytes || a->clock0 < t0 - 1e-6 || a->clock0 > t1 || !call_at(a->seq)) continue;
        any = 1;
        for (m = R.nsnap - 1; m > k; m--) {
            const NrSnap *b = &R.snap[m % NR_SNAPS];
            uint32_t n = b->seq - a->seq;
            if (b->run != a->run || !b->bytes || b->clock0 > t1 + 1e-6 || n > RPW_CALLS_MAX) continue;
            if (n < RPW_CALLS_MIN) break;
            *a_out = a;
            *b_out = b;
            *status = NETREPLAY_OK;
            return 1;
        }
    }
    if (any) *status = NETREPLAY_BREAK;
    return 0;
}

/* The window's calls into w (its state and calls pointing into the record: not freed by rpw_free). */
static int window_fill(const NrSnap *a, const NrSnap *b, RpWindow *w, int *status) {
    const NrRun *run = run_of(a->run);
    unsigned flags = 0;
    int n = (int)(b->seq - a->seq), j, k;
    memset(w, 0, sizeof(*w));
    if (!run || !run->sig) {
        *status = NETREPLAY_BREAK;
        return 0;
    }
    w->call = calloc((size_t)n, sizeof(RpwCall));
    if (!w->call) {
        *status = NETREPLAY_BIG;
        return 0;
    }
    w->sig = run->sig;
    w->nkeys = PHYSRP_KEY_COUNT;
    memcpy(w->keys, run->keys, sizeof(run->keys));
    w->nports = PHYSRP_PORT_COUNT;
    memcpy(w->ports, run->ports, sizeof(run->ports));
    w->nsettings = run->nsettings;
    memcpy(w->settings, run->settings, sizeof(w->settings[0]) * (size_t)run->nsettings);
    w->state_bytes = a->bytes;
    w->state = a->data;
    w->calls = n;
    for (j = 0; j < n; j++) {
        const NrCall *c = call_at(a->seq + (uint32_t)j);
        RpwCall *o = &w->call[j];
        if (!c || c->run != a->run || !c->after) {
            free(w->call);
            w->call = 0;
            *status = NETREPLAY_BREAK;
            return 0;
        }
        flags |= c->flags;
        o->clock1 = c->clock1;
        o->dt = c->dt;
        o->shift = c->shift;
        o->select_gear = c->select_gear;
        o->passes = c->passes;
        o->env = c->env;
        o->wake_mid = memcmp(c->wake_end, c->env.wake, sizeof(c->wake_end)) != 0;
        memcpy(o->wake_end, c->wake_end, sizeof(o->wake_end));
        for (k = 0; k < c->passes && k < RPW_PASSES_MAX; k++) {
            o->pass[k] = c->pass[k];
            if (g_fake) {
                /* "mpcheat=cmd": the commands made up afterwards (a hair more lock and less throttle than driven) */
                o->pass[k].steer = o->pass[k].steer * 0.98f + 0.02f;
                o->pass[k].throttle *= 0.97f;
            }
        }
        if (j == n - 1) memcpy(w->end_pos, c->pos, sizeof(w->end_pos));
    }
    w->end_hash = b->hash;
    *status = reason_of(flags);
    if (*status != NETREPLAY_OK) {
        free(w->call);
        w->call = 0;
        return 0;
    }
    return 1;
}

static uint8_t *deflate_window(const RpWindow *w, int *zbytes, int *raw_bytes) {
    size_t cap = RPW_RAW_MAX, raw;
    uint8_t *buf = malloc(cap), *z;
    uLongf zn;
    *zbytes = *raw_bytes = 0;
    if (!buf) return 0;
    raw = rpw_write(w, buf, cap);
    if (!raw) {
        free(buf);
        return 0;
    }
    zn = compressBound((uLong)raw);
    z = malloc(zn);
    if (!z || compress2(z, &zn, buf, (uLong)raw, 6) != Z_OK) {
        free(z);
        free(buf);
        return 0;
    }
    free(buf);
    *zbytes = (int)zn;
    *raw_bytes = (int)raw;
    return z;
}

/* The bytes of the last window made (the self-test reads them back as the server would). */
static int g_out_raw;
static const NrSnap *g_last_a, *g_last_b;

int netreplay_answer(uint16_t serial, double t0, double t1, int *status) {
    const NrSnap *a = 0, *b = 0;
    RpWindow w;
    uint8_t *z;
    uint64_t us = now_us();
    int zn, raw;
    free(g_out.z);
    memset(&g_out, 0, sizeof(g_out));
    g_last_a = g_last_b = 0;
    if (!window_find(t0, t1, &a, &b, status) || !window_fill(a, b, &w, status)) return 0;
    z = deflate_window(&w, &zn, &raw);
    free(w.call);
    if (!z || zn > NET_RP_MAX) {
        free(z);
        *status = NETREPLAY_BIG;
        return 0;
    }
    g_out.z = z;
    g_out.total = zn;
    g_out.parts = (zn + NET_RP_PART - 1) / NET_RP_PART;
    g_out.serial = serial;
    g_out_raw = raw;
    g_last_a = a;
    g_last_b = b;
    *status = NETREPLAY_OK;
    say("net: resim: window %u made: %.3f .. %.3f s, %u calls, %d bytes (%d before deflate, the car's state %d), %.2f ms", serial,
        a->clock0, call_at(b->seq - 1) ? call_at(b->seq - 1)->clock1 : 0.0, (unsigned)(b->seq - a->seq), zn, raw, a->bytes,
        (double)(now_us() - us) / 1000.0);
    return 1;
}

int netreplay_answer_part(int budget, uint16_t *serial, int *part, int *parts, int *total, uint8_t *data, int *len) {
    int at, n;
    if (!g_out.z || g_out.sent >= g_out.parts) return 0;
    g_out.credit += budget > 0 ? budget : 0;
    if (g_out.credit > 4 * NET_RP_PART) g_out.credit = 4 * NET_RP_PART;
    at = g_out.sent * NET_RP_PART;
    n = g_out.total - at < NET_RP_PART ? g_out.total - at : NET_RP_PART;
    if (g_out.credit < n) return 0;
    g_out.credit -= n;
    *serial = g_out.serial;
    *part = g_out.sent;
    *parts = g_out.parts;
    *total = g_out.total;
    memcpy(data, g_out.z + at, (size_t)n);
    *len = n;
    g_out.sent++;
    return 1;
}

#ifdef RFV_RESIM_COPY

/* ---- the copy: loaded for a car, set up for a window ---- */

static struct {
    int loaded;
    unsigned trk;
    char veh[PATH_CAP];
    uint8_t code[8];
    int body;
    float keys[RPW_KEYS_MAX], ports[RPW_PORTS_MAX];
    int nkeys, nports;
    uint64_t sig;
} g_cp;

static void copy_forget(void) {
    memset(&g_cp, 0, sizeof(g_cp));
}

/* The copy loaded as the client's car is (its VEH, its record's code, its body, the session's track), with the window's
   keys and choices; 1 ready. A copy already loaded so is kept. */
static int copy_load(const NetReplayCar *car, const RpWindow *w, float *ms) {
    uint64_t t0 = now_us();
    PhysPartModel pm;
    unsigned long long rs;
    int ok;
    *ms = 0;
    if (g_cp.loaded && g_cp.trk == g_trk_serial && g_cp.body == car->body && strcmp(g_cp.veh, car->veh) == 0 &&
        memcmp(g_cp.code, car->code, 8) == 0 && g_cp.nkeys == w->nkeys && g_cp.nports == w->nports &&
        memcmp(g_cp.keys, w->keys, sizeof(float) * (size_t)w->nkeys) == 0 &&
        memcmp(g_cp.ports, w->ports, sizeof(float) * (size_t)w->nports) == 0)
        return 1;
    copy_forget();
    rs = *thread_rand_state();
    g_qw = w;
    rp_phys_set_upgrade_code(0, 0, 0);
    rp_phys_set_upgrade_code(car->veh, 0, car->code);
    rp_phys_set_track(g_trk.gdb);
    rp_phys_set_track_mults(g_trk.tire_wear, g_trk.fuel_mult);
    rp_phys_set_drafting(g_trk.has_draft ? g_trk.draft : 0, g_trk.draft_mask);
    rp_phys_set_track_query(g_trk.query);
    rp_phys_set_line(g_trk.has_line ? &g_trk.line : 0);
    ok = rp_phys_load_body(car->veh, car->body) && rp_phys_rp_bytes() > 0;
    if (ok && spin_part_model(car->body, &pm)) rp_phys_set_part_model(&pm);
    g_qw = 0;
    *thread_rand_state() = rs;
    *ms = (float)(now_us() - t0) / 1000.0f;
    if (!ok) return 0;
    g_cp.loaded = 1;
    g_cp.trk = g_trk_serial;
    str_copy(g_cp.veh, sizeof(g_cp.veh), car->veh);
    memcpy(g_cp.code, car->code, 8);
    g_cp.body = car->body;
    g_cp.nkeys = w->nkeys;
    g_cp.nports = w->nports;
    memcpy(g_cp.keys, w->keys, sizeof(float) * (size_t)w->nkeys);
    memcpy(g_cp.ports, w->ports, sizeof(float) * (size_t)w->nports);
    g_cp.sig = rp_phys_rp_sig();
    return 1;
}

/* ---- the replay ---- */

/* The server's own reasons not to judge a window (beyond the client's refusals). */
enum {
    S_SIG = 1, /* a physics of another precision or another version */
    S_LOAD,    /* the car not loaded */
    S_SETUP,   /* its setup not the copy's settings */
    S_CONTACT, /* the replay met something but the track */
    S_DRAW,    /* the replay drew from the tables */
    S_WAKE,    /* a wake given at two collision steps of one call */
    S_NEAR,    /* another car near it (the server's view) */
    S_PITS,    /* in the pits (the states it sent) */
    S_STATES,  /* too few of its states to compare with */
    S_BAD,     /* a window that does not read */
    S_CLOCK,   /* its calls' clocks back over one another (counted as a refusal the server cannot confirm) */
    S_SKIPS
};

const char *netreplay_skip_name(int reason) {
    static const char *const k[S_SKIPS] = {"",
                                           "another physics (precision or version)",
                                           "the car not loaded",
                                           "its setup",
                                           "a contact in the replay",
                                           "a draw in the replay",
                                           "a wake at two collision steps",
                                           "another car near",
                                           "in the pits",
                                           "too few states",
                                           "a window that does not read",
                                           "its clock moved back over its calls"};
    return reason > 0 && reason < S_SKIPS ? k[reason] : "?";
}

typedef struct NjState {
    double t;
    float p[3], v[3];
    uint8_t pits, near;
} NjState;

#define NJ_WIN 512 /* the states of an asked span and their stragglers (its 3 s at most, 1 s before it and 0.5 s after): 4.5 s
                      at the modern network's fastest, NET_HZ_MAX (100 a second; the game's fastest was 35) */

typedef struct NrJob {
    int on, slot, self, phase, call;
    RpWindow w;
    NetReplayCar car;
    NjState st[NJ_WIN];
    int nst;
    /* the self-test's own record: each call's pose, the state after the last call */
    const NrSnap *self_b;
    uint32_t self_seq;
    int self_first, self_calls_equal;
    float self_gap;
    /* what the replay saw */
    int skip, soft, hooks, far, matched, timing, steps, give, broken;
    float gap, vgap, load_ms;
    double far_t;
    unsigned draws0;
    uint64_t run_us;
    int bytes, raw;
    float start_pos[3], start_vel[3];
    int hash_equal, diff_line, diff_at;
} NrJob;

static NrJob g_job;

static void job_end(void) {
    rpw_free(&g_job.w);
    g_job.on = 0;
}

/* The copy's general pass at its collision step: the wake the session's field gave the car there. */
static const RpwCall *g_hook_call;
static int rp_general(float t_into_call) {
    (void)t_into_call;
    g_job.hooks++;
    if (g_hook_call && g_hook_call->wake_mid) rp_phys_set_wake(g_hook_call->wake_end[0], g_hook_call->wake_end[1]);
    /* 0: the player's own pass, as with no field */
    return 0;
}

typedef struct PassCtx {
    const RpwCall *c;
    int k;
} PassCtx;

static void rp_pass(void *ctx, float h, PhysInput *out) {
    PassCtx *p = ctx;
    (void)h;
    if (p->k < p->c->passes) rpw_pass_to(&p->c->pass[p->k], out);
    p->k++;
}

static float dist3(const float a[3], const float b[3]) {
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}

static uint32_t stamp_ms(double t) {
    return t <= 0 ? 0 : t >= 4.0e6 ? 4000000000u : (uint32_t)(t * 1000.0 + 0.5);
}

#define TOL_POS 0.05f /* m */
#define TOL_VEL 0.1f  /* m/s: the states' speeds are sent to 1/32 m/s */

/* The stamps (ms) at which the car stands where call c left it: from the call's end to the next call's start, which differ
   when the client's clock was moved to the server's between the two (race_clock_shift: net.c's clock_frame and
   client_clock, forwards or back), the car not stepped meanwhile. */
static void call_rest(const RpWindow *w, int c, uint32_t *lo, uint32_t *hi) {
    uint32_t e = stamp_ms(w->call[c].clock1), n = c + 1 < w->calls ? stamp_ms(w->call[c + 1].clock1 - w->call[c + 1].dt) : e;
    *lo = e < n ? e : n;
    *hi = e < n ? n : e;
}

/* A pose after call j (or the start: j -1) against the states the client sent stamped then. */
static void compare_at(NrJob *j, int call, const float pos[3], const float vel[3]) {
    int i;
    uint32_t lo = 0, hi = 0;
    if (j->self) return;
    if (call >= 0) call_rest(&j->w, call, &lo, &hi);
    for (i = 0; i < j->nst; i++) {
        NjState *s = &j->st[i];
        float dp, dv;
        uint32_t t = stamp_ms(s->t);
        if (call >= 0 ? t < lo || t > hi : fabs(s->t - (j->w.call[0].clock1 - j->w.call[0].dt)) > 0.0011) continue;
        if (s->near & 1) j->soft = j->soft ? j->soft : S_NEAR;
        if (s->pits) j->soft = j->soft ? j->soft : S_PITS;
        dp = dist3(pos, s->p);
        dv = dist3(vel, s->v);
        j->matched++;
        s->near |= 0x80; /* matched */
        if (dp > j->gap) j->gap = dp;
        if (dv > j->vgap) j->vgap = dv;
        if (dp > TOL_POS || dv > TOL_VEL) {
            if (!j->far) j->far_t = s->t;
            j->far++;
        }
    }
}

/* The window's setup and its state given to the copy: 0 a skip (j->skip), -1 a state refused (apart), 1 ready. */
static int job_setup(NrJob *j) {
    int n, k, r;
    float zero[3] = {0, 0, 0};
    unsigned long long rs;
    for (k = 1; k < j->w.calls; k++) {
        /* each call's stamps after the one before's: a clock moved back over a call leaves its states' stamps ambiguous */
        uint32_t lo0, hi0, lo1, hi1;
        call_rest(&j->w, k - 1, &lo0, &hi0);
        call_rest(&j->w, k, &lo1, &hi1);
        if (lo1 <= hi0) {
            j->skip = S_CLOCK;
            return 0;
        }
    }
    if (!copy_load(&j->car, &j->w, &j->load_ms)) {
        j->skip = S_LOAD;
        return 0;
    }
    if (j->w.sig != g_cp.sig) {
        j->skip = S_SIG;
        return 0;
    }
    n = rp_phys_setting_count();
    if (n != j->w.nsettings) {
        j->skip = S_SETUP;
        return 0;
    }
    for (k = 0; k < n; k++) {
        PhysSetting *s = rp_phys_setting(k);
        if (!s || (int)j->w.settings[k] >= (s->count > 0 ? s->count : 1)) {
            j->skip = S_SETUP;
            return 0;
        }
        s->setting = j->w.settings[k];
    }
    rs = *thread_rand_state();
    g_qw = &j->w;
    rp_phys_apply_settings();
    rp_phys_set_ballast(j->car.ballast, 1);
    rp_phys_place(zero, 0);
    r = rp_phys_rp_give(j->w.state, j->w.state_bytes);
    g_qw = 0;
    *thread_rand_state() = rs;
    j->give = r;
    if (r != 1) return -1;
    {
        float rot[9];
        rp_phys_rp_pose(j->start_pos, rot, j->start_vel);
    }
    j->draws0 = rp_phys_rp_draws();
    return 1;
}

/* The window's calls run while the budget lasts: 1 all done (or stopped by a skip), 0 more to run. */
static int job_run(NrJob *j, uint64_t until_us) {
    unsigned long long rs = *thread_rand_state();
    uint64_t t0 = now_us();
    g_qw = &j->w;
    rp_phys_set_general_pass(rp_general);
    while (j->call < j->w.calls && !j->skip) {
        const RpwCall *c = &j->w.call[j->call];
        PhysInput in;
        PassCtx pc = {c, 0};
        PhysImpact im;
        float pos[3], rot[9], vel[3];
        rp_phys_rp_env_give(&c->env);
        g_q_surface = c->env.water_surface;
        memset(&in, 0, sizeof(in));
        in.shift = c->shift;
        in.select_gear = c->select_gear;
        in.pass = rp_pass;
        in.pass_ctx = &pc;
        g_hook_call = c;
        j->hooks = 0;
        rp_phys_step(&in, c->dt);
        g_hook_call = 0;
        j->steps += pc.k;
        if (c->wake_mid && j->hooks != 1) j->skip = S_WAKE;
        while (rp_phys_take_impact(&im)) {
            if (im.rec_kind != PHYS_REC_TRACK && im.rec_kind != PHYS_REC_IMMOVABLE) j->skip = S_CONTACT;
        }
        if (rp_phys_rp_draws() != j->draws0) j->skip = S_DRAW;
        if (rp_phys_rp_broken()) j->broken = 1;
        rp_phys_rp_pose(pos, rot, vel);
        if (j->self) {
            /* the client's own pose after the call, bit for bit */
            const NrCall *mine = call_at(j->self_seq + (uint32_t)j->call);
            if (mine) {
                float d = dist3(pos, mine->pos);
                if (memcmp(pos, mine->pos, sizeof(pos)) == 0 && memcmp(vel, mine->vel, sizeof(vel)) == 0) j->self_calls_equal++;
                else if (j->self_first < 0) j->self_first = j->call;
                if (d > j->self_gap) j->self_gap = d;
            }
        } else {
            compare_at(j, j->call, pos, vel);
        }
        j->call++;
        if (now_us() >= until_us) break;
    }
    rp_phys_set_general_pass(0);
    g_qw = 0;
    *thread_rand_state() = rs;
    j->run_us += now_us() - t0;
    return j->call >= j->w.calls || j->skip;
}

/* After the last call: the copy's state against the client's own hash (and, for the self-test, its bytes). */
static void job_finish(NrJob *j) {
    int bytes = rp_phys_rp_bytes(), k;
    uint8_t *buf;
    j->hash_equal = 0;
    j->diff_line = 0;
    j->diff_at = -1;
    if (bytes <= 0 || bytes != j->w.state_bytes) return;
    buf = malloc((size_t)bytes);
    if (!buf) return;
    if (rp_phys_rp_take(buf, bytes) == bytes) {
        j->hash_equal = fnv64(buf, (size_t)bytes) == j->w.end_hash;
        if (j->self && j->self_b && j->self_b->bytes == bytes && !j->hash_equal) {
            for (k = 0; k < bytes && buf[k] == j->self_b->data[k]; k++) {
            }
            if (k < bytes) {
                j->diff_at = k;
                j->diff_line = rp_phys_rp_field_line(k);
            }
        }
    }
    free(buf);
}

/* ---- the self-test ("mprpself"): this machine's windows replayed on its own copy ---- */

static unsigned g_self_n, g_self_exact, g_self_refused;

static void self_run(double clock) {
    int status = 0, zn, raw;
    const NrSnap *a, *b;
    uint8_t *buf;
    uLongf n;
    NrJob *j = &g_job;
    uint64_t t0;
    if (!netreplay_answer((uint16_t)g_self_n, clock - 4.5, clock - 1.5, &status)) {
        g_self_refused++;
        const NrSnap *nw = R.nsnap ? &R.snap[(R.nsnap - 1) % NR_SNAPS] : 0;
        say("mprpself: no window over %.2f .. %.2f s: %s (%u calls recorded, %d states, the newest at %.2f s of %d B, run %u)",
            clock - 4.5, clock - 1.5, netreplay_reason_name(status), R.seq, R.nsnap, nw ? nw->clock0 : -1.0, nw ? nw->bytes : 0,
            nw ? nw->run : 0u);
        return;
    }
    a = g_last_a;
    b = g_last_b;
    zn = g_out.total;
    raw = g_out_raw;
    buf = malloc(RPW_RAW_MAX);
    n = RPW_RAW_MAX;
    job_end();
    memset(j, 0, sizeof(*j));
    if (!buf || uncompress(buf, &n, g_out.z, (uLong)zn) != Z_OK || !rpw_read(buf, n, &j->w)) {
        say("mprpself: the window does not read back");
        free(buf);
        return;
    }
    free(buf);
    free(g_out.z);
    memset(&g_out, 0, sizeof(g_out));
    j->on = 1;
    j->self = 1;
    j->self_b = b;
    j->self_seq = a->seq;
    j->self_first = -1;
    str_copy(j->car.veh, sizeof(j->car.veh), g_trk.veh);
    phys_def_upgrade_code(0, j->car.code);
    j->car.body = 0;
    j->car.ballast = 0;
    t0 = now_us();
    if (job_setup(j) == 1) {
        while (!job_run(j, now_us() + 1000000)) {
        }
        job_finish(j);
    }
    g_self_n++;
    if (!j->skip && j->give == 1 && j->hash_equal && j->self_calls_equal == j->w.calls) g_self_exact++;
    say("mprpself: window %u: %d calls %.2f s, %d B (%d raw), load %.1f ms, replay %.1f ms (%d steps), give %d (line %d), %s, poses equal %d/%d "
        "(first apart %d, gap %.6f m), end state %s (field at line %d, byte %d); %u/%u exact",
        g_self_n, j->w.calls, j->w.calls ? j->w.call[j->w.calls - 1].clock1 - j->w.call[0].clock1 + j->w.call[0].dt : 0.0, zn, raw,
        (double)j->load_ms, (double)j->run_us / 1000.0, j->steps, j->give, rp_phys_rp_give_line(), j->skip ? netreplay_skip_name(j->skip) : "run",
        j->self_calls_equal, j->w.calls, j->self_first, (double)j->self_gap, j->hash_equal ? "equal" : "apart", j->diff_line, j->diff_at,
        g_self_exact, g_self_n);
    (void)t0;
    job_end();
}

void netreplay_self_frame(double clock) {
    if (!g_self || !g_trk.on) return;
    netreplay_record(1);
    if (g_self_next <= 0) g_self_next = clock + 8.0;
    if (clock < g_self_next) return;
    g_self_next = clock + 6.0;
    self_run(clock);
}

/* ---- the server's judge ---- */

#define NJ_RING 1024 /* each client's recent states: 10 s at NET_HZ_MAX (the span asked ends 6.5 s back at most) */
#define NJ_STREAK 6  /* refusals in a row the server cannot confirm, reported */
#define NJ_TIMEOUT 90.0

typedef struct NjSlot {
    int on, asked, ready, refusal;
    uint16_t serial;
    double next_wall, ask_wall, t0, t1;
    NjState ring[NJ_RING];
    int rn, rhead;
    NjState win[NJ_WIN];
    int nwin;
    uint8_t *z;
    int ztotal, zparts, zgot;
    uint8_t have[NET_RP_MAX / NET_RP_PART];
    unsigned hist; /* the last judged windows, newest in bit 0: 1 apart */
    int nhist, streak;
    unsigned asks, equal, apart, skipped, refused, timeouts, reports;
    long bytes;
    double run_ms, load_ms;
} NjSlot;

static NjSlot *g_nj[NET_SLOTS];
static uint64_t g_nj_rand;
static int g_nj_rr;
static struct {
    unsigned windows, equal, apart, skipped, refused, timeouts, reports;
    long bytes;
    double run_ms, load_ms, max_ms;
} g_tot;

static double nj_uniform(double lo, double hi) {
    if (!g_nj_rand) g_nj_rand = now_us() | 1;
    g_nj_rand ^= g_nj_rand << 13;
    g_nj_rand ^= g_nj_rand >> 7;
    g_nj_rand ^= g_nj_rand << 17;
    return lo + (hi - lo) * (double)(g_nj_rand >> 11) / 9007199254740992.0;
}

static void nj_drop(NjSlot *s) {
    free(s->z);
    s->z = 0;
    s->asked = s->ready = s->refusal = 0;
    s->ztotal = s->zparts = s->zgot = 0;
}

void netreplay_judge_reset(int slot) {
    int k;
    for (k = 0; k < NET_SLOTS; k++) {
        NjSlot *s = g_nj[k];
        if (!s || (slot >= 0 && k != slot)) continue;
        if (g_job.on && !g_job.self && g_job.slot == k) job_end();
        if (s->asks)
            say("net: resim: slot %d's watch ends: %u asked, %u equal, %u apart, %u not judged, %u refused, %u timed out, %u report(s), "
                "%ld bytes, replays %.1f ms (loads %.1f ms)",
                k, s->asks, s->equal, s->apart, s->skipped, s->refused, s->timeouts, s->reports, s->bytes, s->run_ms, s->load_ms);
        nj_drop(s);
        free(s);
        g_nj[k] = 0;
    }
}

static void judge_forget_all(void) {
    netreplay_judge_reset(-1);
}

static NjSlot *nj_slot(int slot) {
    NjSlot *s;
    if (slot < 0 || slot >= NET_SLOTS) return 0;
    s = g_nj[slot];
    if (!s) {
        s = calloc(1, sizeof(NjSlot));
        if (!s) return 0;
        g_nj[slot] = s;
    }
    return s;
}

void netreplay_judge_state(int slot, double stamp, const float p[3], const float v[3], int pits, int near) {
    NjSlot *s = nj_slot(slot);
    NjState *e;
    if (!s) return;
    e = &s->ring[s->rhead];
    s->rhead = (s->rhead + 1) % NJ_RING;
    if (s->rn < NJ_RING) s->rn++;
    e->t = stamp;
    memcpy(e->p, p, sizeof(e->p));
    memcpy(e->v, v, sizeof(e->v));
    e->pits = (uint8_t)(pits != 0);
    e->near = (uint8_t)(near != 0);
    /* a straggler of the span asked */
    if (s->asked && stamp >= s->t0 - 1.0 && stamp <= s->t1 + 0.5 && s->nwin < NJ_WIN) s->win[s->nwin++] = *e;
}

int netreplay_judge_due(int slot, double newest, double wall, uint16_t *serial, double *t0, double *t1) {
    NjSlot *s = nj_slot(slot);
    double oldest;
    int k;
    if (!s || !g_trk.on) return 0;
    if (!s->on) {
        s->on = 1;
        s->next_wall = wall + nj_uniform(8.0, 15.0);
    }
    /* one window of a client at a time: asked, arrived, being replayed (the next one 15 to 30 s after its verdict) */
    if (s->asked || s->ready || s->refusal || (g_job.on && !g_job.self && g_job.slot == slot) || wall < s->next_wall ||
        s->rn < 64)
        return 0;
    oldest = s->ring[(s->rhead - s->rn + NJ_RING) % NJ_RING].t;
    *t1 = newest - nj_uniform(0.3, 2.5);
    *t0 = *t1 - nj_uniform(2.0, 3.0);
    if (*t0 < oldest + 0.5) return 0;
    s->t0 = *t0;
    s->t1 = *t1;
    s->nwin = 0;
    for (k = 0; k < s->rn; k++) {
        const NjState *e = &s->ring[(s->rhead - s->rn + k + NJ_RING) % NJ_RING];
        if (e->t >= *t0 - 1.0 && e->t <= *t1 + 0.5 && s->nwin < NJ_WIN) s->win[s->nwin++] = *e;
    }
    s->serial++;
    *serial = s->serial;
    s->asked = 1;
    s->ask_wall = wall;
    s->asks++;
    return 1;
}

int netreplay_judge_part(int slot, uint16_t serial, int status, int part, int parts, int total, const uint8_t *data, int len,
                         double wall) {
    NjSlot *s = slot >= 0 && slot < NET_SLOTS ? g_nj[slot] : 0;
    (void)wall;
    if (!s || !s->asked || serial != s->serial) return 0;
    if (status) {
        if (status >= NETREPLAY_REASONS) return 0;
        s->asked = 0;
        s->refusal = status;
        return 1;
    }
    if (parts < 1 || parts > NET_RP_MAX / NET_RP_PART || total < 1 || total > NET_RP_MAX || part < 0 || part >= parts ||
        parts != (total + NET_RP_PART - 1) / NET_RP_PART || len != (total - part * NET_RP_PART < NET_RP_PART ? total - part * NET_RP_PART : NET_RP_PART))
        return 0;
    if (!s->z) {
        s->z = malloc((size_t)total);
        if (!s->z) return 0;
        s->ztotal = total;
        s->zparts = parts;
        s->zgot = 0;
        memset(s->have, 0, sizeof(s->have));
    }
    if (total != s->ztotal || parts != s->zparts) return 0;
    if (!s->have[part]) {
        s->have[part] = 1;
        memcpy(s->z + (size_t)part * NET_RP_PART, data, (size_t)len);
        s->zgot++;
        s->bytes += len;
        g_tot.bytes += len;
    }
    if (s->zgot == s->zparts) {
        s->asked = 0;
        s->ready = 1;
    }
    return 1;
}

static void verdict_base(NetReplayVerdict *v, int slot, const NjSlot *s, int kind) {
    memset(v, 0, sizeof(*v));
    v->slot = slot;
    v->kind = kind;
    v->t0 = s->t0;
    v->t1 = s->t1;
}

/* A window judged equal or apart: the last four kept, the second apart of them reported. */
static void nj_judged(NjSlot *s, NetReplayVerdict *v, int apart) {
    int k, n = 0;
    s->streak = 0;
    s->hist = (s->hist << 1 | (unsigned)(apart != 0)) & 15u;
    if (s->nhist < 4) s->nhist++;
    for (k = 0; k < s->nhist; k++) n += (int)(s->hist >> k & 1u);
    v->apart_n = n;
    if (apart) {
        s->apart++;
        g_tot.apart++;
        if (n >= 2) {
            v->report = 1;
            s->reports++;
            g_tot.reports++;
            s->hist = 0;
            s->nhist = 0;
        }
    } else {
        s->equal++;
        g_tot.equal++;
    }
}

static void nj_next(NjSlot *s, double wall) {
    s->next_wall = wall + nj_uniform(15.0, 30.0);
}

/* A refusal: confirmed by what the server saw over the span, or counted. */
static void nj_refused(int slot, NjSlot *s, int reason, int wet, double wall, NetReplayVerdict *v) {
    int k, near = 0, pits = 0, still = 1, n = s->nwin, counted = 1;
    for (k = 0; k < s->nwin; k++) {
        const float *u = s->win[k].v;
        near |= s->win[k].near & 1;
        pits |= s->win[k].pits;
        /* at rest (its garage after Escape, the monitor: the recorder runs only while the client drives) */
        if (u[0] * u[0] + u[1] * u[1] + u[2] * u[2] > 0.25f) still = 0;
    }
    verdict_base(v, slot, s, NETREPLAY_V_REFUSED);
    v->reason = reason;
    v->states = n;
    switch (reason) {
    case NETREPLAY_NODATA: v->confirmed = n < 3 || pits || still; break;
    case NETREPLAY_BREAK: v->confirmed = n < 3 || pits; break;
    case NETREPLAY_CONTACT:
    case NETREPLAY_DRAW: v->confirmed = near; break;
    case NETREPLAY_WET: v->confirmed = wet; break;
    case NETREPLAY_PIT: v->confirmed = pits; break;
    default: counted = 0; break; /* Brake Help, a window too big, steps not asked: logged, not counted */
    }
    s->refused++;
    g_tot.refused++;
    if (counted && !v->confirmed) {
        s->streak++;
        if (s->streak >= NJ_STREAK) {
            v->report = 1;
            s->reports++;
            g_tot.reports++;
            s->streak = 0;
        }
    } else if (counted) {
        s->streak = 0;
    }
    v->refusal_streak = s->streak;
    s->refusal = 0;
    nj_next(s, wall);
}

/* A window whole: read, its job set up. 0 the window refused (a verdict in *v). */
static int nj_start(int slot, NjSlot *s, int (*car)(int, NetReplayCar *), NetReplayVerdict *v, double wall) {
    NrJob *j = &g_job;
    uint8_t *buf = malloc(RPW_RAW_MAX);
    uLongf n = RPW_RAW_MAX;
    int ok;
    job_end();
    memset(j, 0, sizeof(*j));
    ok = buf && uncompress(buf, &n, s->z, (uLong)s->ztotal) == Z_OK && rpw_read(buf, n, &j->w);
    free(buf);
    j->bytes = s->ztotal;
    j->raw = (int)n;
    nj_drop(s);
    if (!ok || !car(slot, &j->car)) {
        verdict_base(v, slot, s, ok ? NETREPLAY_V_SKIP : NETREPLAY_V_APART);
        v->reason = ok ? S_LOAD : S_BAD;
        v->bytes = j->bytes;
        if (ok) {
            s->skipped++;
            g_tot.skipped++;
        } else {
            nj_judged(s, v, 1);
        }
        g_tot.windows++;
        job_end();
        nj_next(s, wall);
        return 0;
    }
    j->on = 1;
    j->slot = slot;
    memcpy(j->st, s->win, sizeof(NjState) * (size_t)s->nwin);
    j->nst = s->nwin;
    j->phase = 0;
    return 1;
}

/* The verdict of the job ended. */
static void nj_verdict(NrJob *j, NjSlot *s, double wall, NetReplayVerdict *v) {
    int k, timing = 0, inside = 0;
    double a = j->w.calls ? j->w.call[0].clock1 - j->w.call[0].dt : 0, b = j->w.calls ? j->w.call[j->w.calls - 1].clock1 : 0;
    /* every state inside the window's span is stamped at the end of one of its calls */
    double untimed = -1, near_d = 0;
    for (k = 0; k < j->nst; k++) {
        if (j->st[k].t <= a + 0.0011 || j->st[k].t > b + 0.0005) continue;
        inside++;
        if (!(j->st[k].near & 0x80)) {
            timing++;
            if (untimed < 0) {
                int c;
                untimed = j->st[k].t;
                near_d = 1e9;
                for (c = 0; c < j->w.calls; c++) {
                    double d = j->w.call[c].clock1 - untimed;
                    if (fabs(d) < fabs(near_d)) near_d = d;
                }
            }
        }
    }
    j->timing = timing;
    verdict_base(v, j->slot, s, NETREPLAY_V_SKIP);
    v->timing = timing;
    v->inside = inside;
    v->untimed = untimed;
    v->untimed_d = near_d;
    v->t0 = a;
    v->t1 = b;
    v->calls = j->w.calls;
    v->steps = j->steps;
    v->states = j->matched;
    v->bytes = j->bytes;
    v->raw = j->raw;
    v->gap = j->gap;
    v->vgap = j->vgap;
    v->far = j->far;
    v->hash_equal = j->hash_equal;
    v->broken = j->broken;
    v->load_ms = j->load_ms;
    v->run_ms = (float)j->run_us / 1000.0f;
    s->run_ms += v->run_ms;
    s->load_ms += v->load_ms;
    g_tot.run_ms += v->run_ms;
    g_tot.load_ms += v->load_ms;
    if (v->run_ms + v->load_ms > g_tot.max_ms) g_tot.max_ms = v->run_ms + v->load_ms;
    g_tot.windows++;
    if (j->give != 1 && !j->skip) {
        /* a state no honest client sends: past its bounds, or brakes not what its commands give */
        v->kind = NETREPLAY_V_APART;
        v->reason = 0;
        nj_judged(s, v, 1);
    } else if (j->skip) {
        v->reason = j->skip;
        s->skipped++;
        g_tot.skipped++;
        if (j->skip == S_CLOCK) {
            /* an honest client's clock goes back over its calls only when it was jumped back (client_clock: a gap past 1 s) */
            s->streak++;
            if (s->streak >= NJ_STREAK) {
                v->report = 1;
                s->reports++;
                g_tot.reports++;
                s->streak = 0;
            }
            v->refusal_streak = s->streak;
        }
    } else if (j->far >= 2 || timing >= 2) {
        /* apart: it went elsewhere than it said (another car near it, the pits, do not excuse that) */
        v->kind = NETREPLAY_V_APART;
        nj_judged(s, v, 1);
    } else if (j->soft && !j->hash_equal) {
        /* its states followed, its state at the end not: another car near (an air the session did not give), the pits */
        v->reason = j->soft;
        s->skipped++;
        g_tot.skipped++;
    } else if (j->matched < 3) {
        v->reason = S_STATES;
        s->skipped++;
        g_tot.skipped++;
    } else {
        v->kind = j->hash_equal ? NETREPLAY_V_EQUAL : NETREPLAY_V_APART;
        nj_judged(s, v, !j->hash_equal);
    }
    (void)inside;
    nj_next(s, wall);
}

int netreplay_judge_work(double wall, float budget_ms, int (*car)(int, NetReplayCar *), int wet, NetReplayVerdict *v) {
    NrJob *j = &g_job;
    uint64_t until = now_us() + (uint64_t)(budget_ms * 1000.0f);
    int k;
    /* refusals and timeouts first */
    for (k = 0; k < NET_SLOTS; k++) {
        NjSlot *s = g_nj[k];
        if (!s) continue;
        if (s->refusal) {
            nj_refused(k, s, s->refusal, wet, wall, v);
            return 1;
        }
        if (s->asked && wall - s->ask_wall > NJ_TIMEOUT) {
            nj_drop(s);
            verdict_base(v, k, s, NETREPLAY_V_TIMEOUT);
            s->timeouts++;
            g_tot.timeouts++;
            s->streak++;
            if (s->streak >= NJ_STREAK) {
                v->report = 1;
                s->reports++;
                g_tot.reports++;
                s->streak = 0;
            }
            v->refusal_streak = s->streak;
            nj_next(s, wall);
            return 1;
        }
    }
    if (!j->on) {
        /* the next window whole, the slots in turn */
        for (k = 0; k < NET_SLOTS; k++) {
            int i = (g_nj_rr + k) % NET_SLOTS;
            NjSlot *s = g_nj[i];
            if (s && s->ready) {
                g_nj_rr = i + 1;
                if (!nj_start(i, s, car, v, wall)) return 1;
                break;
            }
        }
        if (!j->on) return 0;
    }
    if (j->phase == 0) {
        int r = job_setup(j);
        j->phase = 1;
        if (r != 1) {
            NjSlot *s = g_nj[j->slot];
            if (!s) {
                job_end();
                return 0;
            }
            if (r == 0 && j->skip == S_SIG)
                say("net: resim: slot %d's physics is not this server's (signature %016llx, here %016llx): its windows are not judged",
                    j->slot, (unsigned long long)j->w.sig, (unsigned long long)g_cp.sig);
            nj_verdict(j, s, wall, v);
            job_end();
            return 1;
        }
        compare_at(j, -1, j->start_pos, j->start_vel);
        if (now_us() >= until) return 0;
    }
    if (!job_run(j, until)) return 0;
    if (!j->skip) job_finish(j);
    {
        NjSlot *s = g_nj[j->slot];
        if (!s) {
            job_end();
            return 0;
        }
        nj_verdict(j, s, wall, v);
    }
    job_end();
    return 1;
}

void netreplay_judge_totals(char *out, size_t cap) {
    snprintf(out, cap,
             "%u window(s) replayed (%u equal, %u apart, %u not judged), %u refused, %u timed out, %u report(s); %ld bytes received; "
             "replays %.1f ms, loads %.1f ms, the longest %.1f ms",
             g_tot.windows, g_tot.equal, g_tot.apart, g_tot.skipped, g_tot.refused, g_tot.timeouts, g_tot.reports, g_tot.bytes,
             g_tot.run_ms, g_tot.load_ms, g_tot.max_ms);
}

#else /* no copy in this build: nothing replayed, nothing judged */

static void copy_forget(void) {
}

static void job_end(void) {
}

static void judge_forget_all(void) {
}

const char *netreplay_skip_name(int reason) {
    (void)reason;
    return "?";
}

void netreplay_self_frame(double clock) {
    (void)clock;
}

void netreplay_judge_reset(int slot) {
    (void)slot;
}

int netreplay_judge_due(int slot, double newest, double wall, uint16_t *serial, double *t0, double *t1) {
    (void)slot, (void)newest, (void)wall, (void)serial, (void)t0, (void)t1;
    return 0;
}

void netreplay_judge_state(int slot, double stamp, const float p[3], const float v[3], int pits, int near) {
    (void)slot, (void)stamp, (void)p, (void)v, (void)pits, (void)near;
}

int netreplay_judge_part(int slot, uint16_t serial, int status, int part, int parts, int total, const uint8_t *data, int len,
                         double wall) {
    (void)slot, (void)serial, (void)status, (void)part, (void)parts, (void)total, (void)data, (void)len, (void)wall;
    return 0;
}

int netreplay_judge_work(double wall, float budget_ms, int (*car)(int, NetReplayCar *), int wet, NetReplayVerdict *v) {
    (void)wall, (void)budget_ms, (void)car, (void)wet, (void)v;
    return 0;
}

void netreplay_judge_totals(char *out, size_t cap) {
    if (cap) snprintf(out, cap, "no re-simulation in this build");
}

#endif /* RFV_RESIM_COPY */

/* ---- test words ---- */

void netreplay_fake_commands(int on) {
    g_fake = on != 0;
}

void netreplay_test_read(const char *text) {
    g_self = text && strstr(text, "mprpself") != 0;
    g_self_next = 0;
}
