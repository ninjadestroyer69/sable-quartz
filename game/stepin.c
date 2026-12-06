/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "stepin.h"

#include "controls.h"
#include "plat.h"
#include "port.h"
#include "settings.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static const int k_cmd[SI_COUNT] = {
    CTL_ACCELERATE, CTL_BRAKE,   CTL_STEER_LEFT,   CTL_STEER_RIGHT, CTL_SHIFT_UP,   CTL_SHIFT_DOWN, CTL_NEUTRAL,
    CTL_CLUTCH,     CTL_TC_OVERRIDE, CTL_LAUNCH_CONTROL, CTL_REVERSE, CTL_FIRST_GEAR, CTL_SECOND_GEAR, CTL_THIRD_GEAR,
    CTL_FOURTH_GEAR, CTL_FIFTH_GEAR, CTL_SIXTH_GEAR, CTL_SEVENTH_GEAR, CTL_HANDBRAKE,
};

int stepin_command(int si) {
    return si >= 0 && si < SI_COUNT ? k_cmd[si] : -1;
}

/* ---- the frames' readings, with their game clocks ---- */

static StepInFrame *g_fr;
static int g_fr_n, g_fr_cap, g_fr_cur;
static double g_pass_t;              /* game time at the end of the last pass */
static double g_steps_end;           /* the frame's steps end there */
static int g_steps_n;
static double g_lead, g_lead_v[4];   /* the lead of the aimed instants and the last four values it is made of */
static int g_lead_i;
static double g_frame_real, g_frame_clock;
static float g_frame_dt;
/* The digital ramps (the game's input object, sub_4AD200): value u and, weighted, its speed w. */
enum { R_STEER, R_THROTTLE, R_BRAKE, R_HANDBRAKE, R_CLUTCH, R_COUNT };
static float g_u[R_COUNT], g_w[R_COUNT];
static float g_last_steer;
static int g_st_passes, g_st_older, g_st_sampled, g_st_kept;
/* The pad's steering column (padsteer.h): its state, on while it drives, the car it was made for. */
static PadSteer g_pad;
static int g_pad_on, g_pad_gen = -1;

void stepin_reset(void) {
    g_fr_n = g_fr_cur = 0;
    memset(g_u, 0, sizeof(g_u));
    memset(g_w, 0, sizeof(g_w));
    g_last_steer = 0;
    if (g_pad_on) phys_pad_detail(0);
    g_pad_on = 0;
    g_pad_gen = -1;
}

/* The pad's column for a pass (on the steps' thread, before its step): the stick x, its last step's torque. Taken on
   at the command the car has; made again for each car (its reference) and rotation. 0 when the car has no reference
   (not the multibody car): the game's rule then. */
static int pad_pass(const StepInFrame *f, float x, float h, float *u) {
    PhysPadStep st;
    int have;
    if (!g_pad_on) {
        phys_pad_detail(1);
        g_pad_on = 1;
        g_pad_gen = -1;
    }
    if (g_pad_gen != phys_generation() || g_pad.rotation != f->pad_rotation) {
        PhysFfbRef ref;
        phys_ffb_reference(&ref);
        padsteer_car(&g_pad, &ref, f->pad_rotation);
        g_pad.u = g_last_steer;
        g_pad_gen = phys_generation();
    }
    /* the car's power steering, as the frame read it (the wheel's rule: padsteer.h) */
    padsteer_power(&g_pad, f->pad_ps_assist, f->pad_ps_speed);
    if (!(g_pad.ref > 0)) return 0;
    have = phys_pad_step(&st);
    *u = padsteer_pass(&g_pad, &f->pad_set, x, h, &st, have);
    return 1;
}

static void pad_off(void) {
    if (!g_pad_on) return;
    phys_pad_detail(0);
    g_pad_on = 0;
}

int stepin_pad_gate(void) {
    return port_on(PORT_PAD_FFB_STEERING) && (int)settings_value("FFB Device Type", 0.0f) == 3 && controls_steer_one_axis();
}

int stepin_pad(PadSteer *out) {
    *out = g_pad;
    return g_pad_on && g_pad.ref > 0;
}

