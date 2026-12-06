/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ffb.h"

#include "apps.h"
#include "common.h"
#include "controls.h"
#include "ffbmodel.h"
#include "ffbrec.h"
#include "fsutil.h"
#include "hud.h"
#include "padsteer.h"
#include "physics.h"
#include "plat.h"
#include "port.h"
#include "race.h"
#include "settings.h"
#include "steering.h"
#include "stepin.h"
#include "track.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The simulation's functions (simmath.h) for the force's transcendental steps: not in the steps, but the same bits on
   the PC and the Vita, so that a log of the force compares between the two. Last: the C library's names are poisoned
   after it. */
#include "simmath.h"

/* Force feedback, common to the machines (spec_pc_entrees 5, 7.4; ffb.h). Everything the game decides is here: which
   effects exist and where they play (5.1, 5.2), when they are made again (5.3), what each frame sends (5.4 to 5.6).
   The platform plays them (plat_ffb_*). The Vita has no motor: no device takes effects, ffb_frame returns at once. */

#define PI_F 3.14159265f

/* ---- the keys (5.8) ---- */

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

static int clampi(float v, int lo, int hi) {
    int i = (int)v;
    return i < lo ? lo : i > hi ? hi : i;
}

/* The keys' reading, the steering force of the game and its neutral zone are pure functions shared with the physics
   harness: ffbmodel.c. */

/* ---- the effects on the devices ---- */

typedef struct FfbAxis {
    int slot, axis, dir; /* slot -1: none */
} FfbAxis;

typedef struct Fx {
    int handle;      /* -1 none; -2 the test's virtual wheel (nothing sent) */
    PlatFfbEffect e;
    int sent_offset, sent_mag;
    unsigned sent_period;
    int running;
} Fx;

static FfbParams g_p;
static Fx g_fx[FFB_EFFECTS];
static int fx_update(int handle, const PlatFfbEffect *e);
static int g_have;              /* effects exist */
static FfbAxis g_steer, g_throttle, g_brake;
/* -1 not asked, 0 refused, 1 prepared; past the game's three slots (PORT_ALL_CONTROLLERS) the steering, the throttle
   and the brake may play on a controller too (no spring: the file names those of JOY1 to JOY3 only). */
static signed char g_dev_ok[PLAT_JOY_SLOTS_MAX];
static FfbSteerState g_st;
static int g_paused_sent, g_rumble_was, g_focus = 1, g_in_session, g_touched, g_virtual;
/* The rumble strip effect's other flag (dirt or gravel under a wheel, the rumble pad's) at its last update, and the
   surfaces' signature the rumble pad's jolt compares (sub_4AA060). */
static int g_dirt_was, g_surface_sig;
/* Test word "nopad" (port tool): the effects computed and logged, nothing sent to a device (none prepared). */
static int g_mute;
static int g_jolt_two;          /* the jolt on the steering's and the brake's axes: its direction from the sum */
static int g_fx_ready;          /* the table's handles set to none */
static float g_reset_timer;
static int g_led_slot = -1, g_led_lit;
static uint64_t g_prev_us;
static float g_mult = 1.0f;
static int g_mult_gen = -1;
/* "prof ffb:" */
static unsigned g_prof_frames, g_prof_us, g_prof_sent;
/* "ffblog" */
static void (*g_log)(const char *line);
static char *g_log_text;

static float log_get(const char *key, float def) {
    return ffb_file_value(g_log_text, key, def);
}

/* ---- the port's model (port choice ~Force Feedback Model; ffbmodel.h, PORTING "Force feedback: the port's model") ----
   Each frame (ffb_frame, after its steps) the steps of the player's car (phys_ffb_steps) become torques (ffbm_step),
   queued with their steps' clocks in the player (FfbPlayer); a thread plays them on effect 0, a constant force, every
   2.5 ms (ffbp_tick): it walks the steps' clock with the real time, one frame's interval behind the newest step, and
   closes the loop there with the wheel's angle read at the tick (controls_sample_steer): the car behind the steering's
   compliance, what the wheel can hold without a swing of its own (ffbp_wheel), the column's damping on the wheel's rate
   (ffbp_damping: the controller file's FFB steer damper coefficient times ~FFB Damping). The level fades in and out
   over 0.1 s (the game's jolt fades over that time, sub_4A84F0): at a pause, in the menus, at the monitor, when the car
   is not the player's. Two locks: the player's (the queue, its settings: the frame's model_frame never waits for a
   device) and the devices' (one effect's call at a time: the thread's constant force, the frame's other effects). */
static int g_model;             /* the port's model at the last reset */
/* Real Feel (port choice ~Force Feedback Model 2, the PC's; ffbmodel.h, PORTING "Force feedback: Real Feel"): the game's
   effects as the game makes them, effect 0's value replaced as the plugin replaces it (ffbm_rf_force), the player car's
   telemetry every four steps from its steps (phys_ffb_steps: the rack force, the command, the speed, the front wheels'
   grip and ground). Its settings, the player's RealFeelPlugin.ini where the plugin reads it (the game's folder, or the
   copy's), read when the player gets into the car (the plugin reads them then), never written; the keys' changes kept
   for the program's run (the plugin writes them into its file when the player leaves the car). A rumble pad with the
   pad's steering by the force feedback (~Pad FFB Steering) keeps the port's model: Real Feel is a wheel's. */
static int g_rf;
static FfbRfSet g_rfs;
static FfbRf g_rfst;
static int g_rf_conf, g_rf_file, g_rf_found;
static unsigned g_rf_steps;
static char g_rf_sec[96], g_rf_root[PATH_CAP];
static float g_rf_clock, g_rf_key_at = -1.0f, g_rf_steer;
static int g_rf_kept;
static char g_rf_kept_sec[96];
static FfbRfSet g_rf_kept_set;
/* the game's gain (FFB Gain) carried by the effects' own values, the device's gain at full: the port's model and Real
   Feel (PORTING "Force feedback: the game's slider carried by the levels") */
static int g_carry;
static float g_wheel_nm, g_min_force;
/* the force per car (ffbm_full_m): the share of the wheel's force allowed, the car's torque the level 1 stands for, what
   the driver holds at the reference with the car's power steering */
static float g_strength = 1.0f, g_full = 1.0f, g_held;
/* the column's friction played by the thread instead of the device's effect (~FFB Device Friction 0, or an axis the
   thread found noisy: its firmware's friction on the sign of its own noisy speed would shake the wheel) */
static int g_fric_thread;
static unsigned g_update_us;    /* the shortest interval between two levels sent (~FFB Wheel Update) */
static int g_detail;            /* phys_ffb_detail asked */
static int g_ref_gen = -1;
static float g_ref, g_half, g_rf_sign = 1.0f;
static FfbModelState g_ms;
/* The pad's steering column drives (port choice ~Pad FFB Steering, padsteer.h; stepin_pad_gate with the port's model):
   the rumble pad's steering motor plays the torque's quick part (padsteer_shock, its peak over a frame), no thread; the
   game's jolt and rumble strip effects made again for it, the rumble pad's (the column does not play the whole torque,
   and the model's torque, low-passed at the front wheels' mode, does not carry a kerb's buzz). */
static int g_pad;
static PadShock g_pad_sh;
static float g_pad_peak;
static unsigned g_clip_steps, g_model_steps; /* "prof ffb:": the steps whose torque was past the range */
static uint64_t g_clip_us;      /* the last of them (ffb_clip_shown) */
#define OUT_TICK_US 2500u
static struct {
    ThreadMutex mx;             /* the player */
    ThreadMutex dev;            /* the devices' effects */
    int mx_ok;
    Thread th;
    volatile int run, running;
    FfbPlayer pl;
    int live;                   /* the wheel's angle read at each tick */
    int sent;                   /* the level last sent (x 10000) */
    uint64_t last_us, last_send;
    unsigned sends, reads;
    /* what was sent, for "ffblog" ("ffbo:" lines, read by ffb_frame): real time, the steps' clock played, the level,
       how far behind the newest step, the wheel's command read (or 2: none), the rack's side, the torque */
    uint64_t lw[256];
    double lt[256];
    float ly[256], lg[256], lu[256], lx[256], lq[256];
    unsigned lhead, ltail;
    /* the recorder's (ffbrec.h): what the thread compares from tick to tick to say an event (a clip, the wheel lost
       and back, a sending refused, a peak of the level sent, a late tick) */
    int rec_clip, rec_have, rec_failing;
    float rec_out[8];
    unsigned rec_n;
    uint64_t rec_peak_us;
} g_o;

static void out_lock(void) {
    if (g_o.mx_ok) thread_mutex_lock(&g_o.mx);
}

static void out_unlock(void) {
    if (g_o.mx_ok) thread_mutex_unlock(&g_o.mx);
}

static void dev_lock(void) {
    if (g_o.mx_ok) thread_mutex_lock(&g_o.dev);
}

static void dev_unlock(void) {
    if (g_o.mx_ok) thread_mutex_unlock(&g_o.dev);
}

/* The recorder's event of a tick (ffbrec.h): the wheel lost or back, a sending refused, the clip, a peak of the level
   sent (more than 0.2 of the range in 10 ms, once in 50 ms at most), a tick 4 times late. */
static void rec_event(FfbRecTick *r, float out) {
    float old = g_o.rec_out[(g_o.rec_n + 4) % 8];
    int have = r->have_u || !g_o.live, failing = r->call_us > 0 && r->hr < 0;
    g_o.rec_out[g_o.rec_n++ % 8] = out;
    if (have != g_o.rec_have) {
        r->ev = have ? FFBREC_EV_BACK : FFBREC_EV_LOST;
    } else if (failing != g_o.rec_failing) {
        if (failing) r->ev = FFBREC_EV_FAILED, r->ev_a = (float)r->hr;
        g_o.rec_failing = failing;
    } else if (r->tr.clip != g_o.rec_clip) {
        r->ev = r->tr.clip ? FFBREC_EV_CLIP_ON : FFBREC_EV_CLIP_OFF, r->ev_a = r->tr.torque;
        g_o.rec_clip = r->tr.clip;
    } else if (g_o.rec_n > 4 && fabsf(out - old) > 0.2f && r->t_us - g_o.rec_peak_us > 50000u) {
        r->ev = FFBREC_EV_PEAK, r->ev_a = out - old, r->ev_b = out;
        g_o.rec_peak_us = r->t_us;
    } else if (r->dt > 4.0f * OUT_TICK_US * 1e-6f) {
        r->ev = FFBREC_EV_SLOW, r->ev_a = r->dt;
    }
    g_o.rec_have = have;
}

/* One tick of the thread: the wheel read (outside the locks: the controls' and the platform's own), the level under
   the player's lock, sent when it changed under the devices'. Recording (ffbrec.h): the tick copied, its stages, the
   reading's and the sending's times and the device's answer; nothing allocated nor written here. */
static void out_tick(void) {
    uint64_t now = thread_now_us(), t_read = 0;
    double dt = g_o.last_us ? (double)(now - g_o.last_us) * 1e-6 : 0;
    float u = 0, ue = 0, out;
    int have_u = 0, lv, send = 0, rec = ffbrec_on();
    FfbRecTick r;
    g_o.last_us = now;
    if (g_o.live) have_u = controls_sample_steer(&u, &ue);
    if (rec) {
        t_read = thread_now_us();
        memset(&r, 0, sizeof(r));
    }
    out_lock();
    /* the wheel past the car's full lock (the soft stop's): its position in commands, unclipped */
    g_o.pl.u_ext = ue;
    g_o.pl.ext = have_u;
    out = ffbp_tick(&g_o.pl, dt, have_u, u);
    g_o.reads += (unsigned)have_u;
    lv = (int)(10000.0f * out);
    /* sent when it changed, at most every ~FFB Wheel Update (a firmware that cuts its force at each update) */
    if (lv != g_o.sent && g_fx[FFB_STEER].handle != -1 && (!g_update_us || now - g_o.last_send >= g_update_us)) {
        g_o.sent = lv;
        g_o.last_send = now;
        g_o.sends++;
        send = 1;
    }
    if (g_log && g_o.lhead - g_o.ltail < 256) {
        unsigned k = g_o.lhead++ % 256;
        g_o.lw[k] = now;
        g_o.lt[k] = g_o.pl.tp;
        g_o.ly[k] = out;
        g_o.lg[k] = g_o.pl.lag;
        g_o.lu[k] = have_u ? u : 2.0f;
        g_o.lx[k] = g_o.pl.u_r;
        g_o.lq[k] = g_o.pl.torque;
    }
    if (rec) {
        r.tr = g_o.pl.tr;
        r.tp = g_o.pl.tp;
        r.t_us = thread_now_us();
        r.seq = ffbrec_seq();
    }
    out_unlock();
    if (send) {
        Fx *f = &g_fx[FFB_STEER];
        uint64_t c0 = 0;
        dev_lock();
        f->e.level = lv;
        if (rec) c0 = thread_now_us();
        if (f->handle >= 0) {
            plat_ffb_update(f->handle, &f->e);
            if (rec) r.hr = (int32_t)plat_ffb_last_result();
        }
        if (rec) r.call_us = (float)(thread_now_us() - c0) + 0.05f;
        dev_unlock();
    }
    if (rec) {
        r.dt = (float)dt;
        r.read_us = g_o.live ? (float)(t_read - now) : 0.0f;
        r.sent = send;
        r.level = g_o.sent;
        r.have_u = have_u;
        rec_event(&r, out);
        ffbrec_tick(&r);
    }
}

static void out_thread(void *arg) {
    (void)arg;
    while (g_o.run) {
        uint64_t t0 = thread_now_us(), spent;
        out_tick();
        spent = thread_now_us() - t0;
        thread_sleep_us(spent < OUT_TICK_US ? (unsigned)(OUT_TICK_US - spent) : 0u);
    }
    g_o.running = 0;
}

/* The player's settings from the keys, the port's choices and the car's reference (the caller holds the player's lock
   once the thread runs): the level's mapping, the column's damping, the wheel the loop drives. */
/* The launcher's calibration of the steering wheel (PC manual, "The wheel's calibration"): its values apply when the
   steering's controller is the wheel it measured (~FFB Wheel Vendor and Product, 0 any); set at each reset (g_cal: 1
   theirs, 0 a wheel not measured). */
static int g_cal, g_cal_said = -1;
static void (*g_info)(const char *line); /* main.c's log_line */

void ffb_set_log(void (*fn)(const char *line)) {
    g_info = fn;
}

static int wheel_calibrated(void) {
    float v = port_value(PORT_FFB_WHEEL_VENDOR), d = port_value(PORT_FFB_WHEEL_PRODUCT);
    PlatJoyInfo ji;
    if (!(v > 0) && !(d > 0)) return 1;
    if (g_steer.slot < 0 || g_virtual || !plat_joy_info(g_steer.slot, &ji)) return 0;
    return ji.vendor == (unsigned)v && ji.product == (unsigned)d;
}

float ffb_measured_rotation(void) {
    float r = port_value(PORT_FFB_WHEEL_ROTATION);
    return g_cal && r > 0 ? clampf(r, 90.0f, 3600.0f) : 0.0f;
}

/* The steering wheel's rotation (degrees) the force feedback works through: the one the car is driven with
   (steering.h: the car's own inside the wheel's, the axis scaled), else the wheel's own (the calibration's when it
   measured this wheel, else the controller file's Steering Wheel Range, 90..1440). */
static float wheel_rotation(void) {
    return steering_rotation();
}

/* The share of the device's range the column's friction and damping are a coefficient of (the port's model): its whole
   range, the car's range on it, but for a direct drive wheel in newton metres (~FFB Wheel Torque) whose peak is more
   than twice the car's reference (a light car on a strong wheel: the Formula IS's 1.9 N m on 15): the car's range then,
   so that the game's coefficients stay a share of what the car gives (0.1 of 15 N m would be more than the light car's
   whole torque). The wheel's own friction (~FFB Friction Compensation, a share of its whole range) is taken off after:
   the two add up to the game's coefficient of the car's range. */
static float friction_share(void) {
    /* the car's range on the wheel (the player's range) over the torque the device's whole range stands for */
    float whole = g_strength > 0 ? g_full / g_strength : g_full, car = 2.0f * g_ref;
    if (!g_model || !(g_ref > 0) || !(whole > 0)) return 1.0f;
    if (car > whole) car = whole;
    return clampf(car / whole, 0.0f, 1.0f);
}

/* The column's friction as a level of the device's range: the controller file's coefficient of the car's range, less
   the wheel's own (~FFB Friction Compensation). */
static float friction_level(void) {
    /* before the game's gain (FFB Gain), which the effect then carries (fx_carried; the thread's friction goes into the
       level, which carries it too): the game's coefficient scaled by it as the game's, the wheel's own friction whole at
       any slider (its compensation over the gain here, 0.05 at the least) */
    return clampf(g_p.friction_coef * friction_share() - port_value(PORT_FFB_FRICTION_COMP) / (g_p.gain > 0.05f ? g_p.gain : 0.05f), -1, 1);
}

/* The friction effect's coefficient again once the car's reference is known (the devices' lock held). */
static void friction_update(void) {
    Fx *f = &g_fx[FFB_FRICTION];
    float c = g_fric_thread ? 0.0f : friction_level();
    int k = (int)(10000.0f * c);
    if (!g_model || f->handle == -1 || f->e.cond[0].pos_coef == k) return;
    f->e.cond[0].pos_coef = f->e.cond[0].neg_coef = k;
    g_prof_sent++;
    if (f->handle >= 0) fx_update(f->handle, &f->e);
}

/* The wheel's calibration's corrections to the target response (ffbmodel.h, FfbWheelCal): this wheel's when it measured
   it, else none (a wheel not measured: the thread reads its axis's noise itself). */
static void wheel_cal(FfbWheelCal *c) {
    static const PortChoice curve[FFB_CURVE_NODES] = {PORT_FFB_WHEEL_CURVE10, PORT_FFB_WHEEL_CURVE20, PORT_FFB_WHEEL_CURVE30,
                                                      PORT_FFB_WHEEL_CURVE45, PORT_FFB_WHEEL_CURVE60};
    int i;
    memset(c, 0, sizeof(*c));
    c->dead = g_min_force;
    if (!g_cal) return;
    c->noise = clampf(port_value(PORT_FFB_WHEEL_NOISE), 0, 0.05f);
    c->quantum = clampf(port_value(PORT_FFB_WHEEL_RESOLUTION), 0, 0.05f);
    c->filter = 0.001f * clampf(port_value(PORT_FFB_WHEEL_FILTER), 0, 30);
    c->res_hz = clampf(port_value(PORT_FFB_WHEEL_RESONANCE), 0, 150);
    c->res_peak = clampf(port_value(PORT_FFB_WHEEL_RES_PEAK), 0, 20);
    for (i = 0; i < FFB_CURVE_NODES; i++) c->curve[i] = clampf(port_value(curve[i]), 0, 1);
    c->update = 0.001f * clampf(port_value(PORT_FFB_WHEEL_UPDATE), 0, 20);
    c->sw_spring = clampf(port_value(PORT_FFB_SW_SPRING), 0, 2);
    c->damp_comp = clampf(port_value(PORT_FFB_SW_DAMPING), 0, 2);
}

static void out_settings(void) {
    FfbPlayer *p = &g_o.pl;
    FfbWheelCal wc;
    p->ref = g_ref;
    p->wheel_nm = g_wheel_nm;
    p->out_gain = g_p.output_max != 0 ? g_p.output_max : 1.0f;
    p->min_force = g_min_force;
    /* the strength slider's sign (spec_pc_entrees 18): a negative input max reverses the steering's force */
    p->sign = g_p.input_max < 0 ? -1.0f : 1.0f;
    ffbp_wheel(p, g_cal ? port_value(PORT_FFB_WHEEL_ACCEL) : 0.0f, g_cal ? 0.001f * port_value(PORT_FFB_WHEEL_LATENCY) : 0.0f, g_half, g_p.gain);
    ffbp_scale(p, g_full, g_strength);
    /* the steps' band: their stiffness and damping through the low-pass of their torque (the car's front wheels' mode) */
    ffbp_band(p, g_ms.hop);
    /* the calibration's loop: its stiffness and the parking effort's cap (the choices apply to any wheel: set by hand
       or by the calibration of this one) */
    ffbp_loop(p, port_value(PORT_FFB_LOOP_STIFFNESS), port_value(PORT_FFB_STANDSTILL));
    wheel_cal(&wc);
    ffbp_target(p, &wc, steering_scale());
    ffbp_damping(p, g_p.damper_coef, clampf(port_value(PORT_FFB_DAMPING), 0, 3));
    /* the column's friction: the thread's when the device's is not played */
    ffbp_friction(p, g_fric_thread && g_p.level >= 2 && g_p.friction_sat != 0 ? friction_level() : 0.0f);
    /* the car's rotation inside the wheel's own: the soft stop there; its power steering */
    ffbp_stop(p, steering_scale() > 1.001f);
    {
        float assist, speed_half;
        int ps = steering_power(&assist, &speed_half);
        ffbp_power(p, ps, assist, speed_half);
        /* the recorder: these settings as they were given (ffbrec.h; tools/simtest's ffbreplay gives them again) */
        if (ffbrec_on()) {
            ffbrec_event("settings ref=%.6g wheel_nm=%.6g out_gain=%.6g min_force=%.6g sign=%.0f accel=%.6g latency=%.6g half=%.6g gain=%.6g "
                         "full=%.6g strength=%.6g loop_k=%.6g still=%.6g scale=%.6g damper=%.6g damping_share=%.6g friction=%.6g stop=%d "
                         "ps=%d ps_assist=%.6g ps_speed=%.6g live=%d cal=%d fric_thread=%d update_us=%u band=%.6g",
                         p->ref, p->wheel_nm, p->out_gain, p->min_force, p->sign, g_cal ? port_value(PORT_FFB_WHEEL_ACCEL) : 0.0f,
                         g_cal ? 0.001f * port_value(PORT_FFB_WHEEL_LATENCY) : 0.0f, g_half, g_p.gain, g_full, g_strength,
                         port_value(PORT_FFB_LOOP_STIFFNESS), port_value(PORT_FFB_STANDSTILL), steering_scale(), g_p.damper_coef,
                         clampf(port_value(PORT_FFB_DAMPING), 0, 3), g_fric_thread && g_p.level >= 2 && g_p.friction_sat != 0 ? friction_level() : 0.0f,
                         p->stop_on, ps, assist, speed_half, p->live, g_cal, g_fric_thread, g_update_us, g_ms.hop);
            ffbrec_event("wheelcal noise=%.6g quantum=%.6g filter=%.6g res_hz=%.6g res_peak=%.6g dead=%.6g curve=%.6g,%.6g,%.6g,%.6g,%.6g update=%.6g "
                         "sw_spring=%.6g damp_comp=%.6g tau=%.6g tau_dev=%.6g t_rate=%.6g k_c=%.6g d_c=%.6g damping=%.6g fric_v=%.6g stop_k=%.6g stop_d=%.6g",
                         wc.noise, wc.quantum, wc.filter, wc.res_hz, wc.res_peak, wc.dead, wc.curve[0], wc.curve[1], wc.curve[2], wc.curve[3], wc.curve[4],
                         wc.update, wc.sw_spring, wc.damp_comp, p->tau, p->wcs.tau_dev, p->wcs.t_rate, p->k_c, p->d_c, p->damping, p->fric_v, p->stop_k,
                         p->stop_d);
        }
    }
}

static void out_start(void) {
    if (g_o.running) return;
    if (!g_o.mx_ok) {
        g_o.mx_ok = thread_mutex_create(&g_o.mx, "ffb_out") == 0;
        if (g_o.mx_ok && thread_mutex_create(&g_o.dev, "ffb_dev") != 0) {
            thread_mutex_free(&g_o.mx);
            g_o.mx_ok = 0;
        }
    }
    if (!g_o.mx_ok) return;
    g_o.live = !g_virtual && !g_mute;
    ffbp_init(&g_o.pl, g_o.live);
    out_settings();
    g_o.sent = 0;
    g_o.last_us = 0;
    g_o.lhead = g_o.ltail = 0;
    g_o.run = 1;
    g_o.running = 1;
    if (thread_create(&g_o.th, "rfv_ffb", out_thread, 0, THREAD_CORE_ANY, 32 * 1024) != 0) {
        g_o.run = 0;
        g_o.running = 0;
    }
}

static void out_stop(void) {
    if (!g_o.running) return;
    g_o.run = 0;
    thread_join(&g_o.th);
    g_o.running = 0;
}

/* The force let go over the fade before the effects go (the end of a session): the thread is given the fade's time. */
static void out_fade_out(void) {
    int k;
    if (!g_o.running) return;
    out_lock();
    g_o.pl.target = 0;
    g_o.pl.mimic = 0;
    out_unlock();
    for (k = 0; k < 12 && g_o.pl.gain > 0; k++) thread_sleep_us(10000);
}