void stepin_frame(const StepInFrame *f) {
    if (g_fr_n == g_fr_cap) {
        int cap = g_fr_cap ? g_fr_cap * 2 : 16;
        StepInFrame *n = (StepInFrame *)realloc(g_fr, (size_t)cap * sizeof(*n));
        if (!n) {
            /* No memory for more: the oldest is let go (its passes have run). */
            if (g_fr_n > 1) {
                memmove(g_fr, g_fr + 1, (size_t)(g_fr_n - 1) * sizeof(*g_fr));
                g_fr_n--;
                if (g_fr_cur > 0) g_fr_cur--;
            }
        } else {
            g_fr = n;
            g_fr_cap = cap;
        }
    }
    if (g_fr_n < g_fr_cap) {
        g_fr[g_fr_n] = *f;
        g_fr[g_fr_n].real = f->real;
        g_fr_n++;
    }
    g_frame_real = f->real;
    g_frame_clock = f->clock;
    g_frame_dt = f->dt;
    if (g_fr_n > g_st_kept) g_st_kept = g_fr_n;
}

void stepin_steps(double end, int steps) {
    int k = 0;
    g_steps_end = end;
    g_steps_n = steps;
    g_pass_t = end - (double)steps / 60.0;
    /* The frames whose time ends before the first pass to come are done with (one is kept: the latest of them stands
       for a pass that ends exactly on it). */
    while (k + 1 < g_fr_n && g_fr[k + 1].clock < g_pass_t) k++;
    if (k > 0) {
        memmove(g_fr, g_fr + k, (size_t)(g_fr_n - k) * sizeof(*g_fr));
        g_fr_n -= k;
    }
    g_fr_cur = 0;
}

void stepin_step(int k) {
    g_pass_t = g_steps_end - (double)(g_steps_n - k) / 60.0;
}

/* The frame whose game time holds t (the first whose clock reaches it); the newest past them all. */
static const StepInFrame *frame_at(double t) {
    if (g_fr_n <= 0) return 0;
    while (g_fr_cur + 1 < g_fr_n && g_fr[g_fr_cur].clock < t - 1e-9) g_fr_cur++;
    return &g_fr[g_fr_cur];
}

/* ---- the sampling thread (Fixed Rate Inputs: StartAddress, sub_4AB950) ---- */

#define RING 16
static struct {
    ThreadMutex mx;
    int mx_ok;
    Thread th;
    volatile int run, running;
    int n_total, latest;        /* samples taken (dword_AB1A34) and the newest's place in the ring (dword_AB1A38) */
    float interval[RING];       /* time from the sample before (flt_AB19D0) */
    double last_real;           /* real time of the newest */
    float value[RING][SI_COUNT];
    unsigned char down[RING][SI_COUNT];
    int used_n;                 /* the sample and offset the last pass read (never earlier) */
    float used_d;
    int samples;                /* samples taken since stepin_stats */
} g_s;

static double now_s(void) {
    return (double)thread_now_us() * 1e-6;
}

/* One sample: the interval since the last, the controllers read now, the 19 commands (under the mutex). */
static void take_sample(void) {
    double t = now_s();
    int k = (g_s.latest + 1) % RING;
    float v[SI_COUNT];
    unsigned char d[SI_COUNT];
    controls_sample(k_cmd, SI_COUNT, v, d);
    g_s.interval[k] = (float)(t - g_s.last_real);
    g_s.last_real = t;
    memcpy(g_s.value[k], v, sizeof(v));
    memcpy(g_s.down[k], d, sizeof(d));
    g_s.latest = k;
    g_s.n_total++;
    g_s.samples++;
}

/* The thread: every 9 ms, never within 6.75 ms of the sample before (it sleeps the rest of the 9 ms). */
static void sampler(void *arg) {
    (void)arg;
    while (g_s.run) {
        double e;
        thread_mutex_lock(&g_s.mx);
        e = now_s() - g_s.last_real;
        if (e <= 0.00675) {
            thread_mutex_unlock(&g_s.mx);
            thread_sleep_us((unsigned)((0.009 - e) * 1e6));
        } else {
            take_sample();
            thread_mutex_unlock(&g_s.mx);
            thread_sleep_us(9000);
        }
    }
    g_s.running = 0;
}