static int has_actuator(const PlatJoyInfo *ji, int axis) {
    int k;
    for (k = 0; k < ji->actuators && k < PLAT_JOY_AXES; k++) {
        if (ji->actuator[k] == axis) return 1;
    }
    return 0;
}

/* The axis an effect of a command plays on (5.2): its binding a half of X..RZ (never a slider) of a controller with
   force feedback, not ignored, the axis an actuator; +1 for the + half, -1 for the - half. */
static FfbAxis bound_axis(int cmd) {
    FfbAxis a = {-1, 0, 0};
    PlatJoyInfo ji;
    int s, x, h;
    if (!controls_axis_binding(cmd, &s, &x, &h) || x > PLAT_AXIS_RZ) return a;
    if (!plat_joy_info(s, &ji) || !ji.ffb || (g_p.ignore & (1 << s)) || !has_actuator(&ji, x)) return a;
    a.slot = s;
    a.axis = x;
    a.dir = h ? -1 : 1;
    return a;
}

/* The device's gain: 10,000 x FFB Gain cut towards zero (sub_4A84F0 converts it under the truncating rounding mode).
   The port's model: 10,000, the game's gain carried by every effect's own values (fx_carried; the player's level
   carries it, ffbp_wheel): the game's force slider then acts alike whatever a wheel's firmware does with DirectInput's
   gains (PORTING "Force feedback: the game's slider carried by the levels"). */
static int device_ok(int slot) {
    if (g_virtual || g_mute) return 1;
    if (g_dev_ok[slot] < 0) g_dev_ok[slot] = (signed char)(plat_ffb_device(slot, g_carry ? 10000 : (int)(10000.0f * g_p.gain)) ? 1 : 0);
    return g_dev_ok[slot] > 0;
}

/* An effect as the device gets it: the port's model carries the game's gain (FFB Gain) in each effect's own values, as
   the device's gain would scale them (its magnitude, offset, level, envelope's levels, its conditions' coefficients and
   saturations; a condition's offset and dead band are places, not forces); the steering's own level is the player's,
   which carries it already (out_tick). The game's model: the effect as it is, the device's gain scales it. */
static const PlatFfbEffect *fx_carried(const PlatFfbEffect *e, PlatFfbEffect *tmp) {
    float g = g_p.gain;
    int k;
    if (!g_carry || !(g < 1.0f) || !(g >= 0.0f)) return e;
    *tmp = *e;
    tmp->magnitude = (int)(g * (float)e->magnitude);
    tmp->offset = (int)(g * (float)e->offset);
    tmp->level = (int)(g * (float)e->level);
    tmp->attack_level = (int)(g * (float)e->attack_level);
    tmp->fade_level = (int)(g * (float)e->fade_level);
    for (k = 0; k < PLAT_JOY_AXES; k++) {
        tmp->cond[k].pos_coef = (int)(g * (float)e->cond[k].pos_coef);
        tmp->cond[k].neg_coef = (int)(g * (float)e->cond[k].neg_coef);
        tmp->cond[k].pos_sat = (int)(g * (float)e->cond[k].pos_sat);
        tmp->cond[k].neg_sat = (int)(g * (float)e->cond[k].neg_sat);
    }
    return tmp;
}

static int fx_update(int handle, const PlatFfbEffect *e) {
    PlatFfbEffect tmp;
    return plat_ffb_update(handle, fx_carried(e, &tmp));
}

static void fx_base(PlatFfbEffect *e, int type, const FfbAxis *a) {
    memset(e, 0, sizeof(*e));
    e->type = type;
    e->slot = a->slot;
    e->axes = 1;
    e->axis[0] = (unsigned char)a->axis;
    e->dir[0] = a->dir;
    e->duration_us = PLAT_FFB_INFINITE;
    e->gain = 10000;
    e->period_us = 1000000;
}

/* Creates effect n: downloaded, then started unless start is 0 (the jolt). */
static void fx_make(int n, const PlatFfbEffect *e, int start) {
    Fx *f = &g_fx[n];
    f->e = *e;
    f->sent_offset = f->sent_mag = 0;
    f->sent_period = e->period_us;
    f->running = 0;
    if (!device_ok(e->slot)) return;
    if (g_virtual || g_mute) {
        f->handle = -2;
        f->running = start;
        g_have = 1;
        return;
    }
    {
        PlatFfbEffect tmp;
        f->handle = plat_ffb_create(fx_carried(e, &tmp));
    }
    if (f->handle < 0) {
        f->handle = -1;
        return;
    }
    g_have = 1;
    if (start && plat_ffb_start(f->handle, 0) >= 0) f->running = 1;
}

static void fx_ready(void) {
    int n, s;
    if (g_fx_ready) return;
    for (n = 0; n < FFB_EFFECTS; n++) g_fx[n].handle = -1;
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) g_dev_ok[s] = -1;
    g_fx_ready = 1;
}

static void free_all(void) {
    int n, s;
    fx_ready();
    out_stop();
    for (n = 0; n < FFB_EFFECTS; n++) {
        if (g_fx[n].handle >= 0) plat_ffb_free(g_fx[n].handle);
        g_fx[n].handle = -1;
        g_fx[n].running = 0;
    }
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        if (g_dev_ok[s] > 0 && !g_virtual) plat_ffb_release(s);
        g_dev_ok[s] = -1;
    }
    g_have = 0;
}

static int wave_of(int w) {
    static const int waves[5] = {PLAT_WAVE_SINE, PLAT_WAVE_SQUARE, PLAT_WAVE_TRIANGLE, PLAT_WAVE_SAW_UP, PLAT_WAVE_SAW_DOWN};
    return w >= 0 && w < 5 ? waves[w] : PLAT_WAVE_SINE;
}

/* The ten effects as the game makes them (sub_4A84F0; 5.1 to 5.3): those the level and the keys allow, on the axes of
   5.2, at zero offset and magnitude, friction, damper and springs already with their values. The port's model (PORTING
   "Force feedback: the port's model", what it leaves out): no damper effect (the column's damping is the thread's, from
   the same key) and no spring on the steering's actuator (the car's own centring is in its torque). */
static void create_effects(void) {
    PlatFfbEffect e;
    int level = g_p.level >= 5 ? 4 : g_p.level, s, k;
    PlatJoyInfo sji;
    int steer_ji = g_steer.slot >= 0 && !g_virtual && plat_joy_info(g_steer.slot, &sji);
    float friction = g_model ? (g_fric_thread ? 0.0f : friction_level()) : g_p.friction_coef;
    if (g_steer.slot >= 0 && level >= 1 && g_p.exponent != 0 && g_p.input_max != 0) {
        if (g_model) {
            /* the port's model: the torque in a constant force; the steering's vibration on effect 10 */
            fx_base(&e, PLAT_FFB_CONSTANT, &g_steer);
            fx_make(FFB_STEER, &e, 1);
            if (level >= 4 && g_p.steer_vibe_freq != 0) {
                fx_base(&e, PLAT_FFB_PERIODIC, &g_steer);
                e.wave = wave_of(g_p.steer_vibe_wave);
                fx_make(FFB_VIBE, &e, 1);
            }
        } else {
            fx_base(&e, PLAT_FFB_PERIODIC, &g_steer);
            e.wave = wave_of(g_p.steer_vibe_wave);
            fx_make(FFB_STEER, &e, 1);
        }
    }
    if (g_steer.slot >= 0 && level >= 2 && friction != 0 && g_p.friction_sat != 0) {
        fx_base(&e, PLAT_FFB_FRICTION, &g_steer);
        e.cond[0].pos_coef = e.cond[0].neg_coef = (int)(10000.0f * friction);
        e.cond[0].pos_sat = e.cond[0].neg_sat = (int)(10000.0f * g_p.friction_sat);
        fx_make(FFB_FRICTION, &e, 1);
    }
    if (g_steer.slot >= 0 && level >= 2 && g_p.damper_coef != 0 && g_p.damper_sat != 0 && !g_model) {
        fx_base(&e, PLAT_FFB_DAMPER, &g_steer);
        e.cond[0].pos_coef = e.cond[0].neg_coef = (int)(10000.0f * g_p.damper_coef);
        e.cond[0].pos_sat = e.cond[0].neg_sat = (int)(10000.0f * g_p.damper_sat);
        fx_make(FFB_DAMPER, &e, 1);
    }
    if (level >= 3 && !g_virtual) {
        /* The springs: every controller with force feedback not ignored, on all its actuators (rank k: Axis[k]). */
        for (s = 0; s < PLAT_JOY_SLOTS; s++) {
            PlatJoyInfo ji;
            FfbAxis a = {s, 0, 1};
            int n = 0, na;
            if (!plat_joy_info(s, &ji) || !ji.ffb || (g_p.ignore & (1 << s)) || ji.actuators < 1) continue;
            fx_base(&e, PLAT_FFB_SPRING, &a);
            na = ji.actuators > PLAT_JOY_AXES ? PLAT_JOY_AXES : ji.actuators;
            for (k = 0; k < na; k++) {
                /* the port's model: the steering's actuator left to the car's torque */
                if (g_model && s == g_steer.slot && ji.actuator[k] == g_steer.axis) continue;
                e.axis[n] = ji.actuator[k];
                e.dir[n] = n == 0 ? 1 : 0;
                e.cond[n].pos_sat = (int)(10000.0f * g_p.spring[s][k][0]);
                e.cond[n].pos_coef = (int)(10000.0f * g_p.spring[s][k][1]);
                e.cond[n].neg_sat = (int)(10000.0f * g_p.spring[s][k][2]);
                e.cond[n].neg_coef = (int)(10000.0f * g_p.spring[s][k][3]);
                n++;
            }
            e.axes = n;
            if (n) fx_make(FFB_SPRING0 + s, &e, 1);
        }
    }
    if (g_throttle.slot >= 0 && level >= 4 && g_p.throttle_freq != 0 && (g_p.throttle_zero != 0 || g_p.throttle_slope != 0)) {
        fx_base(&e, PLAT_FFB_PERIODIC, &g_throttle);
        e.wave = wave_of(g_p.throttle_wave);
        fx_make(FFB_THROTTLE, &e, 1);
    }
    if (g_brake.slot >= 0 && level >= 3 && g_p.brake_freq != 0 && (g_p.brake_zero != 0 || g_p.brake_slope != 0)) {
        fx_base(&e, PLAT_FFB_PERIODIC, &g_brake);
        e.wave = wave_of(g_p.brake_wave);
        fx_make(FFB_BRAKE, &e, 1);
    }
    if ((g_steer.slot >= 0 || g_brake.slot >= 0) && level >= 2 && g_p.jolt != 0 && (!g_model || g_pad)) {
        /* The jolt: 0.15 s (0.3 s on a rumble pad), full at once then down to 0 over 0.1 s; on the steering's axis (the
           brake's without one); on the steering's and the brake's axes when they are two axes of one device and the
           brake's effects are not on the steering axis; on X and Y of a rumble pad. Downloaded, started at a jolt. The
           port's model leaves it to the car's torque, but for the pad's column, which does not play that torque whole. */
        const FfbAxis *a = g_steer.slot >= 0 ? &g_steer : &g_brake;
        int pad = g_p.device_type == 3;
        fx_base(&e, PLAT_FFB_CONSTANT, a);
        e.dir[0] = 1;
        g_jolt_two = 0;
        if (pad && steer_ji && has_actuator(&sji, PLAT_AXIS_X) && has_actuator(&sji, PLAT_AXIS_Y)) {
            e.axes = 2;
            e.axis[0] = PLAT_AXIS_X;
            e.axis[1] = PLAT_AXIS_Y;
            e.dir[0] = e.dir[1] = 1;
        } else if (g_steer.slot >= 0 && g_brake.slot == g_steer.slot && g_brake.axis != g_steer.axis && !g_p.brake_on_steer) {
            e.axes = 2;
            e.axis[1] = (unsigned char)g_brake.axis;
            e.dir[1] = 0;
            g_jolt_two = 1;
        }
        e.duration_us = pad ? 300000u : 150000u;
        e.fade_us = 100000u;
        fx_make(FFB_JOLT, &e, 0);
    }
    if (g_steer.slot >= 0 && level >= 2 && g_p.rumble_mag != 0 && (!g_model || g_pad)) {
        fx_base(&e, PLAT_FFB_PERIODIC, &g_steer);
        e.wave = wave_of(g_p.rumble_wave);
        fx_make(FFB_RUMBLE, &e, 1);
    }
}

/* The axes of 5.2: the steering, the throttle and the brake (on the steering's when they have no actuator or their
   effects are asked there), a rumble pad's Y and X. The port's model: the engine's and the brakes' vibrations on the
   steering only when the controller file asks it (FFB Throttle FX on steer axis, FFB Brake FX on steer axis), not for
   pedals without a motor: a car's engine does not shake its steering wheel (PORTING, what the model leaves out). */
static void choose_axes(void) {
    PlatJoyInfo ji;
    g_steer = bound_axis(CTL_STEER_LEFT);
    if (g_virtual) {
        /* The test's wheel: Steer Left on X- of the first controller, an actuator on X. */
        g_steer.slot = 0;
        g_steer.axis = PLAT_AXIS_X;
        g_steer.dir = -1;
    }
    g_throttle = bound_axis(CTL_ACCELERATE);
    if (g_virtual) g_throttle.slot = -1;
    if (g_p.throttle_on_steer || (g_throttle.slot < 0 && !(g_model && g_p.device_type != 3))) g_throttle = g_steer;
    g_brake = bound_axis(CTL_BRAKE);
    if (g_virtual) g_brake.slot = -1;
    if (g_p.brake_on_steer || (g_brake.slot < 0 && !(g_model && g_p.device_type != 3))) g_brake = g_steer;
    if (g_p.device_type == 3 && g_steer.slot >= 0 && !g_virtual && plat_joy_info(g_steer.slot, &ji) && has_actuator(&ji, PLAT_AXIS_Y)) {
        FfbAxis y = {g_steer.slot, PLAT_AXIS_Y, 1}, x = {g_steer.slot, PLAT_AXIS_X, 1};
        g_steer = g_throttle = g_brake = y;
        if (has_actuator(&ji, PLAT_AXIS_X)) {
            if (!g_p.throttle_on_steer) g_throttle = x;
            if (!g_p.brake_on_steer) g_brake = x;
        }
    }
}

/* The Logitech G27's rev lights (5.10): the controller whose name holds "Logitech G27". */
static void find_leds(void) {
    int s;
    g_led_slot = -1;
    g_led_lit = 0;
    for (s = 0; s < PLAT_JOY_SLOTS; s++) {
        PlatJoyInfo ji;
        if (plat_joy_info(s, &ji) && strstr(ji.name, "Logitech G27")) {
            g_led_slot = s;
            break;
        }
    }
}

void ffb_reset(void) {
    int s;
    free_all();
    memset(&g_st, 0, sizeof(g_st));
    g_paused_sent = 0;
    g_rumble_was = 0;
    g_dirt_was = 0;
    if (g_log_text) ffb_params_read(&g_p, log_get);
    else ffb_params_read(&g_p, settings_value);
    find_leds();
    g_virtual = 0;
    /* the port's model or Real Feel (its choices read again at each reset: the launcher's, the profile's
       rfvita_options.ini): 0 the game's, 1 the port's model, 2 Real Feel (a rumble pad with the pad's steering column:
       the port's model, which drives it) */
    {
        int mv = (int)(port_value(PORT_FFB_MODEL) + 0.5f), pad = g_p.device_type == 3 && stepin_pad_gate();
        g_rf = mv == 2 && !pad;
        g_model = mv == 1 || (mv == 2 && pad);
        g_carry = g_model || g_rf;
        g_rf_conf = 0;
    }
    /* the wheel's newton metres as its software lets them through (its power, which the player reads there) */
    g_wheel_nm = clampf(port_value(PORT_FFB_WHEEL_TORQUE), 0, 100) * clampf(port_value(PORT_FFB_SW_POWER), 0.1f, 1.0f);
    g_min_force = clampf(port_value(PORT_FFB_MIN_FORCE), 0, 0.5f);
    g_strength = clampf(port_value(PORT_FFB_WHEEL_STRENGTH), 0.1f, 1.0f);
    g_update_us = (unsigned)(1000.0f * clampf(port_value(PORT_FFB_WHEEL_UPDATE), 0, 20));
    g_detail = (g_model || g_rf) && g_log;
    /* No effect at level 0, nor with FFB Gain 0 (sub_4A84F0 skips each of the eleven slots when either is 0; the
       strength slider at 0 %): the driver's gain and centring are left as they are. */
    if (g_p.level == 0 || g_p.gain == 0) return;
    if (g_log && g_log_text) {
        /* The test's file with no force feedback device, or with "nopad" (nothing sent to a device): the virtual wheel. */
        int any = 0;
        for (s = 0; s < PLAT_JOY_SLOTS; s++) {
            PlatJoyInfo ji;
            any |= plat_joy_info(s, &ji) && ji.ffb;
        }
        g_virtual = !any || g_mute;
    }
    choose_axes();
    /* the pad's column (its own gate: the choice, FFB Device Type 3, the steering one axis), with the port's model */
    g_pad = g_model && g_p.device_type == 3 && stepin_pad_gate();
    memset(&g_pad_sh, 0, sizeof(g_pad_sh));
    g_pad_peak = 0;
    g_cal = wheel_calibrated();
    if (!g_cal) g_update_us = 0;
    /* the column's friction played by the thread when the calibration found the device's own effect shaking the wheel
       (or its axis too noisy for a firmware's friction), or the thread found the axis noisy (model_frame) */
    g_fric_thread = g_model && g_cal && !port_on(PORT_FFB_DEVICE_FRICTION);
    g_ref_gen = -1; /* the rotation may have changed: the reference made again */
    if ((port_value(PORT_FFB_WHEEL_VENDOR) > 0 || port_value(PORT_FFB_WHEEL_ACCEL) > 0) && g_cal != g_cal_said) {
        char line[300];
        g_cal_said = g_cal;
        snprintf(line, sizeof(line), "ffb: the wheel's calibration (%04x:%04x, rotation %.0f deg, acceleration %.0f rad/s^2, loop's delay %.1f ms): %s",
                 (unsigned)port_value(PORT_FFB_WHEEL_VENDOR), (unsigned)port_value(PORT_FFB_WHEEL_PRODUCT), port_value(PORT_FFB_WHEEL_ROTATION),
                 port_value(PORT_FFB_WHEEL_ACCEL), port_value(PORT_FFB_WHEEL_LATENCY),
                 g_cal ? "this wheel's, applied" : "another wheel's: left aside, the values of a wheel not measured");
        if (g_info) g_info(line);
        if (g_log) g_log(line);
    }
    create_effects();
    if (g_model && g_fx[FFB_STEER].handle != -1) {
        g_detail = 1;
        if (!g_pad) out_start();
    }
    /* Real Feel reads the steps' rack force (their detail) */
    if (g_rf && g_fx[FFB_STEER].handle != -1) g_detail = 1;
    if (ffbrec_on()) {
        PlatFfbDeviceInfo di;
        int k = g_steer.slot >= 0 && !g_virtual && plat_ffb_device_info(g_steer.slot, &di);
        ffbrec_event("reset model=%d level=%d gain=%.5f effects=%d thread=%d device_gain=%d taken=%d fx_gain=%d", g_rf ? 2 : g_model, g_p.level, g_p.gain, g_have,
                     g_o.running, k ? di.gain_asked : -1, k ? di.gain_taken : -1, k ? di.fx_gain : -1);
    }
}

/* ---- the force feedback's recorder (ffbrec.h; PC manual, "The force feedback's recorder") ----
   rfpc.ini's FFBRecord (the launcher's card "Force feedback"): a file a session, opened at its start and closed at its
   end; the thread copies its ticks (out_tick), the frame its steps and its ingestion (model_frame), the events here: the
   marks (FFBRecordMarkKey, FFBRecordMarkButton of the steering's wheel), the pause, the focus, the car driven or not, the
   resets and the settings made again. */
static PlatFfbRecordSettings g_rs;
static int g_rec_marks, g_rec_key_was, g_rec_btn_was, g_rec_own = -1, g_rec_paused = -1, g_rec_focus = -1;
static uint64_t g_rec_mark_us;

int ffb_mark_shown(int *n) {
    if (!ffbrec_on() || !g_rec_mark_us || thread_now_us() - g_rec_mark_us > 1500000u) return 0;
    if (n) *n = g_rec_marks;
    return 1;
}

/* The car's HDV as a recording names it: its path under the game's Vehicles folder (no folder of the player's machine
   in a recording), else its file's name. */
static const char *rec_car(void) {
    const char *p = phys_hdv_path(), *best = 0, *q;
    for (q = p; *q; q++) {
        static const char k[] = "vehicles";
        size_t i;
        if (q[0] != '/' && q[0] != '\\') continue;
        for (i = 0; i < 8 && q[1 + i] && (q[1 + i] | 0x20) == k[i]; i++) {
        }
        if (i == 8 && (q[9] == '/' || q[9] == '\\')) best = q + 10;
    }
    if (best) return best;
    for (q = p; *q; q++) {
        if (*q == '/' || *q == '\\') best = q + 1;
    }
    return best ? best : p;
}

/* The header: the program, the wheel, the game's keys of the force feedback, the port's choices of it, the car. */
static void rec_header(char *h, size_t cap) {
    PlatJoyInfo ji;
    PlatFfbDeviceInfo di;
    int c, have = g_steer.slot >= 0 && !g_virtual && plat_joy_info(g_steer.slot, &ji);
    h[0] = 0;
    ffbrec_kv(h, cap, "format", "ORFFBREC 1");
    ffbrec_kv(h, cap, "program", "%s", g_rs.version);
    ffbrec_kv(h, cap, "marks", "key DIK %d, the wheel's button %d", g_rs.mark_key, g_rs.mark_button);
    if (have) {
        ffbrec_kv(h, cap, "wheel.slot", "JOY%d", g_steer.slot + 1);
        ffbrec_kv(h, cap, "wheel.name", "%s", ji.name);
        ffbrec_kv(h, cap, "wheel.usb", "%04x:%04x", ji.vendor, ji.product);
        ffbrec_kv(h, cap, "wheel.axis", "%d (direction %d), actuators %d, range %d..%d", g_steer.axis, g_steer.dir, ji.actuators,
                  ji.range_min[g_steer.axis < PLAT_JOY_AXES ? g_steer.axis : 0], ji.range_max[g_steer.axis < PLAT_JOY_AXES ? g_steer.axis : 0]);
        if (plat_ffb_device_info(g_steer.slot, &di)) {
            if (di.model[0])
                ffbrec_kv(h, cap, "wheel.model", "%s (%s; drive %s, its maker's peak %.1f N m, rotation %.0f..%.0f, default %.0f)", di.model, di.maker,
                          di.drive, di.peak_nm, di.rot_min, di.rot_max, di.rot_default);
            else ffbrec_kv(h, cap, "wheel.model", "not in the wheels pack");
            ffbrec_kv(h, cap, "wheel.device_gain", "%d asked, %s; each effect carries %d%s%s", di.gain_asked, di.gain_taken ? "taken by the driver" : "refused by the driver",
                      di.fx_gain, di.sine_only ? "; periodic effects as sines" : "", di.test_device ? "; a device of the test words (nothing sent)" : "");
        }
    } else {
        ffbrec_kv(h, cap, "wheel.name", "%s", g_virtual || g_mute ? "the test words' virtual wheel (nopad: nothing sent nor read)" : "none");
    }
    ffbrec_kv(h, cap, "wheel.calibration", "%s",
              !(port_value(PORT_FFB_WHEEL_VENDOR) > 0 || port_value(PORT_FFB_WHEEL_ACCEL) > 0) ? "none (a wheel not measured: the loop's defaults)"
              : g_cal                                                                         ? "this wheel's (the launcher's calibration)"
                                                                                              : "another wheel's: left aside");
    ffbrec_kv(h, cap, "wheel.rotation", "%.0f deg (%s); the car driven at %.0f deg, the axis x %.3f", ffb_measured_rotation() > 0 ? ffb_measured_rotation() : settings_value("Steering Wheel Range", 270.0f),
              ffb_measured_rotation() > 0 ? "the calibration's" : "Steering Wheel Range", wheel_rotation(), steering_scale());
    ffbrec_kv(h, cap, "wheel.torque", "%.2f N m (~FFB Wheel Torque x ~FFB Software Power; 0 not known)", g_wheel_nm);
    ffbrec_kv(h, cap, "model", "%s; the game's gain %s",
              g_rf ? "Real Feel (~Force Feedback Model 2)" : g_model ? "the port's (~Force Feedback Model 1)" : "the game's (~Force Feedback Model 0)",
              g_carry ? "carried by the levels and the effects' values, the device's gain at full" : "the device's");
    ffbrec_kv(h, cap, "game.FFB Gain", "%.5f", g_p.gain);
    ffbrec_kv(h, cap, "game.FFB Effects Level", "%d", g_p.level);
    ffbrec_kv(h, cap, "game.FFB steer force", "input max %.1f, output max %.4f, exponent %.4f", g_p.input_max, g_p.output_max, g_p.exponent);
    ffbrec_kv(h, cap, "game.FFB steer damper", "coefficient %.4f, saturation %.4f", g_p.damper_coef, g_p.damper_sat);
    ffbrec_kv(h, cap, "game.FFB steer friction", "coefficient %.4f, saturation %.4f", g_p.friction_coef, g_p.friction_sat);
    ffbrec_kv(h, cap, "game.FFB steer vibe", "freq mult %.4f, zero %.4f, slope %.6f, wave %d", g_p.steer_vibe_freq, g_p.steer_vibe_zero, g_p.steer_vibe_slope,
              g_p.steer_vibe_wave);
    ffbrec_kv(h, cap, "game.FFB others", "device type %d, throttle on steer %d, brake on steer %d, mimic %d, reset time %.2f, Steering Wheel Range %.0f",
              g_p.device_type, g_p.throttle_on_steer, g_p.brake_on_steer, g_p.mimic, g_p.reset_time, settings_value("Steering Wheel Range", 270.0f));
    for (c = 0; c < PORT_CHOICES; c++) {
        const char *k = port_key((PortChoice)c);
        if (k && k[0] && (strstr(k, "FFB") || strstr(k, "Force Feedback") || strstr(k, "Wheel Firmware") || strstr(k, "Steering Per Car") ||
                          strstr(k, "Controllers") || strstr(k, "XInput") || strstr(k, "Fixed Rate"))) {
            char key[80];
            snprintf(key, sizeof(key), "port.%s", k);
            ffbrec_kv(h, cap, key, "%.6g", port_value((PortChoice)c));
        }
    }
    ffbrec_kv(h, cap, "car.hdv", "%s", rec_car());
}