void stepin_thread_update(int want) {
    if (want && !g_s.running) {
        int k;
        if (!g_s.mx_ok) g_s.mx_ok = thread_mutex_create(&g_s.mx, "stepin") == 0;
        if (!g_s.mx_ok) return;
        /* The ring starts with sixteen intervals of 9 ms and the newest at its last place (StartAddress). */
        g_s.n_total = 0;
        g_s.latest = RING - 1;
        for (k = 0; k < RING; k++) g_s.interval[k] = 0.009f;
        memset(g_s.value, 0, sizeof(g_s.value));
        memset(g_s.down, 0, sizeof(g_s.down));
        g_s.last_real = now_s();
        g_s.used_n = -1;
        g_s.used_d = 0;
        g_s.run = 1;
        g_s.running = 1;
        if (thread_create(&g_s.th, "rfv_inputs", sampler, 0, THREAD_CORE_ANY, 32 * 1024) != 0) {
            g_s.run = 0;
            g_s.running = 0;
        }
    } else if (!want && g_s.running) {
        g_s.run = 0;
        thread_join(&g_s.th);
        g_s.running = 0;
    }
}

int stepin_thread_running(void) {
    return g_s.running;
}

static float lerp01(float a, float b, float ph) {
    float r = a + (b - a) * ph;
    return r < 0 ? 0 : r > 1.0f ? 1.0f : r;
}

/* The samples at the aimed instant (sub_4AD200 with the thread): v, d the 19 commands; analog: the five values as the
   frame's (filtered over Filter Samples pairs back at the same phase for the commands of Analog Control Filter). */
static void sampled(const StepInFrame *f, double aim, float *v, unsigned char *d) {
    int k, prev, n_k, i;
    double dd, e;
    float ph, iv;
    thread_mutex_lock(&g_s.mx);
    e = now_s() - g_s.last_real;
    dd = aim - g_s.last_real;
    /* Aimed past the newest sample by more than 6.75 ms, and that sample older than 2.25 ms: one is taken now. */
    if (dd > 0.00675 && e > 0.00225) {
        take_sample();
        dd = aim - g_s.last_real;
    }
    k = g_s.latest;
    if (g_s.interval[k] + dd < 0) {
        double acc = g_s.interval[k] + dd, off = dd;
        for (;;) {
            k = (k + RING - 1) % RING;
            off = acc;
            acc += g_s.interval[k];
            if (k == (g_s.latest + 2) % RING) break;
            if (acc >= 0) break;
        }
        dd = acc < 0 ? -(double)g_s.interval[k] : off;
    }
    n_k = g_s.n_total - (g_s.latest - k + RING) % RING;
    if (n_k < g_s.used_n || (n_k == g_s.used_n && dd < g_s.used_d)) {
        k = (k + g_s.used_n - n_k) % RING;
        dd = g_s.used_d;
    } else {
        g_s.used_n = n_k;
        g_s.used_d = (float)dd;
    }
    prev = (k + RING - 1) % RING;
    iv = g_s.interval[k] > 1e-6f ? g_s.interval[k] : 1e-6f;
    ph = (float)((dd + g_s.interval[k]) / iv);
    if (ph < -1.0f) ph = -1.0f;
    if (ph > 2.0f) ph = 2.0f;
    for (i = 0; i < SI_COUNT; i++) {
        v[i] = lerp01(g_s.value[prev][i], g_s.value[k][i], ph);
        d[i] = g_s.down[ph >= 0.5f ? k : prev][i];
    }
    if (f->filter_mask > 0) {
        /* Analog Control Filter with the thread: the Filter Samples pairs back from this one, each at the same phase. */
        static const int ana[SI_ANALOG][2] = {{SI_STEER_RIGHT, SI_STEER_LEFT}, {SI_THROTTLE, -1}, {SI_BRAKE, -1}, {SI_HANDBRAKE, -1}, {SI_CLUTCH, -1}};
        int n = f->filter_n < 3 ? 3 : f->filter_n > 10 ? 10 : f->filter_n, age = (g_s.latest - k + RING) % RING, back = -n, a, j;
        float hist[SI_ANALOG][10];
        if (back < age - 15) back = age - 15;
        for (j = 0; j < n; j++) {
            int p0 = (k + back + j + 2 * RING) % RING, p1 = (p0 + 1) % RING;
            for (a = 0; a < SI_ANALOG; a++) {
                float x = lerp01(g_s.value[p0][ana[a][0]], g_s.value[p1][ana[a][0]], ph);
                if (ana[a][1] >= 0) x -= lerp01(g_s.value[p0][ana[a][1]], g_s.value[p1][ana[a][1]], ph);
                hist[a][j] = x;
            }
        }
        for (a = 0; a < SI_ANALOG; a++) {
            float s[10], sum = 0, x;
            int q, r;
            if (!(f->filter_mask & (1 << a))) continue;
            memcpy(s, hist[a], sizeof(float) * (size_t)n);
            for (q = 1; q < n; q++) {
                x = s[q];
                for (r = q; r > 0 && s[r - 1] > x; r--) s[r] = s[r - 1];
                s[r] = x;
            }
            for (q = 1; q < n - 1; q++) sum += s[q];
            x = sum / (float)(n - 2);
            /* The filtered steering is kept as right - left: its halves get it back below. */
            if (a == 0) {
                v[SI_STEER_RIGHT] = x > 0 ? x : 0;
                v[SI_STEER_LEFT] = x < 0 ? -x : 0;
            } else {
                v[ana[a][0]] = x;
            }
        }
    }
    thread_mutex_unlock(&g_s.mx);
}