static void rec_start(void) {
    char *h, line[PATH_CAP + 64];
    plat_ffb_record_settings(&g_rs);
    if (!g_rs.on || ffbrec_on()) return;
    h = malloc(FFBREC_HEADER_BYTES);
    if (!h) return;
    rec_header(h, FFBREC_HEADER_BYTES - 64);
    g_o.rec_clip = 0, g_o.rec_have = 1, g_o.rec_failing = 0, g_o.rec_n = 0, g_o.rec_peak_us = 0;
    g_rec_marks = 0, g_rec_mark_us = 0, g_rec_own = g_rec_paused = g_rec_focus = -1;
    g_rec_key_was = g_rec_btn_was = 1;
    if (ffbrec_open(h)) {
        snprintf(line, sizeof(line), "ffb: recording the force feedback (FFBRecord=1) into %s; mark key DIK %d, the wheel's button %d", ffbrec_path(),
                 g_rs.mark_key, g_rs.mark_button);
        /* the player's settings now (out_settings says them again at each change) */
        out_lock();
        out_settings();
        out_unlock();
    } else {
        snprintf(line, sizeof(line), "ffb: the force feedback's recording could not start (its folder or its file)");
    }
    free(h);
    if (g_info) g_info(line);
}

static void rec_stop(void) {
    char sum[300], line[PATH_CAP + 360];
    if (!ffbrec_on()) return;
    snprintf(line, sizeof(line), "ffb: the force feedback's recording %s: ", ffbrec_path());
    ffbrec_close(sum, sizeof(sum));
    strncat(line, sum, sizeof(line) - strlen(line) - 1);
    if (g_info) g_info(line);
}

/* Each frame of a session: a mark (the key's or the button's press), the pause, the focus. */
static void rec_frame(const RaceFfbWatch *w, int focus) {
    int key = 0, btn = 0;
    if (!ffbrec_on()) return;
    if (g_rs.mark_key > 0 && g_rs.mark_key < 256) {
        unsigned char down[256];
        plat_keys(down);
        key = down[g_rs.mark_key] != 0;
    }
    if (g_rs.mark_button > 0 && g_steer.slot >= 0 && !g_virtual) {
        PlatJoyState js;
        if (plat_joy_state(g_steer.slot, &js)) btn = (js.buttons >> (g_rs.mark_button - 1)) & 1u;
    }
    if ((key && !g_rec_key_was) || (btn && !g_rec_btn_was)) {
        char line[120];
        g_rec_marks++;
        g_rec_mark_us = thread_now_us();
        ffbrec_event("mark n=%d by=%s", g_rec_marks, key && !g_rec_key_was ? "key" : "button");
        snprintf(line, sizeof(line), "ffb: mark %d in the force feedback's recording (the %s)", g_rec_marks, key && !g_rec_key_was ? "key" : "wheel's button");
        if (g_info) g_info(line);
    }
    g_rec_key_was = key, g_rec_btn_was = btn;
    if (w->paused != g_rec_paused) {
        if (g_rec_paused >= 0) ffbrec_event("pause %s", w->paused ? "on" : "off");
        g_rec_paused = w->paused;
    }
    if (focus != g_rec_focus) {
        if (g_rec_focus >= 0) ffbrec_event("focus %s", focus ? "back" : "lost");
        g_rec_focus = focus;
    }
}

void ffb_session_start(void) {
    g_in_session = 1;
    /* Real Feel reads its file again at a session's start */
    g_rf_conf = 0;
    g_reset_timer = g_p.reset_time;
    rec_start();
}

void ffb_session_drive(void) {
    if (!g_touched) return;
    /* The options of force feedback changed during the session: DirectInput made again, the devices enumerated, the
       bindings and the effects made again (sub_4BC3B0). */
    g_touched = 0;
    ffb_enumerate();
    ffb_reset();
}

void ffb_enumerate(void) {
    free_all();
    plat_joy_enumerate();
}

void ffb_start_button(void) {
    int s, g27 = 0;
    for (s = 0; s < PLAT_JOY_SLOTS && !g27; s++) {
        PlatJoyInfo ji;
        g27 = plat_joy_info(s, &ji) && strstr(ji.name, "Logitech G27") != 0;
    }
    if (!g27) return;
    /* sub_4E3B50: with a G27's lights object, the inputs are made again (HWInput::Setup) before the session loads. */
    ffb_enumerate();
    ffb_reset();
}

void ffb_session_end(void) {
    g_in_session = 0;
    /* the port's model: the force let go before the effects are made again (the menus) */
    out_fade_out();
    rec_stop();
    ffb_reset();
}

void ffb_settings_touched(void) {
    g_touched = 1;
}

void ffb_settings_mark(int in_session) {
    g_touched = in_session != 0;
}

/* ---- once a frame (5.4) ---- */

/* The distance n of the wheel from its neutral position, over the axis's travel (sub_57EB80): the steering position
   whose wheel angle (the axis's curve x the binding's direction x L(v) phi(v), spec_reglages B.5) equals the mean of the
   front hubs' slip angles atan2(-u_T, -u_L) weighted by their Fmax (u_T scaled by |u_L u_T| / MinSpeed under
   MinSpeed), found by halving down to 0.02 and a last secant step, from the axis's position now. 0 unless Steer Left
   is a half of a controller's axis. The test's virtual wheel: a linear centred axis at the steering command. */
static float curve_axis(void *ctx, float p) {
    const int *sa = ctx;
    return controls_axis_curve_at(sa[0], sa[1], p);
}

static float curve_linear(void *ctx, float p) {
    (void)ctx;
    return 2.0f * p - 1.0f;
}

static float neutral_core(const PhysFfb *ph, int virt, int s, int a, int h) {
    int sa[2] = {s, a};
    return ffb_neutral_distance(ph, settings_value("Steer Ratio Speed", 20.0f), settings_value("Speed Sensitive Steering", 0.6f), h == 0 ? -1.0f : 1.0f,
                                virt ? curve_linear : curve_axis, sa, virt ? 0.5f * (1.0f + ph->steer) : controls_axis_position(s, a));
}

static float neutral_distance(const PhysFfb *ph) {
    int s = 0, a = 0, h = 1;
    if (controls_axis_binding(CTL_STEER_LEFT, &s, &a, &h)) return neutral_core(ph, 0, s, a, h);
    return g_virtual ? neutral_core(ph, 1, 0, 0, 1) : 0;
}

float ffb_neutral_linear(const PhysFfb *ph) {
    return neutral_core(ph, 1, 0, 0, 1);
}

/* Sends an effect's parameters (no restart) when its offset changed by more than 10000 x the threshold truncated to
   an integer (5.4: any change below 1), its period by more, its magnitude fell to 0, or the threshold is 0. */
static void fx_send(int n, int offset, int mag, unsigned period, float thresh) {
    Fx *f = &g_fx[n];
    int t = 10000 * (int)thresh;
    int dp = (int)period - (int)f->sent_period;
    if (f->handle == -1) return;
    if (!(thresh == 0 || abs(offset - f->sent_offset) > t || abs(dp) > t || (mag == 0 && f->sent_mag != 0))) return;
    f->e.offset = offset;
    f->e.magnitude = mag;
    f->e.period_us = period;
    f->sent_offset = offset;
    f->sent_mag = mag;
    f->sent_period = period;
    g_prof_sent++;
    if (f->handle >= 0) fx_update(f->handle, &f->e);
}

/* Effect 9's parameters sent as they are (its own comparison is made by the caller). */
static void fx_send_rumble(int offset, int mag, unsigned period) {
    Fx *f = &g_fx[FFB_RUMBLE];
    f->e.offset = offset;
    f->e.magnitude = mag;
    f->e.period_us = period;
    f->sent_offset = offset;
    f->sent_mag = mag;
    f->sent_period = period;
    g_prof_sent++;
    if (f->handle >= 0) fx_update(f->handle, &f->e);
}

static void fx_run(int n, int on) {
    Fx *f = &g_fx[n];
    if (f->handle == -1 || f->running == on) return;
    f->running = on;
    if (f->handle < 0) return;
    if (on) plat_ffb_start(f->handle, 0);
    else plat_ffb_stop(f->handle);
}

static unsigned period_of(float freq, float omega) {
    float t = 2.0f * PI_F * 1.0e6f / (freq * omega);
    return t > 0 && t < 4.0e9f ? (unsigned)t : 0;
}

static void actuators(int on) {
    const FfbAxis *a[3] = {&g_steer, &g_throttle, &g_brake};
    int done = 0, k;
    for (k = 0; k < 3; k++) {
        if (a[k]->slot < 0 || (done & (1 << a[k]->slot)) || g_virtual || g_mute) continue;
        done |= 1 << a[k]->slot;
        plat_ffb_actuators(a[k]->slot, on);
    }
}

/* ---- Real Feel (port choice ~Force Feedback Model 2; ffbmodel.h, PORTING "Force feedback: Real Feel") ---- */

/* The "ffbm:" lines' column rf: Real Feel's level of the last call when it plays, else the rack force over the plugin's
   own default 1,500 N with the sign that pulls as the bars do (a comparison in the port's model's log) */
static float rf_like(float rack) {
    if (g_rf && g_rfs.input_max != 0) return clampf(g_rfst.f_out / g_rfs.input_max, -1, 1);
    return clampf(g_rf_sign * rack / 1500.0f, -1, 1);
}

/* Its settings when the player gets into the car (the plugin reads its file then: after the session's start and each
   time the player left the car): the player's RealFeelPlugin.ini in the game's folder (the plugin opens it in the
   game's own folder; a copy made by the installer is a game's folder), never written; the car's section named as the
   game names the car to the plugins (its class field: M, PORTING; here its Team, then its first class, the first the
   file has), else [General]'s defaults; the keys' changes of the run kept for the same section. */