/* ---- the digital ramps (spec_reglages B.4; sub_4AD200, at every step with its length h) ---- */

static void ramp_linear(int r, int on, int brake_on, float rate, float h) {
    float step = 10.0f * rate * h;
    if (on) g_u[r] = fminf(1.0f, g_u[r] + step);
    else g_u[r] = fmaxf(0.0f, g_u[r] - step * (r == R_THROTTLE && brake_on ? 1.5f : 1.0f));
}

static void ramp_weighted(int r, float push, float rate, float damping, float h) {
    float stiff = 40.0f * rate, lo = r == R_STEER ? -1.0f : 0.0f;
    if (push != 0) g_w[r] += stiff * h * push;
    else g_w[r] -= stiff * h * g_u[r];
    g_w[r] -= sqrtf(stiff) * damping * g_w[r] * h;
    g_u[r] += g_w[r] * h;
    if (g_u[r] < lo) {
        g_u[r] = lo;
        g_w[r] = 0;
    } else if (g_u[r] > 1.0f) {
        g_u[r] = 1.0f;
        g_w[r] = 0;
    }
}

void stepin_pass(void *ctx, float h, PhysInput *out) {
    const StepInFrame *f;
    float v[SI_COUNT], a[SI_ANALOG];
    unsigned char b[SI_COUNT];
    int i;
    (void)ctx;
    g_pass_t += h;
    f = frame_at(g_pass_t);
    g_st_passes++;
    if (!f) {
        out->steer = out->throttle = out->brake = out->handbrake = out->clutch = 0;
        return;
    }
    if (f != &g_fr[g_fr_n - 1]) g_st_older++;
    for (i = 0; i < SI_COUNT; i++) {
        v[i] = f->value[i];
        b[i] = f->pressed[i];
    }
    memcpy(a, f->analog, sizeof(a));
    if (f->fixed_rate && g_s.running) {
        /* The aimed instant: the real time of the frame's clock, plus the pass's end minus that clock, plus the lead. */
        sampled(f, f->real + (g_pass_t - f->clock) + g_lead, v, b);
        a[SI_A_STEER] = v[SI_STEER_RIGHT] - v[SI_STEER_LEFT];
        a[SI_A_THROTTLE] = v[SI_THROTTLE];
        a[SI_A_BRAKE] = v[SI_BRAKE];
        a[SI_A_HANDBRAKE] = v[SI_HANDBRAKE];
        a[SI_A_CLUTCH] = v[SI_CLUTCH];
        g_st_sampled++;
    }
    /* The bytes the step reads (taken from the samples with the thread, from the frame without). */
    out->shift_up = b[SI_SHIFT_UP];
    out->shift_down = b[SI_SHIFT_DOWN];
    out->neutral = b[SI_NEUTRAL];
    out->tc_override = b[SI_TC_OVERRIDE];
    out->launch = b[SI_LAUNCH];
    out->neutral_bound = f->neutral_bound;
    out->alt_neutral = f->alt_neutral;
    /* A direct gear (spec_commandes 4.3), when one of the eight is assigned: the highest pressed of 7 .. 1, then reverse;
       none pressed: neutral with Gear Select Button Hold, else no request. */
    out->direct_on = 0;
    if (f->gears_bound) {
        int g;
        for (g = 6; g >= 0 && !b[SI_GEAR1 + g]; g--) {
        }
        if (g >= 0) {
            out->direct_on = 1;
            out->direct = (signed char)(g + 1);
        } else if (b[SI_REVERSE]) {
            out->direct_on = 1;
            out->direct = -1;
        } else if (f->gear_hold) {
            out->direct_on = 1;
            out->direct = 0;
        }
    }
    /* The pedals, the steering and the clutch: a command on a half-axis gives its value, else its ramp moves with the
       frame's "pressed" byte (the frame's, also with the thread). */
    {
        const unsigned char *p = f->pressed;
        float rates[R_COUNT] = {f->k_steer, f->k_throttle, f->k_brake, f->k_brake, f->k_clutch};
        int axis[R_COUNT] = {f->axis[SI_STEER_LEFT] && f->axis[SI_STEER_RIGHT], f->axis[SI_THROTTLE], f->axis[SI_BRAKE], f->axis[SI_HANDBRAKE],
                             f->axis[SI_CLUTCH]};
        int on[R_COUNT] = {(int)p[SI_STEER_RIGHT] - (int)p[SI_STEER_LEFT], p[SI_THROTTLE] != 0, p[SI_BRAKE] != 0, p[SI_HANDBRAKE] != 0,
                           p[SI_CLUTCH] != 0};
        float an[R_COUNT] = {a[SI_A_STEER], a[SI_A_THROTTLE], a[SI_A_BRAKE], a[SI_A_HANDBRAKE], a[SI_A_CLUTCH]};
        int r;
        for (r = 0; r < R_COUNT; r++) {
            if (axis[r]) {
                g_u[r] = an[r];
                continue;
            }
            if (f->weighted) {
                ramp_weighted(r, (float)on[r], rates[r], f->damping, h);
            } else if (r == R_STEER) {
                float step = 10.0f * rates[r] * h, u = g_u[r];
                if (on[r] < 0) {
                    if (u > 0) u -= 3.0f * step;
                    u = fmaxf(-1.0f, u - step);
                } else if (on[r] > 0) {
                    if (u < 0) u += 3.0f * step;
                    u = fminf(1.0f, u + step);
                } else {
                    u = u > 0 ? fmaxf(0.0f, u - step) : fminf(0.0f, u + step);
                }
                g_u[r] = u;
            } else if (r == R_CLUTCH && on[r]) {
                /* Clutch In pressed: out at once (spec_commandes 3.2). */
                g_u[r] = 1.0f;
            } else {
                ramp_linear(r, on[r], on[R_BRAKE], rates[r], h);
            }
        }
        if (f->forced) {
            /* A test word drives the car: its values as given. */
            g_u[R_STEER] = f->forced_v[0];
            g_u[R_THROTTLE] = f->forced_v[1];
            g_u[R_BRAKE] = f->forced_v[2];
            g_u[R_HANDBRAKE] = f->forced_v[3];
        }
        out->steer = g_u[R_STEER];
        out->pad_column = 0;
        /* The pad's column (port choice ~Pad FFB Steering): the stick pushes it, the car's torque too; never for a test
           word that drives the car. */
        if (f->pad && axis[R_STEER] && !f->forced) {
            float u;
            if (pad_pass(f, g_u[R_STEER], h, &u)) {
                out->steer = u;
                out->pad_column = 1;
            }
        } else {
            pad_off();
        }
        out->throttle = g_u[R_THROTTLE];
        out->brake = g_u[R_BRAKE];
        out->handbrake = g_u[R_HANDBRAKE];
        out->clutch = g_u[R_CLUTCH];
        g_last_steer = out->steer;
    }
}

double stepin_lead(void) {
    return g_lead;
}

float stepin_steer(void) {
    return g_last_steer;
}

void stepin_frame_end(void) {
    /* The lead (sub_4625A0, dbl_756C68): the continuous clock now minus the last pass, plus a quarter of the frame's
       time, held to [0, 0.036 s]; half the mean of the last four. */
    double v = (g_frame_clock + (now_s() - g_frame_real)) - g_pass_t + 0.25 * g_frame_dt;
    if (v < 0) v = 0;
    if (v > 0.036) v = 0.036;
    g_lead_v[g_lead_i++ & 3] = v;
    g_lead = (g_lead_v[0] + g_lead_v[1] + g_lead_v[2] + g_lead_v[3]) * 0.125;
}

void stepin_stats(int *passes, int *older, int *sampled_n, int *samples, int *kept) {
    *passes = g_st_passes;
    *older = g_st_older;
    *sampled_n = g_st_sampled;
    *samples = g_s.samples;
    *kept = g_st_kept;
    g_st_passes = g_st_older = g_st_sampled = g_s.samples = g_st_kept = 0;
}