static void rf_config(void) {
    char path[PATH_CAP], team[96] = "", cls[96] = "", name[64], line[700];
    const char *names[2];
    uint8_t *raw = 0;
    size_t size = 0;
    char *text = 0;
    int i;
    if (!g_rf_root[0]) {
        for (i = 0; plat_game_root(i) && !g_rf_root[0]; i++) {
            char ui[PATH_CAP], osc[PATH_CAP];
            snprintf(ui, sizeof(ui), "%s/UIData", plat_game_root(i));
            if (find_ci(ui, "UI.OSC", osc, sizeof(osc))) str_copy(g_rf_root, sizeof(g_rf_root), plat_game_root(i));
        }
    }
    g_rf_file = g_rf_root[0] && find_ci(g_rf_root, "RealFeelPlugin.ini", path, sizeof(path)) && read_file(path, &raw, &size);
    if (g_rf_file) {
        text = xrealloc(raw, size + 1);
        text[size] = 0;
        /* zero bytes read as blanks */
        for (i = 0; i < (int)size; i++)
            if (!text[i]) text[i] = ' ';
    }
    ffbm_rf_general(&g_rfs, text);
    apps_driver(name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
    names[0] = team, names[1] = cls;
    g_rf_found = ffbm_rf_car(&g_rfs, text, names, 2, g_rf_sec, sizeof(g_rf_sec));
    if (!g_rf_found) {
        /* the section the plugin would make for it (its first name) */
        size_t l = strlen(team), lim = g_rfs.delimiter > 0 ? (size_t)g_rfs.delimiter : 0;
        if (l > 31) l = 31;
        if (l > lim) l = lim;
        if (l >= sizeof(g_rf_sec)) l = sizeof(g_rf_sec) - 1;
        memcpy(g_rf_sec, team, l);
        g_rf_sec[l] = 0;
    }
    /* ~Real Feel Car Sign (PC 1; 0 Real Feel's): a car without its section pulls the way its steering does */
    if (!g_rf_found && port_on(PORT_RF_CAR_SIGN) && g_rf_sign != 0) g_rfs.max_force = fabsf(g_rfs.max_force) * (g_rf_sign < 0 ? -1.0f : 1.0f);
    if (g_rf_kept && strcmp(g_rf_kept_sec, g_rf_sec) == 0) g_rfs = g_rf_kept_set;
    free(text);
    /* the standstill model armed again, its force at nothing (the plugin's at each reading) */
    g_rfst.armed = 1;
    g_rfst.force = 0;
    g_rf_conf = 1;
    snprintf(line, sizeof(line),
             "ffb: Real Feel: %s%s; the car [%s]: %s; MaxForceAtSteeringRack %.0f, SteeringDamper %.0f, SmoothingLevel %d, FrontGripEffect %.2f, "
             "FFBMixerRealFeelPercent %.0f, Kf %.0f, Ks %.2f, A %.2f, Kr %.2f; SteerForceInputMax %.0f (the controller file's input max %.0f)%s",
             g_rf_file ? path : "no RealFeelPlugin.ini in the game's folder: the plugin's own values", g_rf_file ? " (read, never written)" : "", g_rf_sec,
             g_rf_found ? "its section" : "no section: [General]'s defaults", g_rfs.max_force, g_rfs.damper, g_rfs.smoothing, g_rfs.grip_effect, g_rfs.mix,
             g_rfs.kf, g_rfs.ks, g_rfs.a, g_rfs.kr, g_rfs.input_max, g_p.input_max, g_rfs.on ? "" : "; RealFeelIsOn False: the game's force");
    if (g_info) g_info(line);
    if (g_log) g_log(line);
    if (ffbrec_on())
        ffbrec_event("realfeel file=%d found=%d max_force=%.6g damper=%.6g smoothing=%d grip_effect=%.6g mix=%.6g kf=%.6g ks=%.6g a=%.6g kr=%.6g "
                     "input_max=%.6g on=%d",
                     g_rf_file, g_rf_found, g_rfs.max_force, g_rfs.damper, g_rfs.smoothing, g_rfs.grip_effect, g_rfs.mix, g_rfs.kf, g_rfs.ks, g_rfs.a,
                     g_rfs.kr, g_rfs.input_max, g_rfs.on);
}

/* A step of the player's car: every fourth one the telemetry the game hands the plugins (1/90 s; spec_ai_physics 21):
   the rack force, the command, the speed, the front wheels' grip and ground. */
static void rf_step(const PhysFfbStep *st) {
    float grip[2];
    int ground[2], i;
    g_rf_steer = st->steer_u;
    if (++g_rf_steps % 4u) return;
    for (i = 0; i < 2; i++) {
        grip[i] = st->w[i].g;
        ground[i] = st->w[i].surface;
    }
    ffbm_rf_telemetry(&g_rfst, &g_rfs, st->rack_force, st->steer_u, st->speed, 4.0f / 360.0f, grip, ground);
}

/* Its keys (the right or the left Ctrl with the numeric keypad; DirectInput's key codes), read where the plugin reads
   them: at each call, while the player drives. One action a press: a key acts when none of them was held for the
   plugin's KeyRepeatDelay. Its words shown in the message centre (the plugin speaks them). */
static void rf_keys(float dt) {
    static const struct {
        unsigned char ctrl, key;
        int what;
    } k_keys[] = {
        {0x9D, 0x53, FFBM_RF_KEY_SMOOTH_UP},       {0x9D, 0x52, FFBM_RF_KEY_SMOOTH_DOWN},   {0x9D, 0x49, FFBM_RF_KEY_FORCE_UP},
        {0x1D, 0x49, FFBM_RF_KEY_FORCE_UP_BIG},    {0x9D, 0x47, FFBM_RF_KEY_FORCE_DOWN},    {0x1D, 0x47, FFBM_RF_KEY_FORCE_DOWN_BIG},
        {0x9D, 0x48, FFBM_RF_KEY_REVERSE},         {0x1D, 0x48, FFBM_RF_KEY_RESET_MINMAX},  {0x9D, 0x4B, FFBM_RF_KEY_DAMPER_DOWN},
        {0x1D, 0x4B, FFBM_RF_KEY_DAMPER_DOWN_BIG}, {0x9D, 0x4D, FFBM_RF_KEY_DAMPER_UP},     {0x1D, 0x4D, FFBM_RF_KEY_DAMPER_UP_BIG},
        {0x9D, 0x4C, FFBM_RF_KEY_DAMPER_MAX},      {0x1D, 0x4C, FFBM_RF_KEY_DAMPER_ZERO},   {0x9D, 0x4F, FFBM_RF_KEY_MIX_DOWN},
        {0x9D, 0x51, FFBM_RF_KEY_MIX_UP},          {0x9D, 0x50, FFBM_RF_KEY_ONOFF},
    };
    unsigned char down[256];
    size_t i;
    g_rf_clock += dt > 0 ? dt : 0;
    if (g_virtual || g_mute) return;
    plat_keys(down);
    for (i = 0; i < sizeof(k_keys) / sizeof(k_keys[0]); i++) {
        char msg[64];
        if (!down[k_keys[i].ctrl] || !down[k_keys[i].key]) continue;
        if ((g_rf_key_at < 0 || g_rf_clock - g_rf_key_at >= g_rfs.key_delay) && ffbm_rf_key(&g_rfs, k_keys[i].what, msg, sizeof(msg))) {
            if (msg[0]) hud_message_keyed("realfeel", msg, 3);
            g_rf_kept = 1;
            str_copy(g_rf_kept_sec, sizeof(g_rf_kept_sec), g_rf_sec);
            g_rf_kept_set = g_rfs;
            if (g_info) {
                char line[200];
                snprintf(line, sizeof(line), "ffb: Real Feel's key: %s (MaxForceAtSteeringRack %.0f, SteeringDamper %.0f, SmoothingLevel %d, mix %.0f, %s)",
                         msg[0] ? msg : "RealFeel off", g_rfs.max_force, g_rfs.damper, g_rfs.smoothing, g_rfs.mix, g_rfs.on ? "on" : "off");
                g_info(line);
            }
        }
        g_rf_key_at = g_rf_clock;
    }
}

/* The recorder's tick of a frame with Real Feel (ffbrec.h; no thread plays it): the value sent, the telemetry's rack
   force, Real Feel's parts, the steering command. */
static void rf_record(float dt, float game, int offset, int sent) {
    FfbRecTick r;
    memset(&r, 0, sizeof(r));
    r.t_us = thread_now_us();
    r.seq = ffbrec_seq();
    r.dt = dt;
    r.sent = sent;
    r.level = offset;
    r.have_u = 1;
    r.tr.u_live = r.tr.u_f = r.tr.u_ext = g_rf_steer;
    r.tr.level = r.tr.scaled = r.tr.shaped = r.tr.capped = r.tr.out = (float)offset / 10000.0f;
    r.tr.fade = 1;
    r.rf_rack = g_rfst.f_rack;
    r.rf_value = g_rfst.f_rf;
    r.rf_still = g_rfst.f_still;
    r.rf_game = game;
    ffbrec_tick(&r);
}

/* The port's model once a frame, after its steps: their torques and levels into the thread's queue (when the player
   drives the car: own), the fade's aim, Mimic Steering's level; with "ffblog" an "ffbm:" line a step (game_out the
   game's steering force of the frame, for the comparison) and an "ffbo:" line for what the thread sent. With Real Feel:
   the steps' telemetry for the plugin (rf_step), their torques for the log and the recorder only. */
static void model_frame(int own, float mimic, float game_out) {
    static int detail_on;
    static uint64_t last_in;
    static int header;
    PhysFfbStep st[32];
    int n, i, any = 0;
    char line[460];
    if (g_detail != detail_on) {
        phys_ffb_detail(g_detail);
        detail_on = g_detail;
        g_ref_gen = -1;
    }
    if (!detail_on) return;
    if (g_ref_gen != phys_generation()) {
        /* the car's reference, its low-pass, the steering wheel's half rotation (the calibration's, else Steering Wheel
           Range) */
        PhysFfbRef ref;
        float range = wheel_rotation();
        phys_ffb_reference(&ref);
        g_half = 0.5f * range * PI_F / 180.0f;
        g_ref = ffbm_reference(&ref, g_half);
        {
            /* the force per car: what the driver holds at the reference with the car's power steering, the HDV's
               SteeringFFBMult (the game's multiplier of the car's force) */
            float assist = 0, speed_half = 0;
            int ps = steering_power(&assist, &speed_half);
            g_held = g_ref * (ps ? 1.0f - clampf(assist, 0, 0.95f) : 1.0f);
            g_mult = phys_hdv("CONTROLS", "SteeringFFBMult", 0, 1.0f);
            g_mult_gen = phys_generation();
            g_full = ffbm_full_m(g_ref, g_held, g_mult, g_wheel_nm, g_strength, clampf(port_value(PORT_FFB_CLIP_MARGIN), 0.3f, 1.0f));
        }
        g_rf_sign = ref.rack_sign != 0 ? ref.rack_sign : 1.0f;
        ffbm_reset(&g_ms, 0.5f * (ref.hop[0] + ref.hop[1]));
        g_ref_gen = phys_generation();
        ffbrec_event("car hdv=%s ref=%.6g held=%.6g mult=%.6g full=%.6g rotation=%.1f hop=%.3f", rec_car(), g_ref, g_held, g_mult, g_full, range,
                     0.5f * (ref.hop[0] + ref.hop[1]));
        out_lock();
        out_settings();
        out_unlock();
        dev_lock();
        friction_update();
        dev_unlock();
        if (g_log) {
            snprintf(line, sizeof(line),
                     "ffb: the port's model: reference %.2f N m (held %.2f, SteeringFFBMult %.2f, the car's real force: level 1 for %.2f N m, the "
                     "wheel's force at %.0f %%; the wheel's rotation %.0f deg: %s), front wheels' mode %.1f Hz, caster %.2f deg, "
                     "inclination %.2f deg, trail %.1f mm, scrub %.1f mm, wheel torque %.1f N m, minimum force %.2f, output max %.2f%s",
                     g_ref, g_held, g_mult, g_full, 100.0f * g_strength, range,
                     steering_scale() > 1.001f ? "the car's, inside the wheel's own" : ffb_measured_rotation() > 0 ? "the calibration's" : "Steering Wheel Range",
                     0.5f * (ref.hop[0] + ref.hop[1]), ref.caster[0] * 57.29578f, ref.inclination[0] * 57.29578f,
                     ref.mech_trail[0] * 1000.0f, ref.scrub[0] * 1000.0f, g_wheel_nm, g_min_force, g_p.output_max,
                     g_p.output_max == 0 ? " (taken as 1)" : "");
            g_log(line);
        }
    }
    if (g_log && !header) {
        header = 1;
        g_log("ffbm: t,phase,v,u,trail,caster,scrub,load,twist,other,bar,total,level,clip,game,rf,g0,g1,fz0,fz1,s0,s1,psi0,psi1,rack,legs,dyn,felt");
    }
    for (;;) {
        out_lock();
        n = phys_ffb_steps(st, 32);
        for (i = 0; i < n; i++) {
            FfbTorque tq;
            int clip;
            float y;
            ffbm_step(&st[i], g_half, &g_ms, &tq);
            y = g_strength * ffbm_level(tq.felt, g_full, g_p.output_max != 0 ? g_p.output_max : 1.0f, &clip);
            /* the strength slider's sign (spec_pc_entrees 18): a negative input max reverses the steering's force */
            if (g_p.input_max < 0) y = -y;
            g_model_steps++;
            g_clip_steps += (unsigned)clip;
            if (clip) g_clip_us = thread_now_us();
            if (own && !g_pad && g_model) {
                ffbp_push(&g_o.pl, &tq, st[i].t);
                any++;
            }
            if (g_rf) rf_step(&st[i]);
            if (g_pad && g_ref > 0) {
                /* the pad's column: the torque's quick part, its peak over the frame (the torque in the motor's levels, its
                   stiffness in the column's, the level 1 for R) */
                float full = padsteer_full(g_ref);
                float s = padsteer_shock(&g_pad_sh, -tq.felt / full, tq.stiff_u / g_ref, PAD_DAMPING + clampf(g_p.damper_coef, 0, 1), 1.0f / 360.0f);
                if (own && fabsf(s) > g_pad_peak) g_pad_peak = fabsf(s);
            }
            if (ffbrec_on()) {
                FfbRecStep rs;
                rs.t = st[i].t, rs.t_us = thread_now_us(), rs.seq = ffbrec_seq(), rs.tq = tq, rs.level = y, rs.clip = clip, rs.own = own;
                ffbrec_step(&rs);
            }
            if (g_log) {
                snprintf(line, sizeof(line),
                         "ffbm: %.5f,%s,%.3f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%.4f,%.4f,%.4f,%.4f,%.1f,%.1f,%d,%d,%.5f,%.5f,%.1f,%.4f,%.4f,%.4f",
                         st[i].t, own ? "drive" : "none", st[i].speed * 3.6f, st[i].steer_u, tq.trail, tq.caster, tq.scrub, tq.load, tq.twist,
                         tq.other, tq.bar, tq.total, y, clip, game_out, rf_like(st[i].rack_force), st[i].w[0].g, st[i].w[1].g,
                         st[i].w[0].fz, st[i].w[1].fz, st[i].w[0].surface, st[i].w[1].surface, g_ms.psi[0], g_ms.psi[1], st[i].rack_force, tq.legs,
                         tq.dynamic, tq.felt);
                out_unlock();
                g_log(line);
                out_lock();
            }
        }
        if (n < 32) break;
        out_unlock();
    }
    if (g_model && g_o.live && !g_fric_thread && g_fx[FFB_FRICTION].handle != -1) {
        /* the axis the thread read noisier than four times a clean 16-bit one's: a firmware's friction effect, on the sign of
           its own speed from the same encoder, would shake the wheel; the thread plays the column's friction instead */
        const FfbWheelCalState *w = &g_o.pl.wcs;
        if (w->win_n >= 4 && w->noise_live > 4.0f * w->scale / (32767.0f * 3.4641016f)) {
            g_fric_thread = 1;
            out_settings();
            out_unlock();
            dev_lock();
            friction_update();
            dev_unlock();
            out_lock();
            if (g_info) g_info("ffb: the wheel's axis is noisy: the steering column's friction is played by the force feedback's thread");
        }
    }
    if (any) {
        /* the playback's depth: the real time between two frames' steps and twice its spread */
        uint64_t now = thread_now_us();
        float iv = last_in ? (float)(now - last_in) * 1e-6f : 0.0f;
        if (last_in) ffbp_ingested(&g_o.pl, iv);
        last_in = now;
        if (ffbrec_on()) {
            FfbRecFrame fr;
            fr.t_us = now, fr.seq = ffbrec_seq(), fr.t_step = g_o.pl.s[(g_o.pl.head - 1) % FFBP_RING].t, fr.interval = iv, fr.steps = any, fr.own = own, fr.target = own ? 1.0f : 0.0f, fr.mimic = mimic, fr.depth = (float)g_o.pl.depth;
            ffbrec_frame(&fr);
        }
    }
    if (own != g_rec_own) {
        if (g_rec_own >= 0) ffbrec_event("drive %s", own ? "on" : "off");
        g_rec_own = own;
    }
    g_o.pl.target = own ? 1.0f : 0.0f;
    g_o.pl.mimic = mimic;
    if (g_log) {
        while (g_o.ltail != g_o.lhead) {
            unsigned k = g_o.ltail++ % 256;
            snprintf(line, sizeof(line), "ffbo: %.6f %.5f %.4f %.5f %.5f %.4f %.4f %.3f", (double)g_o.lw[k] * 1e-6, g_o.lt[k], g_o.ly[k], g_o.lg[k],
                     g_o.pl.depth, g_o.lu[k], g_o.lx[k], g_o.lq[k]);
            out_unlock();
            g_log(line);
            out_lock();
        }
    }
    out_unlock();
}

int ffb_clip_shown(void) {
    return (g_model || g_rf) && g_clip_us && thread_now_us() - g_clip_us < 500000u;
}

void ffb_frame(void) {
    uint64_t t0 = thread_now_us();
    RaceFfbWatch w;
    PhysFfb ph;
    FfbSteerOut so;
    float dt, wf, wr = 0, wm, b, pull = 0;
    int focus = plat_focus(), level, N, rumble = 0, dirt = 0, sig = 0, road = 0, i, steer_off = 0, steer_mag = 0, jolt_level = 0;
    unsigned steer_per = 1000000, thr_per = 1000000, brk_per = 1000000, rum_per = 1000000;
    int thr_mag = 0, thr_off = 0, brk_mag = 0, rum_mag = 0, rum_off = 0;
    dt = g_prev_us ? (float)(t0 - g_prev_us) / 1e6f : 1.0f / 60.0f;
    g_prev_us = t0;
    /* The focus back in a session: a reset (4.4). */
    if (focus && !g_focus && g_in_session) ffb_reset();
    g_focus = focus;
    /* the recorder's marks, pause and focus (whatever the effects) */
    if (ffbrec_on()) {
        RaceFfbWatch rw;
        race_ffb_watch(&rw);
        if (rw.session) rec_frame(&rw, focus);
    }
    /* Nothing to drive: no effect, no lights, no log (the Vita, the PC at level 0 without a G27). */
    if (!g_have && g_led_slot < 0 && !g_log) {
        g_prof_frames++;
        g_prof_us += (unsigned)(thread_now_us() - t0);
        return;
    }
    race_ffb_watch(&w);
    if (!w.session) return;
    /* The pad's column taken or left (its choice, the force feedback's type, the steering's binding): the effects again. */
    if (g_have && g_pad != (port_value(PORT_FFB_MODEL) >= 0.5f && g_p.device_type == 3 && stepin_pad_gate())) ffb_reset();
    /* The G27's lights, every frame of a session (5.10): from 80 % to 98 % of the maximum rpm; a last call under it. */
    if (g_led_slot >= 0 && w.rpm_max > 0) {
        dev_lock();
        if ((w.rpm >= 0.8f * w.rpm_max || g_led_lit) && !g_mute) plat_ffb_leds(g_led_slot, w.rpm, 0.8f * w.rpm_max, 0.98f * w.rpm_max);
        dev_unlock();
        g_led_lit = w.rpm >= 0.8f * w.rpm_max;
    }
    /* Reset FFB Time (5.3): counted down by the frame, a reset when it passes 0. */
    if (g_p.reset_time > 0) {
        g_reset_timer -= dt;
        if (g_reset_timer < 0) {
            ffb_reset();
            g_reset_timer = g_p.reset_time;
        }
    }
    if (!g_have) return;
    level = g_p.level >= 5 ? 4 : g_p.level;
    if (g_mult_gen != phys_generation()) {
        g_mult = phys_hdv("CONTROLS", "SteeringFFBMult", 0, 1.0f);
        g_mult_gen = phys_generation();
    }
    /* The frame's quantities of the car the views follow; the jolt's sum is taken every frame. */
    phys_ffb(&ph);
    N = !w.own;
    if (!w.own || w.parked) {
        double jolt[3];
        memcpy(jolt, ph.jolt, sizeof(jolt));
        memset(&ph, 0, sizeof(ph));
        for (i = 0; i < 4; i++) ph.surface[i] = -1;
        if (!w.parked) {
            ph.engine = w.engine;
            ph.brake = w.brake;
            for (i = 0; i < 4; i++) ph.omega[i] = w.wheel[i];
            if (w.wheels) {
                /* an AI car watched: its wheels' contact and ground, as the effects read them on any vehicle */
                for (i = 0; i < 2; i++) ph.contact[i] = w.contact[i];
                for (i = 0; i < 4; i++) ph.surface[i] = w.surface[i];
            }
        }
        if (w.own) memcpy(ph.jolt, jolt, sizeof(jolt));
    }
    wf = ph.contact[1] ? fabsf(ph.omega[1]) : ph.contact[0] ? fabsf(ph.omega[0]) : 0;
    /* a replay's car: no contact kept, the front right wheel (the replay holds its rotations only) */
    if (N && !w.parked && !w.wheels) wf = fabsf(ph.omega[1]);
    wr = sim_fmaxf(fabsf(ph.omega[2]), fabsf(ph.omega[3]));
    wm = ph.engine;
    b = ph.brake;
    for (i = 0; i < 4; i++) {
        if (ph.surface[i] == TERRAIN_SOUND_RUMBLE) {
            static const float side[4] = {1.0f, -1.0f, 0.25f, -0.25f};
            rumble = 1;
            pull += side[i];
        }
        /* Dirt or gravel (the game's classes 20, 21) under a wheel: the rumble pad's vibration (effect 9). */
        if (ph.surface[i] == TERRAIN_SOUND_DIRT || ph.surface[i] == TERRAIN_SOUND_GRAVEL) dirt = 1;
        /* The surfaces' signature: the sum of the game's sound classes under the wheels (dry 17 ... rumble 22). */
        if (ph.surface[i] >= 0) sig += 17 + ph.surface[i];
        if (i < 2 && (ph.surface[i] == TERRAIN_SOUND_DRY || ph.surface[i] == TERRAIN_SOUND_WET)) road++;
    }
    /* Not driving: no pull; without Mimic Steering, neither flag either (sub_4AA060). */
    if (N) pull = 0;
    if (N && !g_p.mimic) rumble = dirt = 0;
    /* The pause (5.4): the actuators off once, every effect at zero; on again at the end. The port's model: its force
       let go over the fade first. */
    dev_lock();
    if (w.paused && !g_paused_sent && (!g_model || !g_o.running || g_o.pl.gain <= 0)) {
        actuators(0);
        g_paused_sent = 1;
    } else if (!w.paused && g_paused_sent) {
        actuators(1);
        g_paused_sent = 0;
    }
    dev_unlock();
    /* Real Feel: the frame's steps first (the game hands the plugins their telemetry in the steps, and asks for the force
       after them); its settings read when the player gets into the car, again after he left it (the plugin's) */
    if (g_rf) {
        static int in_car_was;
        int in_car = !N && !w.parked;
        if (!in_car && in_car_was) g_rf_conf = 0;
        in_car_was = in_car;
        model_frame(in_car && !w.paused, 0.0f, g_rfst.f_game / (g_p.input_max != 0 ? g_p.input_max : 1.0f));
        if (in_car && !g_rf_conf) rf_config();
    }
    memset(&so, 0, sizeof(so));
    /* Effect 0: the steering force in the offset, the steering's vibration in the magnitude. */
    if (g_fx[FFB_STEER].handle != -1 && !w.paused) {
        if (!N) {
            FfbSteerIn in;
            in.lat_mean = ph.lat_mean;
            in.mult = g_mult;
            in.g[0] = ph.g[0];
            in.g[1] = ph.g[1];
            in.contact[0] = ph.contact[0];
            in.contact[1] = ph.contact[1];
            in.road_front = road;
            in.neutral = neutral_distance(&ph);
            in.dt = dt;
            steer_off = (int)(10000.0f * ffb_steer_force(&g_p, &in, &g_st, &so));
            if (g_rf && w.hw_plugins) {
                /* Real Feel, the game's plugin (sub_4AA060, spec_pc_entrees 5.4 point 9), while the hardware plugins are on
                   (Toggle use of hardware plugins): its keys, then its value in place of the game's, input max x a in,
                   over input max out, held to [-1, 1] */
                float v, a;
                rf_keys(dt);
                v = ffbm_rf_force(&g_rfst, &g_rfs, g_p.input_max * so.out);
                a = v / g_p.input_max;
                if (a > 1.0f || a < -1.0f) g_clip_us = thread_now_us();
                steer_off = (int)(10000.0f * clampf(a, -1.0f, 1.0f));
                if (ffbrec_on()) rf_record(dt, g_p.input_max * so.out, steer_off, 1);
            }
        } else if (g_p.mimic) {
            /* Mimic Steering: the wheel led towards the car's own steering, +-5000 at most. */
            const ControlState *cs = controls_last();
            float s = w.steer, t = 0.5f * (1.0f + (s < 0 ? -sqrtf(-s) : sqrtf(s)));
            float sl = cs->value[CTL_STEER_LEFT], sr = cs->value[CTL_STEER_RIGHT];
            float p = sl == 0 ? 0.5f * (1.0f + sr) : 0.5f * (1.0f - sl);
            steer_off = clampi(20000.0f * (p - t), -5000, 5000);
            if (g_p.input_max < 0) steer_off = -steer_off;
        }
        if (wf != 0 && g_p.steer_vibe_freq != 0 && level >= 4 && (!N || g_p.mimic)) {
            unsigned t = period_of(g_p.steer_vibe_freq, wf);
            if (t > 0 && t <= 2000000u) {
                steer_per = t;
                steer_mag = clampi(10000.0f * g_p.steer_vibe_zero + g_p.steer_vibe_slope * wf, 0, 10000);
            }
        }
    }
    if (g_model) {
        /* the port's model: the frame's steps to its thread; the vibration on effect 10 */
        int own = !N && !w.parked && !w.paused;
        model_frame(own, N && g_p.mimic ? (float)steer_off / 10000.0f : 0.0f, so.out);
        dev_lock();
        fx_send(FFB_VIBE, 0, steer_mag, steer_per, g_p.steer_thresh);
        if (g_pad) {
            /* the pad's column: the steering's motor at the frame's peak of the torque's quick part (in the column's levels,
               through the soft clip and the steering force's output max), nothing when the player does not drive */
            Fx *f = &g_fx[FFB_STEER];
            int lv = own ? (int)(10000.0f * ffbm_level(g_pad_peak, 1.0f, g_p.output_max != 0 ? g_p.output_max : 1.0f, 0)) : 0;
            if (lv < 0) lv = -lv;
            if (f->handle != -1 && lv != f->sent_offset) {
                f->e.level = lv;
                f->sent_offset = lv;
                g_prof_sent++;
                if (f->handle >= 0) fx_update(f->handle, &f->e);
            }
            if (g_log) {
                char line[120];
                snprintf(line, sizeof(line), "ffbpad: t %.3f peak %.4f level %d", race_clock(), g_pad_peak, lv);
                dev_unlock();
                g_log(line);
                dev_lock();
            }
            g_pad_peak = 0;
        }
    } else {
        fx_send(FFB_STEER, steer_off, steer_mag, steer_per, g_p.steer_thresh);
    }
    /* Effect 6: the engine. */
    if (g_fx[FFB_THROTTLE].handle != -1) {
        int braking = b != 0 && wr != 0 && g_fx[FFB_BRAKE].handle != -1 && g_brake.slot == g_throttle.slot && g_brake.axis == g_throttle.axis;
        if (!(wm <= 0 || w.paused || (N && !g_p.mimic) || braking)) {
            if (g_p.device_type == 3) {
                thr_off = clampi(g_p.throttle_zero * sim_fmaxf(0.0f, (wm - 400.0f) * 10000.0f / 1450.0f), -10000, 10000);
            } else {
                unsigned t = period_of(g_p.throttle_freq, wm);
                if (t > 0 && t <= 1000000u) {
                    thr_per = t;
                    thr_mag = clampi(10000.0f * g_p.throttle_zero + g_p.throttle_slope * wm, 0, 10000);
                }
            }
        }
        fx_send(FFB_THROTTLE, thr_off, thr_mag, thr_per, g_p.throttle_thresh);
    }
    /* Effect 7: the brakes. */
    if (g_fx[FFB_BRAKE].handle != -1) {
        if (b > 0 && wr != 0 && !w.paused && (!N || g_p.mimic)) {
            unsigned t = period_of(g_p.brake_freq, wr);
            brk_per = t > 2000000u || t == 0 ? 2000000u : t;
            brk_mag = clampi(10000.0f * (g_p.brake_zero + g_p.brake_slope * b), 0, 10000);
        }
        fx_send(FFB_BRAKE, 0, brk_mag, brk_per, g_p.brake_thresh);
    }
    /* Effect 8: the jolt of the frame's collisions. */
    if (g_fx[FFB_JOLT].handle != -1 && !w.paused && !N) {
        double jn;
        if (g_p.device_type == 3 && sig != g_surface_sig) {
            /* The rumble pad: the surfaces under the wheels changed (their signature, after a first one) add a knock of
               (w_front / 300) x 40 000 to the sum's first axis (sub_4AA060, spec_pc_entrees 14.3). */
            int prev = g_surface_sig;
            g_surface_sig = sig;
            if (prev != 0) ph.jolt[0] += (double)(1.0f / 300.0f) * (double)wf * 40000.0;
        }
        jn = sqrt(ph.jolt[0] * ph.jolt[0] + ph.jolt[1] * ph.jolt[1] + ph.jolt[2] * ph.jolt[2]);
        if (jn != 0) {
            Fx *f = &g_fx[FFB_JOLT];
            /* The size in double, truncated, then held to +-10 000 (sub_4AA060). */
            double lv = jn * ((double)g_p.jolt * 0.1);
            jolt_level = lv >= 2147483647.0 ? 10000 : lv <= -2147483648.0 ? -10000 : (int)lv;
            if (jolt_level > 10000) jolt_level = 10000;
            if (jolt_level < -10000) jolt_level = -10000;
            f->e.level = jolt_level;
            f->e.attack_level = jolt_level;
            f->e.fade_level = 0;
            if (g_jolt_two) {
                /* Steering and brake axes: the direction (x, -z) of the sum in the car's axes. */
                f->e.dir[0] = (int)ph.jolt[0];
                f->e.dir[1] = (int)-ph.jolt[2];
            }
            g_prof_sent++;
            if (f->handle >= 0) {
                fx_update(f->handle, &f->e);
                plat_ffb_start(f->handle, 1);
            }
        }
    }
    /* Effect 9 (sub_4AA060): the rumble strip, pulling to its side; on a rumble pad also dirt and gravel. */
    if (g_fx[FFB_RUMBLE].handle != -1) {
        Fx *f = &g_fx[FFB_RUMBLE];
        int pad = g_p.device_type == 3, live = rumble || (pad && dirt);
        if (wf != 0 && live) {
            /* The rumble strip's period constant 2 pi 10^6 / freq mult, over the front wheel's spin. */
            float k = g_p.rumble_freq != 0 ? 2.0f * PI_F * 1.0e6f / g_p.rumble_freq : 0;
            float off = 0;
            if (pad) {
                /* The rumble pad: on a rumble strip, the force in the offset, (w / 300) x magnitude x 10 000, nothing
                   periodic; on dirt or gravel, (w / 300) x magnitude x 8 000 with 3/4 of it as the wave's magnitude, at
                   half the strip's frequency. The period sent on the strip is (w / 300) x 10 000, as the game sends it. */
                float u = wf / 300.0f;
                rum_per = (unsigned)(int)(u * 10000.0f);
                if (rumble) {
                    rum_mag = 0;
                    off = u * g_p.rumble_mag * 10000.0f;
                } else {
                    off = u * g_p.rumble_mag * 8000.0f;
                    rum_mag = (int)(0.75f * off);
                    rum_per = (unsigned)(int)(2.0f * k / wf);
                }
                rum_off = clampi(off, -10000, 10000);
            } else {
                int t = (int)(k / wf);
                if (t <= 2000000) {
                    rum_per = (unsigned)t;
                    rum_mag = clampi(10000.0f * g_p.rumble_mag, 0, 10000);
                    rum_off = clampi(pull * (float)f->sent_mag * g_p.rumble_pull, -10000, 10000);
                } else {
                    rum_per = 1000000;
                    rum_off = rum_mag = 0;
                }
            }
            if (!g_rumble_was && !g_dirt_was) {
                /* Arriving on it: the effect started again with the parameters it had (the new ones next frame). */
                f->running = 0;
                fx_run(FFB_RUMBLE, 1);
            } else if (w.paused) {
                fx_send_rumble(0, 0, 1000000);
            } else {
                int t = 10000 * (int)g_p.rumble_thresh, dp = (int)f->sent_period - (int)rum_per;
                /* Sent when the period moved past the threshold (the offset is not compared), or the magnitude fell
                   to 0. */
                if (g_p.rumble_thresh == 0 || dp > t || dp < -t || (rum_mag == 0 && f->sent_mag != 0)) fx_send_rumble(rum_off, rum_mag, rum_per);
            }
            g_rumble_was = rumble;
            g_dirt_was = dirt;
        } else if ((!pad && !rumble && g_rumble_was) || (pad && !live && (g_rumble_was || g_dirt_was))) {
            /* Off it: stopped. */
            fx_run(FFB_RUMBLE, 0);
            g_rumble_was = g_dirt_was = 0;
        }
    }
    if (g_model) dev_unlock();
    if (g_log) {
        char line[400];
        snprintf(line, sizeof(line),
                 "ffb: t %.3f N %d paused %d F %.1f g %.3f m %.4f x %.4f y %.4f f %.4f fp %.4f a %.4f k %.3f offset %d | vibe %u us %d | "
                 "engine %u us %d off %d | brake %u us %d | jolt %d | rumble %d dirt %d %u us %d off %d | road %d w %.1f %.1f %.1f",
                 race_clock(), N, w.paused, ph.lat_mean, so.gbar, so.m, so.x, so.y, so.f, so.fp, so.a, so.factor, steer_off, steer_per,
                 steer_mag, thr_per, thr_mag, thr_off, brk_per, brk_mag, jolt_level, rumble, dirt, rum_per, rum_mag, rum_off, road, wf, wr, wm);
        g_log(line);
    }
    g_prof_frames++;
    g_prof_us += (unsigned)(thread_now_us() - t0);
}

void ffb_prof_line(char *out, size_t cap, int frames) {
    int n, k = 0;
    fx_ready();
    for (n = 0; n < FFB_EFFECTS; n++) k += g_fx[n].handle != -1;
    snprintf(out, cap, "prof ffb: %u frames, %.2f us/frame; %d effects%s, %u sent, level %d; the port's model %s: %u steps, %.1f %% past the range, "
             "%u sent by its thread, %u wheel's readings, reference %.2f N m; Real Feel %s",
             g_prof_frames, g_prof_frames ? (float)g_prof_us / (float)g_prof_frames : 0.0f, k, g_virtual ? " (virtual)" : "", g_prof_sent, g_p.level,
             g_model ? (g_o.running ? "playing" : "idle") : "off", g_model_steps, g_model_steps ? 100.0f * (float)g_clip_steps / (float)g_model_steps : 0.0f,
             g_o.sends, g_o.reads, g_ref, g_rf ? (g_rf_file ? "playing (the player's file)" : "playing (its own values)") : "off");
    (void)frames;
    g_prof_frames = g_prof_us = g_prof_sent = 0;
    g_model_steps = g_clip_steps = 0;
    g_o.sends = g_o.reads = 0;
}

void ffb_test_mute(int on) {
    g_mute = on != 0;
}

void ffb_test_log(void (*emit)(const char *line), const char *root, const char *file) {
    free(g_log_text);
    g_log_text = 0;
    g_log = emit;
    if (emit && file && file[0]) {
        char dir[PATH_CAP], name[96], found[PATH_CAP];
        uint8_t *text = 0;
        size_t size = 0;
        snprintf(dir, sizeof(dir), "%s/UserData/Controller", plat_own_root(root));
        snprintf(name, sizeof(name), "%s.ini", file);
        if (find_ci(dir, name, found, sizeof(found)) && read_file(found, &text, &size)) {
            size_t i;
            g_log_text = xrealloc(text, size + 1);
            /* The zero bytes of a file made from the game's first presets read as blanks (spec 17.4), as settings.c. */
            for (i = 0; i < size; i++) {
                if (!g_log_text[i]) g_log_text[i] = ' ';
            }
            g_log_text[size] = 0;
        }
        {
            char line[300];
            snprintf(line, sizeof(line), "ffb: test keys from %s: %s", name, g_log_text ? "read" : "NOT FOUND");
            emit(line);
        }
    }
    ffb_reset();
}
