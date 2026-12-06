/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host harness: runs physics.c on a flat plane with the Hammer's files. */
#include "physics.h"
#include "common.h"
#include "port.h"
#ifdef MB_GEN
#include "mbody.h"
#endif
#include "track.h"
#include "weather.h"
#include "water.h"
#include "ffb.h"
#include "ffbmodel.h"
#include "padsteer.h"
#include "steerfile.h"
#include "orf_ffbcal.h"
#include "orf_ffbtune.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

void phys_harness_tyre_temp(float t);
void phys_harness_geometry(void);
void phys_harness_upgrades(void);
void phys_harness_ai_dump(void);
void phys_harness_roll_wheels(void);
void phys_harness_engine_brakes(float pit_kph);
void phys_harness_engine_heat(float rpm, float speed);
void phys_harness_brake_run(float v0_kmh, float v1_kmh, float t0);
void phys_harness_curves(void);
int phys_harness_curve_find(const char *name);
float phys_harness_curve(int index, float s, float sp);
void phys_harness_tyre_info(int i);
void phys_harness_tyre_point(int i, float fz, float fp, float out[4]);
void phys_harness_tyre_force(int i, float sx, float sy, float fz, float v, float uf, float gamma, float mus, float phi, float out[11]);
float phys_harness_pressure(int i, float tc);
float phys_harness_phi(int i, float t, float fz);
void phys_harness_tyre_balance(int i, float fz, float v, float gamma, float u, float secs, float air, float track, float out[10]);

void phys_harness_tyre_state(int i, float out[10]);
void phys_harness_trans_info(void);
void phys_harness_trans_oval(int oval);
float phys_harness_trans_diff(float axle, float delta, float a);
void phys_harness_trans_held(int from, int to, float we0, int origin, float driver, int steps);
void phys_harness_trans_state(float out[16]);
void phys_harness_aero_info(void);
void phys_harness_aero_direct(float hf, float hr, float h4, float hfw, float v, float yaw_deg);
void phys_harness_aero_motion(const float u[3], const float w[3], float hf, float hr, float h4, float hfw);
void phys_harness_aero_pose(float rh_f, float rh_r, float v, float yaw_deg);
void phys_harness_aero_rest(void);
void phys_harness_aero_state(void);
void phys_harness_integ(long *trials, long *cuts);
void phys_harness_life(float rpm, float oil_c, int nlife);
void phys_harness_boost(float rpm, float ram_kmh);
void phys_harness_launch(void);
void phys_harness_trans_4wd(float axle, float dc, float df, float dr, float a, float hb);
void phys_harness_life_hit(float rpm, float oil_c, int n);

void phys_harness_wheel_wet(float out[4]);
void phys_harness_set_wet(int i, float w);
void phys_harness_tyre_grip(float dry, float wet);
float phys_harness_ground_grip(float dry, float wet, float w);
float phys_harness_wet_lookup(float d);
float phys_harness_wet_ratio(void);
void phys_harness_wet_bench(int n);
static void harness_dry(void);
static void wx_push(void);

void phys_harness_mb(void);
void phys_harness_mb_state(const char *tag);
void phys_harness_mb_counts(unsigned *solves, unsigned *probes);
void phys_harness_mb_kin(void);

/* Phase 3: the multibody model at rest. mbrest <veh> [gdb]: placed, pedal held, its state every 0.25 s for SECS s. */
static void mb_rest(void) {
    float zero[3] = {0, 0, 0}, pos[3], rot[9], secs = getenv("SECS") ? (float)atof(getenv("SECS")) : 5.0f;
    PhysInput in;
    PhysProbe pr;
    int i;
    phys_place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    in.brake = 1.0f;
    phys_harness_mb_state("t=0.00");
    for (i = 1; i <= (int)(secs * 90); i++) {
        phys_step(&in, 1 / 90.0f);
        if (i % 9 == 0 || i < 9) {
            char tag[32];
            phys_pose(pos, rot);
            phys_probe(&pr);
            snprintf(tag, sizeof(tag), "t=%.3f", i / 90.0f);
            phys_harness_mb_state(tag);
            printf("        origin y %.4f up (%+.5f %.5f %+.5f) v %.4f m/s  defl %.4f %.4f %.4f %.4f\n", pos[1], rot[3], rot[4], rot[5], phys_speed(),
                   pr.wheel_defl[0], pr.wheel_defl[1], pr.wheel_defl[2], pr.wheel_defl[3]);
        }
    }
}

/* Phase 3: cost of the player's physics. mbtime <veh>: SECS (60) of driving at 1/60 s calls, a slow weave at 60 % throttle;
   the CPU time per call. */
#include <time.h>
#ifdef _WIN32
#include <windows.h>
double harness_us(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1.0e6 / (double)f.QuadPart;
}
#else
double harness_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1.0e6 + (double)ts.tv_nsec * 1.0e-3;
}
#endif
#ifdef MB_PROF
extern double g_mbprof[6];
extern double g_mbsolve_prof[7];
#endif
static float g_shift_mode;
static void place(const float pos[3], float yaw);
static void mb_time(void) {
    float zero[3] = {0, 0, 0}, secs = getenv("SECS") ? (float)atof(getenv("SECS")) : 60.0f;
    PhysInput in;
    clock_t t0;
    long trials = 0, cuts = 0;
    unsigned solves = 0, probes = 0;
    int i, n = (int)(secs * 60);
    double ms;
    g_shift_mode = 1;
    place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
#ifndef BASE_SRC
    if (getenv("PPROF")) {
        char line[600];
        phys_harness_pp(1);
        phys_prof_line(line, sizeof(line), 1);
    }
#endif
    t0 = clock();
    for (i = 0; i < n; i++) {
        in.throttle = 0.6f;
        in.steer = 0.25f * sinf(i / 60.0f * 0.7f);
        phys_step(&in, 1 / 60.0f);
    }
    ms = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
    phys_harness_integ(&trials, &cuts);
    phys_harness_mb_counts(&solves, &probes);
    printf("mbtime: %d calls of 1/60 s in %.0f ms: %.4f ms per call; trials %ld (shortened %ld), solves %u, ground probes %u (%.2f per eval), v %.1f km/h\n",
           n, ms, ms / n, trials, cuts, solves, probes, solves ? (double)probes / (solves) : 0.0, phys_speed() * 3.6f);
#ifndef BASE_SRC
    if (getenv("PPROF")) {
        char line[600];
        phys_prof_line(line, sizeof(line), n);
        printf("  %s\n", line);
    }
#endif
#ifdef MB_OPCOUNT
    {
        extern unsigned long mb_opcp[4][4], mb_opcn;
        static const char *part[4] = {"rows", "asm", "fac", "react"};
        int p;
        for (p = 0; p < 4; p++)
            printf("  vector form %s per solve: Q arith %.1f, Q ld/st %.1f, D arith %.1f, D/lane ld/st %.1f\n", part[p],
                   (double)mb_opcp[p][0] / mb_opcn, (double)mb_opcp[p][1] / mb_opcn, (double)mb_opcp[p][2] / mb_opcn, (double)mb_opcp[p][3] / mb_opcn);
    }
#endif
#ifdef MB_PROF
    printf("  per call (us): tyres %.1f  legs %.1f  rest of eval %.1f  transmission %.1f  links %.1f  stage 1 + repose %.1f\n", g_mbprof[0] / n,
           g_mbprof[1] / n, g_mbprof[2] / n, g_mbprof[3] / n, g_mbprof[4] / n, g_mbprof[5] / n);
    printf("  links per call (us): rows %.2f  M^-1 J %.2f  assembly %.2f  factorisation %.2f  substitution %.2f  reactions %.2f\n",
           g_mbsolve_prof[0] / n, g_mbsolve_prof[1] / n, g_mbsolve_prof[2] / n, g_mbsolve_prof[3] / n, g_mbsolve_prof[4] / n, g_mbsolve_prof[5] / n);
#endif
}

/* Phase 3: the rack. mbsteer <veh>: at rest, the command stepped from -1 to 1; the front wheels' angles (degrees) against
   the lock L (top of SteerLockRange at rest). */
static void mb_steer(void) {
    float zero[3] = {0, 0, 0}, st[4], rl[4], off[4][3];
    PhysInput in;
    int i, k;
    phys_place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    in.brake = 1.0f;
    for (i = 0; i < 90; i++) phys_step(&in, 1 / 90.0f);
    for (k = -4; k <= 4; k++) {
        in.steer = 0.25f * (float)k;
        for (i = 0; i < 90; i++) phys_step(&in, 1 / 90.0f);
        phys_wheels(st, rl, off);
        printf("steer %+.2f: wheels %+.3f %+.3f deg (rear %+.3f %+.3f)\n", in.steer, st[0] * 57.29578f, st[1] * 57.29578f, st[2] * 57.29578f,
               st[3] * 57.29578f);
    }
}

/* Phase 2: the player's integrator, trials and trials done again shorter (INTEGSTATS=1 prints them at exit). */
static void integ_report(void) {
    long t = 0, c = 0;
    phys_harness_integ(&t, &c);
    printf("integrator: %ld trials, %ld shortened\n", t, c);
}

static float g_shift_mode;
static void place(const float pos[3], float yaw);
static int g_bad;

/* One line of the player's tyres: g, anchor set and distance, tread temperature, spin, load. Flags a NaN. */
static void tyre_line(const char *tag, float t) {
    float s[10], pos[3], rot[9];
    PhysProbe p;
    int w, k;
    phys_probe(&p);
    phys_pose(pos, rot);
    printf("%s t=%6.2f v=%7.3f km/h yaw %+.3f lat %+.2f pos (%.4f %.4f %.4f) up (%+.5f %.5f %+.5f) |", tag, t, phys_speed() * 3.6f,
           p.local_rot[1], p.local_vel[0], pos[0], pos[1], pos[2], rot[3], rot[4], rot[5]);
    for (w = 0; w < 4; w++) {
        phys_harness_tyre_state(w, s);
        for (k = 0; k < 10; k++) if (s[k] != s[k]) g_bad = 1;
        printf(" g%.2f a%d %.4f T%.1f W%.5f om%+.2f F%.0f", s[0], (int)s[3], s[4], s[5], s[6], s[8], s[9]);
    }
    if (pos[0] != pos[0] || phys_speed() != phys_speed()) g_bad = 1;
    printf("\n");
}

/* The player's tyre at low speed and in the usual runs (spec_pneu_joueur 3.12): slow <veh>. */
static void slow_tests(void) {
    float zero[3] = {0, 0, 0};
    PhysInput in;
    int i;
    float vmax = 0, vmin = 1e9f;
    g_shift_mode = 1;
    /* 1. At rest as placed: neutral, the pedal held until a gear goes in. */
    phys_place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    for (i = 0; i <= 90 * 30; i++) {
        if (i % (90 * 5) == 0) tyre_line("rest", i / 90.0f);
        phys_step(&in, 1 / 90.0f);
    }
    /* 2. First gear, no pedal at all (the auto clutch opens at idle). */
    phys_force_gear(1);
    for (i = 0; i <= 90 * 20; i++) {
        if (i % (90 * 5) == 0) tyre_line("idle1", i / 90.0f);
        phys_step(&in, 1 / 90.0f);
    }
    /* 3. Coasting down from 15 m/s in neutral, no brake, then held still. */
    phys_place(zero, 0);
    for (i = 0; i < 90 * 3; i++) phys_step(&in, 1 / 90.0f);
    /* A gear in once releases the pedal held since the placement. */
    phys_force_gear(1);
    phys_step(&in, 1 / 90.0f);
    phys_force_gear(0);
    phys_harness_velocity(0, 0, -15.0f);
    phys_harness_roll_wheels();
    for (i = 0; i <= 90 * 60; i++) {
        if (i % 45 == 0 && (phys_speed() < 14.0f || i == 0)) tyre_line("coast", i / 90.0f);
        phys_step(&in, 1 / 90.0f);
        if (phys_speed() < 0.02f && i > 90 * 2) {
            int j;
            for (j = 0; j < 90 * 5; j++) phys_step(&in, 1 / 90.0f);
            tyre_line("coast-stopped", (i + j) / 90.0f);
            break;
        }
    }
    /* 4. Slow corner: first gear, throttle held around 8 m/s, steer 0.5 after 4 s. */
    place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    for (i = 0; i <= 90 * 20; i++) {
        float v = phys_speed();
        in.throttle = v < 8.0f ? 0.35f : 0.1f;
        in.steer = i > 90 * 4 ? 0.5f : 0;
        phys_step(&in, 1 / 90.0f);
        if (i > 90 * 10) {
            if (v > vmax) vmax = v;
            if (v < vmin) vmin = v;
        }
        if (i % 90 == 0) tyre_line("corner8", i / 90.0f);
    }
    printf("corner8 speed range in the last 10 s: %.3f .. %.3f m/s\n", vmin, vmax);
    /* 5. Straight braking from 100 km/h in neutral, full pedal. */
    phys_place(zero, 0);
    for (i = 0; i < 90 * 3; i++) phys_step(&in, 1 / 90.0f);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    phys_force_gear(0);
    phys_harness_velocity(0, 0, -27.78f);
    phys_harness_roll_wheels();
    in.brake = 1.0f;
    for (i = 0; i <= 90 * 8; i++) {
        if (i % 18 == 0) tyre_line("brake", i / 90.0f);
        phys_step(&in, 1 / 90.0f);
        if (phys_speed() < 0.01f && i > 90) {
            tyre_line("brake-stopped", i / 90.0f);
            break;
        }
    }
    /* 6. Standing start, full throttle in first for 5 s. */
    place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    in.throttle = 1.0f;
    for (i = 0; i <= 90 * 5; i++) {
        if (i % 18 == 0) tyre_line("launch", i / 90.0f);
        phys_step(&in, 1 / 90.0f);
    }
    printf("slow tests: %s\n", g_bad ? "NaN seen" : "no NaN");
}

void phys_harness_burst(int i);

/* A burst front-left tyre: at rest (the car sinks onto the rim), then a straight run at 0.5 throttle for 10 s. */
static void burst_test(void) {
    float zero[3] = {0, 0, 0};
    PhysInput in;
    int i;
    g_shift_mode = 1;
    place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    for (i = 0; i < 90 * 2; i++) phys_step(&in, 1 / 90.0f);
    tyre_line("before", 0);
    phys_harness_burst(0);
    for (i = 0; i <= 90 * 3; i++) {
        if (i % 45 == 0) tyre_line("burst-rest", i / 90.0f);
        phys_step(&in, 1 / 90.0f);
    }
    in.throttle = 0.5f;
    for (i = 0; i <= 90 * 10; i++) {
        if (i % 90 == 0) tyre_line("burst-run", i / 90.0f);
        phys_step(&in, 1 / 90.0f);
    }
    printf("burst test: %s\n", g_bad ? "NaN seen" : "no NaN");
}

/* Tyre control values (spec_pneu_joueur 8) of the loaded car: tyre <veh> [gdb]. */
static void tyre_control(void) {
    static const float xs[] = {0.5f, 3.5f, 7.0f, 7.2989f, 8.0f, 100.0f, 340.0f};
    static const float ss[] = {0.01f, 0.05f, 0.10f, 0.16715f, 0.30f, 0.60f, 1.00f};
    static const float sd[] = {0.05f, 0.10553f, 0.20f, 0.50f, 1.00f};
    static const float fzs[] = {1500, 2000, 2500, 3000, 3500, 5000, 7000, 10000};
    static const float pairs[][2] = {{0, 0.02f}, {0, 0.10f}, {0, 0.30f}, {0.05f, 0}, {-0.05f, 0}, {0.20f, 0}, {-0.20f, 0},
                                     {0.10f, 0.10f}, {-0.10f, 0.10f}, {0.02f, 0.15f}};
    float o[11], p[4], b[10];
    int k, w;
    phys_harness_curves();
    for (w = 0; w < 4; w++) phys_harness_tyre_info(w);
    {
        int lf = phys_harness_curve_find("LatFront"), la = phys_harness_curve_find("LongFrontAccel"), ld = phys_harness_curve_find("LongFrontDecel");
        if (lf < 0) lf = 0;
        printf("curve %d at X:", lf);
        for (k = 0; k < (int)(sizeof(xs) / sizeof(xs[0])); k++) printf("  %.4f -> %.6f", xs[k], phys_harness_curve(lf, xs[k], 0));
        printf("\ncurve %d C(s; 0.16715):", lf);
        for (k = 0; k < (int)(sizeof(ss) / sizeof(ss[0])); k++) printf("  %.5f -> %.6f", ss[k], phys_harness_curve(lf, ss[k], 0.16715f));
        printf("\n");
        if (la >= 0 && ld >= 0) {
            printf("dropoff (sp 0.10553), traction / braking:");
            for (k = 0; k < (int)(sizeof(sd) / sizeof(sd[0])); k++)
                printf("  %.5f -> %.6f / %.6f", sd[k], phys_harness_curve(la, sd[k], 0.10553f), phys_harness_curve(ld, sd[k], 0.10553f));
            printf("\n");
        }
    }
    for (w = 0; w < 4; w += 2) {
        for (k = 0; k < (int)(sizeof(fzs) / sizeof(fzs[0])); k++) {
            float s1 = 0;
            phys_harness_tyre_point(w, fzs[k], fzs[k], p);
            printf("wheel %d Fz %5.0f: mu/Sec lat %.4f long %.4f  sp lat %.5f long %.5f", w, fzs[k], p[0], p[1], p[2], p[3]);
            phys_harness_tyre_force(w, 0, 0.0001f, 1000, 0, 0, 0, 1, 1, o);
            (void)s1;
            phys_harness_tyre_point(w, fzs[k], fzs[k] + 400.0f, p);
            printf("   | Fpeak = Fz + 400: sp lat %.5f long %.5f\n", p[2], p[3]);
        }
    }
    for (w = 0; w < 4; w += 2) {
        printf("forces wheel %d (Fz 2500, V 20, Phi 1, mus 1):\n", w);
        for (k = 0; k < (int)(sizeof(pairs) / sizeof(pairs[0])); k++) {
            phys_harness_tyre_force(w, pairs[k][0], pairs[k][1], 2500, 20, 20, 0, 1, 1, o);
            printf("  sx %+.2f sy %.2f: lam %.3f sp %.5f F^ %.4f g %.4f mu %.4f Fmax %.1f Fx %+.1f Fy %+.1f\n", pairs[k][0], pairs[k][1],
                   o[0], o[1], o[4], o[5], o[6], o[7], o[8], o[9]);
        }
    }
    {
        static const float us[] = {0, 0.5f, -0.5f, 1.5f, -1.5f};
        printf("blend wheel 0, Fz 2500, sx -0.30:");
        for (k = 0; k < 5; k++) {
            phys_harness_tyre_force(0, -0.30f, 0, 2500, fabsf(us[k]), us[k], 0, 1, 1, o);
            printf("  u %+.1f -> F_L %.4f", us[k], o[3]);
        }
        printf("\n");
    }
    for (w = 0; w < 4; w++) {
        static const float cams[] = {1.5f, -2.0f, 6.0f, 1.0f, 0.5f};
        static const float fz[] = {2500, 5000};
        int j, f;
        for (f = 0; f < 2; f++) {
            float v = f ? 40.0f : 20.0f, fy0;
            phys_harness_tyre_force(w, 0, 0.0001f, fz[f], v, v, 0, 1, 1, o);
            fy0 = o[9];
            printf("camber wheel %d Fz %.0f V %.0f (Fmax %.1f):", w, fz[f], v, o[7]);
            for (j = 0; j < 5; j++) {
                phys_harness_tyre_force(w, 0, 0.0001f, fz[f], v, v, cams[j] * 0.0174532925f, 1, 1, o);
                printf("  g %+.1f -> %+.1f N (%.1f %%)", cams[j], o[9] - fy0, 100.0f * (o[9] - fy0) / o[7]);
            }
            printf("\n");
        }
        phys_harness_tyre_force(w, 0.1f, 0, 2500, 20, 20, 1.5f * 0.0174532925f, 1, 1, o);
        {
            float fx1 = o[8];
            phys_harness_tyre_force(w, 0.1f, 0, 2500, 20, 20, 0, 1, 1, o);
            printf("camber wheel %d longitudinal loss at 1.5 deg: x %.4f\n", w, fx1 / o[8]);
        }
    }
    for (w = 0; w < 4; w += 2) {
        printf("pressure wheel %d:", w);
        for (k = 0; k < 4; k++) {
            static const float tc[] = {20, 60, 80, 95};
            printf("  %.0f C -> %.1f kPa", tc[k], phys_harness_pressure(w, tc[k]));
        }
        printf("\nPhi wheel %d (Fz 2500):", w);
        for (k = 0; k < 4; k++) {
            static const float t[] = {20, 60, 95, 120};
            printf("  %.0f C -> %.4f", t[k], phys_harness_phi(w, t[k], 2500));
        }
        printf("\n");
    }
    {
        static const struct { int w; float fz, v, g, u, air, track; } cases[] = {
            {0, 2500, 30, 0, 1, 20, 21.5f}, {0, 2500, 30, 1.5f, 1, 20, 21.5f}, {0, 3000, 20, 1.5f, 0.9f, 20, 21.5f},
            {0, 3500, 20, 1.5f, 0.5f, 20, 21.5f}, {2, 2500, 30, 0, 1, 20, 21.5f}, {0, 2500, 30, 0, 1, 30, 36}};
        float secs = getenv("BAL_T") ? (float)atof(getenv("BAL_T")) : 1500.0f;
        for (k = 0; k < (int)(sizeof(cases) / sizeof(cases[0])); k++) {
            phys_harness_tyre_balance(cases[k].w, cases[k].fz, cases[k].v, cases[k].g, cases[k].u, secs, cases[k].air, cases[k].track, b);
            printf("balance wheel %d Fz %.0f V %.0f gamma %+.1f u %.2f air %.0f track %.1f: zones %.1f / %.1f / %.1f  carcass %.1f"
                   "  P %.1f (Popt %.1f)  k %.0f  Phi %.4f  Qr %.3f Qg %.3f K/s\n", cases[k].w, cases[k].fz, cases[k].v, cases[k].g,
                   cases[k].u, cases[k].air, cases[k].track, b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9]);
        }
    }
}

/* The rFactor 1 installation the harness reads, read only: the environment variable RFACTOR_ROOT (the folder that holds
   GameData, with '/' as the separator, e.g. RFACTOR_ROOT=C:/Games/rFactor). The outputs name files under it: compare
   them only with outputs made with the same RFACTOR_ROOT. */
static const char *rfactor_root(void) {
    const char *r = getenv("RFACTOR_ROOT");
    if (!r || !r[0]) {
        fprintf(stderr, "sim: set RFACTOR_ROOT to your rFactor 1 installation (the folder that holds GameData)\n");
        exit(2);
    }
    return r;
}

/* <RFACTOR_ROOT>/GameData/Vehicles, the installed game's VehiclesDir. */
static const char *vehicles_dir(void) {
    static char dir[1024];
    if (!dir[0]) snprintf(dir, sizeof(dir), "%s/GameData/Vehicles", rfactor_root());
    return dir;
}
static float g_shift_mode = 3;

int read_file(const char *path, uint8_t **out, size_t *out_size) {
    FILE *f = fopen(path, "rb");
    long n;
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    *out = malloc(n + 1);
    fread(*out, 1, n, f);
    fclose(f);
    *out_size = (size_t)n;
    return 1;
}

void parent_of(const char *path, char *out, size_t cap) {
    char *s;
    str_copy(out, cap, path);
    s = strrchr(out, '/');
    if (s) *s = 0;
}

static int exists(const char *p) {
    FILE *f = fopen(p, "rb");
    if (f) fclose(f);
    return f != 0;
}

int walk_find(const char *start, const char *name, char *out, size_t cap) {
    char dir[512];
    int i;
    snprintf(dir, sizeof(dir), "%s", start ? start : "");
    for (i = 0; i < 8 && dir[0]; i++) {
        char *p;
        snprintf(out, cap, "%s/%s", dir, name ? name : "");
        for (p = out; *p; p++) {
            if (*p == '\\') *p = '/';
        }
        if (exists(out)) return 1;
        parent_of(dir, dir, sizeof(dir));
    }
    return 0;
}

/* fsutil's folder listing (the upgrade file's TrackConfig*.ini). */
#include <dirent.h>
int dir_list(const char *dir, char **names) {
    DIR *d = opendir(dir);
    struct dirent *e;
    size_t used = 0, cap = 0;
    char *buf = 0;
    int count = 0;
    *names = 0;
    if (!d) return -1;
    while ((e = readdir(d)) != 0) {
        size_t n = strlen(e->d_name) + 1;
        if (used + n > cap) {
            cap = (used + n) * 2 + 256;
            buf = realloc(buf, cap);
        }
        memcpy(buf + used, e->d_name, n);
        used += n;
        count++;
    }
    closedir(d);
    *names = buf;
    return count;
}

/* ---- fsutil's listings and veh_ref_find on the host, for vehrefs.c and physics.c (spec_shared 1, 1.1) ----
   Each folder is listed once (opendir, stat for the folder flag) and kept: the files do not change during a run. */
#include "fsutil.h"
#include "vehrefs.h"
#include <strings.h>
#include <sys/stat.h>

typedef struct HostDir {
    char *path;
    char *names;
    unsigned char *is_dir;
    int count;
} HostDir;
static HostDir *g_hd;
static int g_hd_n, g_hd_cap, *g_hd_slots, g_hd_slot_cap;

static unsigned host_hash(const char *s) {
    unsigned h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h;
}

static void host_rehash(int cap) {
    int i;
    free(g_hd_slots);
    g_hd_slots = calloc((size_t)cap, sizeof(int));
    g_hd_slot_cap = cap;
    for (i = 0; i < g_hd_n; i++) {
        unsigned h = host_hash(g_hd[i].path) & (unsigned)(cap - 1);
        while (g_hd_slots[h]) h = (h + 1) & (unsigned)(cap - 1);
        g_hd_slots[h] = i + 1;
    }
}

static const HostDir *host_dir(const char *dir) {
    unsigned h;
    HostDir *d;
    DIR *dp;
    struct dirent *e;
    size_t used = 0, cap = 0;
    int fcap = 0;
    if ((g_hd_n + 1) * 2 > g_hd_slot_cap) host_rehash(g_hd_slot_cap ? g_hd_slot_cap * 2 : 4096);
    h = host_hash(dir) & (unsigned)(g_hd_slot_cap - 1);
    while (g_hd_slots[h]) {
        d = &g_hd[g_hd_slots[h] - 1];
        if (strcmp(d->path, dir) == 0) return d;
        h = (h + 1) & (unsigned)(g_hd_slot_cap - 1);
    }
    if (g_hd_n >= g_hd_cap) {
        g_hd_cap = g_hd_cap ? g_hd_cap * 2 : 1024;
        g_hd = realloc(g_hd, (size_t)g_hd_cap * sizeof(HostDir));
    }
    d = &g_hd[g_hd_n];
    memset(d, 0, sizeof(*d));
    d->path = strdup(dir);
    d->count = -1;
    if ((dp = opendir(dir)) != 0) {
        d->count = 0;
        while ((e = readdir(dp)) != 0) {
            char p[700];
            struct stat st;
            size_t n = strlen(e->d_name) + 1;
            if (used + n > cap) {
                cap = (used + n) * 2 + 256;
                d->names = realloc(d->names, cap);
            }
            if (d->count >= fcap) {
                fcap = fcap ? fcap * 2 : 32;
                d->is_dir = realloc(d->is_dir, (size_t)fcap);
            }
            memcpy(d->names + used, e->d_name, n);
            used += n;
            snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
            d->is_dir[d->count++] = stat(p, &st) == 0 && S_ISDIR(st.st_mode);
        }
        closedir(dp);
    }
    g_hd_slots[h] = ++g_hd_n;
    return d;
}

int fs_listing_stamps(const char *dir, const char **names, const unsigned char **is_dir, const FsStamp **stamps) {
    const HostDir *d = host_dir(dir);
    *names = d->names;
    *is_dir = d->is_dir;
    if (stamps) *stamps = 0;
    return d->count;
}

/* The entry of a folder named so without case: 1 and its path; *dir_flag its folder flag. */
static int host_find_ci(const char *dir, const char *name, char *out, size_t cap, int *dir_flag) {
    const HostDir *d = host_dir(dir);
    const char *e = d->names;
    int i;
    if (d->count <= 0 || !name[0]) return 0;
    for (i = 0; i < d->count; i++, e += strlen(e) + 1) {
        if (strcasecmp(e, name) == 0) {
            snprintf(out, cap, "%s/%s", dir, e);
            if (dir_flag) *dir_flag = d->is_dir[i];
            return 1;
        }
    }
    return 0;
}

/* fsutil's resolve_from: the relative game path segment by segment, without case; *dir_flag of the last one. */
static int host_resolve(const char *base, const char *rel, char *out, size_t cap, int *dir_flag) {
    char cur[512], seg[96];
    const char *p = rel;
    snprintf(cur, sizeof(cur), "%s", base);
    while (*p) {
        size_t n = 0;
        while (*p == '\\' || *p == '/') p++;
        while (p[n] && p[n] != '\\' && p[n] != '/' && n + 1 < sizeof(seg)) {
            seg[n] = p[n];
            n++;
        }
        seg[n] = 0;
        p += n;
        if (!seg[0]) break;
        if (!host_find_ci(cur, seg, out, cap, dir_flag)) return 0;
        snprintf(cur, sizeof(cur), "%s", out);
    }
    return 1;
}

/* fsutil.c's veh_ref_find, same rule: ext when the name has no dot, the VEH folder then each parent while not shorter
   than VehiclesDir, a folder is not taken. */
int veh_ref_find(const char *veh_dir, const char *vehicles_abs, const char *name, const char *ext, char *out, size_t cap) {
    char dir[512], want[160];
    size_t floor = vehicles_abs ? strlen(vehicles_abs) : 0;
    int i;
    if (!veh_dir || !veh_dir[0] || !name || !name[0]) return 0;
    snprintf(want, sizeof(want), "%s", name);
    if (ext && ext[0] && !strchr(want, '.') && strlen(want) + strlen(ext) + 1 < sizeof(want)) strcat(want, ext);
    while (floor > 1 && (vehicles_abs[floor - 1] == '/' || vehicles_abs[floor - 1] == '\\')) floor--;
    snprintf(dir, sizeof(dir), "%s", veh_dir);
    for (i = 0; i < 32 && dir[0]; i++) {
        int is_dir = 1;
        if (host_resolve(dir, want, out, cap, &is_dir) && !is_dir) return 1;
        if (strlen(dir) <= floor) break;
        parent_of(dir, dir, sizeof(dir));
        if (strlen(dir) < floor) break;
    }
    if (cap) out[0] = 0;
    return 0;
}

/* The mod's VehiclesDir and its TBC registry, as content.c makes them when a mod is loaded (spec_shared 1.1.3). */
static void harness_tbc_visit(void *ctx, const char *path, const char *name, const FsStamp *st) {
    size_t n = strlen(name);
    (void)ctx;
    (void)st;
    if (n > 4 && strcasecmp(name + n - 4, ".tbc") == 0) vref_tbc_add(strdup(path));
}

static void harness_mod(const char *vehicles_abs) {
    vref_mod_begin(vehicles_abs);
    vref_walk(vehicles_abs, harness_tbc_visit, 0);
}

int spin_wheel_geom(int corner, float center[3], float *radius) {
    center[0] = (corner & 1) ? -0.757f : 0.757f;
    center[1] = 0.19f;
    center[2] = corner < 2 ? -1.52f : 1.377f;
    if (getenv("WB")) {
        /* Another wheelbase around the same middle (a car without AlignWheels, e.g. the NSC's 2.794 m). */
        float mid = 0.5f * (-1.52f + 1.377f), wb = (float)atof(getenv("WB"));
        center[2] = corner < 2 ? mid - 0.5f * wb : mid + 0.5f * wb;
    }
    *radius = 0.255f;
    return 1;
}

int spin_body_wheel_geom(int body, int corner, float center[3], float *radius) {
    (void)body;
    return spin_wheel_geom(corner, center, radius);
}

int track_height(float x, float z, float y_hint, float *y, float normal[3]) {
    (void)x; (void)z; (void)y_hint;
    *y = 0;
    if (normal) { normal[0] = 0; normal[1] = 1; normal[2] = 0; }
    return 1;
}

/* Smooth oval road from orchard_lake.tdf. */
static const TrackTerrain k_road = {1.0f, 0.8f, 0, 0.001f, 13.0f, 0, 1, 0.4f, TERRAIN_SOUND_DRY, 1, 1, 1.0f};
static const TrackTerrain k_wall = {1.0f, 0.8f, 0, 0, 10.0f, 0, 1, 0.4f, TERRAIN_SOUND_SOLIDWALL, 1, 1, 1.0f};

static const TrackTerrain k_flat = {1.0f, 0.8f, 0, 0, 13.0f, 0, 1, 0.4f, TERRAIN_SOUND_DRY, 1, 1, 1.0f};

/* The ffb mode's ground (FFBGROUND=1): Brianza's road, rumble strips and grass ([FEEDBACK] blocks and TRACKVARS of
   Brianza.tdf): the road everywhere, a kerb under the car's left wheels (x 0.35..2 m) from z -80 to -120 m, grass there
   from z -160 to -220 m (the car runs towards -z). */
static const TrackTerrain k_ffb_road = {1.0f, 0.8f, 0, 0.007f, 9.0f, 0, 1, 0.4f, TERRAIN_SOUND_DRY, 1, 1, 1.0f};
static const TrackTerrain k_ffb_kerb = {0.995f, 0.65f, 0, 0.010f, 8.0f, 0, 0, 0.4f, TERRAIN_SOUND_RUMBLE, 0, 1, 0.98f};
static const TrackTerrain k_ffb_grass = {0.65f, 0.45f, 100.0f, 0.050f, 8.0f, 0.014f, 0, 0.8f, TERRAIN_SOUND_GRASS, 0, 0, 0.35f};
static int g_ffb_ground;
/* ffbloop's SCEN kerb (g_ffb_ground 2): Brianza's road, its kerb under the left wheels for 40 m from g_kerb_z (the car
   runs towards -z), no grass */
static float g_kerb_z;

static const TrackTerrain *ffb_ground(float x, float z) {
    if (g_ffb_ground == 2) return x > 0.35f && x < 2.0f && z < g_kerb_z && z > g_kerb_z - 40.0f ? &k_ffb_kerb : &k_ffb_road;
    if (x > 0.35f && x < 2.0f && z < -80.0f && z > -120.0f) return &k_ffb_kerb;
    if (x > 0.35f && z < -160.0f && z > -220.0f) return &k_ffb_grass;
    return &k_ffb_road;
}

int track_surface(float x, float z, float y_hint, float *y, float normal[3], const TrackTerrain **terrain) {
    /* FLAT=1: the same road without its relief (the aero control values are for flat ground). */
    static int flat = -1;
    if (flat < 0) flat = getenv("FLAT") != 0;
    if (terrain) *terrain = g_ffb_ground ? ffb_ground(x, z) : flat ? &k_flat : &k_road;
    return track_height(x, z, y_hint, y, normal);
}

/* The game's ground probe from a point (track.h track_ground): the flat road, always found (triangle 1). */
int track_ground(float x, float y, float z, float up, int *tri, float *y_out, float normal[3], const TrackTerrain **terrain) {
    (void)y;
    (void)up;
    if (tri) *tri = 1;
    return track_surface(x, z, 0, y_out, normal, terrain);
}

/* The same probe as the player's tyres ask it (track.h track_ground_any): the flat road, always found (triangle 1). */
int track_ground_any(float x, float y, float z, float up, int *tri, float *y_out, const TrackTerrain **terrain) {
    (void)y;
    (void)up;
    if (tri) *tri = 1;
    return track_surface(x, z, 0, y_out, 0, terrain);
}

/* No triangle of the flat road lies over another (track.h track_ground_flagged). */
int track_ground_flagged(int tri) {
    (void)tri;
    return 0;
}

/* Optional vertical wall at x = g_wall_x, 1.2 m high. */
static float g_wall_x = 1e9f;
/* The wall's face for the player's collision pass (one-sided, as the game's triangles): its normal along x, towards
   the side the car comes from (wall() sets it; else towards the origin). */
static float g_wall_nx = 0;

/* No trigger instances (XPITIN, XFINISH...) on the harness's ground. */
int track_triggers(const float a[3], const float b[3]) {
    (void)a;
    (void)b;
    return 0;
}

int track_trigger_cuts(const float s[3], const float (*ends)[3], int n, int want, TrackTriggerCut out[TRIGGER_N]) {
    (void)s;
    (void)ends;
    (void)n;
    (void)want;
    (void)out;
    return 0;
}

/* The player's collision pass (spec_collisions_joueur 3, 5): the wall as a one-sided face and the road (y = 0, normal
   up, a CollTarget surface as at Brianza; NOGROUNDCOLL=1 leaves it out). One cut per segment, the nearest to s. */
int track_feelers(const float s[3], const float (*ends)[3], int n, PhysFeelerHit *hits) {
    static int no_ground = -1;
    int mask = 0, j;
    float nx = g_wall_nx != 0 ? g_wall_nx : (g_wall_x > 0 ? -1.0f : 1.0f);
    if (no_ground < 0) no_ground = getenv("NOGROUNDCOLL") != 0;
    for (j = 0; j < n; j++) {
        const float *f = ends[j];
        if (g_wall_x < 1e8f) {
            float ds = nx * (s[0] - g_wall_x), df = nx * (f[0] - g_wall_x);
            if (ds > 0 && df < 0) {
                float t = ds / (ds - df), y = s[1] + (f[1] - s[1]) * t;
                if (y <= 1.2f) {
                    hits[j].t = t;
                    hits[j].n[0] = nx;
                    hits[j].n[1] = hits[j].n[2] = 0;
                    hits[j].terrain = &k_wall;
                    mask |= 1 << j;
                }
            }
        }
        if (!no_ground && s[1] > 0 && f[1] < 0) {
            float t = s[1] / (s[1] - f[1]);
            if (!(mask >> j & 1) || t < hits[j].t) {
                hits[j].t = t;
                hits[j].n[0] = hits[j].n[2] = 0;
                hits[j].n[1] = 1;
                hits[j].terrain = &k_road;
                mask |= 1 << j;
            }
        }
    }
    return mask;
}

int track_collide(const float a[3], const float b[3], float *t, float normal[3], const TrackTerrain **terrain) {
    float da = a[0] - g_wall_x, db = b[0] - g_wall_x;
    float f, y;
    if (da * db >= 0) return 0;
    f = da / (da - db);
    y = a[1] + (b[1] - a[1]) * f;
    if (y > 1.2f) return 0;
    *t = f;
    normal[0] = da > 0 ? 1.0f : -1.0f;
    normal[1] = normal[2] = 0;
    if (terrain) *terrain = &k_wall;
    return 1;
}

static int g_replay;

/* getenv once per name (the Windows CRT getenv costs ~15 us: read every call it was most of the harness's time). */
static char g_cenv_names[512][64];
static const char *g_cenv_vals[512];
static int g_cenv_n;
#define names g_cenv_names
#define vals g_cenv_vals
#define n g_cenv_n
static const char *cgetenv(const char *name) {
    int i;
    for (i = 0; i < n; i++)
        if (strcmp(names[i], name) == 0) return vals[i];
    if (n < 512 && strlen(name) < 64) {
        strcpy(names[n], name);
        vals[n] = getenv(name);
        return vals[n++];
    }
    return getenv(name);
}
#undef names
#undef vals
#undef n

/* The machine whose column of the port's choices the physics reads (port.c): the PC's. HUB=0 sets ~Hub Damage to the
   game's rule (main). */
int plat_id(void) {
    return 2; /* PLAT_PC */
}

const char *plat_emulator_words(void) {
    return 0;
}

float settings_value(const char *key, float fallback) {
    /* Driving aids off unless AIDS=1 (then the game's PLR defaults), for the weight penalties. */
    static const char *const aids[] = {"Throttle Control", "Antilock Brakes", "Stability Control", "Invulnerability", "Steering Help",
                                       "Brake Help", "Spin Recovery", "Autopit", "Auto Lift", "Auto Blip"};
    size_t a;
    {
        /* KEY_<key> (spaces as _) sets any key: Repeat Shifts, Auto Reverse, Pitcrew Push, Hold Clutch On Start... */
        char env[64], *p;
        snprintf(env, sizeof(env), "KEY_%s", key);
        for (p = env; *p; p++) if (*p == ' ') *p = '_';
        if (cgetenv(env)) return (float)atof(cgetenv(env));
    }
    for (a = 0; a < sizeof(aids) / sizeof(aids[0]); a++) {
        if (strcmp(key, aids[a]) == 0) {
            char env[32], *p;
            snprintf(env, sizeof(env), "AID_%s", key);
            for (p = env; *p; p++) if (*p == ' ') *p = '_';
            if (cgetenv(env)) return (float)atof(cgetenv(env));
            return cgetenv("AIDS") ? fallback : 0;
        }
    }
    if (strcmp(key, "Auto Clutch") == 0 && cgetenv("AUTOCLUTCH")) return (float)atof(cgetenv("AUTOCLUTCH"));
    if (strcmp(key, "Fuel Consumption Multiplier") == 0 && cgetenv("FUELMULT")) return (float)atof(cgetenv("FUELMULT"));
    if (strcmp(key, "Shift Mode") == 0) return g_replay ? 0 : g_shift_mode;
    if ((strcmp(key, "Speed Sensitive Steering") == 0 || strcmp(key, "Steer Ratio Speed") == 0) && g_replay) return 0;
    if (strcmp(key, "Damage Multiplier") == 0 && cgetenv("DAMAGE")) return (float)atof(cgetenv("DAMAGE"));
    if (strcmp(key, "Tire Wear Multiplier") == 0 && cgetenv("TIREWEAR")) return (float)atof(cgetenv("TIREWEAR"));
    return fallback;
}

/* ---- replay of a recording made by the rfvitaTelemetry plugin ---- */

#define COLS 128
static char g_cols[COLS][24];
static int g_col_count;

static int split_csv(char *line, char **out, int max) {
    int n = 0;
    char *p = line;
    while (*p && n < max) {
        char *start;
        if (*p == '"') {
            start = ++p;
            while (*p && *p != '"') p++;
            if (*p) *p++ = 0;
        } else {
            start = p;
        }
        while (*p && *p != ',' && *p != '\n' && *p != '\r') p++;
        if (*p) *p++ = 0;
        out[n++] = start;
    }
    return n;
}

static int col(const char *name) {
    int i;
    for (i = 0; i < g_col_count; i++) {
        if (strcmp(g_cols[i], name) == 0) return i;
    }
    return -1;
}

static float fcol(char **v, int n, const char *name) {
    int i = col(name);
    return i >= 0 && i < n ? (float)atof(v[i]) : 0.0f;
}

typedef struct Err { double sum2; double max; int n; } Err;

static void err_add(Err *e, double d) {
    e->sum2 += d * d;
    if (fabs(d) > e->max) e->max = fabs(d);
    e->n++;
}

static double err_rms(const Err *e) {
    return e->n ? sqrt(e->sum2 / e->n) : 0;
}

/* AI suspension rates from the HDV, as ai.c's load_params sets them. */
static void ai_rates_from_hdv(void) {
    float even = phys_hdv("GENERAL", "AIEvenSuspension", 0, 0);
    float spring = phys_hdv("GENERAL", "AISpringRate", 0, 1.0f);
    float slow = phys_hdv("GENERAL", "AIDamperSlow", 0, -1.0f), fast = phys_hdv("GENERAL", "AIDamperFast", 0, -1.0f);
    phys_ai_rates(even, spring, slow >= 0 && fast >= 0 ? slow + fast : 1.0f);
    phys_pace_skill(1.0f);
    phys_power_skill(1.0f);
}

/* Speed hold for the AI tests: PI throttle, times the square of ai.c's rear grip blend (0.7 on the weaker
   rear tyre, 0.3 on the other) above 10 m/s, brakes when 0.7 m/s too fast; the AI gearbox. */
static void ai_speed_hold(PhysInput *in, float e, float *integ) {
    float thr, g[4], lo, hi, b;
    *integ += e * 0.025f;
    if (*integ > 2.0f) *integ = 2.0f;
    if (*integ < -2.0f) *integ = -2.0f;
    thr = 0.25f + 0.4f * e + 0.5f * *integ;
    phys_wheel_grip(g);
    lo = g[2] < g[3] ? g[2] : g[3];
    hi = g[2] < g[3] ? g[3] : g[2];
    b = 0.7f * lo + 0.3f * hi;
    if (phys_speed() > 10.0f) thr *= b * b;
    in->throttle = thr < 0 ? 0 : (thr > 1.0f ? 1.0f : thr);
    in->brake = e < -0.7f ? fminf(1.0f, -0.2f * e) : 0;
    in->select_gear = phys_ai_gear();
}

/* The car is placed in neutral; the tests start from first gear with the shift already done. The player's engine
   is stopped at placement (spec_freins_moteur 2.6): it is left to start in neutral, pedals off, first. */
static void place(const float pos[3], float yaw) {
    PhysInput in;
    int i;
    phys_place(pos, yaw);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    for (i = 0; i < 90 * 10 && phys_rpm() < phys_engine("IdleRPMLogic", 0, 954.9f) - 1.0f; i++) phys_step(&in, 1 / 90.0f);
    phys_force_gear(1);
}

static int replay(const char *csv, const char *out_path) {
    static const char *const wn[4] = {"fl", "fr", "rl", "rr"};
    FILE *f = fopen(csv, "r");
    FILE *o = fopen(out_path, "w");
    static char line[8192];
    char *v[COLS];
    float zero[3] = {0, 0, 0};
    PhysInput in;
    Err e_speed = {0}, e_rpm = {0}, e_yaw = {0}, e_load[4] = {{0}}, e_rot[4] = {{0}};
    int n, rows = 0, i;
    double t = 0;
    if (!f || !o) {
        printf("cannot open %s or %s\n", csv, out_path);
        return 1;
    }
    if (!fgets(line, sizeof(line), f)) return 1;
    n = split_csv(line, v, COLS);
    for (i = 0; i < n; i++) str_copy(g_cols[i], sizeof(g_cols[i]), v[i]);
    g_col_count = n;
    g_replay = 1;
    place(zero, 0);
    memset(&in, 0, sizeof(in));
    fprintf(o, "t,rf_speed,sim_speed,rf_rpm,sim_rpm,rf_gear,sim_gear,rf_yaw,sim_yaw,rf_vx,sim_vx");
    for (i = 0; i < 4; i++) fprintf(o, ",rf_%s_load,sim_%s_load,rf_%s_rot,sim_%s_rot,rf_%s_defl,sim_%s_defl", wn[i], wn[i], wn[i], wn[i], wn[i], wn[i]);
    fprintf(o, "\n");
    while (fgets(line, sizeof(line), f)) {
        PhysProbe p;
        float dt, rf_speed, sim_speed;
        char key[32];
        n = split_csv(line, v, COLS);
        if (n < g_col_count) continue;
        dt = fcol(v, n, "dt");
        if (dt <= 0 || dt > 0.1f) continue;
        in.throttle = fcol(v, n, "throttle");
        in.brake = fcol(v, n, "brake");
        in.steer = fcol(v, n, "steer");
        in.handbrake = 0;
        in.shift = 0;
        in.select_gear = (int)fcol(v, n, "gear");
        phys_step(&in, dt);
        t += dt;
        phys_probe(&p);
        rf_speed = sqrtf(fcol(v, n, "vx") * fcol(v, n, "vx") + fcol(v, n, "vy") * fcol(v, n, "vy") + fcol(v, n, "vz") * fcol(v, n, "vz"));
        sim_speed = sqrtf(p.local_vel[0] * p.local_vel[0] + p.local_vel[1] * p.local_vel[1] + p.local_vel[2] * p.local_vel[2]);
        err_add(&e_speed, sim_speed - rf_speed);
        err_add(&e_rpm, p.rpm - fcol(v, n, "rpm"));
        err_add(&e_yaw, p.local_rot[1] - fcol(v, n, "wy"));
        fprintf(o, "%.3f,%.3f,%.3f,%.0f,%.0f,%d,%d,%.4f,%.4f,%.3f,%.3f", t, rf_speed, sim_speed, fcol(v, n, "rpm"), p.rpm,
                (int)fcol(v, n, "gear"), p.gear, fcol(v, n, "wy"), p.local_rot[1], fcol(v, n, "vx"), p.local_vel[0]);
        for (i = 0; i < 4; i++) {
            float rf_load, rf_rot, rf_defl;
            snprintf(key, sizeof(key), "%s_load", wn[i]); rf_load = fcol(v, n, key);
            snprintf(key, sizeof(key), "%s_rot", wn[i]); rf_rot = fcol(v, n, key);
            snprintf(key, sizeof(key), "%s_defl", wn[i]); rf_defl = fcol(v, n, key);
            err_add(&e_load[i], p.wheel_load[i] - rf_load);
            err_add(&e_rot[i], fabsf(p.wheel_rot[i]) - fabsf(rf_rot));
            fprintf(o, ",%.0f,%.0f,%.2f,%.2f,%.4f,%.4f", rf_load, p.wheel_load[i], rf_rot, p.wheel_rot[i], rf_defl, p.wheel_defl[i]);
        }
        fprintf(o, "\n");
        rows++;
    }
    fclose(f);
    fclose(o);
    printf("%d rows, %.1f s\n", rows, t);
    printf("speed  rms %.2f m/s  max %.2f\n", err_rms(&e_speed), e_speed.max);
    printf("rpm    rms %.0f  max %.0f\n", err_rms(&e_rpm), e_rpm.max);
    printf("yaw    rms %.3f rad/s  max %.3f\n", err_rms(&e_yaw), e_yaw.max);
    for (i = 0; i < 4; i++) {
        printf("%s load rms %.0f N (max %.0f)  spin rms %.2f rad/s\n", wn[i], err_rms(&e_load[i]), e_load[i].max, err_rms(&e_rot[i]));
    }
    printf("side by side: %s\n", out_path);
    return 0;
}

static void side(const char *veh) {
    float zero[3] = {0, 0, 0};
    PhysInput in;
    int i, g;
    g_shift_mode = 0;
    if (!phys_load(veh)) {
        printf("load failed: %s\n", phys_status());
        return;
    }
    printf("%s\n", phys_status());
    for (g = 0; g < 16; g++) {
        float r = phys_gear_list(g);
        if (r != 0) printf("  list %2d  %.4f\n", g, r);
    }
    printf("  final0 %.4f\n", phys_final_list(0));
    place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    in.throttle = 1;
    printf("-- gear 1\n");
    for (i = 0; i < 8 * 60; i++) {
        phys_step(&in, 1 / 60.0f);
        if (i % 30 == 29) {
            PhysProbe p;
            phys_probe(&p);
            printf("t=%4.1f v=%5.1f rpm=%5.0f  RL %6.1f RR %6.1f  load %5.0f %5.0f  shaft %6.0f\n",
                   (i + 1) / 60.0f, phys_speed() * 3.6f, phys_rpm(), p.wheel_rot[2], p.wheel_rot[3],
                   p.wheel_load[2], p.wheel_load[3], p.shaft_torque);
        }
    }
    printf("-- gear 2\n");
    phys_force_gear(2);
    for (i = 0; i < 4 * 60; i++) {
        phys_step(&in, 1 / 60.0f);
        if (i % 30 == 29) {
            PhysProbe p;
            phys_probe(&p);
            printf("t=%4.1f v=%5.1f rpm=%5.0f  RL %6.1f RR %6.1f  load %5.0f %5.0f  shaft %6.0f\n",
                   (i + 1) / 60.0f, phys_speed() * 3.6f, phys_rpm(), p.wheel_rot[2], p.wheel_rot[3],
                   p.wheel_load[2], p.wheel_load[3], p.shaft_torque);
        }
    }
}

static void report(float t) {
    float pos[3], rot[9];
    phys_pose(pos, rot);
    printf("t=%5.2f  v=%6.1f km/h  gear=%d rpm=%5.0f  pos=(%7.2f %5.3f %8.2f) up=(%5.2f %5.2f %5.2f) fwd.z=%5.2f\n",
           t, phys_speed() * 3.6f, phys_gear(), phys_rpm(), pos[0], pos[1], pos[2], rot[3], rot[4], rot[5], -rot[8]);
}

#include "garage.h"
void ui_rect(int x, int y, int w, int h, unsigned color) { (void)x; (void)y; (void)w; (void)h; (void)color; }
/* The gear chart's drawing and clock (garage_draw_gears), never drawn here. */
void ui_line_px(int x0, int y0, int x1, int y1, unsigned color) { (void)x0; (void)y0; (void)x1; (void)y1; (void)color; }
void ui_menu_to_px(int x, int y, int *px, int *py) { *px = x; *py = y; }
uint64_t thread_now_us(void) { return 0; }

static void garage_dump(void) {
    static const char *const kinds[] = {
        "APP_SPINBOX_GARAGE_FLPRESSURE", "APP_SPINBOX_GARAGE_FRSPRING", "APP_SPINBOX_GARAGE_RRSLOWBUMP",
        "APP_SPINBOX_GARAGE_FLRIDEHEIGHT", "APP_SPINBOX_GARAGE_FRONTANTISWAY", "APP_SPINBOX_GARAGE_REARANTISWAY",
        "APP_SPINBOX_GARAGE_STEERLOCK", "APP_SPINBOX_GARAGE_BRAKEBALANCE", "APP_SPINBOX_GARAGE_BRAKEPRESSURE",
        "APP_SPINBOX_GARAGE_GEARONE", "APP_SPINBOX_GARAGE_GEARFIVE", "APP_SPINBOX_GARAGE_GEARSIX",
        "APP_SPINBOX_GARAGE_GEARFINAL", "APP_SPINBOX_GARAGE_REVLIMITER", "APP_SPINBOX_GARAGE_FUELLEVEL",
        "APP_SPINBOX_GARAGE_WEIGHTDISTRIB", "APP_SPINBOX_GARAGE_FRONTTIRECOMPOUND", "APP_SPINBOX_GARAGE_REARWING",
        "APP_SPINBOX_GARAGE_SYMMETRIC", "APP_TEXTVALUE_GARAGETOPSPEED", "APP_TEXTVALUE_GARAGECORNERING",
        "APP_TEXTVALUE_GARAGEACCELERATION",
    };
    size_t i;
    for (i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        char t[64];
        if (!garage_text(kinds[i], t, sizeof(t))) garage_spin_text(kinds[i], t, sizeof(t));
        printf("  %-40s %s\n", kinds[i] + 14, t);
    }
}

/* Same straight-line tables as telem_facts.py, from our physics: full-throttle run with auto upshifts,
   coast in neutral, then full braking. */
static void bench(void) {
    float zero[3] = {0, 0, 0};
    PhysInput in;
    float acc_sum[8][30] = {{0}};
    int acc_n[8][30] = {{0}};
    float prev_v = 0;
    int i;
    g_replay = 0;
    g_shift_mode = 1;
    place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    for (i = 0; i < 120; i++) phys_step(&in, 1 / 90.0f);
    in.throttle = 1;
    prev_v = phys_speed();
    for (i = 0; i < 90 * 60; i++) {
        float v;
        phys_step(&in, 1 / 90.0f);
        v = phys_speed();
        if (phys_gear() > 0 && phys_gear() < 8) {
            int b = (int)(v * 3.6f / 10.0f);
            if (b < 30) { acc_sum[phys_gear()][b] += (v - prev_v) * 90.0f; acc_n[phys_gear()][b]++; }
        }
        prev_v = v;
    }
    printf("== full throttle accel (sim)\n");
    for (i = 1; i < 8; i++) {
        int b;
        for (b = 0; b < 30; b++) {
            if (acc_n[i][b] > 10) printf(" gear %d  %3d-%3d km/h  accel %.3f g\n", i, b * 10, b * 10 + 10, acc_sum[i][b] / acc_n[i][b] / 9.81f);
        }
    }
    {
        PhysProbe p;
        phys_probe(&p);
        printf(" top speed after 60 s: %.1f km/h  gear %d rpm %.0f (limit %.0f)  spin %.1f %.1f %.1f %.1f\n", phys_speed() * 3.6f,
               p.gear, p.rpm, phys_rev_limit(), fabsf(p.wheel_rot[0]), fabsf(p.wheel_rot[1]), fabsf(p.wheel_rot[2]), fabsf(p.wheel_rot[3]));
    }
    printf("== coasting in neutral (sim)\n");
    in.throttle = 0;
    in.select_gear = 0;
    prev_v = phys_speed();
    for (i = 0; i < 90 * 40; i++) {
        float v;
        phys_step(&in, 1 / 90.0f);
        v = phys_speed();
        if (i % 90 == 0 && (int)(v * 3.6f) % 20 < 4) printf(" %5.1f km/h  decel %.3f g\n", v * 3.6f, (prev_v - v) * 90.0f / 9.81f);
        prev_v = v;
        if (v < 3) break;
    }
    printf("== full braking from top speed in 5th (sim)\n");
    place(zero, 0);
    in.select_gear = PHYS_NO_GEAR;
    in.throttle = 1;
    for (i = 0; i < 90 * 60; i++) phys_step(&in, 1 / 90.0f);
    {
        PhysProbe p;
        phys_probe(&p);
        printf(" after 60 s flat out: brakes %.0f %.0f %.0f %.0f C  tread %.1f %.1f %.1f %.1f C  pressure %.1f %.1f %.1f %.1f kPa\n",
               p.brake_temp[0], p.brake_temp[1], p.brake_temp[2], p.brake_temp[3],
               p.tread_temp[0], p.tread_temp[1], p.tread_temp[2], p.tread_temp[3],
               p.pressure[0], p.pressure[1], p.pressure[2], p.pressure[3]);
    }
    if (getenv("TYRE_T")) phys_harness_tyre_temp((float)atof(getenv("TYRE_T")));
    in.throttle = 0;
    in.brake = 1;
    prev_v = phys_speed();
    for (i = 0; i < 90 * 20; i++) {
        float v;
        PhysProbe p;
        phys_step(&in, 1 / 90.0f);
        v = phys_speed();
        phys_probe(&p);
        if (i % 20 == 0) printf(" %5.1f km/h  decel %.3f g  gear %d  spin %.1f %.1f %.1f %.1f  loads %.0f %.0f %.0f %.0f\n",
                                v * 3.6f, (prev_v - v) * 90.0f / 9.81f, p.gear,
                                fabsf(p.wheel_rot[0]), fabsf(p.wheel_rot[1]), fabsf(p.wheel_rot[2]), fabsf(p.wheel_rot[3]),
                                p.wheel_load[0], p.wheel_load[1], p.wheel_load[2], p.wheel_load[3]);
        prev_v = v;
        if (v < 1) break;
    }
    {
        PhysProbe p;
        phys_probe(&p);
        printf(" after the stop: brakes %.0f %.0f %.0f %.0f C  tread %.1f %.1f %.1f %.1f C\n",
               p.brake_temp[0], p.brake_temp[1], p.brake_temp[2], p.brake_temp[3],
               p.tread_temp[0], p.tread_temp[1], p.tread_temp[2], p.tread_temp[3]);
    }
}

/* Steady cornering sweep: rear slip against side force over load, the same table telem_lat.py builds from rF. */
static void lateral(void) {
    float zero[3] = {0, 0, 0};
    PhysInput in;
    float sum[2][80] = {{0}}, temp[2][80] = {{0}}, load[2][80] = {{0}};
    int cnt[2][80] = {{0}};
    int s, i, b;
    float vt = getenv("LAT_V") ? (float)atof(getenv("LAT_V")) : 30.0f;
    g_replay = 1;
    for (s = -12; s <= 12; s++) {
        if (s == 0) continue;
        place(zero, 0);
        phys_harness_tyre_temp(50.0f);
        memset(&in, 0, sizeof(in));
        in.select_gear = vt > 38.0f ? 4 : 3;
        for (i = 0; i < 90 * 30; i++) {
            PhysProbe p;
            float v = phys_speed();
            in.throttle = v < vt ? 0.6f : v < vt + 1.0f ? 0.35f : 0.1f;
            in.steer = i > 90 * 12 ? s / 12.0f * 0.35f : 0;
            phys_step(&in, 1 / 90.0f);
            if (i < 90 * 18) continue;
            phys_probe(&p);
            for (b = 2; b < 4; b++) {
                int k;
                if (p.wheel_load[b] < 800) continue;
                k = (int)floorf(p.wheel_slip[b] / 0.005f + 0.5f) + 40;
                if (k < 0 || k >= 80) continue;
                sum[b - 2][k] += p.wheel_lat[b] / p.wheel_load[b];
                temp[b - 2][k] += p.tread_temp[b];
                load[b - 2][k] += p.wheel_load[b];
                cnt[b - 2][k]++;
            }
        }
    }
    for (i = 0; i < 2; i++) {
        printf("== %s tyre in steady corners (sim)\n", i ? "rr" : "rl");
        for (b = 0; b < 80; b++) {
            if (cnt[i][b] > 20 && b % 2 == 0)
                printf("  slip(sin) %+.3f  Flat/load %+.3f  tread %.0f C  load %.0f N  n %d\n", (b - 40) * 0.005f,
                       sum[i][b] / cnt[i][b], temp[i][b] / cnt[i][b], load[i][b] / cnt[i][b], cnt[i][b]);
        }
    }
}

/* Control values of spec_collisions_joueur 21: collide <veh> [incidence deg, 90 head-on] at 150 km/h (V km/h), in
   neutral, a wall ahead (head-on) or on the left; GAP m between the car's origin track and the wall (PHASE 0..1 moves it
   by one pass's travel). Prints every record of the passes, then the speed, the speed off the wall and the yaw rate
   0.3 s after the first contact, and the engine. */
static void collide(float inc_deg) {
    float zero[3] = {0, 0, 0}, pos[3], rot[9], v0 = (getenv("V") ? (float)atof(getenv("V")) : 150.0f) / 3.6f;
    float a = inc_deg * 3.14159265f / 180.0f, fwd[3], gap = getenv("GAP") ? (float)atof(getenv("GAP")) : 2.6f;
    float phase = getenv("PHASE") ? (float)atof(getenv("PHASE")) : 0.0f;
    PhysInput in;
    PhysImpact im;
    int i, first = -1, impacts = 0;
    place(zero, -a);
    phys_force_gear(0);
    phys_pose(pos, rot);
    for (i = 0; i < 3; i++) fwd[i] = -rot[6 + i];
    phys_harness_velocity(fwd[0] * v0, 0, fwd[2] * v0);
    phys_harness_roll_wheels();
    /* The wall across +x, facing the car; one pass moves the car v0 sin(a) / 40 towards it. */
    g_wall_x = pos[0] + gap + phase * v0 * sinf(a) / 40.0f;
    g_wall_nx = -1.0f;
    phys_harness_coll_print(2);
    printf("collide: %.0f deg, %.1f km/h, wall at x %.3f (origin %.3f)\n", inc_deg, v0 * 3.6f, g_wall_x, pos[0]);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    phys_harness_coll_print(1);
    for (i = 0; i < 90 * 3; i++) {
        phys_step(&in, 1 / 90.0f);
        while (phys_take_impact(&im)) {
            impacts++;
            if (first < 0) first = i;
            printf("   impact J %6.0f  J_d %6.0f  at (%+.2f %+.2f %+.2f)  deform %.3f  radius %.2f\n", im.impulse, im.impulse * 0.5f,
                   im.point[0], im.point[1], im.point[2], im.deform, im.radius);
        }
        if (getenv("STEPLOG") && first >= 0 && i <= first + 12) {
            float vel[3];
            phys_body(pos, rot, vel);
            printf("    i %d x %.3f y %.4f v (%+.2f %+.2f %+.2f) up.y %.4f\n", i - first, pos[0], pos[1], vel[0], vel[1], vel[2], rot[4]);
        }
        if (first >= 0 && i == first + 27) {
            PhysProbe pr;
            float vel[3];
            phys_body(pos, rot, vel);
            phys_probe(&pr);
            phys_harness_coll_print(0);
            printf("after 0.3 s: %.1f km/h, off the wall %+.2f m/s, yaw rate %+.2f rad/s, up.y %.3f, y %.3f, engine dead %d\n",
                   phys_speed() * 3.6f, -vel[0], pr.local_rot[1], rot[4], pos[1], phys_engine_dead());
        }
    }
    phys_pose(pos, rot);
    printf("collide end: %d impacts, engine dead %d, y %.3f, up.y %.3f\n", impacts, phys_engine_dead(), pos[1], rot[4]);
    if (getenv("HUBLOG")) {
        /* ~Hub Damage (port.h): each wheel's bend and hub after the hit. */
        PhysHub hb;
        float toe[4], cam[4], drag[4];
        int w;
        phys_test_bends(toe, cam);
        phys_test_hubs(&hb, drag);
        for (w = 0; w < 4; w++)
            printf("  wheel %d bend toe %+.2f camber %+.2f deg  hub shift (%+.3f %+.3f %+.3f) m  toe %+.2f camber %+.2f deg  set %.2f  rub %.0f N m\n", w,
                   toe[w] * 57.29578f, cam[w] * 57.29578f, hb.shift[w][0], hb.shift[w][1], hb.shift[w][2], hb.turn[w][0] * 57.29578f,
                   hb.turn[w][1] * 57.29578f, hb.set[w], drag[w]);
    }
    g_wall_x = 1e9f;
    g_wall_nx = 0;
}

/* A rival box overlapping the feelers must shove the car. No rival leaves it where the brake holds it. */
static void pair(void) {
    float zero[3] = {0, 0, 0};
    PhysInput in;
    PhysRival rival;
    float alone[3], pushed[3], rot[9];
    int i;
    place(zero, 0);
    phys_halt();
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    in.brake = 1;
    phys_set_rivals(0, 0);
    for (i = 0; i < 30; i++) phys_step(&in, 1.0f / 90.0f);
    phys_pose(alone, rot);
    place(zero, 0);
    phys_halt();
    phys_pose(pushed, rot);
    memset(&rival, 0, sizeof(rival));
    memcpy(rival.pos, pushed, sizeof(pushed));
    memcpy(rival.rot, rot, sizeof(rot));
    /* +Z is rear at yaw 0. Park the rival one car length ahead so the front feeler
       crosses its rear face and the CG stays outside the box. */
    rival.pos[2] -= 3.0f;
    phys_set_rivals(&rival, 1);
    for (i = 0; i < 30; i++) phys_step(&in, 1.0f / 90.0f);
    phys_pose(pushed, rot);
    phys_set_rivals(0, 0);
    printf("pair nose  alone x %.3f y %.3f z %.3f  pushed x %.3f y %.3f z %.3f  d %.3f %.3f %.3f  v %.2f\n",
           alone[0], alone[1], alone[2], pushed[0], pushed[1], pushed[2],
           pushed[0] - alone[0], pushed[1] - alone[1], pushed[2] - alone[2], phys_speed());
    place(zero, 0);
    phys_halt();
    phys_pose(pushed, rot);
    memset(&rival, 0, sizeof(rival));
    memcpy(rival.pos, pushed, sizeof(pushed));
    memcpy(rival.rot, rot, sizeof(rot));
    /* Side by side, boxes overlapping by a few tenths. Must shove aside, not upward. */
    rival.pos[0] -= 1.3f;
    phys_set_rivals(&rival, 1);
    for (i = 0; i < 30; i++) phys_step(&in, 1.0f / 90.0f);
    phys_pose(pushed, rot);
    phys_set_rivals(0, 0);
    printf("pair side  alone x %.3f y %.3f z %.3f  pushed x %.3f y %.3f z %.3f  d %.3f %.3f %.3f  v %.2f\n",
           alone[0], alone[1], alone[2], pushed[0], pushed[1], pushed[2],
           pushed[0] - alone[0], pushed[1] - alone[1], pushed[2] - alone[2], phys_speed());
    /* Closing at 12 m/s into the same nose overlap. The closing speed goes away.
       The car must not gain a sideways or upward speed. */
    place(zero, 0);
    phys_halt();
    phys_harness_velocity(0, 0, -12.0f);
    phys_pose(pushed, rot);
    memset(&rival, 0, sizeof(rival));
    memcpy(rival.pos, pushed, sizeof(pushed));
    memcpy(rival.rot, rot, sizeof(rot));
    rival.pos[2] -= 3.0f;
    phys_set_rivals(&rival, 1);
    for (i = 0; i < 15; i++) phys_step(&in, 1.0f / 90.0f);
    phys_pose(pushed, rot);
    phys_set_rivals(0, 0);
    printf("pair close alone x %.3f y %.3f z %.3f  pushed x %.3f y %.3f z %.3f  d %.3f %.3f %.3f  v %.2f\n",
           alone[0], alone[1], alone[2], pushed[0], pushed[1], pushed[2],
           pushed[0] - alone[0], pushed[1] - alone[1], pushed[2] - alone[2], phys_speed());
}

/* Full throttle into a wall at 20 degrees: the car must glance off, not climb or fly. */
static void wall(void) {
    float zero[3] = {0, 0, 0};
    PhysInput in;
    float max_y = 0, pos[3], rot[9], v_hit = 0;
    int i, hit = 0, impacts = 0;
    /* A frozen weather: air 20, track 21.5, dry (the reference's). */
    harness_dry();
    g_shift_mode = 1;
    float side = 1, run = getenv("WALL_T") ? (float)atof(getenv("WALL_T")) : 20.0f;
    int started = 0;
    /* In first gear from the placement; the pedal waits for the engine, which the starter brings to idle
       (spec_freins_moteur 2.6: the auto clutch is out with the pedal off). */
    phys_place(zero, (float)atof(getenv("WALL_YAW") ? getenv("WALL_YAW") : "0.5"));
    phys_force_gear(1);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    for (i = 0; i < 90 * 60; i++) {
        PhysImpact im;
        if (!started && phys_rpm() >= phys_engine("IdleRPMLogic", 0, 954.9f) - 1.0f) {
            started = 1;
            printf("engine running at t=%.2f s, %.0f rpm\n", i / 90.0f, phys_rpm());
        }
        in.throttle = started ? 1.0f : 0.0f;
        phys_step(&in, 1 / 90.0f);
        phys_pose(pos, rot);
        if (getenv("TRACE") && i % 45 == 0) printf("t=%.1f v=%.1f gear %d rpm %.0f x %.2f head %.4f\n", i / 90.0f, phys_speed() * 3.6f, phys_gear(), phys_rpm(), pos[0], -rot[6]);
        {
            static int lastg = -9;
            if (getenv("TRACE") && phys_gear() != lastg) {
                printf("shift t=%.3f gear %d rpm %.0f v=%.1f head %.4f\n", i / 90.0f, phys_gear(), phys_rpm(), phys_speed() * 3.6f, -rot[6]);
                lastg = phys_gear();
            }
        }
        if (i == (int)(run * 90)) {
            float prev[3];
            memcpy(prev, pos, sizeof(prev));
            phys_step(&in, 1 / 90.0f);
            phys_pose(pos, rot);
            side = pos[0] > prev[0] ? 1.0f : -1.0f;
            g_wall_x = pos[0] + side * 15.0f;
            g_wall_nx = -side;
            printf("wall placed at x=%.1f, heading x %.2f\n", g_wall_x, -rot[6]);
        }
        if (!hit && g_wall_x < 1e8f && (pos[0] - g_wall_x) * side > -2.5f) {
            hit = 1;
            v_hit = phys_speed() * 3.6f;
            printf("reaching the wall at %.1f km/h\n", v_hit);
        }
        if (hit && pos[1] > max_y) max_y = pos[1];
        if (hit && getenv("MBLOG") && i < (int)(run * 90) + 90) {
            char tag[32];
            snprintf(tag, sizeof(tag), "  mb t=%.3f", i / 90.0f);
            phys_harness_mb_state(tag);
        }
        while (phys_take_impact(&im)) {
            impacts++;
            printf(" impact t=%.2f  J=%.0f N s  deform %.3f m  radius %.2f  at (%.2f %.2f %.2f) dir (%.2f %.2f %.2f)\n", i / 90.0f,
                   im.impulse, im.deform, im.radius, im.point[0], im.point[1], im.point[2], im.dir[0], im.dir[1], im.dir[2]);
        }
        {
            int bits = phys_take_detached();
            if (bits) printf(" detached parts 0x%x\n", bits);
        }
        if (hit && getenv("HITLOG") && i % 3 == 0 && i < (int)(run * 90) + 90 * 2) {
            PhysProbe pr;
            phys_probe(&pr);
            printf("    hit t=%.3f v=%6.1f x=%.3f y=%.4f up (%.3f %.3f %.3f) head %.3f yaw %+.2f roll %+.2f lat %+.2f loads %.0f %.0f %.0f %.0f"
                   " lat %.0f %.0f %.0f %.0f\n", i / 90.0f, phys_speed() * 3.6f, pos[0], pos[1], rot[3], rot[4], rot[5], -rot[6],
                   pr.local_rot[1], pr.local_rot[2], pr.local_vel[0], pr.wheel_load[0], pr.wheel_load[1], pr.wheel_load[2], pr.wheel_load[3],
                   pr.wheel_lat[0], pr.wheel_lat[1], pr.wheel_lat[2], pr.wheel_lat[3]);
        }
        if (hit && i % 9 == 0 && (pos[0] - g_wall_x) * side > -4.0f) {
            printf("  t=%.2f v=%6.1f km/h  x=%.2f (wall %.1f) y=%.3f  up.y=%.2f  heading x %.2f\n", i / 90.0f, phys_speed() * 3.6f,
                   pos[0], g_wall_x, pos[1], rot[4], -rot[6]);
        }
        if (hit && i > 0 && phys_speed() < 1.0f) break;
        if (hit && (pos[0] - g_wall_x) * side < -30) break;
        if (hit && i > (int)(run * 90) + 90 * 6) break;
    }
    if (getenv("WALLTYRES")) {
        PhysProbe p;
        phys_probe(&p);
        printf("tyres at the end: pressure %.1f %.1f %.1f %.1f kPa, loads %.0f %.0f %.0f %.0f N, wheels off %d %d %d %d\n", p.pressure[0],
               p.pressure[1], p.pressure[2], p.pressure[3], p.wheel_load[0], p.wheel_load[1], p.wheel_load[2], p.wheel_load[3], phys_wheel_off(0),
               phys_wheel_off(1), phys_wheel_off(2), phys_wheel_off(3));
    }
    printf("highest origin after the hit %.3f m, %d impacts, engine dead %d, final x %.2f (wall %.1f)\n", max_y, impacts,
           phys_engine_dead(), pos[0], g_wall_x);
    if (getenv("WEARLOG")) {
        float wr[4], wg[4];
        phys_tyre_wear(wr, wg);
        printf("tyre wear %.4f %.4f %.4f %.4f  grip %.4f %.4f %.4f %.4f\n", wr[0], wr[1], wr[2], wr[3], wg[0], wg[1], wg[2], wg[3]);
    }
}

/* ---- driving aids (spec_aides, spec_freins_moteur 4): aids <veh> [test...] ----
   A line for the aids that follow the AIW: LINE=0 straight along -z through x = 0 (point i at z = 40 - 4 i), LINE=1 a
   circle of radius LR turning right from the origin; road LW metres each side. The braking speed: VB (constant), or
   VBP="s v a" (v at s metres along the line, braking at a m/s^2 before it, 200 m/s elsewhere), else unknown. */
static int g_ln_kind, g_ln_n = 600;
static float g_ln_r = 60.0f, g_ln_w = 5.0f, g_ln_vb = -1.0f, g_vbp[3] = {-1, 0, 0}, g_ln_o[3];
static float g_ln_wet; /* the wet line's latitude (wp_path[1]) of the harness's line */

static void ln_point(int i, float e[3], float perp[3], float *s) {
    *s = g_ln_kind ? 4.0f * (float)i : 4.0f * (float)i - 40.0f;
    if (g_ln_kind) {
        float a = *s / g_ln_r;
        e[0] = g_ln_o[0] - g_ln_r + g_ln_r * cosf(a);
        e[1] = 0;
        e[2] = g_ln_o[2] - g_ln_r * sinf(a);
        perp[0] = -cosf(a);
        perp[1] = 0;
        perp[2] = sinf(a);
    } else {
        e[0] = g_ln_o[0];
        e[1] = 0;
        e[2] = g_ln_o[2] - *s;
        perp[0] = -1.0f;
        perp[1] = perp[2] = 0;
    }
}

static int ln_get(int i, PhysWaypoint *o) {
    float s;
    int k;
    if (i < 0 || i >= g_ln_n) return 0;
    ln_point(i, o->e, o->perp, &s);
    for (k = 0; k < 3; k++) o->wp[k] = o->e[k];
    o->width_l = o->width_r = g_ln_w;
    o->wet = g_ln_wet;
    o->v_brake = g_ln_vb;
    if (g_vbp[0] >= 0) {
        float d = g_vbp[0] - s;
        o->v_brake = d < 0 ? (d > -60.0f ? g_vbp[1] : 200.0f) : fminf(200.0f, sqrtf(g_vbp[1] * g_vbp[1] + 2.0f * g_vbp[2] * d));
    }
    o->prev = i > 0 ? i - 1 : (g_ln_kind ? g_ln_n - 1 : -1);
    o->next = i + 1 < g_ln_n ? i + 1 : (g_ln_kind ? 0 : -1);
    return 1;
}

static int ln_nearest(const float p[3], int hint) {
    int i, best = -1;
    float bd = 1e30f;
    (void)hint;
    for (i = 0; i < g_ln_n; i++) {
        float e[3], perp[3], s, d;
        ln_point(i, e, perp, &s);
        d = (e[0] - p[0]) * (e[0] - p[0]) + (e[2] - p[2]) * (e[2] - p[2]);
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

static void ln_setup(void) {
    PhysLine l = {ln_get, ln_nearest};
    g_ln_kind = getenv("LINE") ? atoi(getenv("LINE")) : 0;
    if (getenv("LR")) g_ln_r = (float)atof(getenv("LR"));
    if (getenv("LW")) g_ln_w = (float)atof(getenv("LW"));
    g_ln_vb = getenv("VB") ? (float)atof(getenv("VB")) : -1.0f;
    g_vbp[0] = -1;
    if (getenv("VBP")) sscanf(getenv("VBP"), "%f %f %f", &g_vbp[0], &g_vbp[1], &g_vbp[2]);
    g_ln_n = g_ln_kind ? (int)(2.0f * 3.14159265f * g_ln_r / 4.0f) : 600;
    g_ln_o[0] = g_ln_o[1] = g_ln_o[2] = 0;
    phys_set_line(&l);
}

static float a_yaw(void) {
    float pos[3], rot[9];
    phys_pose(pos, rot);
    return atan2f(rot[6], rot[8]);
}

static float a_beta(void) {
    PhysProbe p;
    phys_probe(&p);
    return sqrtf(p.local_vel[0] * p.local_vel[0] + p.local_vel[2] * p.local_vel[2]) > 1.0f ? atan2f(-p.local_vel[0], -p.local_vel[2]) : 0;
}

static float wrap_pi(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}

static int a_nan(void) {
    PhysProbe p;
    float pos[3], rot[9];
    int k;
    phys_probe(&p);
    phys_pose(pos, rot);
    if (pos[0] != pos[0] || pos[2] != pos[2] || p.rpm != p.rpm || phys_speed() != phys_speed()) return 1;
    for (k = 0; k < 4; k++) if (p.wheel_rot[k] != p.wheel_rot[k]) return 1;
    return 0;
}

/* Up to v (m/s) on a straight, heading held (steer against yaw and yaw rate), the automatic box, no aid's line. */
static void set_aid(const char *key, int level);
static float a_runup(PhysInput *in, float v, float yaw0) {
    int i;
    float t = 0;
    /* With traction control at 3 (a stock car without it spins at full throttle in first). */
    set_aid("Throttle Control", 3);
    for (i = 0; i < 90 * 60 && phys_speed() < v; i++) {
        PhysProbe p;
        phys_probe(&p);
        in->throttle = 1.0f;
        in->brake = 0;
        in->steer = fmaxf(-1.0f, fminf(1.0f, -2.0f * (wrap_pi(a_yaw() - yaw0) + 0.3f * p.local_rot[1])));
        phys_step(in, 1 / 90.0f);
        t += 1 / 90.0f;
    }
    set_aid("Throttle Control", 0);
    return t;
}

static void set_aid(const char *key, int level) {
    char env[64], val[16], *p;
    snprintf(env, sizeof(env), "AID_%s", key);
    for (p = env; *p; p++) if (*p == ' ') *p = '_';
    snprintf(val, sizeof(val), "%d", level);
#ifdef _WIN32
    _putenv_s(env, val);
    g_cenv_n = 0;
#else
    setenv(env, val, 1);
#endif
}

static void set_key(const char *key, const char *val) {
    char env[64], *p;
    snprintf(env, sizeof(env), "KEY_%s", key);
    for (p = env; *p; p++) if (*p == ' ') *p = '_';
#ifdef _WIN32
    _putenv_s(env, val);
    g_cenv_n = 0;
#else
    setenv(env, val, 1);
#endif
}

/* ABS (spec_freins_moteur 4.3): full braking from v0 km/h, straight or after 2 s of a steady turn (steer held through
   the stop), at ABS 0 / 1 / 2. Stop time and distance, the share of time a wheel is locked (|omega r| < v / 2 above
   3 m/s), the ABS factor (mean, lowest) and its total change per second (chatter), heading change, highest |beta|. */
static void t_abs(float v0kmh, float steer) {
    int lvl;
    for (lvl = 0; lvl <= 2; lvl++) {
        float zero[3] = {0, 0, 0}, pos0[3], pos[3], rot[9], t = 0, locked = 0, tot = 0, fsum = 0, fmin = 9, fvar = 0, fprev = -1, bmax = 0, y0;
        PhysInput in;
        PhysProbe pr0;
        int i, n = 0, bad = 0;
        set_aid("Antilock Brakes", 0);
        g_shift_mode = 3;
        place(zero, 0);
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        a_runup(&in, v0kmh / 3.6f, 0);
        if (steer != 0) {
            in.throttle = 0.35f;
            in.steer = steer;
            for (i = 0; i < 180; i++) phys_step(&in, 1 / 90.0f);
        }
        set_aid("Antilock Brakes", lvl);
        phys_pose(pos0, rot);
        y0 = a_yaw();
        if (steer != 0) printf("    (turning at %.1f km/h, beta %+.1f deg, yaw rate %+.3f rad/s when the brake goes on)\n", phys_speed() * 3.6f, a_beta() * 57.2958f,
                               (phys_probe(&pr0), pr0.local_rot[1]));
        in.throttle = 0;
        in.brake = 1.0f;
        for (i = 0; i < 90 * 20 && phys_speed() > 0.3f; i++) {
            PhysProbe p;
            PhysAidProbe ap;
            float v = phys_speed(), fa = 1;
            int k, lk = 0;
            phys_step(&in, 1 / 90.0f);
            t += 1 / 90.0f;
            phys_probe(&p);
            phys_harness_aids(&ap);
            if (a_nan()) bad = 1;
            if (v > 3.0f) {
                for (k = 0; k < 4; k++) if (fabsf(p.wheel_rot[k]) * 0.3f < 0.5f * v) lk = 1;
                locked += lk;
                tot += 1;
            }
            for (k = 0; k < 4; k++) fa = fminf(fa, ap.abs_f[k]);
            fsum += fa;
            n++;
            if (fa < fmin) fmin = fa;
            if (fprev >= 0) fvar += fabsf(fa - fprev);
            fprev = fa;
            if (fabsf(a_beta()) > bmax) bmax = fabsf(a_beta());
        }
        phys_pose(pos, rot);
        printf("  ABS %d: stop %.2f s, %.1f m; locked %.0f%% of the time; ABS factor mean %.3f lowest %.3f, change %.2f /s; heading %+.1f deg, |beta| max %.1f deg%s\n",
               lvl, t, sqrtf((pos[0] - pos0[0]) * (pos[0] - pos0[0]) + (pos[2] - pos0[2]) * (pos[2] - pos0[2])), tot > 0 ? 100.0f * locked / tot : 0,
               n ? fsum / n : 0, fmin, t > 0 ? fvar / t : 0, wrap_pi(a_yaw() - y0) * 57.2958f, bmax * 57.2958f, bad ? "  NaN" : "");
    }
    set_aid("Antilock Brakes", 0);
}

/* Traction control (4.2): full throttle in first from rest (Shift Mode 0), no steering, at levels 0 to 3: speed at 1, 2
   and 3 s, the heading lost, the driven wheels' slip (spin x radius / speed - 1) at 2 s, the TC factor's mean. */
static void t_tc(void) {
    int lvl;
    for (lvl = 0; lvl <= 3; lvl++) {
        float zero[3] = {0, 0, 0}, v1 = 0, v2 = 0, v3 = 0, ymax = 0, slip2 = 0, fsum = 0, bmax = 0, fprev = -1, fvar = 0;
        PhysInput in;
        int i, bad = 0;
        set_aid("Throttle Control", lvl);
        g_shift_mode = 0;
        place(zero, 0);
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        in.throttle = 1.0f;
        for (i = 0; i < 270; i++) {
            PhysProbe p;
            PhysAidProbe ap;
            phys_step(&in, 1 / 90.0f);
            phys_probe(&p);
            phys_harness_aids(&ap);
            if (a_nan()) bad = 1;
            fsum += lvl ? ap.tc_f : 1.0f;
            if (lvl && fprev >= 0) fvar += fabsf(ap.tc_f - fprev);
            if (lvl) fprev = ap.tc_f;
            if (fabsf(wrap_pi(a_yaw())) > ymax) ymax = fabsf(wrap_pi(a_yaw()));
            if (fabsf(a_beta()) > bmax) bmax = fabsf(a_beta());
            if (i == 89) v1 = phys_speed();
            if (i == 179) {
                v2 = phys_speed();
                slip2 = v2 > 0.5f ? (fabsf(p.wheel_rot[2]) + fabsf(p.wheel_rot[3])) * 0.5f * p.roll_radius[2] / v2 - 1.0f : 0;
            }
            if (i == 269) v3 = phys_speed();
        }
        printf("  TC %d: %.1f / %.1f / %.1f km/h at 1 / 2 / 3 s; heading lost %.1f deg, |beta| max %.1f deg; driven slip at 2 s %.2f; TC factor mean %.3f, change %.2f /s%s\n",
               lvl, v1 * 3.6f, v2 * 3.6f, v3 * 3.6f, ymax * 57.2958f, bmax * 57.2958f, slip2, fsum / 270.0f, fvar / 3.0f, bad ? "  NaN" : "");
    }
    set_aid("Throttle Control", 0);
}

/* Stability Control (spec_aides 5): at v0 km/h on a straight, a steer step to u (held 4 s) with throttle thr, at
   levels 0 to 2: highest |beta| and |r|, heading turned at 4 s, k (mean |k|, max) and the throttle floor. */
static void t_sc(float v0kmh, float u, float thr) {
    int lvl;
    for (lvl = 0; lvl <= 2; lvl++) {
        float zero[3] = {0, 0, 0}, bmax = 0, rmax = 0, kmax = 0, ksum = 0, y0, v;
        PhysInput in;
        int i, bad = 0, n = 0;
        set_aid("Stability Control", 0);
        g_shift_mode = 3;
        place(zero, 0);
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        a_runup(&in, v0kmh / 3.6f, 0);
        set_aid("Stability Control", lvl);
        y0 = a_yaw();
        in.throttle = thr;
        in.steer = u;
        for (i = 0; i < 360; i++) {
            PhysProbe p;
            PhysAidProbe ap;
            phys_step(&in, 1 / 90.0f);
            phys_probe(&p);
            phys_harness_aids(&ap);
            if (a_nan()) bad = 1;
            if (fabsf(a_beta()) > bmax) bmax = fabsf(a_beta());
            if (fabsf(p.local_rot[1]) > rmax) rmax = fabsf(p.local_rot[1]);
            if (fabsf(ap.sc_k) > kmax) kmax = fabsf(ap.sc_k);
            ksum += fabsf(ap.sc_k);
            n++;
        }
        v = phys_speed();
        printf("  SC %d: |beta| max %.1f deg, |r| max %.2f rad/s, heading turned %+.0f deg in 4 s, %.1f km/h at the end; |k| mean %.3f max %.3f%s\n",
               lvl, bmax * 57.2958f, rmax, wrap_pi(a_yaw() - y0) * 57.2958f, v * 3.6f, ksum / n, kmax, bad ? "  NaN" : "");
    }
    set_aid("Stability Control", 0);
}

/* Steering Help (spec_aides 3) on the line: the car starts x0 m left of it (a straight) or on it (circle), the speed
   held near v (m/s), the driver's u; lateral offset every second, the help's h and u1. */
static void t_sh(int lvl, float x0, float v, float u) {
    float pos[3] = {x0, 0, 0}, rot[9];
    PhysInput in;
    int i, bad = 0;
    set_aid("Steering Help", lvl);
    g_shift_mode = 3;
    place(pos, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    for (i = 0; i < 90 * 16; i++) {
        PhysAidProbe ap;
        float off, s;
        in.throttle = phys_speed() < v ? 0.6f : 0.1f;
        in.steer = u;
        phys_step(&in, 1 / 90.0f);
        if (a_nan()) bad = 1;
        phys_pose(pos, rot);
        phys_harness_aids(&ap);
        if (g_ln_kind) {
            float dx = pos[0] + g_ln_r, dz = pos[2];
            off = g_ln_r - sqrtf(dx * dx + dz * dz);
            s = g_ln_r * atan2f(-dz, dx);
        } else {
            off = pos[0];
            s = -pos[2];
        }
        if (i % 90 == 89)
            printf("    SH %d t=%2.0f s %6.1f m along, %5.1f km/h: offset %+6.2f m (left +), h %+.3f u1 %+.3f, wheel %+.2f of lock\n", lvl, (i + 1) / 90.0f,
                   s, phys_speed() * 3.6f, off, ap.sh_h, ap.sh_u1, phys_steer_fraction());
    }
    if (bad) printf("    NaN\n");
    set_aid("Steering Help", 0);
}

/* Brake Help (spec_aides 4): a full-throttle run from rest along the straight line (braking profile VBP), at level
   lvl: the speed at the profile's corner and the most brake given. */
static void t_bh(int lvl) {
    float zero[3] = {0, 0, 0}, pos[3], rot[9], bmax = 0, vc = -1;
    PhysInput in;
    int i, bad = 0;
    set_aid("Brake Help", lvl);
    set_aid("Throttle Control", 3);
    g_shift_mode = 3;
    place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    for (i = 0; i < 90 * 40; i++) {
        PhysAidProbe ap;
        PhysProbe p;
        float s;
        in.throttle = 1.0f;
        phys_probe(&p);
        in.steer = fmaxf(-1.0f, fminf(1.0f, -2.0f * (wrap_pi(a_yaw()) + 0.3f * p.local_rot[1])));
        phys_step(&in, 1 / 90.0f);
        if (a_nan()) bad = 1;
        phys_pose(pos, rot);
        phys_harness_aids(&ap);
        s = -pos[2];
        if (ap.bh_b > bmax) bmax = ap.bh_b;
        if (i % 90 == 89 && s < g_vbp[0] + 80)
            printf("    BH %d t=%2.0f s %6.1f m: %5.1f km/h (V_ref %5.1f km/h) brake %.2f throttle %.2f\n", lvl, (i + 1) / 90.0f, s, phys_speed() * 3.6f,
                   ap.bh_vref * 3.6f, ap.bh_b, ap.bh_t);
        if (vc < 0 && s >= g_vbp[0]) vc = phys_speed();
    }
    set_aid("Throttle Control", 0);
    printf("  BH %d: %.1f km/h at the corner (profile %.1f), most brake %.2f%s\n", lvl, vc * 3.6f, g_vbp[1] * 3.6f, bmax, bad ? "  NaN" : "");
    set_aid("Brake Help", 0);
}

/* Brake Help 2's guard of the road's edge: on the circle, the car held straight at v (m/s), throttle to hold it: V_r,
   the crossing distance t, the brake given and the speed every 0.25 s until it leaves the road (offset > LW + 3). */
static void t_guard(float v) {
    float zero[3] = {0, 0, 0}, pos[3], rot[9];
    PhysInput in;
    PhysLine l = {ln_get, ln_nearest};
    int i;
    set_aid("Brake Help", 0);
    g_shift_mode = 3;
    place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    a_runup(&in, v, 0);
    /* The circle starts where the car now is, heading -z as the car. */
    phys_pose(pos, rot);
    g_ln_o[0] = pos[0];
    g_ln_o[2] = pos[2];
    g_ln_kind = 1;
    g_ln_n = (int)(2.0f * 3.14159265f * g_ln_r / 4.0f);
    phys_set_line(&l);
    set_aid("Brake Help", 2);
    for (i = 0; i < 90 * 8; i++) {
        PhysAidProbe ap;
        PhysProbe p;
        float off, dx, dz;
        phys_probe(&p);
        in.throttle = 0.6f;
        in.brake = 0;
        in.steer = fmaxf(-1.0f, fminf(1.0f, -2.0f * (wrap_pi(a_yaw()) + 0.3f * p.local_rot[1])));
        phys_step(&in, 1 / 90.0f);
        if (a_nan()) printf("    NaN\n");
        phys_pose(pos, rot);
        phys_harness_aids(&ap);
        dx = pos[0] - (g_ln_o[0] - g_ln_r);
        dz = pos[2] - g_ln_o[2];
        off = sqrtf(dx * dx + dz * dz) - g_ln_r;
        if (i % 22 == 0)
            printf("    guard t=%.2f: %5.1f km/h, %+5.1f m out of the line, V_r %5.1f km/h (t %5.1f m), brake %.2f throttle %.2f\n", i / 90.0f,
                   phys_speed() * 3.6f, off, ap.guard_vr * 3.6f, ap.guard_t, ap.bh_b, ap.bh_t);
        if (off > g_ln_w + 3.0f || phys_speed() < 1.0f) break;
    }
    printf("  guard: %.1f km/h when %s\n", phys_speed() * 3.6f, phys_speed() < 1.0f ? "stopped" : "off the road");
    set_aid("Brake Help", 0);
}

/* Spin Recovery (spec_aides 6): the car at rest across the straight line (yaw a), engine idling in neutral: its heading
   every 0.25 s for 4 s, at levels 0 and 1. */
static void t_sr(float a) {
    int lvl;
    for (lvl = 0; lvl <= 1; lvl++) {
        float zero[3] = {0, 0, 0};
        PhysInput in;
        int i, bad = 0;
        set_aid("Spin Recovery", 0);
        g_shift_mode = 0;
        place(zero, a);
        set_aid("Spin Recovery", lvl);
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        printf("    SR %d:", lvl);
        for (i = 0; i < 90 * 4; i++) {
            PhysAidProbe ap;
            phys_step(&in, 1 / 90.0f);
            in.select_gear = PHYS_NO_GEAR;
            if (a_nan()) bad = 1;
            phys_harness_aids(&ap);
            if (i == 0) printf(" [torque %.0f N m]", ap.sr_tau);
            if (i % 30 == 29) printf(" %.0f", wrap_pi(a_yaw()) * 57.2958f);
        }
        printf(" deg%s\n", bad ? "  NaN" : "");
    }
    set_aid("Spin Recovery", 0);
}

/* Pitcrew Push (spec_aides 10): out of fuel in the pit lane, neutral, throttle 1: the speed at 1, 3, 6, 10 s. */
static void t_push(void) {
    float zero[3] = {0, 0, 0};
    PhysInput in;
    PhysAidCtx ctx;
    int i;
    float fuel;
    g_shift_mode = 0;
    place(zero, 0);
    fuel = phys_fuel();
    phys_set_fuel(0);
    phys_set_pit_lane(1);
    memset(&ctx, 0, sizeof(ctx));
    phys_set_aid_ctx(&ctx);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    phys_step(&in, 1 / 90.0f);
    in.throttle = getenv("PUSHGEAR") ? 1.0f : 0;
    in.select_gear = getenv("PUSHGEAR") ? PHYS_NO_GEAR : 0;
    phys_step(&in, 1 / 90.0f);
    in.throttle = 1.0f;
    in.select_gear = PHYS_NO_GEAR;
    printf("  push (%s):", getenv("PUSHGEAR") ? "first gear" : "neutral");
    for (i = 0; i < 900; i++) {
        PhysAidProbe ap;
        phys_step(&in, 1 / 90.0f);
        phys_harness_aids(&ap);
        if (i == 89 || i == 269 || i == 539 || i == 899) printf(" %.2f m/s (push %.0f N)", phys_speed(), ap.push);
    }
    phys_set_fuel(fuel);
    printf("\n");
    phys_set_pit_lane(0);
}

/* Auto Reverse (spec_aides 8), Shift Mode 3 and the key at 1: at rest in neutral the brake held (reverse after 1 s),
   then the brake pedal at 0.5 drives backwards for 3 s, then the throttle pedal (the brake in reverse) held: stop, back
   to neutral after 1 s, and first with the throttle. */
static void t_rev(void) {
    float zero[3] = {0, 0, 0};
    PhysInput in;
    int i, last = 99;
    set_key("Auto Reverse", "1");
    g_shift_mode = 3;
    place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = 0;
    for (i = 0; i < 90 * 12; i++) {
        PhysAidProbe ap;
        float t = i / 90.0f;
        in.brake = t < 2.0f ? 1.0f : t < 5.0f ? 0.5f : 0;
        in.throttle = t < 5.0f ? 0 : t < 8.5f ? 1.0f : 0.6f;
        phys_step(&in, 1 / 90.0f);
        in.select_gear = PHYS_NO_GEAR;
        phys_harness_aids(&ap);
        if (phys_gear() != last || i % 45 == 0) {
            PhysProbe p;
            phys_probe(&p);
            printf("    rev t=%5.2f gear %+d (engaged %+d) speed %+5.2f m/s (forward +) integral %.2f\n", t, phys_gear(), p.gear, -p.local_vel[2], ap.rev_t);
            last = phys_gear();
        }
    }
    set_key("Auto Reverse", "0");
}

/* Repeat Shifts (spec_aides 9.1): Shift Mode 0 at speed in second, up at t and t + dt: the gear after. */
static void t_repeat(int n, float dt) {
    float zero[3] = {0, 0, 0};
    PhysInput in;
    char v[8];
    int i, at = -1;
    snprintf(v, sizeof(v), "%d", n);
    set_key("Repeat Shifts", v);
    g_shift_mode = 0;
    place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    in.throttle = 1.0f;
    for (i = 0; i < 270; i++) phys_step(&in, 1 / 90.0f);
    for (i = 0; i < 360; i++) {
        in.shift = (i == 0 || i == (int)(dt * 90.0f + 0.5f)) ? 1 : 0;
        if (in.shift && at < 0) at = phys_gear();
        phys_step(&in, 1 / 90.0f);
    }
    printf("  Repeat Shifts %d, two upshifts %.3f s apart from gear %d: gear %d\n", n, dt, at, phys_gear());
    set_key("Repeat Shifts", "0");
}

/* Auto Shift Override Time (spec_aides 9.2): Shift Mode 3 at full throttle; dt after the first automatic upshift a
   manual upshift: kept or dropped. */
static void t_override(float dt) {
    float zero[3] = {0, 0, 0};
    PhysInput in;
    int i, g0, t_up = -1, sent = 0, before = 0;
    g_shift_mode = 3;
    place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    in.throttle = 1.0f;
    g0 = phys_gear();
    set_aid("Throttle Control", 3);
    for (i = 0; i < 90 * 20; i++) {
        PhysProbe p;
        phys_probe(&p);
        in.steer = fmaxf(-1.0f, fminf(1.0f, -2.0f * (wrap_pi(a_yaw()) + 0.3f * p.local_rot[1])));
        in.shift = 0;
        if (t_up >= 0 && !sent && i >= t_up + (int)(dt * 90.0f + 0.5f)) {
            in.shift = 1;
            sent = 1;
            before = phys_gear();
        }
        phys_step(&in, 1 / 90.0f);
        if (getenv("OVTRACE") && i % 9 == 0) printf("      t=%.2f gear %d rpm %.0f v %.1f\n", i / 90.0f, phys_gear(), phys_rpm(), phys_speed() * 3.6f);
        if (t_up < 0 && phys_gear() > g0 && phys_gear() >= 2) t_up = i;
        if (sent && i > t_up + (int)(dt * 90.0f + 0.5f) + 2) break;
    }
    set_aid("Throttle Control", 0);
    printf("  Auto Shift Override Time 0.55 s: manual upshift %.2f s after the automatic one, gear %d -> %d (%s)\n", dt, before, phys_gear(),
           phys_gear() > before ? "kept" : "dropped");
}

/* Autopit (spec_aides 7): in the pit lane on the straight line, Autopit on, a stop under way (state 2) at a stall SX m
   aside at SZ m, the lane's limit 60 km/h: the car drives itself; every second its place and speed, then where it
   stopped against the stall. A car parked in the lane at RIVAL metres (optional) to test the traffic rule. */
static void t_autopit(void) {
    float zero[3] = {0, 0, 0}, pos[3], rot[9], sx = getenv("SX") ? (float)atof(getenv("SX")) : -3.0f,
          sz = getenv("SZ") ? (float)atof(getenv("SZ")) : 150.0f;
    PhysInput in;
    PhysAidCtx ctx;
    PhysRival rv;
    int i, missed = 0;
    set_aid("Autopit", 1);
    g_shift_mode = 0;
    place(zero, 0);
    phys_set_pit_lane(1);
    phys_speed_limiter(0, 60.0f / 3.6f);
    memset(&ctx, 0, sizeof(ctx));
    ctx.pit_state = 2;
    ctx.stall_ok = 1;
    ctx.stall[0] = sx;
    ctx.stall[2] = -sz;
    ctx.stall_dir[2] = -1.0f;
    ctx.garage_ok = 1;
    ctx.garage[0] = -30.0f;
    ctx.garage[2] = -sz;
    ctx.garage_depth = 5.0f;
    phys_set_aid_ctx(&ctx);
    if (getenv("RIVAL")) {
        memset(&rv, 0, sizeof(rv));
        rv.rot[0] = rv.rot[4] = rv.rot[8] = 1.0f;
        rv.pos[2] = -(float)atof(getenv("RIVAL"));
        phys_set_rivals(&rv, 1);
    }
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    for (i = 0; i < 90 * 40; i++) {
        PhysAidProbe ap;
        phys_step(&in, 1 / 90.0f);
        phys_pose(pos, rot);
        phys_harness_aids(&ap);
        missed |= phys_take_stall_missed();
        if (i % 90 == 89)
            printf("    autopit t=%2.0f: x %+6.2f z %7.2f, %5.1f km/h gear %d %5.0f rpm, brake %.2f throttle %.2f u1 %+.3f\n", (i + 1) / 90.0f, pos[0],
                   pos[2], phys_speed() * 3.6f, phys_gear(), phys_rpm(), ap.bh_b, ap.bh_t, ap.sh_u1);
        if (i > 90 * 3 && phys_speed() < 0.05f) break;
    }
    {
        float q[2], ref[3];
        phys_aiw_q(-2.2f, q);
        ref[0] = pos[0] + q[0] * rot[0] + q[1] * rot[6];
        ref[2] = pos[2] + q[0] * rot[2] + q[1] * rot[8];
        printf("  Autopit: stopped %s, the car's origin %.2f m before the stall along it, %.2f m aside (stall missed %d)\n", phys_speed() < 0.05f ? "yes" : "no",
               ctx.stall[2] - pos[2] > 0 ? -(ctx.stall[2] - pos[2]) : pos[2] - ctx.stall[2], pos[0] - sx, missed);
        (void)ref;
    }
    phys_set_rivals(0, 0);
    phys_set_pit_lane(0);
    memset(&ctx, 0, sizeof(ctx));
    phys_set_aid_ctx(&ctx);
    set_aid("Autopit", 0);
}

/* Hold Clutch On Start (spec_aides 9.4): Shift Mode 3, full throttle at rest with the start hold for 3 s, then
   released: speed and rpm. */
static void t_hold(void) {
    float zero[3] = {0, 0, 0};
    PhysInput in;
    PhysAidCtx ctx;
    int i;
    g_shift_mode = 3;
    place(zero, 0);
    memset(&ctx, 0, sizeof(ctx));
    ctx.start_hold = 1;
    phys_set_aid_ctx(&ctx);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    in.throttle = 1.0f;
    for (i = 0; i < 90 * 6; i++) {
        if (i == 270) {
            ctx.start_hold = 0;
            phys_set_aid_ctx(&ctx);
        }
        phys_step(&in, 1 / 90.0f);
        if (i % 45 == 44) printf("    hold t=%.1f %s: %5.1f km/h, %5.0f rpm, gear %d\n", (i + 1) / 90.0f, i < 270 ? "held" : "free", phys_speed() * 3.6f, phys_rpm(),
                                 phys_gear());
    }
}

/* Effective levels (spec_aides 1.2) and the weight they add, after one call with the AID_ levels of the environment. */
static void t_levels(void) {
    static const char *const names[PHYS_AIDS] = {"TC", "ABS", "Stability", "Shift", "Clutch", "Invulnerable", "Opposite", "Steering", "Braking",
                                                 "Spin", "Autopit", "Lift", "Blip"};
    float zero[3] = {0, 0, 0};
    PhysInput in;
    int a;
    place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    phys_step(&in, 1 / 90.0f);
    printf("  levels:");
    for (a = 0; a < PHYS_AIDS; a++) printf(" %s %d", names[a], phys_aid_level(a));
    printf("\n");
}

static int aids_main(const char *veh, int argc, char **argv) {
    int k;
    if (!phys_load(veh)) {
        printf("load failed: %s\n", phys_status());
        return 1;
    }
    printf("%s\n", phys_status());
    for (k = 0; k < argc; k++) {
        const char *t = argv[k];
        if (strcmp(t, "abs") == 0) {
            float v = getenv("V0") ? (float)atof(getenv("V0")) : 120.0f;
            printf("ABS, straight from %.0f km/h\n", v);
            t_abs(v, 0);
        } else if (strcmp(t, "abscurve") == 0) {
            float v = getenv("V0") ? (float)atof(getenv("V0")) : 100.0f, u = getenv("U") ? (float)atof(getenv("U")) : 0.25f;
            printf("ABS, in a turn from %.0f km/h, steer %.2f\n", v, u);
            t_abs(v, u);
        } else if (strcmp(t, "tc") == 0) {
            printf("Traction control, full throttle in first\n");
            t_tc();
        } else if (strcmp(t, "sc") == 0) {
            float v = getenv("V0") ? (float)atof(getenv("V0")) : 100.0f, u = getenv("U") ? (float)atof(getenv("U")) : 0.5f,
                  thr = getenv("THR") ? (float)atof(getenv("THR")) : 1.0f;
            printf("Stability Control, steer step %.2f at %.0f km/h, throttle %.2f\n", u, v, thr);
            t_sc(v, u, thr);
        } else if (strcmp(t, "sh") == 0) {
            int lvl = getenv("LVL") ? atoi(getenv("LVL")) : 3;
            ln_setup();
            printf("Steering Help %d, line %d, from %.1f m aside, %.0f km/h, driver %.2f\n", lvl, g_ln_kind,
                   getenv("X0") ? (float)atof(getenv("X0")) : 3.0f, getenv("V0") ? (float)atof(getenv("V0")) : 50.0f,
                   getenv("U") ? (float)atof(getenv("U")) : 0.0f);
            t_sh(lvl, getenv("X0") ? (float)atof(getenv("X0")) : 3.0f, (getenv("V0") ? (float)atof(getenv("V0")) : 50.0f) / 3.6f,
                 getenv("U") ? (float)atof(getenv("U")) : 0.0f);
            phys_set_line(0);
        } else if (strcmp(t, "bh") == 0) {
            int lvl;
            ln_setup();
            printf("Brake Help, braking profile %s\n", getenv("VBP") ? getenv("VBP") : "(none)");
            for (lvl = 0; lvl <= 2; lvl++) t_bh(lvl);
            phys_set_line(0);
        } else if (strcmp(t, "guard") == 0) {
            float v = getenv("V0") ? (float)atof(getenv("V0")) : 90.0f;
            ln_setup();
            printf("Brake Help 2, the road's edge, circle of %.0f m, held straight at %.0f km/h\n", g_ln_r, v);
            t_guard(v / 3.6f);
            phys_set_line(0);
        } else if (strcmp(t, "sr") == 0) {
            float a = getenv("YAW") ? (float)atof(getenv("YAW")) : 1.5708f;
            ln_setup();
            printf("Spin Recovery, at rest %.0f deg across the line\n", a * 57.2958f);
            t_sr(a);
            phys_set_line(0);
        } else if (strcmp(t, "push") == 0) {
            printf("Pitcrew Push\n");
            t_push();
        } else if (strcmp(t, "rev") == 0) {
            printf("Auto Reverse\n");
            t_rev();
        } else if (strcmp(t, "repeat") == 0) {
            t_repeat(0, 0.1f);
            t_repeat(2, 0.1f);
            t_repeat(2, 0.2f);
            t_repeat(4, 0.2f);
        } else if (strcmp(t, "override") == 0) {
            t_override(0.3f);
            t_override(0.7f);
        } else if (strcmp(t, "autopit") == 0) {
            ln_setup();
            printf("Autopit\n");
            t_autopit();
            phys_set_line(0);
        } else if (strcmp(t, "hold") == 0) {
            printf("Hold Clutch On Start\n");
            t_hold();
        } else if (strcmp(t, "levels") == 0) {
            t_levels();
        }
    }
    return 0;
}


/* ---- weather (spec_annexes_physique 6, weather.c): weather [veh] ----
   The harness's weather is frozen (air 20, track 21.5, dry: harness_dry, at the start of every mode, and again for wall
   and the tyre tests). The weather mode runs weather.c as race.c does (frames of 1/60 s on a double session clock) and
   the physics' wet laws, against the control values of spec 6.10. */
static void wx_push(void) {
    WeatherState w;
    PhysWeather p;
    weather_state(&w);
    p.air = w.air;
    p.track = w.track;
    p.rain = w.rain;
    p.wet_on = w.wet_on;
    p.wet_off = w.wet_off;
    memcpy(p.lat, w.lat, sizeof(p.lat));
    phys_set_weather(&p);
}

static void harness_dry(void) {
    weather_fixed(20.0f, 21.5f, 0, 0, 0);
    wx_push();
}

static double g_wx_clock;

/* Frames of 1/60 s up to the session time t (the clock of race.c, a double as the game's), N vehicles. */
static void wx_run(float t, int cars) {
    while (g_wx_clock < t - 1.0e-4f) {
        g_wx_clock += 1.0f / 60.0f;
        weather_frame(1.0f / 60.0f, g_wx_clock, cars);
    }
}

static void wx_setup(int mode, double start, float scale, const WeatherBlock *b) {
    WeatherSetup su;
    memset(&su, 0, sizeof(su));
    su.mode = mode;
    su.start = start;
    su.scale = weather_scale_of(scale);
    if (b) {
        su.have_block = 1;
        su.block = *b;
    }
    weather_restart(&su);
    g_wx_clock = 0;
}

static void wx_line(const char *tag) {
    WeatherState w;
    double h = weather_day_seconds();
    weather_state(&w);
    printf("  %-26s %02d:%02d:%02d  air %6.2f  track %6.2f  c %.2f clouds %.2f rain %.2f  w_on %.4f w_off %.4f\n", tag, (int)(h / 3600),
           (int)(h / 60) % 60, (int)h % 60, w.air, w.track, w.cond, w.clouds, w.rain, w.wet_on, w.wet_off);
}

/* The straight line of LINE=0 with an O(1) nearest point (the game walks from the last one), for the cost. */
static int ln_nearest_fast(const float p[3], int hint) {
    int i = (int)floorf((40.0f - p[2]) / 4.0f + 0.5f);
    (void)hint;
    return i < 0 ? 0 : i >= g_ln_n ? g_ln_n - 1 : i;
}

static double wx_cost(int wet, float secs) {
    float zero[3] = {0, 0, 0};
    PhysInput in;
    double t0, us;
    int i, n = (int)(secs * 60);
    if (wet) {
        weather_fixed(20.0f, 21.5f, 0, 0.2f, 0.6f);
    } else {
        weather_fixed(20.0f, 21.5f, 0, 0, 0);
    }
    wx_push();
    g_shift_mode = 1;
    place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    t0 = harness_us();
    for (i = 0; i < n; i++) {
        in.throttle = 0.6f;
        in.steer = 0.25f * sinf(i / 60.0f * 0.7f);
        wx_push();
        phys_step(&in, 1 / 60.0f);
    }
    us = (harness_us() - t0) / n;
    printf("  %s: %.2f us per call of 1/60 s (%d calls, v %.1f km/h at the end)\n", wet ? "w_on 0.2, w_off 0.6, the table read" : "dry", us, n,
           phys_speed() * 3.6f);
    return us;
}

static int weather_main(int argc, char **argv) {
    static const float mins_s1[4] = {2, 4, 8, 10}, mins_s5[3] = {2, 8, 10};
    const double h14 = 14.0 * 3600.0;
    WeatherBlock b;
    float o[11], mu0;
    int k, m;
    if (argc >= 1 && !phys_load(argv[0])) {
        printf("load failed: %s\n", phys_status());
        return 1;
    }
    printf("start times: RaceStart \"14:00\" -> %.0f s, PLR 840 min -> %.0f s; scales: 5 -> %.2f, 18 -> %.2f, 2.9 -> %.2f, 70 -> %.2f, -1 -> %.2f\n",
           weather_clock_of("14:00"), 840.0 * 60.0, weather_scale_of(5), weather_scale_of(18), weather_scale_of(2.9f), weather_scale_of(70),
           weather_scale_of(-1));

    printf("Mode 0 (Sunny), 14:00 (spec: air 26.88, sigma 0.9989, target 32.57 + 0.1 N = 33.77 with 12, track at the start 25.76)\n");
    wx_setup(0, h14, 1, 0);
    wx_line("start (30 x 10 s, 1 car)");
    weather_frame(600.0f, 0.0, 12);
    wx_line("target, N 12 (dt_m >= 500)");
    weather_frame(600.0f, 0.0, 0);
    wx_line("target, N 0");
    printf("  scale 1, N 12 (spec: track 27.47 / 28.81 / 30.69 / 31.34 at 2 / 4 / 8 / 10 min; air 26.81 at 10 min)\n");
    wx_setup(0, h14, 1, 0);
    for (k = 0; k < 4; k++) {
        char tag[32];
        wx_run(mins_s1[k] * 60.0f, 12);
        snprintf(tag, sizeof(tag), "%.0f min", mins_s1[k]);
        wx_line(tag);
    }
    printf("  scale 5, N 12 (spec: track 31.35 / 33.46 / 33.40 at 2 / 8 / 10 min; air 26.45 at 10 min, 14:50)\n");
    wx_setup(0, h14, 5, 0);
    for (k = 0; k < 3; k++) {
        char tag[32];
        wx_run(mins_s5[k] * 60.0f, 12);
        snprintf(tag, sizeof(tag), "%.0f min", mins_s5[k]);
        wx_line(tag);
    }
    printf("  air at 9:00 and 11:00 (spec: 23.37, 25.90)\n");
    wx_setup(0, 9.0 * 3600.0, 1, 0);
    wx_line("9:00 start");
    wx_setup(0, 11.0 * 3600.0, 1, 0);
    wx_line("11:00 start");

    printf("Modes 1 to 3, 14:00 (spec: c 0.65 clouds 1 rain 0; 0.82 rain 0.40; 0.94 rain 0.80; w_on = w_off = h)\n");
    for (m = 1; m <= 3; m++) {
        char tag[32];
        wx_setup(m, h14, 1, 0);
        snprintf(tag, sizeof(tag), "mode %d start", m);
        wx_line(tag);
        wx_run(600.0f, 12);
        snprintf(tag, sizeof(tag), "mode %d, 10 min, N 12", m);
        wx_line(tag);
    }
    printf("Modes 4 and 5 without a block: Sunny\n");
    wx_setup(4, h14, 1, 0);
    wx_line("mode 4");
    wx_setup(5, h14, 1, 0);
    wx_line("mode 5, no block");

    printf("Mode 5, Orchard Lake's Race block (Conditions = Nice -> %.2f, TrackWetness = Dry -> %.2f, 28, 32), 14:00\n",
           weather_conditions_of("Nice"), weather_wetness_of("Dry"));
    memset(&b, 0, sizeof(b));
    b.cond = weather_conditions_of("Nice");
    b.wet_on = b.wet_off = weather_wetness_of("Dry");
    b.air = 28.0f;
    b.track = 32.0f;
    wx_setup(5, h14, 1, &b);
    wx_line("start");
    wx_run(600.0f, 12);
    wx_line("10 min, N 12");
    printf("  names: Best %.2f Clear %.2f Overcast %.2f Drizzle %.2f Rain %.2f Monsoon %.2f \"50\" %.2f; Damp %.2f Wet %.2f Soaked %.2f "
           "Monsoon %.2f \"40\" %.2f\n", weather_conditions_of("Best"), weather_conditions_of("Clear"), weather_conditions_of("Overcast"),
           weather_conditions_of("Drizzle"), weather_conditions_of("Rain"), weather_conditions_of("Monsoon"), weather_conditions_of("50"),
           weather_wetness_of("Damp"), weather_wetness_of("Wet"), weather_wetness_of("Soaked"), weather_wetness_of("Monsoon"),
           weather_wetness_of("40"));
    printf("  steps: start Nice 20 C, Minute 10 Rain 15 C, Minute 20 Clear 18 C\n");
    memset(&b, 0, sizeof(b));
    b.cond = 0.30f;
    b.air = 20.0f;
    b.track = 21.5f;
    b.nsteps = 2;
    b.step[0].t = 600.0f;
    b.step[0].cond = 0.85f;
    b.step[0].air = 15.0f;
    b.step[1].t = 1200.0f;
    b.step[1].cond = 0.60f;
    b.step[1].air = 18.0f;
    wx_setup(5, h14, 1, &b);
    for (k = 1; k <= 5; k++) {
        char tag[32];
        wx_run(k * 300.0f, 12);
        snprintf(tag, sizeof(tag), "%d min", k * 5);
        wx_line(tag);
    }

    printf("Drying, the rain stopped (spec: 12 cars, track 30 C: -0.667 / h on the path, -0.167 off; 1 car, 20 C: -0.167 and -0.125)\n");
    for (k = 0; k < 2; k++) {
        int cars = k ? 1 : 12;
        float t_track = k ? 20.0f : 30.0f, w0[2], w1[2], tr0, tr1;
        WeatherState s;
        memset(&b, 0, sizeof(b));
        b.cond = 0.30f;
        b.wet_on = b.wet_off = 0.5f;
        /* The air that holds the track near its value at 14:00 (target = air + 4.2955 + 0.1 N). */
        b.air = t_track - 4.2955f - 0.1f * (cars - 1);
        b.track = t_track;
        wx_setup(5, h14, 1, &b);
        weather_state(&s);
        w0[0] = s.wet_on;
        w0[1] = s.wet_off;
        tr0 = s.track;
        wx_run(600.0f, cars);
        weather_state(&s);
        w1[0] = s.wet_on;
        w1[1] = s.wet_off;
        tr1 = s.track;
        printf("  %2d car(s), track %.2f -> %.2f C over 10 min: w_on %.4f -> %.4f (%.3f / h), w_off %.4f -> %.4f (%.3f / h)\n", cars, tr0, tr1,
               w0[0], w1[0], (w1[0] - w0[0]) * 6.0f, w0[1], w1[1], (w1[1] - w0[1]) * 6.0f);
    }

    printf("Lateral table, w_on 0.2, w_off 0.6 (spec: 0.22 on the line, 0.20 at 0.75 m, 0.30 at 1.75, 0.40 at 2.25, 0.60 past 3.75)\n");
    weather_fixed(20.0f, 21.5f, 0, 0.2f, 0.6f);
    wx_push();
    {
        static const float ds[8] = {0, 0.5f, 0.75f, 1.0f, 1.75f, 2.25f, 3.75f, 6.0f};
        printf("  d (m):   ");
        for (k = 0; k < 8; k++) printf("  %5.2f", ds[k]);
        printf("\n  weather: ");
        for (k = 0; k < 8; k++) printf("  %5.3f", weather_wet_at(ds[k]));
        printf("\n  physics: ");
        for (k = 0; k < 8; k++) printf("  %5.3f", phys_harness_wet_lookup(ds[k]));
        printf("\n");
    }
    {
        /* The player's car on the straight line (along -z through x = 0), its CG x metres aside: the four wheels' wetness
           after one step. */
        static const float xs[4] = {0, 0.5f, 1.0f, 2.0f};
        PhysLine l = {ln_get, ln_nearest_fast};
        PhysInput in;
        float wv[4];
        g_ln_kind = 0;
        g_ln_n = 600;
        g_ln_w = 5.0f;
        g_ln_vb = -1.0f;
        g_vbp[0] = -1;
        g_ln_o[0] = g_ln_o[1] = g_ln_o[2] = 0;
        phys_set_line(&l);
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        for (k = 0; k < 4; k++) {
            float pos[3] = {xs[k], 0, 0};
            phys_place(pos, 0);
            phys_step(&in, 1 / 90.0f);
            phys_harness_wheel_wet(wv);
            printf("  car %.1f m aside: wheels LF %.4f RF %.4f LR %.4f RR %.4f\n", xs[k], wv[0], wv[1], wv[2], wv[3]);
        }
        {
            /* A wet line 1 m to the right of wp_pos (perp is -x here): the car on it sees what it saw centred on the
               line above, the car on wp_pos what it saw 1 m aside. */
            float pos[3] = {-1.0f, 0, 0};
            g_ln_wet = 1.0f;
            phys_set_line(&l);
            phys_place(pos, 0);
            phys_step(&in, 1 / 90.0f);
            phys_harness_wheel_wet(wv);
            printf("  wet line at +1 m, car on it: wheels LF %.4f RF %.4f LR %.4f RR %.4f\n", wv[0], wv[1], wv[2], wv[3]);
            pos[0] = 0;
            phys_place(pos, 0);
            phys_step(&in, 1 / 90.0f);
            phys_harness_wheel_wet(wv);
            printf("  wet line at +1 m, car on wp_pos: wheels LF %.4f RF %.4f LR %.4f RR %.4f\n", wv[0], wv[1], wv[2], wv[3]);
            g_ln_wet = 0;
            phys_set_line(&l);
        }
        weather_fixed(20.0f, 21.5f, 0, 0.4f, 0.4f);
        wx_push();
        phys_step(&in, 1 / 90.0f);
        phys_harness_wheel_wet(wv);
        printf("  w_on = w_off = 0.4: wheels %.4f %.4f %.4f %.4f (no lookup)\n", wv[0], wv[1], wv[2], wv[3]);
        phys_set_line(0);
    }

    printf("Wet grip, road DRY 1.00 WET 0.80, tyre DryLatLong 1.37 WetLatLong 1.05 (spec: x 0.895 / 0.834 / 0.795 / 0.683)\n");
    harness_dry();
    phys_harness_tyre_grip(1.37f, 1.05f);
    phys_harness_set_wet(0, 0);
    phys_harness_tyre_force(0, 0, 0.0001f, 2500, 20, 20, 0, 1, 1, o);
    mu0 = o[6];
    {
        static const float ws[5] = {0, 0.25f, 0.40f, 0.50f, 0.80f};
        for (k = 0; k < 5; k++) {
            float mus = phys_harness_ground_grip(1.0f, 0.8f, ws[k]);
            phys_harness_set_wet(0, ws[k]);
            phys_harness_tyre_force(0, 0, 0.0001f, 2500, 20, 20, 0, 1, 1, o);
            printf("  w %.2f: mu_s %.3f  tyre %.3f (x %.3f)  product x %.3f\n", ws[k], mus, 1.37f * o[6] / mu0, o[6] / mu0, mus * o[6] / mu0);
        }
        phys_harness_set_wet(0, 0);
    }
    printf("Brake Help's wet factor: rho %.4f (1.05 / 1.37); V_ref 30 m/s on the line\n", phys_harness_wet_ratio());
    {
        PhysLine l = {ln_get, ln_nearest_fast};
        PhysInput in;
        PhysAidProbe ap;
        static const float wm[3] = {0, 0.4f, 1.0f};
        float zero[3] = {0, 0, 0};
        g_ln_vb = 30.0f;
        phys_set_line(&l);
        set_aid("Brake Help", 1);
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        for (k = 0; k < 3; k++) {
            weather_fixed(20.0f, 21.5f, 0, wm[k], wm[k]);
            wx_push();
            phys_place(zero, 0);
            phys_step(&in, 1 / 90.0f);
            phys_harness_aids(&ap);
            printf("  wetness %.1f: V_ref %.3f m/s (x %.4f)\n", wm[k], ap.bh_vref, ap.bh_vref / 30.0f);
        }
        set_aid("Brake Help", 0);
        g_ln_vb = -1.0f;
        phys_set_line(0);
    }
    printf("Tyre heat exchanges x (1 + h + w): wheel 0, 2500 N, 30 m/s, 1500 s, air 20, track 21.5\n");
    {
        float bd[10];
        harness_dry();
        phys_harness_set_wet(0, 0);
        phys_harness_tyre_balance(0, 2500, 30, 0, 1, 1500, 20, 21.5f, bd);
        printf("  dry:                  zones %.1f / %.1f / %.1f  carcass %.1f  P %.1f\n", bd[0], bd[1], bd[2], bd[3], bd[4]);
        weather_fixed(20.0f, 21.5f, 0.4f, 0.4f, 0.4f);
        wx_push();
        phys_harness_set_wet(0, 0.4f);
        phys_harness_tyre_balance(0, 2500, 30, 0, 1, 1500, 20, 21.5f, bd);
        printf("  rain 0.4, wet 0.4:    zones %.1f / %.1f / %.1f  carcass %.1f  P %.1f\n", bd[0], bd[1], bd[2], bd[3], bd[4]);
        phys_harness_set_wet(0, 0);
    }
    printf("Cost of the player's step (60 s at 1/60 s, the line's nearest point O(1) as the game's walk)\n");
    {
        PhysLine l = {ln_get, ln_nearest_fast};
        double d0, d1;
        g_ln_vb = -1.0f;
        phys_set_line(&l);
        d0 = wx_cost(0, 60.0f);
        d1 = wx_cost(1, 60.0f);
        printf("  difference %+.2f us per call\n", d1 - d0);
        {
            /* The table read alone: once per evaluation, 12 evaluations per call (6 steps at their middle and end). */
            int n = 1000000;
            double t0;
            weather_fixed(20.0f, 21.5f, 0, 0.2f, 0.6f);
            wx_push();
            t0 = harness_us();
            phys_harness_wet_bench(n);
            d1 = (harness_us() - t0) / n;
            weather_fixed(20.0f, 21.5f, 0, 0.4f, 0.4f);
            wx_push();
            t0 = harness_us();
            phys_harness_wet_bench(n);
            d0 = (harness_us() - t0) / n;
            printf("  wheel_wetness alone: %.4f us (w_on != w_off), %.4f us (w_on = w_off) per evaluation\n", d1, d0);
        }
        phys_set_line(0);
    }
    {
        /* weather.c's own frame: 10 minutes of frames. */
        double t0;
        int n = 36000;
        wx_setup(0, h14, 5, 0);
        t0 = harness_us();
        wx_run(600.0f, 13);
        printf("  weather_frame: %.3f us per frame (%d frames, one update a second)\n", (harness_us() - t0) / n, n);
    }
    harness_dry();
    return 0;
}

/* ---------- inventory of the installed vehicles ----------
   inv [vehicles dir]: every VEH under the folder (GameData/Vehicles by default) is read as the player's car, as the game
   does at the arrival on a track: HDV with its upgrade lines, engine, gears, TBC, PM, multibody, settings and garage
   object. Then it is put on the harness's flat ground and left INV_SECS (3) s at rest, brakes on, at 1/90 s calls.
   One line per VEH: OK, REPLI (read, with notes), REFUS (refused), NAN, INSTABLE (moving, sinking or tilted at the
   end of the rest), its mod, its path, the multibody's shape, the rest, the notes. Then the counts by status, by cause
   and by mod. INV_START / INV_COUNT take a slice of the sorted list, INV_GREP a substring of the paths, INV_REST=0
   skips the rest. With MBCHECK=1 the vector form is checked against the older one at every solve of every car. */
#ifndef BASE_SRC
#include <strings.h>
#include <sys/stat.h>
void phys_harness_mb_shape(int out[7]);
void phys_harness_vcheck(unsigned *checked, unsigned *bad);
const char *phys_load_notes(void);

static char **g_inv;
static int g_inv_n, g_inv_cap;

/* Every VEH under the folder in the game's scan order (vehrefs.c: sub-folders first, then files, NTFS order). */
static void inv_visit(void *ctx, const char *path, const char *name, const FsStamp *st) {
    size_t l = strlen(name);
    (void)ctx;
    (void)st;
    if (l > 4 && strcasecmp(name + l - 4, ".veh") == 0) {
        if (g_inv_n == g_inv_cap) {
            g_inv_cap = g_inv_cap ? 2 * g_inv_cap : 1024;
            g_inv = realloc(g_inv, sizeof(char *) * (size_t)g_inv_cap);
        }
        g_inv[g_inv_n++] = strdup(path);
    }
}

/* A key of a VEH as the catalogue reads it (content.c read_keys): "Key[ ]=[ ]value" at a line start, the first line
   wins, a quoted value up to its quote, else up to // or the line end, trailing blanks off. */
static void inv_veh_key(const char *text, const char *key, char *out, size_t cap) {
    const char *p = text;
    size_t kl = strlen(key);
    out[0] = 0;
    while (*p) {
        const char *s = p, *v;
        size_t n = 0;
        while (*s == ' ' || *s == '\t') s++;
        if (strncasecmp(s, key, kl) == 0) {
            v = s + kl;
            while (*v == ' ' || *v == '\t') v++;
            if (*v == '=') {
                v++;
                while (*v == ' ' || *v == '\t') v++;
                if (*v == '"') {
                    v++;
                    while (v[n] && v[n] != '"' && v[n] != '\n') n++;
                } else {
                    while (v[n] && v[n] != '\n' && v[n] != '\r' && !(v[n] == '/' && v[n + 1] == '/')) n++;
                    while (n > 0 && (v[n - 1] == ' ' || v[n - 1] == '\t')) n--;
                }
                if (n >= cap) n = cap - 1;
                memcpy(out, v, n);
                out[n] = 0;
                return;
            }
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
}

/* INV_CLASS: a class the VEH's Classes must hold (the rFm's "OR:" filter of one class), as words without case. */
static int inv_class_ok(const char *classes, const char *want) {
    char buf[256], *tok, *save = 0;
    if (!want || !want[0]) return 1;
    snprintf(buf, sizeof(buf), "%s", classes);
    for (tok = strtok_r(buf, " ,\t", &save); tok; tok = strtok_r(0, " ,\t", &save)) {
        if (strcasecmp(tok, want) == 0) return 1;
    }
    return 0;
}

#define INV_KEYS 512
typedef struct InvCount {
    char key[160];
    int n[6]; /* OK, REPLI, REFUS, NAN, INSTABLE, ECARTE */
    int total;
} InvCount;
static InvCount g_inv_cause[INV_KEYS], g_inv_mod[INV_KEYS], g_inv_cm[INV_KEYS * 2];
static int g_inv_ncause, g_inv_nmod, g_inv_ncm;

static void inv_count(InvCount *t, int *nt, int cap, const char *key, int status) {
    int i;
    for (i = 0; i < *nt; i++) {
        if (strcmp(t[i].key, key) == 0) break;
    }
    if (i == *nt) {
        if (*nt >= cap) return;
        memset(&t[i], 0, sizeof(t[i]));
        snprintf(t[i].key, sizeof(t[i].key), "%s", key);
        (*nt)++;
    }
    t[i].n[status]++;
    t[i].total++;
}

static int inv_by_total(const void *a, const void *b) {
    const InvCount *x = a, *y = b;
    return x->total != y->total ? y->total - x->total : strcmp(x->key, y->key);
}

static int inv_main(int argc, char **argv) {
    static const char *const st_name[6] = {"OK", "FALLBACK", "REFUSED", "NAN", "UNSTABLE", "LEFT_OUT"};
    const char *root = argc >= 1 ? argv[0] : vehicles_dir();
    int start = getenv("INV_START") ? atoi(getenv("INV_START")) : 0, count = getenv("INV_COUNT") ? atoi(getenv("INV_COUNT")) : 1 << 30;
    int rest = !getenv("INV_REST") || atoi(getenv("INV_REST")) != 0, i, k, totals[6] = {0, 0, 0, 0, 0, 0};
    int listed = 0, passed = 0, accepted = 0, n_acc = 0;
    float secs = getenv("INV_SECS") ? (float)atof(getenv("INV_SECS")) : 3.0f;
    unsigned vchk = 0, vbad = 0;
    size_t rl = strlen(root);
    char **acc_names;
    /* The folder is the mod's VehiclesDir: the scan, the references' floor and the TBC registry (spec_shared 1.1). */
    harness_mod(root);
    vref_walk(root, inv_visit, 0);
    acc_names = calloc((size_t)g_inv_n + 1, sizeof(char *));
    printf("inventory: %d VEH under %s (game order), %d TBC in the registry\n", g_inv_n, root, vref_tbc_count());
    vref_scan_begin();
    for (i = start; i < g_inv_n && i < start + count; i++) {
        const char *path = g_inv[i], *rel = path + (strncmp(path, root, rl) == 0 ? rl + 1 : 0);
        char notes[700], status[160], mod[96], rests[160] = "", *tok, *save = 0;
        float zero[3] = {0, 0, 0}, pos[3], rot[9], y_mid = 0, vmax = 0;
        int ok, st, shape[7], finite = 1;
        const char *base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
        if (getenv("INV_GREP") && !strstr(path, getenv("INV_GREP"))) continue;
        /* the mod: the first folder under the root, and the second one for the counts by mod */
        {
            const char *a = strchr(rel, '/'), *b = a ? strchr(a + 1, '/') : 0;
            size_t ml = b ? (size_t)(b - rel) : a ? (size_t)(a - rel) : strlen(rel);
            if (ml >= sizeof(mod)) ml = sizeof(mod) - 1;
            memcpy(mod, rel, ml);
            mod[ml] = 0;
        }
        listed++;
        {
            /* The game's scan (spec_shared 1.1.6): name length, a name already accepted, the class filter, then the
               references; a VEH left out is never loaded. */
            char why[400] = "", dir[512], hdv[96], cam[96], head[96], snd[96], gen[96], cls[256];
            uint8_t *text = 0;
            size_t size = 0, need = 0;
            VrefVeh v;
            int j, out = 0;
            if (strlen(base) > 23) {
                out = 1;
                snprintf(why, sizeof(why), "name of more than 23 characters");
            }
            for (j = 0; !out && j < n_acc; j++) {
                if (strcasecmp(acc_names[j], base) == 0) {
                    out = 1;
                    snprintf(why, sizeof(why), "the same name as an accepted VEH");
                }
            }
            if (!out) {
                if (!read_file(path, &text, &size)) {
                    out = 1;
                    snprintf(why, sizeof(why), "VEH unreadable");
                } else {
                    text = realloc(text, size + 1);
                    text[size] = 0;
                    inv_veh_key((char *)text, "Classes", cls, sizeof(cls));
                    if (!inv_class_ok(cls, getenv("INV_CLASS"))) {
                        free(text);
                        continue;
                    }
                    passed++;
                    inv_veh_key((char *)text, "HDVehicle", hdv, sizeof(hdv));
                    inv_veh_key((char *)text, "Cameras", cam, sizeof(cam));
                    inv_veh_key((char *)text, "HeadPhysics", head, sizeof(head));
                    inv_veh_key((char *)text, "Sounds", snd, sizeof(snd));
                    inv_veh_key((char *)text, "Graphics", gen, sizeof(gen));
                    free(text);
                    v.hdv = hdv;
                    v.cameras = cam;
                    v.head = head;
                    v.sounds = snd;
                    v.graphics = gen;
                    parent_of(path, dir, sizeof(dir));
                    if (!vref_check_vehicle(dir, root, &v, 0, 0, why, sizeof(why), &need)) out = 1;
                }
            } else {
                passed++;
            }
            if (out) {
                char cm[200], key[160], *par;
                totals[5]++;
                printf("%-8s %-28s %s | %s\n", st_name[5], mod, rel, why);
                snprintf(key, sizeof(key), "left out: %s", why);
                if ((par = strstr(key, " (")) != 0) *par = 0;
                inv_count(g_inv_cause, &g_inv_ncause, INV_KEYS, key, 5);
                inv_count(g_inv_mod, &g_inv_nmod, INV_KEYS, mod, 5);
                snprintf(cm, sizeof(cm), "%s @ %s", key, mod);
                inv_count(g_inv_cm, &g_inv_ncm, INV_KEYS * 2, cm, 5);
                continue;
            }
            acc_names[n_acc++] = strdup(base);
            accepted++;
        }
        phys_set_track("");
        phys_set_upgrades(0, 0, 0);
        ok = phys_load(path);
        snprintf(status, sizeof(status), "%s", phys_status());
        snprintf(notes, sizeof(notes), "%s", phys_load_notes());
        phys_harness_mb_shape(shape);
        if (!ok) memset(shape, 0, sizeof(shape));
        st = !ok ? 2 : notes[0] ? 1 : 0;
        if (ok) {
            garage_arrive();
            snprintf(notes, sizeof(notes), "%s", phys_load_notes());
            st = notes[0] ? 1 : 0;
        }
        if (ok && rest) {
            PhysInput in;
            int n = (int)(secs * 90.0f), j;
            unsigned c0, b0;
            phys_place(zero, 0);
            memset(&in, 0, sizeof(in));
            in.select_gear = PHYS_NO_GEAR;
            in.brake = 1.0f;
            for (j = 1; j <= n; j++) {
                phys_step(&in, 1 / 90.0f);
                phys_pose(pos, rot);
                for (k = 0; k < 3; k++) finite &= isfinite(pos[k]);
                for (k = 0; k < 9; k++) finite &= isfinite(rot[k]);
                finite &= isfinite(phys_speed());
                if (!finite) break;
                if (j == n - 90) y_mid = pos[1];
                if (j > n - 90 && phys_speed() > vmax) vmax = phys_speed();
            }
            phys_harness_vcheck(&c0, &b0);
            vchk += c0;
            vbad += b0;
            if (!finite) {
                st = 3;
                snprintf(rests, sizeof(rests), "NaN at %.2f s", j / 90.0f);
            } else {
                snprintf(rests, sizeof(rests), "y %.4f dy(1s) %+.4f v %.4f up %.4f", pos[1], pos[1] - y_mid, vmax, rot[4]);
                if (vmax > 0.05f || fabsf(pos[1] - y_mid) > 0.002f || rot[4] < 0.98f || pos[1] < -0.5f || pos[1] > 3.0f) st = 4;
            }
        }
        totals[st]++;
        printf("%-8s %-28s %s | mb %d/%d/%d nnz %d fill %d motif %d vec %d | %s | %s%s%s\n", st_name[st], mod, rel, shape[0], shape[1], shape[2],
               shape[3], shape[4], shape[5], shape[6], rests, ok ? "" : status, ok || !notes[0] ? "" : "; ", notes);
        inv_count(g_inv_mod, &g_inv_nmod, INV_KEYS, mod, st);
        if (!ok && !strstr(notes, "multibody refusal")) {
            /* a refusal before the multibody: the status says why */
            inv_count(g_inv_cause, &g_inv_ncause, INV_KEYS, status, st);
            {
                char cm[160];
                snprintf(cm, sizeof(cm), "%s @ %s", status, mod);
                inv_count(g_inv_cm, &g_inv_ncm, INV_KEYS * 2, cm, st);
            }
        }
        for (tok = strtok_r(notes, ";", &save); tok; tok = strtok_r(0, ";", &save)) {
            char key[160], cm[200], *par;
            while (*tok == ' ') tok++;
            snprintf(key, sizeof(key), "%s", tok);
            if ((par = strstr(key, " (")) != 0) *par = 0;
            inv_count(g_inv_cause, &g_inv_ncause, INV_KEYS, key, st);
            snprintf(cm, sizeof(cm), "%s @ %s", key, mod);
            inv_count(g_inv_cm, &g_inv_ncm, INV_KEYS * 2, cm, st);
        }
        if (st >= 3) inv_count(g_inv_cause, &g_inv_ncause, INV_KEYS, st == 3 ? "rest: NaN" : "rest: unstable", st);
    }
    {
        int nh = 0, ng = 0;
        vref_scan_counts(&nh, &ng);
        printf("\n== scan (spec_shared 1.1.6): %d VEH listed, %d past the class filter%s%s, %d accepted, %d left out; %d HDV and %d GEN "
               "checked once each\n", listed, passed, getenv("INV_CLASS") ? " " : "", getenv("INV_CLASS") ? getenv("INV_CLASS") : "",
               accepted, totals[5], nh, ng);
    }
    vref_scan_end();
    printf("== totals: OK %d, FALLBACK %d, REFUSED %d, NAN %d, UNSTABLE %d, LEFT_OUT %d\n", totals[0], totals[1], totals[2], totals[3], totals[4],
           totals[5]);
    if (getenv("MBCHECK")) printf("== vector form: checked %u solves, differing %u\n", vchk, vbad);
    qsort(g_inv_cause, (size_t)g_inv_ncause, sizeof(InvCount), inv_by_total);
    printf("== by cause (VEH): total  OK FALLBACK REFUSED NAN UNSTABLE LEFT_OUT\n");
    for (i = 0; i < g_inv_ncause; i++) {
        const InvCount *c = &g_inv_cause[i];
        printf("  %5d  %4d %4d %4d %4d %4d %4d  %s\n", c->total, c->n[0], c->n[1], c->n[2], c->n[3], c->n[4], c->n[5], c->key);
    }
    qsort(g_inv_mod, (size_t)g_inv_nmod, sizeof(InvCount), inv_by_total);
    printf("== by mod (VEH): total  OK FALLBACK REFUSED NAN UNSTABLE LEFT_OUT\n");
    for (i = 0; i < g_inv_nmod; i++) {
        const InvCount *c = &g_inv_mod[i];
        printf("  %5d  %4d %4d %4d %4d %4d %4d  %s\n", c->total, c->n[0], c->n[1], c->n[2], c->n[3], c->n[4], c->n[5], c->key);
    }
    qsort(g_inv_cm, (size_t)g_inv_ncm, sizeof(InvCount), inv_by_total);
    printf("== by cause and mod (VEH): total  OK FALLBACK REFUSED NAN UNSTABLE LEFT_OUT\n");
    for (i = 0; i < g_inv_ncm; i++) {
        const InvCount *c = &g_inv_cm[i];
        printf("  %5d  %4d %4d %4d %4d %4d %4d  %s\n", c->total, c->n[0], c->n[1], c->n[2], c->n[3], c->n[4], c->n[5], c->key);
    }
    return 0;
}
#endif

#ifndef BASE_SRC
void phys_harness_vcheck(unsigned *checked, unsigned *bad);
static void vcheck_report(void) {
    unsigned c, b;
    phys_harness_vcheck(&c, &b);
    fprintf(stderr, "vector form: checked %u differing %u\n", c, b);
}
#endif
/* ---- the port's force feedback (ffbmodel.h; PORTING "Force feedback: the port's model"): ffb <veh> <scenario> <csv> ----
   A scenario driven on the harness's ground, the car's every step written to the CSV: the port's torque at the steering
   wheel and its parts (N m, + towards Steer Left), its level, the game's steering force (ffb_steer_force with the keys of
   the game's LogitechG27.ini, once a frame of 1/60 s, as the game) and the force "in the manner of RealFeel" (the rack
   force of the frame, ffbm_realfeel), the front tyres' g, loads, grounds, twists. RANGE: Steering Wheel Range (deg, 540).
   Scenarios: straight (full throttle, the wheel let go), corner (V km/h held, the steering from 0 to full lock in 8 s),
   brake (to V km/h then the brakes full, no ABS), park (at rest then rolling at 1, 3 and 8 m/s, the wheel swept from lock
   to lock), kerb (V km/h, the left wheels over a kerb then onto grass: FFBGROUND), wall (V km/h at 12 degrees into the
   wall), rain (corner on a wet road: rain 1 and the wetness WET, 1 by default), drift (V km/h, 60 by default, a corner
   at a quarter of the lock, the rear broken loose by the handbrake and full throttle for KICK seconds (0.25), then held
   with a counter-steer pointing the front wheels a share CS (0.6) along the car's path, turned at most a full lock in
   half a second, then straight again). The last column, the torque with a power
   steering (steerfile.h steer_assist: PSA its share at the car's reference, 0.6; PSV the speed it halves at, 0 none). */
static FILE *g_ffb_csv;
static FfbParams g_ffb_game;
static FfbSteerState g_ffb_gst;
static FfbModelState g_ffb_st;
static float g_ffb_half, g_ffb_ref, g_ffb_mult, g_ffb_rfsign, g_ffb_wet;
static float g_ffb_game_out, g_ffb_rf_out, g_ffb_psa, g_ffb_psv;
static double g_ffb_t0;
static int g_ffb_have_t0;
static char *g_ffb_keys;

static float ffb_key(const char *key, float def) {
    return g_ffb_keys ? ffb_file_value(g_ffb_keys, key, def) : def;
}

static float ffb_curve_linear(void *ctx, float p) {
    (void)ctx;
    return 2.0f * p - 1.0f;
}

/* One frame of 1/60 s: the steps (the port's torque each), then the game's force and the RealFeel-like one of the frame,
   held over the frame's steps as a device holds them. */
static void ffb_frame_run(PhysInput *in, const char *phase) {
    PhysFfbStep st[64];
    FfbTorque tq[64];
    PhysFfb ph;
    FfbSteerIn gi;
    FfbSteerOut go;
    int n, i, k, road = 0;
    phys_step(in, 1 / 60.0f);
    n = phys_ffb_steps(st, 64);
    for (i = 0; i < n; i++) ffbm_step(&st[i], g_ffb_half, &g_ffb_st, &tq[i]);
    phys_ffb(&ph);
    for (k = 0; k < 2; k++) {
        if (ph.surface[k] == TERRAIN_SOUND_DRY || ph.surface[k] == TERRAIN_SOUND_WET) road++;
    }
    memset(&gi, 0, sizeof(gi));
    gi.lat_mean = ph.lat_mean;
    gi.mult = g_ffb_mult;
    gi.g[0] = ph.g[0];
    gi.g[1] = ph.g[1];
    gi.contact[0] = ph.contact[0];
    gi.contact[1] = ph.contact[1];
    gi.road_front = road;
    gi.neutral = ffb_neutral_distance(&ph, 20.0f, 0.0f, 1.0f, ffb_curve_linear, 0, 0.5f * (1.0f + ph.steer));
    gi.dt = 1 / 60.0f;
    g_ffb_game_out = ffb_steer_force(&g_ffb_game, &gi, &g_ffb_gst, &go);
    {
        /* Real Feel (ffbm_rf_force) with its own values and the sign that pulls as the bars do: the telemetry every four
           steps, the call once a frame, the game's value at full Real Feel (FFBMixerRealFeelPercent 100) */
        static FfbRfSet rs;
        static FfbRf rf;
        static int ready;
        if (!ready) {
            ffbm_rf_defaults(&rs);
            ffbm_rf_reset(&rf);
            ready = 1;
        }
        rs.max_force = (g_ffb_rfsign < 0 ? -1.0f : 1.0f) * rs.d_max_force;
        for (i = 0; i < n; i++) {
            static unsigned k;
            if (++k % 4u == 0) {
                float gr[2] = {st[i].w[0].g, st[i].w[1].g};
                int gd[2] = {st[i].w[0].surface, st[i].w[1].surface};
                ffbm_rf_telemetry(&rf, &rs, st[i].rack_force, st[i].steer_u, st[i].speed, 4.0f / 360.0f, gr, gd);
            }
        }
        g_ffb_rf_out = ffbm_rf_force(&rf, &rs, 0.0f) / rs.input_max;
        g_ffb_rf_out = g_ffb_rf_out > 1.0f ? 1.0f : g_ffb_rf_out < -1.0f ? -1.0f : g_ffb_rf_out;
    }
    for (i = 0; i < n; i++) {
        const FfbTorque *o = &tq[i];
        int clip;
        float lv = ffbm_level(o->felt, 2.0f * g_ffb_ref, g_ffb_game.output_max, &clip);
        if (!g_ffb_have_t0) {
            g_ffb_t0 = st[i].t;
            g_ffb_have_t0 = 1;
        }
        fprintf(g_ffb_csv,
                "%.5f,%s,%.3f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%.4f,%.4f,%.4f,%.4f,%.1f,%.1f,%d,%d,%.5f,%.5f,%.1f,%d,%d,%.2f,%.2f,"
                "%.4f,%.4f,%.2f,%.2f,%.3f,%.4f,%.4f,%.4f\n",
                st[i].t - g_ffb_t0, phase, st[i].speed * 3.6f, st[i].steer_u, o->trail, o->caster, o->scrub, o->load, o->twist, o->other, o->bar,
                o->total, lv, clip, g_ffb_game_out, g_ffb_rf_out, st[i].w[0].g, st[i].w[1].g, st[i].w[0].fz, st[i].w[1].fz, st[i].w[0].surface,
                st[i].w[1].surface, g_ffb_st.psi[0], g_ffb_st.psi[1], st[i].rack_force, st[i].w[0].contact, st[i].w[1].contact, st[i].w[0].m_bar,
                st[i].w[1].m_bar, st[i].w[0].ratio, st[i].w[1].ratio, o->legs, o->bar - o->legs, st[i].rack_per_u, o->dynamic, o->felt,
                steer_assist(o->felt, g_ffb_ref, g_ffb_psa, g_ffb_psv, st[i].speed * 3.6f));
    }
}

/* Throttle and brake that hold v (m/s): proportional and integral (a frame of 1/60 s), the brake when too fast. */
static float g_ffb_hold_i;
static void ffb_hold(PhysInput *in, float v) {
    float e = v - phys_speed(), u;
    g_ffb_hold_i = fmaxf(-0.5f, fminf(0.8f, g_ffb_hold_i + 0.05f * e / 60.0f * 10.0f));
    u = 0.15f * e + g_ffb_hold_i;
    in->throttle = fmaxf(0.0f, fminf(1.0f, u));
    in->brake = u < -0.05f ? fminf(1.0f, -u) : 0;
}

/* The heading held at yaw0 (a driver's small corrections). */
static float ffb_line(float yaw0, float x0) {
    PhysProbe p;
    float pos[3], rot[9];
    phys_probe(&p);
    phys_pose(pos, rot);
    (void)x0;
    return fmaxf(-1.0f, fminf(1.0f, -2.0f * (wrap_pi(a_yaw() - yaw0) + 0.3f * p.local_rot[1])));
}

static int ffb_main(const char *veh, const char *scen, const char *csv) {
    float zero[3] = {0, 0, 0}, v = getenv("V") ? (float)atof(getenv("V")) / 3.6f : 0, range = getenv("RANGE") ? (float)atof(getenv("RANGE")) : 540.0f;
    PhysInput in;
    PhysFfbRef ref;
    char path[600];
    uint8_t *txt = 0;
    int i, k;
    if (!phys_load(veh)) {
        printf("load failed: %s\n", phys_status());
        return 1;
    }
    g_ffb_csv = fopen(csv, "w");
    if (!g_ffb_csv) return 1;
    /* the game's model with the game's G27 file (read only), its defaults without it */
    snprintf(path, sizeof(path), "%s/UserData/Controller/LogitechG27.ini", getenv("RFACTOR_ROOT") ? getenv("RFACTOR_ROOT") : ".");
    {
        FILE *f = fopen(path, "rb");
        if (f) {
            long sz;
            fseek(f, 0, SEEK_END);
            sz = ftell(f);
            fseek(f, 0, SEEK_SET);
            txt = malloc((size_t)sz + 1);
            if (txt && fread(txt, 1, (size_t)sz, f) == (size_t)sz) {
                for (i = 0; i < sz; i++) if (!txt[i]) txt[i] = ' ';
                txt[sz] = 0;
                g_ffb_keys = (char *)txt;
            }
            fclose(f);
        }
    }
    ffb_params_read(&g_ffb_game, ffb_key);
    g_ffb_mult = phys_hdv("CONTROLS", "SteeringFFBMult", 0, 1.0f);
    g_ffb_half = 0.5f * range * 3.14159265f / 180.0f;
    phys_ffb_detail(1);
    memset(&g_ffb_gst, 0, sizeof(g_ffb_gst));
    g_ffb_ground = strcmp(scen, "kerb") == 0;
    g_ffb_wet = strcmp(scen, "rain") == 0 ? (getenv("WET") ? (float)atof(getenv("WET")) : 1.0f) : 0;
    if (g_ffb_wet > 0) {
        /* a wet road (spec_annexes_physique 6.9): the rain and the wetness on and off the line, frozen */
        weather_fixed(15.0f, 15.0f, 1.0f, g_ffb_wet, g_ffb_wet);
        wx_push();
    }
    place(zero, 0);
    phys_ffb_reference(&ref);
    g_ffb_ref = ffbm_reference(&ref, g_ffb_half);
    /* the RealFeel user's sign: the one that pulls as the bars do (PhysFfbRef) */
    g_ffb_rfsign = ref.rack_sign;
    ffbm_reset(&g_ffb_st, 0.5f * (ref.hop[0] + ref.hop[1]));
    printf("ffb %s: %s; G27 keys %s; SteeringFFBMult %.2f; Steering Wheel Range %.0f deg; reference %.2f N m\n", scen, veh, g_ffb_keys ? "read" : "defaults",
           g_ffb_mult, range, g_ffb_ref);
    for (k = 0; k < 2; k++)
        printf("  %s: W %.0f N, Fmax %.0f N, trail %.1f mm, moment %.1f N m, caster %.2f deg, inclination %.2f deg, mech trail %.1f mm, scrub %.1f mm, ratio %.4f rad/f\n",
               k ? "FR" : "FL", ref.load[k], ref.fmax[k], ref.trail[k] * 1000.0f, ref.moment[k], ref.caster[k] * 57.29578f, ref.inclination[k] * 57.29578f,
               ref.mech_trail[k] * 1000.0f, ref.scrub[k] * 1000.0f, ref.ratio[k]);
    printf("  lock %.2f deg (SteerLockSetting), %.2f deg (top of SteerLockRange); front wheels' vertical mode %.1f %.1f Hz\n", ref.lock_set * 57.29578f,
           ref.lock_max * 57.29578f, ref.hop[0], ref.hop[1]);
    g_ffb_psa = getenv("PSA") ? (float)atof(getenv("PSA")) : 0.6f;
    g_ffb_psv = getenv("PSV") ? (float)atof(getenv("PSV")) : 0.0f;
    fprintf(g_ffb_csv, "t,phase,v,u,trail,caster,scrub,load,twist,other,bar,total,level,clip,game,rf,g0,g1,fz0,fz1,s0,s1,psi0,psi1,rack,c0,c1,mbar0,mbar1,ratio0,ratio1,legs,barlegs,rpu,dyn,felt,assisted\n");
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    g_shift_mode = 3;
    {
        PhysFfbStep junk[64];
        while (phys_ffb_steps(junk, 64) > 0) {
        }
    }
    if (strcmp(scen, "straight") == 0) {
        in.brake = 1.0f;
        for (i = 0; i < 60; i++) ffb_frame_run(&in, "rest");
        in.brake = 0;
        for (i = 0; i < 60 * 14; i++) {
            in.throttle = 1.0f;
            ffb_frame_run(&in, "throttle");
        }
        in.throttle = 0;
        for (i = 0; i < 60 * 4; i++) ffb_frame_run(&in, "coast");
    } else if (strcmp(scen, "corner") == 0 || strcmp(scen, "rain") == 0) {
        float vt = v > 0 ? v : 60.0f / 3.6f;
        set_aid("Throttle Control", 3);
        for (i = 0; i < 60 * 30 && phys_speed() < vt; i++) {
            ffb_hold(&in, vt);
            in.steer = ffb_line(0, 0);
            ffb_frame_run(&in, "runup");
        }
        for (i = 0; i < 60 * 2; i++) {
            ffb_hold(&in, vt);
            in.steer = ffb_line(0, 0);
            ffb_frame_run(&in, "hold");
        }
        for (i = 0; i < 60 * 8; i++) {
            ffb_hold(&in, vt);
            in.steer = (float)i / (60.0f * 8.0f);
            ffb_frame_run(&in, "ramp");
        }
        for (i = 0; i < 60 * 3; i++) {
            ffb_hold(&in, vt);
            in.steer = i < 30 ? 1.0f - (float)i / 30.0f : 0.0f;
            ffb_frame_run(&in, "release");
        }
        set_aid("Throttle Control", 0);
    } else if (strcmp(scen, "brake") == 0) {
        float vt = v > 0 ? v : 100.0f / 3.6f;
        set_aid("Throttle Control", 3);
        set_aid("Antilock Brakes", 0);
        for (i = 0; i < 60 * 30 && phys_speed() < vt; i++) {
            in.throttle = 1.0f;
            in.steer = ffb_line(0, 0);
            ffb_frame_run(&in, "runup");
        }
        set_aid("Throttle Control", 0);
        in.throttle = 0;
        /* a little steering held through the stop: the front's grip, then its loss when the wheels lock */
        for (i = 0; i < 60 * 8 && phys_speed() > 0.5f; i++) {
            in.brake = 1.0f;
            in.steer = 0.06f;
            ffb_frame_run(&in, "brake");
        }
        for (i = 0; i < 60; i++) ffb_frame_run(&in, "stopped");
    } else if (strcmp(scen, "park") == 0) {
        /* at rest (the brake held), then coasting in neutral from 5, 15 and 30 km/h: the wheel swept from lock to lock */
        static const float speeds[4] = {0, 5.0f, 15.0f, 30.0f};
        int sp;
        in.brake = 1.0f;
        for (i = 0; i < 60; i++) ffb_frame_run(&in, "rest");
        for (sp = 0; sp < 4; sp++) {
            char ph[16];
            snprintf(ph, sizeof(ph), "v%.0f", speeds[sp]);
            if (speeds[sp] > 0) {
                in.brake = 0;
                phys_force_gear(1);
                set_aid("Throttle Control", 3);
                for (i = 0; i < 60 * 20 && phys_speed() < speeds[sp] / 3.6f; i++) {
                    in.throttle = 0.5f;
                    in.steer = ffb_line(a_yaw(), 0) * 0;
                    ffb_frame_run(&in, "roll");
                }
                set_aid("Throttle Control", 0);
                in.throttle = 0;
                phys_force_gear(0);
            }
            /* two sweeps from lock to lock, 4 s each */
            for (i = 0; i < 60 * 8; i++) {
                in.brake = speeds[sp] > 0 ? 0.0f : 1.0f;
                in.steer = sinf(6.2831853f * (float)i / (60.0f * 4.0f));
                ffb_frame_run(&in, ph);
            }
            in.steer = 0;
            in.brake = 1.0f;
            for (i = 0; i < 60 * 3 && phys_speed() > 0.2f; i++) ffb_frame_run(&in, "stop");
        }
    } else if (strcmp(scen, "kerb") == 0) {
        float vt = v > 0 ? v : 80.0f / 3.6f;
        set_aid("Throttle Control", 3);
        for (i = 0; i < 60 * 30 && phys_speed() < vt; i++) {
            in.throttle = 1.0f;
            in.steer = ffb_line(0, 0);
            ffb_frame_run(&in, "runup");
        }
        for (i = 0; i < 60 * 30; i++) {
            float pos[3], rot[9];
            phys_pose(pos, rot);
            if (pos[2] < -240.0f) break;
            ffb_hold(&in, vt);
            in.steer = ffb_line(0, 0);
            ffb_frame_run(&in, pos[2] < -160.0f ? "grass" : pos[2] < -120.0f ? "road" : pos[2] < -80.0f ? "kerb" : "road");
        }
        set_aid("Throttle Control", 0);
    } else if (strcmp(scen, "wall") == 0) {
        float vt = v > 0 ? v : 80.0f / 3.6f, yaw = 12.0f * 3.14159265f / 180.0f;
        set_aid("Throttle Control", 3);
        for (i = 0; i < 60 * 30 && phys_speed() < vt; i++) {
            in.throttle = 1.0f;
            in.steer = ffb_line(0, 0);
            ffb_frame_run(&in, "runup");
        }
        /* the car turned by 12 degrees, then a wall 3 m ahead of it on the side it now drifts to */
        for (i = 0; i < 30; i++) {
            PhysProbe p;
            phys_probe(&p);
            ffb_hold(&in, vt);
            in.steer = fmaxf(-1.0f, fminf(1.0f, -2.0f * (wrap_pi(a_yaw() - yaw) + 0.3f * p.local_rot[1])));
            ffb_frame_run(&in, "aim");
        }
        {
            float pos[3], rot[9], vel[3];
            phys_body(pos, rot, vel);
            g_wall_nx = vel[0] > 0 ? -1.0f : 1.0f;
            g_wall_x = pos[0] - 3.0f * g_wall_nx;
        }
        for (i = 0; i < 60 * 6; i++) {
            PhysProbe p;
            phys_probe(&p);
            ffb_hold(&in, vt);
            in.steer = fmaxf(-1.0f, fminf(1.0f, -2.0f * (wrap_pi(a_yaw() - yaw) + 0.3f * p.local_rot[1])));
            ffb_frame_run(&in, "wall");
        }
        set_aid("Throttle Control", 0);
    } else if (strcmp(scen, "drift") == 0) {
        /* a corner, the rear broken loose, the counter-steer that points the front wheels along the car's path */
        float vt = v > 0 ? v : 60.0f / 3.6f, lock = ref.lock_set > 0 ? ref.lock_set : 0.26f, s0 = 0.25f;
        set_aid("Throttle Control", 0);
        set_aid("Stability Control", 0);
        for (i = 0; i < 60 * 30 && phys_speed() < vt; i++) {
            ffb_hold(&in, vt);
            in.steer = ffb_line(0, 0);
            ffb_frame_run(&in, "runup");
        }
        for (i = 0; i < 60 * 2; i++) {
            ffb_hold(&in, vt);
            in.steer = s0 * fminf(1.0f, (float)i / 60.0f);
            ffb_frame_run(&in, "corner");
        }
        {
            float kick = getenv("KICK") ? (float)atof(getenv("KICK")) : 0.25f, gain = getenv("CS") ? (float)atof(getenv("CS")) : 0.6f;
            for (i = 0; i < (int)(60.0f * kick); i++) {
                in.handbrake = 1.0f;
                in.throttle = 1.0f;
                in.brake = 0;
                in.steer = s0;
                ffb_frame_run(&in, "kick");
            }
            in.handbrake = 0;
            for (i = 0; i < 60 * 3; i++) {
                PhysProbe p;
                float beta;
                phys_probe(&p);
                /* the path's angle to the nose, + to the right (car axes: +x left, +z rear) */
                beta = atan2f(-p.local_vel[0], fmaxf(0.5f, -p.local_vel[2]));
                in.throttle = 0.3f;
                {
                    /* a driver's hands: a share CS of the front wheels along the path, at most a full lock in half a
                       second */
                    float aim = fmaxf(-1.0f, fminf(1.0f, gain * beta / lock)), step = 2.0f / 60.0f;
                    in.steer += fmaxf(-step, fminf(step, aim - in.steer));
                }
                ffb_frame_run(&in, "slide");
            }
        }
        for (i = 0; i < 60 * 2; i++) {
            ffb_hold(&in, vt);
            in.steer = ffb_line(a_yaw(), 0);
            ffb_frame_run(&in, "recover");
        }
    } else {
        printf("unknown scenario %s\n", scen);
    }
    fclose(g_ffb_csv);
    free(txt);
    return 0;
}

/* ---- the force feedback's closed loop with a wheel on the desk (ffbmodel.h, FfbPlayer; orf_ffbcal.h, OrfWheel;
   PORTING "Force feedback: the wheel let go, the loop closed at the device"): ffbloop <veh> <km/h> <csv> ----
   The car at that speed on the harness's road (0: at rest, the brakes held), a wheel on the desk (OrfWheel: PROFILE one
   of the calibration's, else J inertia kg m2, VISC N m s/rad, COUL N m, PEAK N m, ROT its rotation in degrees, LAGIN and
   LAGOUT s, QBITS the axis's bits) steering it through the game's chain: the input thread's samples every 8.7 ms (the
   steps read them at their own instant, interpolated), the frames at FPS (160) whose steps run at the frame's start and
   reach the force feedback at its end, the player's thread every 2.5 ms (LIVE 1 the port's, 0 the model of 28 November
   2026), the level on the motor (GAIN FFB Gain, RANGE the game's Steering Wheel Range, WT ~FFB Wheel Torque, 0 the
   automatic scale, DAMP the controller file's FFB steer damper coefficient, 0.1, DSHARE ~FFB Damping, MINF ~FFB Minimum
   Force, FCOMP ~FFB Friction Compensation; ACCEL and TAU the wheel the player's coupling is made for, 400 rad/s^2 and
   8 ms; FULL 1: effects level Full, the device's friction effect, 0.1 less FCOMP; CAL 1: the wheel calibrated first
   (orf_ffbcal.h, its settings taken, KNOWN 1 its peak torque known); STEER 1: the car's own rotation (steering.h, ~Steering
   Per Car): CROT its rotation (degrees, 0 the game's RANGE), driven at the smaller of it and the wheel's rotation the
   game knows (the calibration's, else RANGE), the axis scaled by their ratio and the soft stop there (ffbp_stop); PS 1:
   the power steering (ffbp_power: PSA its share at the car's reference, 0.6, PSV the speed it halves at, 0 none).
   SCEN drift (30 November 2026, the PXN tester's "the wheel forces itself to go the other way, rapidly"): once at speed
   a firm hand turns the wheel to a quarter of the car's lock in 1 s and holds it 1 s, the rear broken loose by the
   handbrake and full throttle for 0.25 s, then a light hand (HK 3 N m/rad, HC 0.1) for 1.5 s and the wheel let go for
   3.25 s with the throttle at 0.35 then 0.3: the wheel's own swing over the car's motion (its angle less its 2 Hz
   low-pass: rms, reversals past half a degree a second), the motor's 3 to 20 Hz (rms); SCEN corner: a firm hand turns
   the wheel to a quarter of the lock (CORNER, 0.25) in 1 s and holds it 3 s: the hand's mean torque over the last
   second (the force the driver holds) and its quick part; SCEN park (at rest): a firm hand turns it by 30 degrees in 1 s,
   holds 1 s and back: the hand's largest torque and its mean while held (engine off: ENGINE 0); SCEN kerb (30 November
   2026): once at speed (80 km/h: KMH) Brianza's kerb under the left wheels for 40 m from 10 m ahead, the wheel held
   straight by a relaxed hand (HK, HC).
   The game's gain as the wheel's firmware takes it (FW_GAIN: 0 on the level before its drive, the PID's rule; 1 on the
   force past its drive's curve; 2 not at all: a driver that takes it and a firmware that ignores it): the device's gain
   the port asks (FFB Gain on main), or each effect's; in every scenario from the release, the rim's force (the motor's
   mean, its rms), its peaks (the largest change over 10 ms, the changes past KNOCK N m (0.5) over 10 ms a second) and
   the rim's rebounds (its speed reversing past 20 degrees a second each way, a second): ffbloop rim:.
   SCEN push: once at speed the hand turns the wheel into the stop with a torque rising to HT N m (5) in 1 s, held 2 s,
   then let go; SCEN slam: the hand spins the wheel towards the stop at WV degrees a second (600) and lets go 5 degrees
   before it; both print how far past the stop the wheel went and how it came back (CARGAIN 0: the stop alone, the
   car's force off). A hand holds the wheel straight while the car gets
   up to speed (at most 30 s), then lets it go turned by DEFL degrees (10; TURN > 0: the hand turns it there in TURN
   seconds and holds it 0.5 s first, else it is let go there at once): SECS (4) seconds hands off. Every millisecond
   to the CSV; last, the wheel's largest swing from the centre over the last second and the swings' frequency (a crossing
   of the centre counted once the wheel was 0.05 degree past it), the motor's quick part (a buzz) and where it stopped. */
static double env_d(const char *k, double def) {
    return getenv(k) ? atof(getenv(k)) : def;
}

/* The device's gain the port asks and the gain its levels and effects carry (ffbmodel.h): since 30 November 2026 the
   device's at full, the game's carried; the harness also builds against the model of before, which gave it to the
   device. */
#ifdef FFBP_LEVEL_CARRIES_GAIN
#define HARNESS_DEVICE_GAIN(g) 1.0
#define HARNESS_CARRIED_GAIN(g) (g)
#else
#define HARNESS_DEVICE_GAIN(g) (g)
#define HARNESS_CARRIED_GAIN(g) 1.0
#endif

/* The calibration on a wheel on the desk: the player's half turn (a hand on the rim, a stiff arm, to 180 degrees and
   err_deg, held, back straight; the rotation read every millisecond), then OrfCal at 1 kHz, the device's friction
   effect played as its firmware plays it (the game's coefficient 0.1 of its force, tried at rest); its time in *t_end.
   Returns the rotation taken (the half turn's, snapped), the reading in *rot_deg. */
static double cal_run(OrfWheel *w, double err_deg, OrfCal *c, double *rot_deg, double *t_end) {
    OrfRot rot;
    double t = 0, u = 0, target = (180.0 + err_deg) * 3.14159265358979 / 180.0, snap;
    int i;
    for (i = 0; i < 1000; i++) u = orf_wheel_step(w, 0, -400.0 * w->angle - 8.0 * w->rate), t += w->dt;
    orf_rot_start(&rot, t, u);
    for (i = 0; i < 60000 && rot.state < 2; i++) {
        /* HAND_PAUSE: the hand stops on its way at that angle (degrees) for HAND_PAUSE_S seconds (to change its grip),
           then goes on (30 November 2026, the PXN tester's 1,058 degrees) */
        double pd = env_d("HAND_PAUSE", 0) * 3.14159265358979 / 180.0, ps = env_d("HAND_PAUSE_S", 0.8), tw = t < 0.1 ? 0 : t - 0.1, s, aim;
        if (pd > 0 && pd < target && tw > 0.8 * pd / target) tw = tw < 0.8 * pd / target + ps ? 0.8 * pd / target : tw - ps;
        s = tw / 0.8, aim = target * (s > 1 ? 1 : s);
        u = orf_wheel_step(w, 0, 400.0 * (aim - w->angle) - 8.0 * w->rate);
        t += w->dt;
        if ((i % 10) == 0) orf_rot_step(&rot, t, u);
    }
    *rot_deg = orf_rot_degrees(&rot, 180.0);
    snap = orf_rot_snap(*rot_deg);
    for (i = 0; i < 15000; i++) u = orf_wheel_step(w, 0, 400.0 * (0 - w->angle) - 8.0 * w->rate), t += w->dt;
    /* let go: the calibration at 1 kHz */
    orf_cal_start(c, t, 0.5 * snap, env_d("CFRIC", 0.1));
    orf_cal_set_cap(c, env_d("STRENGTH", 1));
    {
        /* CALTRACE=<csv>: every sample of the calibration */
        FILE *tr = getenv("CALTRACE") ? fopen(getenv("CALTRACE"), "w") : 0;
        if (tr) fprintf(tr, "t,phase,sub,step,u,v,v_slow,level,fx\n");
        for (i = 0; i < 600000 && c->state == ORF_CAL_RUNNING; i++) {
            double lv = orf_cal_step(c, t, u, 1);
            int k;
            if (tr) fprintf(tr, "%.4f,%d,%d,%d,%.6f,%.4f,%.4f,%.4f,%.3f\n", t, c->phase, c->sub, c->step_i, u, c->v, c->v_slow, lv, c->fx_friction);
            w->effect_friction = (float)(c->fx_friction * w->peak);
            for (k = 0; k < 10; k++) u = orf_wheel_step(w, lv, 0), t += w->dt;
        }
        if (tr) fclose(tr);
    }
    w->effect_friction = 0;
    *t_end = t;
    return snap;
}

/* One more pass (orf_cal_start_prior), the wheel at rest from t: planned from the last reading. */
static void cal_more(OrfWheel *w, OrfCal *c, double half_deg, const OrfCalResult *prev, int pass, double *t) {
    double u = 0;
    int i;
    for (i = 0; i < 5000; i++) u = orf_wheel_step(w, 0, 0), *t += w->dt;
    orf_cal_start_prior(c, *t, half_deg, env_d("CFRIC", 0.1), prev);
    orf_cal_set_cap(c, env_d("STRENGTH", 1));
    c->pass = pass;
    for (i = 0; i < 600000 && c->state == ORF_CAL_RUNNING; i++) {
        double lv = orf_cal_step(c, *t, u, 1);
        int k;
        w->effect_friction = (float)(c->fx_friction * w->peak);
        for (k = 0; k < 10; k++) u = orf_wheel_step(w, lv, 0), *t += w->dt;
    }
    w->effect_friction = 0;
}

/* A reading's settings for the controller file's coefficients (CDAMP, CFRIC) and peak, then (tune 1) the scenarios on
   its model at GAIN and STRENGTH, as the launcher does */
static void cal_settings(const OrfCalResult *r, double snap, double peak, int tune, OrfCalSettings *st) {
    orf_cal_settings(r, snap, env_d("CDAMP", 0.1), env_d("CFRIC", 0.1), peak, (int)env_d("WDRIVE", 0), st);
    if (tune) {
        OrfWheel *m = calloc(1, sizeof(OrfWheel));
        OrfTuneIn in;
        OrfTuneOut out;
        memset(&in, 0, sizeof(in));
        /* the scenarios at the game's full force (TUNE_GAIN): the slider scales the loop after, its worst case at 100 % */
        in.rotation = snap, in.gain = env_d("TUNE_GAIN", 1), in.strength = env_d("STRENGTH", 1), in.damper = env_d("CDAMP", 0.1), in.friction = env_d("CFRIC", 0.1), in.car_share = 0.6;
        if (m) {
            orf_tune_model(r, snap, m);
            orf_tune(m, st, &in, &out);
            free(m);
        }
    }
}

/* The calibration in passes (30 November 2026): the half turn and the first pass (cal_run), then passes planned from
   the best reading so far until two in a row agree (orf_cal_converged) or ORF_CAL_PASSES (PASSES: at most that many, 1
   the rule before); the last when two agreed, else the best reading (orf_cal_better), and its settings; each pass printed. Returns the number of passes
   (0: failed). */
static int cal_passes(OrfWheel *w, double err_deg, OrfCal *c, OrfCalResult *r, OrfCalSettings *st, double peak, int tune, double *snap,
                      double *rot_deg, double *t_end) {
    int n = 1, max = (int)env_d("PASSES", ORF_CAL_PASSES);
    OrfCalResult last;
    OrfCalSettings slast;
    *snap = cal_run(w, err_deg, c, rot_deg, t_end);
    if (!(c->state == ORF_CAL_DONE && orf_cal_result(c, r))) return 0;
    cal_settings(r, *snap, peak, tune, st);
    printf("  pass 1: acceleration %.0f rad/s^2, delay %.1f ms, friction %.4f, resonance %.1f Hz (cut %.1f), loop stiffness %.2f, fit %.4f, %.1f s\n", st->accel,
           1000.0 * (r->latency + r->filter), r->friction, st->res_found, st->res_hz, st->loop_k, r->fit_rms, r->duration);
    last = *r, slast = *st;
    while (n < max) {
        OrfCalResult r2;
        OrfCalSettings s2;
        int conv;
        cal_more(w, c, 0.5 * *snap, r, n, t_end);
        if (!(c->state == ORF_CAL_DONE && orf_cal_result(c, &r2))) {
            printf("  pass %d: stopped (why %d, phase %d, step %d): the best of the others kept%c", n + 1, c->why, c->phase, c->step_i, 10);
            break;
        }
        orf_cal_merge_travel(&r2, r);
        cal_settings(&r2, *snap, peak, tune, &s2);
        conv = orf_cal_converged(&last, &slast, &r2, &s2);
        n++;
        printf("  pass %d: acceleration %.0f rad/s^2, delay %.1f ms, friction %.4f, resonance %.1f Hz (cut %.1f), loop stiffness %.2f, fit %.4f, %.1f s%s\n", n,
               s2.accel, 1000.0 * (r2.latency + r2.filter), r2.friction, s2.res_found, s2.res_hz, s2.loop_k, r2.fit_rms, r2.duration,
               conv ? ": the same as the last, done" : "");
        /* the converged pass, else the best so far (orf_cal_better) */
        if (orf_cal_better(r, &r2) || (conv && r2.rigid && r2.accel > 0)) *r = r2, *st = s2;
        last = r2, slast = s2;
        if (conv) break;
    }
    printf("  kept: pass %d\n", r->pass + 1);
    return n;
}

/* A profile's parts changed one by one (what makes a machine gun, a drive's curve): its axis's noise (units of the half
   range) and bits, its firmware's friction, its updates' cut and hold, its play, its drive's curve (the exponent of its
   force against the level) and dead zone; the same in the calibration's wheel and the loop's. */
static void wheel_overrides(OrfWheel *wh) {
    if (getenv("W_NOISE")) wh->noise = (float)env_d("W_NOISE", 0);
    if (getenv("W_BITS")) wh->bits = (int)env_d("W_BITS", 16);
    if (getenv("W_FW")) wh->fw_friction = (int)env_d("W_FW", 0);
    if (getenv("W_GLITCH")) wh->upd_glitch = (float)env_d("W_GLITCH", 0);
    if (getenv("W_PERIOD")) wh->upd_period = (float)env_d("W_PERIOD", 0);
    if (getenv("W_BACKLASH")) wh->backlash = (float)env_d("W_BACKLASH", 0);
    if (getenv("W_CURVE")) wh->curve = (float)env_d("W_CURVE", 1);
    if (getenv("W_DEAD")) wh->dead = (float)env_d("W_DEAD", 0);
    /* its software's settings (the player's, left as they are): a centring spring (N m/rad), a damping (N m s/rad), a
       smooth friction (N m), a simulated inertia (kg m^2), its force filter (s), its power (a share), the motor's
       cogging (N m) */
    if (getenv("W_SPRING")) wh->spring = (float)env_d("W_SPRING", 0);
    if (getenv("W_SWDAMP")) wh->sw_damp = (float)env_d("W_SWDAMP", 0);
    if (getenv("W_SWFRIC")) wh->sw_fric = (float)env_d("W_SWFRIC", 0), wh->sw_fric_v = wh->sw_fric_v > 0 ? wh->sw_fric_v : 1.0f;
    if (getenv("W_SWINERTIA")) wh->sw_inertia = (float)env_d("W_SWINERTIA", 0), wh->sw_inertia_hz = wh->sw_inertia_hz > 0 ? wh->sw_inertia_hz : 30.0f;
    if (getenv("W_FILTER")) wh->filter = (float)env_d("W_FILTER", 0);
    if (getenv("W_POWER")) wh->power = (float)env_d("W_POWER", 1);
    if (getenv("W_COG")) wh->cogging = (float)env_d("W_COG", 0), wh->cog_period = wh->cog_period > 0 ? wh->cog_period : 6.0f;
    /* its firmware past a level (W_SAT, the slope past it W_SATSLOPE), its force's rate limit (W_SLEW, the peak a
       second); the wheel's own values (W_J, W_PEAK, W_COUL, W_STICK, W_VISC, W_LAGIN, W_LAGOUT, W_COGP) */
    if (getenv("W_SAT")) wh->sat = (float)env_d("W_SAT", 0), wh->sat_slope = (float)env_d("W_SATSLOPE", 0.3);
    if (getenv("W_SLEW")) wh->slew = (float)env_d("W_SLEW", 0);
    if (getenv("W_J")) wh->inertia = (float)env_d("W_J", 0.05);
    if (getenv("W_PEAK")) wh->peak = (float)env_d("W_PEAK", 10);
    if (getenv("W_COUL")) wh->coulomb = (float)env_d("W_COUL", 0);
    if (getenv("W_STICK")) wh->stiction = (float)env_d("W_STICK", 0);
    if (getenv("W_VISC")) wh->viscous = (float)env_d("W_VISC", 0);
    if (getenv("W_LAGIN")) wh->lag_in = (float)env_d("W_LAGIN", 0.002);
    if (getenv("W_LAGOUT")) wh->lag_out = (float)env_d("W_LAGOUT", 0.002);
    if (getenv("W_COGP")) wh->cog_period = (float)env_d("W_COGP", 15);
}

/* The calibration of a wheel on the desk (ffbcal's): its settings for the game's damper and friction coefficients 0.1
   and the peak torque when known (0 else); its result in *res when given. 0: failed. */
static int ffbloop_calibrate(int prof, double peak_known, OrfCalSettings *st, OrfCalResult *res) {
    /* TUNE 1: then the scenarios on the wheel's model, as the launcher does (orf_ffbtune.h), at GAIN and STRENGTH; the
       passes (cal_passes) */
    OrfWheel *w = calloc(1, sizeof(OrfWheel));
    OrfCal *c = calloc(1, sizeof(OrfCal));
    OrfCalResult r;
    double snap, rd, te;
    int ok;
    if (!w || !c) return 0;
    orf_wheel_profile(w, prof);
    wheel_overrides(w);
    ok = cal_passes(w, 0.0, c, &r, st, peak_known, env_d("TUNE", 0) > 0, &snap, &rd, &te) > 0;
    if (ok && env_d("TUNE", 0) > 0)
        printf("ffbloop: the scenarios: loop stiffness %.2f, clip margin %.2f, standstill %.2f, software spring %.3f, damping off %.3f, min force %.3f, "
               "friction comp %.3f\n", st->loop_k, st->clip_margin, st->standstill, st->sw_spring, st->damp_comp, st->min_force, st->friction_comp);
    if (ok && res) *res = r;
    free(w);
    free(c);
    return ok;
}

static int ffbloop_main(const char *veh, float kmh, const char *csv) {
    float zero[3] = {0, 0, 0};
    double fps = env_d("FPS", 160), range = env_d("RANGE", 540), gain = env_d("GAIN", 1), secs = env_d("SECS", 4),
           defl = env_d("DEFL", 10) * 3.14159265 / 180.0, wt = env_d("WT", 15), damp = env_d("DAMP", 0.1), share = env_d("DSHARE", 1),
           minf = env_d("MINF", 0), fcomp = env_d("FCOMP", 0), full = env_d("FULL", 0), accel = env_d("ACCEL", 400), tau = env_d("TAU", 0.008),
           turn = env_d("TURN", 0), t_turn = -1, let_go = 0, half_dev, k_axis = 1.0, rot_drive = 0, u_cmd = 0, u_ext = 0,
           ht = env_d("HT", 5), wv = env_d("WV", 600) * 3.14159265 / 180.0, stop_rad = 0, pen_max = -1e9, pen_hold = 0, tq_hold = 0,
           back_min = 1e9, t_peak = -1, t_off = -1, v_in = 0, v_out = 0, hold_avg = 0, hold_q = 0, hold_n = 0, chatter = 0, chatter_n = 0, peak_t = 0, mavg = 0;
    int live = (int)env_d("LIVE", 1), prof = (int)env_d("PROFILE", -1), cal = (int)env_d("CAL", 0), steer = (int)env_d("STEER", 0),
        scen = getenv("SCEN") ? (!strcmp(getenv("SCEN"), "push") ? 1 : !strcmp(getenv("SCEN"), "slam") ? 2 : !strcmp(getenv("SCEN"), "grip") ? 3
                                 : !strcmp(getenv("SCEN"), "drift") ? 4 : !strcmp(getenv("SCEN"), "corner") ? 5 : !strcmp(getenv("SCEN"), "park") ? 6
                                 : !strcmp(getenv("SCEN"), "kerb") ? 7 : 0) : 0,
        stop_cross = 0, stop_side = 0, mg_on = 0;
    /* SCEN grip: a relaxed hand holds the rim where it let it go (HK N m/rad, HC N m s/rad); the knocks of the wheel's
       play and the motor's quick parts measured from a second after the release (ffbloop knocks:) */
    double hk = env_d("HK", 15), hc = env_d("HC", 0.3), grip_at = 0, lp10 = 0, lp100 = 0, band_q = 0, hf_q = 0, mg_n = 0, mg_t0 = 0, ke0 = 0;
    /* the drift's, the corner's and the parking's measures (SCEN drift, corner, park) */
    double hand_now = 0, sc_lp = 0, sc_q = 0, sc_n = 0, m3 = 0, m20 = 0, mq = 0, peak_rate = 0, h_sum = 0, h_q = 0, h_n = 0, h_peak = 0, h_avg = 0,
           max_steer = 0, min_steer = 0, f_sum = 0;
    int sc_rev = 0, sc_side = 0, sc_on = 0;
    /* the game's gain as the wheel's firmware takes it (FW_GAIN) and the gain the port asks of the device: at full, the
       game's gain carried by the levels and the effects' own values (ffb.c, device_ok and fx_carried; ffbp_wheel); the
       rim's force, its peaks and rebounds from the release (ffbloop rim:) */
    int fw_at = (int)env_d("FW_GAIN", ORF_FW_GAIN_LEVEL), rim_side = 0, rim_k = 0, rim_on = 0;
    double dev_asked = HARNESS_DEVICE_GAIN(gain), carried = HARNESS_CARRIED_GAIN(gain), knock_nm = env_d("KNOCK", 0.5), rim_f[11], rim_sum = 0, rim_abs = 0, rim_q = 0, rim_n = 0, rim_dmax = 0, rim_fmax = 0;
    unsigned rim_knocks = 0, rim_rebounds = 0, rim_ms = 0;
    unsigned kn0 = 0, up0 = 0;
    OrfWheel *wh = calloc(1, sizeof(OrfWheel));
    FfbPlayer *pl = calloc(1, sizeof(FfbPlayer));
    FfbModelState ms;
    PhysFfbRef ref;
    PhysInput in;
    FILE *o;
    /* the input thread's samples */
    static double in_t[4096], in_u[4096];
    int nin = 0, i;
    double t = 0, t_sim = 0, next_in = 0, next_tick = 0, next_frame = 0, ingest_at = -1, half, v = kmh / 3.6, t_release = -1, run_end, u_read = 0,
           level = 0, prev_angle = 0;
    PhysFfbStep pend[256];
    FfbTorque ptq[256];
    int npend = 0, nh = 0;
    double swing_max = 0, last_cross = -1, cross_sum = 0;
    int crosses = 0, far_side = 0;
    float ref_t;
    OrfCalSettings st;
    double full_nm = 1, strength_v = 1, fric_lv = 0, upd_iv = 0, t_send = -1, sent_level = 0;
    int dev_fric = 1;
    if (!wh || !pl) return 1;
    memset(&st, 0, sizeof(st));
    if (!phys_load(veh)) {
        printf("load failed: %s\n", phys_status());
        return 1;
    }
    o = fopen(csv, "w");
    if (!o) return 1;
    /* the wheel: a profile of the calibration's (PROFILE), else the one of 29 November 2026's tests (J, VISC, COUL,
       PEAK, ROT, LAGIN, LAGOUT) */
    if (prof >= 0) {
        orf_wheel_profile(wh, prof);
        wheel_overrides(wh);
    } else {
        memset(wh, 0, sizeof(*wh));
        wh->inertia = (float)env_d("J", 0.05);
        wh->viscous = (float)env_d("VISC", 0.02);
        wh->coulomb = wh->stiction = (float)env_d("COUL", 0.03);
        wh->peak = (float)env_d("PEAK", 15);
        wh->rotation = (float)env_d("ROT", range);
        wh->lag_in = (float)env_d("LAGIN", 0.002);
        wh->lag_out = (float)env_d("LAGOUT", 0.002);
        wh->bits = (int)env_d("QBITS", 16);
        orf_wheel_reset(wh, 1e-4);
    }
    wh->fw_gain = (float)dev_asked;
    wh->fw_gain_at = fw_at;
    /* the port's settings: the blank profile's (the game's range, 400 rad/s^2 and 8 ms, no minimum force nor
       friction compensation, the damping at 100 %), or the calibration's (CAL, KNOWN: the peak torque known) */
    half = 0.5 * range * 3.14159265 / 180.0;
    half_dev = half;
    if (cal) {
        if (!ffbloop_calibrate(prof >= 0 ? prof : ORF_WHEEL_DD15, env_d("KNOWN", 0) > 0 ? wh->peak : 0, &st, 0)) {
            printf("ffbloop: the calibration failed\n");
            return 1;
        }
        half = half_dev = 0.5 * st.rotation * 3.14159265 / 180.0;
        accel = st.accel, tau = 0.001 * st.latency_ms, minf = st.min_force, fcomp = st.friction_comp, share = st.damping, wt = st.torque;
        /* LAT_MS, FILTER_MS: the calibration's loop delay and its software's filter replaced (the experiments) */
        if (getenv("LAT_MS")) tau = 0.001 * env_d("LAT_MS", 8), st.latency_ms = env_d("LAT_MS", 8);
        if (getenv("FILTER_MS")) st.filter_ms = env_d("FILTER_MS", 0);
        printf("ffbloop: calibrated: rotation %.0f, acceleration %.0f, latency %.1f ms, minimum force %.3f, friction compensation %.3f, damping %.0f %%, "
               "torque %.1f\n", st.rotation, st.accel, st.latency_ms, st.min_force, st.friction_comp, 100.0 * st.damping, st.torque);
    }
    if (steer) {
        /* the car's own rotation inside the wheel's (steering.c): the wheel's as the game knows it, the car's or RANGE */
        double hw = 2.0 * half_dev * 180.0 / 3.14159265, car = env_d("CROT", 0) > 0 ? env_d("CROT", 0) : range;
        rot_drive = car < hw ? car : hw;
        k_axis = hw / rot_drive;
        half = half_dev = 0.5 * rot_drive * 3.14159265 / 180.0;
        /* the stop where the real wheel reaches the full command */
        stop_rad = 0.5 * wh->rotation * 3.14159265 / 180.0 / k_axis;
        printf("ffbloop: the car's rotation %.0f deg, the wheel's %.0f: driven at %.0f deg, the axis x %.2f, the stop at %.1f deg\n", car, hw, rot_drive,
               k_axis, stop_rad * 180.0 / 3.14159265);
    }
    phys_ffb_detail(1);
    g_shift_mode = 3;
    place(zero, 0);
    phys_ffb_reference(&ref);
    ref_t = ffbm_reference(&ref, (float)half);
    /* the force per car (ffbmodel.h, ffbm_full_m: the car's real force, the only one since 30 November 2026); MULT the
       HDV's SteeringFFBMult (the car's, NOMULT 1: 1, the model before it), STRENGTH the share of the wheel's force
       (~FFB Wheel Strength) */
    {
        double mult = getenv("MULT") ? env_d("MULT", 1) : env_d("NOMULT", 0) > 0 ? 1.0 : phys_hdv("CONTROLS", "SteeringFFBMult", 0, 1.0f);
        double strength = env_d("STRENGTH", 1), held = ref_t * (env_d("PS", 0) > 0 ? 1.0 - env_d("PSA", 0.6) : 1.0);
        full_nm = ffbm_full_m(ref_t, (float)held, (float)mult, (float)wt, (float)strength, cal && st.clip_margin > 0 ? (float)st.clip_margin : 1.0f);
        strength_v = strength;
        printf("ffbloop: the car's real force, SteeringFFBMult %.2f, held at the reference %.2f N m: level 1 for %.2f N m of the car, the wheel's force "
               "at %.0f %%\n", mult, held, full_nm, 100.0 * strength);
    }
    /* effects level Full (FULL): the friction effect of the controller file (0.1), a share of the car's range on the
       wheel (ffb.c, friction_share), less the compensation, played by the device (its gain), or by the player's thread
       (the calibration's ~FFB Device Friction 0) */
    {
        double whole = full_nm / strength_v, car = 2.0 * ref_t < whole ? 2.0 * ref_t : whole, fshare = whole > 0 ? car / whole : 1.0;
        fric_lv = full > 0 ? fmax(-1.0, fmin(1.0, env_d("FRIC", 0.1) * fshare - fcomp / (gain > 0.05 ? gain : 0.05))) : 0.0;
        /* LEGACY: the rule of 29 November 2026, the device's friction effect always */
        dev_fric = env_d("LEGACY", 0) > 0 || !(cal && !st.device_friction);
        wh->effect_friction = dev_fric ? (float)(fric_lv * carried * wh->peak * (fw_at == ORF_FW_GAIN_NONE ? 1.0 : dev_asked)) : 0.0f;
    }
    ffbm_reset(&ms, 0.5f * (ref.hop[0] + ref.hop[1]));
    ffbp_init(pl, live);
#ifdef FFBP_BAND
    ffbp_band(pl, ms.hop);
#endif
    pl->rule0 = env_d("LEGACY", 0) > 0;

    pl->ref = ref_t;
    pl->wheel_nm = (float)wt;
    pl->min_force = (float)minf;
    ffbp_wheel(pl, (float)accel, (float)tau, (float)half_dev, (float)gain);
    ffbp_scale(pl, (float)full_nm, (float)strength_v);
    {
        /* the calibration's corrections to the target response (CAL), else a wheel not measured (NOTARGET 1: none of
           them, the rule of before: no rate filter, the tick's own) */
        FfbWheelCal wc;
        memset(&wc, 0, sizeof(wc));
        wc.dead = (float)minf;
        if (cal) {
            int k;
            wc.noise = (float)st.noise, wc.quantum = (float)st.quantum, wc.filter = (float)(0.001 * st.filter_ms);
            wc.res_hz = (float)st.res_hz, wc.res_peak = (float)st.res_peak, wc.update = (float)(0.001 * st.update_ms);
            for (k = 0; k < FFB_CURVE_NODES; k++) wc.curve[k] = (float)st.curve[k];
            wc.sw_spring = (float)st.sw_spring, wc.damp_comp = (float)st.damp_comp;
            upd_iv = env_d("LEGACY", 0) > 0 ? 0.0 : 0.001 * st.update_ms;
            /* UPDATE_MS, RES_HZ: the calibration's update interval and resonance replaced (the experiments) */
            if (getenv("UPDATE_MS")) wc.update = (float)(0.001 * env_d("UPDATE_MS", 0)), upd_iv = wc.update;
            if (getenv("RES_HZ")) wc.res_hz = (float)env_d("RES_HZ", 0);
        }
        ffbp_target(pl, &wc, (float)k_axis);
        printf("ffbloop: the target: noise %.2e, rate filter %.1f ms, the loop's delay %.1f ms (the device's %.1f), lead %d, notch %d (%.1f Hz x %.2f), "
               "curve %.3f %.3f %.3f %.3f %.3f, updates every %.1f ms, friction by the %s\n",
               pl->wcs.noise, 1000.0 * pl->wcs.t_rate, 1000.0 * pl->tau, 1000.0 * pl->wcs.tau_dev, pl->wcs.eq_on, pl->wcs.notch_on, wc.res_hz, wc.res_peak,
               wc.curve[0], wc.curve[1], wc.curve[2], wc.curve[3], wc.curve[4], 1000.0 * upd_iv, dev_fric ? "device" : "thread");
    }
    ffbp_damping(pl, (float)damp, (float)share);
    ffbp_loop(pl, cal && st.loop_k > 0 && !getenv("LOOPK") ? (float)st.loop_k : (float)env_d("LOOPK", 1), cal ? (float)st.standstill : (float)env_d("STILL", 0));
    if (!dev_fric) ffbp_friction(pl, (float)fric_lv);
    ffbp_stop(pl, k_axis > 1.001);
    /* CARGAIN 0: the car's force off (the stop alone) */
    if (getenv("CARGAIN")) pl->out_gain = (float)env_d("CARGAIN", 1);
    ffbp_power(pl, env_d("PS", 0) > 0, (float)env_d("PSA", 0.6), (float)env_d("PSV", 0));
    if (pl->stop_on) printf("ffbloop: the soft stop: %.2f level per command past it, %.3f per command a second\n", pl->stop_k, pl->stop_d);
    pl->target = 1;
    pl->gain = 1;
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    {
        PhysFfbStep junk[64];
        while (phys_ffb_steps(junk, 64) > 0) {
        }
    }
    printf("ffbloop: %s at %.0f km/h, %s, %.0f fps, wheel J %.3f visc %.3f coul %.3f dead %.2f filter %.1f ms peak %.1f rot %.0f deg, range %.0f, "
           "strength %.2f, wheel torque %.1f, damping %.3f x %.2f, reference %.2f N m\n",
           veh, kmh, live ? "live" : "28 November", fps, wh->inertia, wh->viscous, wh->coulomb, wh->dead, 1000.0 * wh->filter, wh->peak, wh->rotation,
           2.0 * half * 180.0 / 3.14159265, gain, wt, damp, share, ref_t);
    fprintf(o, "t,phase,angle_deg,rate,motor,level,u,base,k_u,lag,speed,torque,u_rack\n");
    set_aid("Throttle Control", 3);
    run_end = 40.0;
    while (t < run_end) {
        const double dt = 1e-4;
        /* the wheel: the hand holds it straight until the release */
        {
            double aim = 0, hand;
            if (t_turn >= 0) {
                double s = fmin(1.0, (t - t_turn) / turn);
                aim = defl * s * s * (3.0 - 2.0 * s);
            }
            hand = t_release < 0 ? -300.0 * (wh->angle - aim) - 6.0 * wh->rate : 0.0;
            if (t_release >= 0 && (scen == 3 || scen == 7)) hand = -hk * (wh->angle - grip_at) - hc * wh->rate;
            if (t_release >= 0 && scen >= 4 && scen <= 6) {
                /* drift, corner, park: a firm hand to its aim, a light one, none (the scenarios' own timeline) */
                double tt = t - t_release, half_w = 0.5 * wh->rotation * 3.14159265 / 180.0, q, aim2;
                if (scen == 6) {
                    double a1 = fmin(1.0, fmax(0.0, tt)), a2 = fmin(1.0, fmax(0.0, tt - 2.0));
                    aim2 = 30.0 * 3.14159265 / 180.0 * (a1 * a1 * (3.0 - 2.0 * a1) - a2 * a2 * (3.0 - 2.0 * a2));
                    hand = -300.0 * (wh->angle - aim2) - 6.0 * wh->rate;
                } else {
                    q = fmin(1.0, tt);
                    aim2 = env_d("CORNER", 0.25) * half_w / k_axis * q * q * (3.0 - 2.0 * q);
                    if (scen == 5 || tt < 2.25) {
                        hand = -300.0 * (wh->angle - aim2) - 6.0 * wh->rate;
                        grip_at = wh->angle;
                    } else if (tt < 3.75) {
                        hand = -env_d("HK", 3.0) * (wh->angle - grip_at) - env_d("HC", 0.1) * wh->rate;
                    } else {
                        hand = 0;
                    }
                }
                hand_now = hand;
            }
            if (t_release >= 0 && scen == 1) {
                /* push: into the stop with a torque rising to HT in 1 s, held 2 s, then let go */
                double tt = t - t_release;
                hand = tt < 3.0 ? ht * fmin(1.0, tt) : 0.0;
                if (tt >= 3.0 && t_off < 0) t_off = t;
            } else if (t_release >= 0 && scen == 2 && t_off < 0) {
                /* slam: spun towards the stop at WV, let go 5 degrees before it */
                hand = fmax(-ht * 4.0, fmin(ht * 4.0, 2.0 * (wv - wh->rate)));
                if (wh->angle >= stop_rad - 5.0 * 3.14159265 / 180.0) t_off = t;
            }
            prev_angle = wh->angle;
            u_read = orf_wheel_step(wh, level, hand);
            /* the command the game reads: the axis scaled to the car's rotation, clipped; past it, the stop's */
            u_ext = k_axis * u_read;
            u_cmd = u_ext > 1.0 ? 1.0 : u_ext < -1.0 ? -1.0 : u_ext;
        }
        nh++;
        /* the input thread */
        if (t >= next_in) {
            in_t[nin % 4096] = t;
            in_u[nin % 4096] = u_cmd;
            nin++;
            next_in += 0.0087;
        }
        /* the frame's start: its steps, up to now */
        if (t >= next_frame) {
            if (ingest_at >= 0) {
                /* the last frame's steps reach the force feedback at its end (now) */
                for (i = 0; i < npend; i++) ffbp_push(pl, &ptq[i], pend[i].t);
                ffbp_ingested(pl, (float)(1.0 / fps));
                npend = 0;
            }
            while (t_sim + 1.0 / 360.0 <= t + 1e-9) {
                double ts = t_sim + 1.0 / 360.0, u = 0;
                int j, n;
                /* the step's command: the samples interpolated at its own instant */
                for (j = nin - 1; j > 0 && in_t[j % 4096] > ts; j--) {
                }
                if (j <= 0) u = nin ? in_u[0] : 0;
                else if (j + 1 < nin) {
                    double a = (ts - in_t[j % 4096]) / (in_t[(j + 1) % 4096] - in_t[j % 4096]);
                    u = in_u[j % 4096] + a * (in_u[(j + 1) % 4096] - in_u[j % 4096]);
                } else u = in_u[j % 4096];
                in.steer = (float)u;
                in.handbrake = 0;
                if (kmh <= 0) {
                    in.brake = 1.0f;
                    in.throttle = 0;
                } else if (scen == 4 && t_release >= 0 && ts - t_release >= 2.0 && ts - t_release < 5.5) {
                    /* the drift: the handbrake and full throttle for 0.25 s, then the throttle held */
                    double tt = ts - t_release;
                    in.brake = 0;
                    in.handbrake = tt < 2.25 ? 1.0f : 0.0f;
                    in.throttle = tt < 2.25 ? 1.0f : tt < 3.75 ? 0.35f : 0.3f;
                } else {
                    float e = (float)v - phys_speed();
                    in.throttle = fmaxf(0.0f, fminf(1.0f, 0.4f + 0.3f * e));
                    in.brake = e < -1.0f ? fminf(1.0f, -0.2f * (e + 1.0f)) : 0.0f;
                }
                phys_step(&in, 1.0f / 360.0f);
                t_sim = ts;
                n = phys_ffb_steps(pend + npend, 256 - npend);
                for (j = 0; j < n; j++) ffbm_step(&pend[npend + j], (float)half, &ms, &ptq[npend + j]);
                npend += n;
            }
            ingest_at = t;
            next_frame += 1.0 / fps;
        }
        /* the player's thread: its level held on the device (+ towards Steer Left, the axis's way is the other) */
        if (t >= next_tick) {
            float lv;
            pl->u_ext = (float)u_ext;
            pl->ext = 1;
            lv = ffbp_tick(pl, 0.0025, 1, (float)u_cmd);
            /* sent as ffb.c sends it: 10,000 x the level, cut towards zero, when it changed and at most every ~FFB Wheel
               Update; the device's gain (dev_asked) on the wheel's firmware (fw_gain, fw_gain_at) */
            {
                double nl = -(double)(int)(10000.0f * lv) / 10000.0;
                if (nl != sent_level && (upd_iv <= 0 || t_send < 0 || t - t_send >= upd_iv - 1e-9)) {
                    sent_level = nl;
                    t_send = t;
                }
                level = sent_level;
            }
            /* the thread finds the axis noisy (ffb.c's rule: past four times a clean 16-bit one's): its friction then,
               not the device's */
            if (dev_fric && full > 0 && live && !pl->rule0 && pl->wcs.win_n >= 4 && pl->wcs.noise_live > 4.0f * pl->wcs.scale / (32767.0f * 3.4641016f)) {
                dev_fric = 0;
                wh->effect_friction = 0;
                ffbp_friction(pl, (float)fric_lv);
                printf("ffbloop: at %.2f s the axis read noisy (%.2e): the column's friction by the thread\n", t, pl->wcs.noise_live);
            }
            next_tick += 0.0025;
        }
        /* the release, once at speed (or after 2 s at rest; at 30 s whatever the speed) */
        if (t_release < 0 && t_turn < 0 && ((kmh > 0 && phys_speed() >= v - 0.3) || kmh <= 0 || t > 30.0) && t > 2.0) {
            if (turn > 0) {
                t_turn = t;
            } else {
                t_release = t;
                if (scen == 7) {
                    /* the kerb: 10 m ahead, 40 m long, the wheel held where it is */
                    float pos[3], rot[9];
                    phys_pose(pos, rot);
                    g_kerb_z = pos[2] - 10.0f;
                    g_ffb_ground = 2;
                    run_end = t + 3.5;
                } else if (scen < 4) {
                    wh->angle = defl;
                    wh->rate = 0;
                    run_end = t + secs;
                } else {
                    run_end = t + (scen == 4 ? 7.0 : scen == 5 ? 4.0 : 3.5);
                }
            }
        }
        if (t_release < 0 && t_turn >= 0 && t >= t_turn + turn + 0.5) {
            t_release = t;
            run_end = t + secs;
        }
        if (t_release == t) {
            let_go = wh->angle * 180.0 / 3.14159265;
            grip_at = wh->angle;
        }
        if (t_release >= 0 && t >= t_release + 1.0) {
            /* the machine gun's measures: the play's knocks, the motor's force between 10 and 100 Hz and above */
            double f = wh->force;
            if (!mg_on) {
                mg_on = 1;
                kn0 = wh->knocks, ke0 = wh->knock_e, up0 = wh->updates, mg_t0 = t;
                lp10 = lp100 = f;
            }
            lp10 += (f - lp10) * (1.0 - exp(-dt * 2.0 * 3.14159265 * 10.0));
            lp100 += (f - lp100) * (1.0 - exp(-dt * 2.0 * 3.14159265 * 100.0));
            band_q += (lp100 - lp10) * (lp100 - lp10);
            hf_q += (f - lp100) * (f - lp100);
            mg_n += 1;
        }
        if (scen && stop_rad > 0 && t_release >= 0) {
            /* the stop: how far past it, held and at most; after the hand let go, how far back inside and how often
               the wheel crossed the stop's edge again */
            double pen = (wh->angle - stop_rad) * 180.0 / 3.14159265;
            if (pen > pen_max) {
                pen_max = pen;
                t_peak = t;
            }
            if (scen == 1 && t_off < 0 && t - t_release <= 3.0) {
                pen_hold = pen;
                tq_hold = -pl->stop_level * carried * (fw_at == ORF_FW_GAIN_NONE ? 1.0 : dev_asked) * wh->peak;
                /* the motor's quick part while the hand holds the wheel in the stop (its last second) */
                if (t - t_release >= 2.0) {
                    hold_avg += (wh->force - hold_avg) * (dt / 0.05);
                    hold_q += (wh->force - hold_avg) * (wh->force - hold_avg);
                    hold_n += 1;
                } else {
                    hold_avg = wh->force;
                }
            }
            /* the wheel's speed into the stop (the first crossing of its edge) and out of it (the first after) */
            if (pen > 0 && v_in == 0 && wh->rate > 0) v_in = wh->rate * 180.0 / 3.14159265;
            if (t_off >= 0 && (scen == 1 || t > t_peak)) {
                if (pen < back_min) back_min = pen;
                if (pen > 0.05) {
                    if (stop_side < 0) stop_cross++;
                    stop_side = 1;
                } else if (pen < -0.05) {
                    if (stop_side > 0) stop_cross++;
                    stop_side = -1;
                }
                if (pen < 0 && v_out == 0 && wh->rate < 0 && pen_max > 0) v_out = -wh->rate * 180.0 / 3.14159265;
            }
            if (scen == 1 && run_end < t_release + 6.0) run_end = t_release + 6.0;
            if (scen == 2 && run_end < t_release + 4.0) run_end = t_release + 4.0;
        }
        if (t_release >= 0) {
            double a = wh->angle * 180.0 / 3.14159265, f = wh->force;
            if (t > run_end - 1.0) {
                if (fabs(a) > swing_max) swing_max = fabs(a);
                /* the motor's quick part: what a 50 ms average does not hold (a buzz, a chatter) */
                mavg += (f - mavg) * (dt / 0.05);
                chatter += (f - mavg) * (f - mavg), chatter_n += 1;
                if (fabs(f) > peak_t) peak_t = fabs(f);
            } else {
                mavg = f;
            }
            /* a crossing of the centre once the wheel was 0.05 degree past it since the last */
            if (fabs(a) > 0.05) far_side = a > 0 ? 1 : -1;
            if (far_side && far_side * a < 0) {
                if (last_cross >= 0) {
                    cross_sum += t - last_cross;
                    crosses++;
                }
                last_cross = t;
                far_side = 0;
            }
        }
        if (t_release >= 0 && (nh % 10) == 0) {
            /* the rim's force every millisecond: its mean and rms, its largest change over 10 ms, the changes past KNOCK
               (counted once each), the rim's speed reversing past 20 degrees a second each way */
            double f = wh->force, r = wh->rate * 180.0 / 3.14159265, d;
            int side = r > 20.0 ? 1 : r < -20.0 ? -1 : 0;
            rim_f[rim_ms % 11] = f;
            rim_ms++;
            rim_sum += f, rim_abs += fabs(f), rim_q += f * f, rim_n += 1;
            if (fabs(f) > rim_fmax) rim_fmax = fabs(f);
            if (rim_ms > 10) {
                d = fabs(f - rim_f[(rim_ms - 11) % 11]);
                if (d > rim_dmax) rim_dmax = d;
                if (d > knock_nm && !rim_k) rim_knocks++;
                rim_k = d > knock_nm;
            }
            if (side && rim_side && side != rim_side) rim_rebounds++;
            if (side) rim_side = side;
            rim_on = 1;
        }
        if (scen >= 4 && scen <= 6 && t_release >= 0) {
            double tt = t - t_release, a = wh->angle * 180.0 / 3.14159265, f = wh->force;
            if (scen == 4 && tt >= 2.25) {
                /* the wheel's own swing: its angle less its 2 Hz low-pass; the motor's 3 to 20 Hz */
                if (!sc_on) sc_on = 1, sc_lp = a, m3 = m20 = f;
                sc_lp += (a - sc_lp) * (1.0 - exp(-dt * 2.0 * 3.14159265 * 2.0));
                m3 += (f - m3) * (1.0 - exp(-dt * 2.0 * 3.14159265 * 3.0));
                m20 += (f - m20) * (1.0 - exp(-dt * 2.0 * 3.14159265 * 20.0));
                if (tt >= 2.5) {
                    double hp = a - sc_lp;
                    int sg = hp > 0.5 ? 1 : hp < -0.5 ? -1 : 0;
                    sc_q += hp * hp, mq += (m20 - m3) * (m20 - m3), sc_n += 1;
                    if (sg && sc_side && sg != sc_side) sc_rev++;
                    if (sg) sc_side = sg;
                    if (fabs(wh->rate) * 180.0 / 3.14159265 > peak_rate) peak_rate = fabs(wh->rate) * 180.0 / 3.14159265;
                }
                if (a > max_steer) max_steer = a;
                if (a < min_steer) min_steer = a;
            }
            if ((scen == 5 && tt >= 3.0) || (scen == 6 && tt >= 1.2 && tt < 2.0)) {
                /* the force the driver holds: the hand's torque (its mean and its quick part over a 50 ms mean) */
                if (h_n == 0) h_avg = -hand_now;
                h_avg += (-hand_now - h_avg) * (dt / 0.05);
                h_sum += -hand_now, h_q += (-hand_now - h_avg) * (-hand_now - h_avg), h_n += 1, f_sum += f;
            }
            if (scen == 6 && fabs(hand_now) > h_peak) h_peak = fabs(hand_now);
        }
        (void)prev_angle;
        if ((nh % 10) == 0)
            fprintf(o, "%.4f,%s,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.5f,%.2f,%.4f,%.5f\n", t, t_release < 0 ? "held" : "free",
                    wh->angle * 180.0 / 3.14159265, wh->rate, wh->force, level, u_read, pl->s[pl->cur % FFBP_RING].base, pl->s[pl->cur % FFBP_RING].k_u,
                    pl->lag, phys_speed() * 3.6f, pl->torque, pl->u_r);
        t += dt;
    }
    set_aid("Throttle Control", 0);
    if (scen && stop_rad > 0)
        printf("ffbloop stop: %s at %.1f deg; past it at most %.2f deg%s; after the hand: back inside to %.2f deg past it, %d crossings of the stop, "
               "the wheel at %.2f deg; in at %.0f deg/s, out at %.0f deg/s\n",
               scen == 1 ? "push" : "slam", stop_rad * 180.0 / 3.14159265, pen_max,
               scen == 1 ? "" : " (let go 5 deg before)", back_min, stop_cross, wh->angle * 180.0 / 3.14159265, v_in, v_out);
    if (scen == 1 && stop_rad > 0)
        printf("ffbloop stop: held by the hand's %.1f N m: %.2f deg past it, the stop's %.2f N m, the motor's buzz %.3f N m rms\n", ht, pen_hold, tq_hold,
               hold_n > 0 ? sqrt(hold_q / hold_n) : 0.0);
    if (scen == 4)
        printf("ffbloop drift: the wheel from %.1f to %.1f deg; its own swing %.2f deg rms, %.1f reversals a second; the motor's 3 to 20 Hz %.3f N m rms; "
               "fastest %.0f deg/s\n",
               min_steer, max_steer, sc_n > 0 ? sqrt(sc_q / sc_n) : 0.0, sc_n > 0 ? sc_rev / (sc_n * 1e-4) : 0.0, sc_n > 0 ? sqrt(mq / sc_n) : 0.0, peak_rate);
    if (scen == 5 || scen == 6)
        printf("ffbloop %s: the motor gives %.3f N m; the hand holds %.3f N m (its quick part %.4f N m rms)%s%.3f N m\n", scen == 5 ? "corner" : "park",
               h_n > 0 ? f_sum / h_n : 0.0, h_n > 0 ? h_sum / h_n : 0.0,
               h_n > 0 ? sqrt(h_q / h_n) : 0.0, scen == 6 ? ", at most " : ", motor at most ", scen == 6 ? h_peak : peak_t);
    if (rim_on && rim_n > 0) {
        double span = rim_n * 1e-3;
        printf("ffbloop rim: %s, the firmware's gain %.3f %s; the motor's mean %.3f N m, |mean| %.3f, rms %.3f, at most %.3f; the largest change over 10 ms "
               "%.3f N m, %.2f changes past %.2f N m a second; %.2f rebounds a second\n",
               scen == 7 ? "kerb" : scen == 6 ? "park" : scen == 5 ? "corner" : scen == 4 ? "drift" : scen == 3 ? "grip" : "let go", dev_asked,
               fw_at == ORF_FW_GAIN_LEVEL ? "on the level" : fw_at == ORF_FW_GAIN_FORCE ? "on the force" : "ignored", rim_sum / rim_n, rim_abs / rim_n,
               sqrt(rim_q / rim_n), rim_fmax, rim_dmax, rim_knocks / span, knock_nm, rim_rebounds / span);
    }
    printf("ffbloop result: largest swing over the last second %.3f deg; %d crossings of the centre, %.2f Hz; speed %.1f km/h; buzz %.3f N m rms, "
           "motor at most %.2f N m, let go at %.2f deg, the wheel at %.2f deg\n",
           swing_max, crosses, crosses > 0 ? 0.5 / (cross_sum / crosses) : 0.0, phys_speed() * 3.6f, chatter_n > 0 ? sqrt(chatter / chatter_n) : 0.0, peak_t,
           let_go, wh->angle * 180.0 / 3.14159265);
    if (mg_on && t > mg_t0) {
        double span = t - mg_t0;
        printf("ffbloop knocks: %.1f a second, %.3f mJ a second; the motor between 10 and 100 Hz %.3f N m rms, above 100 Hz %.3f N m rms; %.0f updates "
               "taken a second\n",
               (wh->knocks - kn0) / span, 1000.0 * (wh->knock_e - ke0) / span, sqrt(band_q / mg_n), sqrt(hf_q / mg_n), (wh->updates - up0) / span);
    }
    fclose(o);
    free(pl);
    free(wh);
    return 0;
}

/* ---- a force feedback's recording replayed (game/ffbrec.h; PC manual, "The force feedback's recorder"): ffbreplay
   <window.txt> <csv> ----
   The window tools/ffbrec.py replay makes of a recording: the player's settings in force (as ffb.c gave them), every
   frame with the car's torque of its steps as the physics gave it, every tick of the thread (the wheel read, the level
   sent). The recorded steps go into the port's player (ffbmodel.h) at their frames' times, as ffb.c queued them:
   - OPEN 1: at each recorded tick, with its period and the wheel where the recording read it: the levels come back as
     the thread sent them (the recording is whole and the replay true): the difference with the recorded levels;
   - else on a wheel on the desk (PROFILE, the PXN tester's 11 by default; FW_GAIN as ffbloop's; its rotation the
     recording's unless ROT), a hand (HK N m/rad, HC N m s/rad; 15 and 0.3, HK 0 the wheel let go) holding it on the
     path the recorded wheel took, every 2.5 ms a tick: what the wheel does with that car's torque, its peaks and
     rebounds measured as ffbloop's (ffbloop rim:); GAIN replaces the recording's game's gain (FFB Gain).
   Every millisecond to the CSV: the time, the recorded level and command, the replayed level, the wheel's angle and
   its aim (degrees), the motor's force and the hand's (N m).
   RF 1: Real Feel (~Force Feedback Model 2, ffbm_rf_*) on the same steps, its telemetry every fourth step (the rack
   force from the steps' bars torque: RF_K N per N m over the wheel's ratio, the car's steering arm, -5.6415 for the
   Shift Street mod's 180SX, the harness's ffb mode's fit), its call at each frame, the game's value nothing (the car's
   SteeringFFBMult 0, the mods made for the plugin; RF_GAME 1: the port's level in its place), its settings RF_MAX
   (MaxForceAtSteeringRack, 4500), RF_DAMP (6450), RF_SMOOTH (0), RF_GRIP (0), RF_MIX (100), RF_KF (4000), RF_KS (7),
   RF_A (1.5), RF_KR (3), RF_IN (SteerForceInputMax 11500), RF_GIN (the controller file's input max, 11500); the CSV's
   columns rf_out (its level as the device gets it, the game's gain in it), rf_rack (N), rf_still, rf_level (before the
   gain); RF_DRIVE 1 (closed loop): the desk's wheel driven by Real Feel's level instead of the port's. */
/* The rim's measures of ffbloop's (ffbloop rim:): from the replay's start, every millisecond: the motor's force, its
   largest change over 10 ms, the changes past KNOCK N m over 10 ms (each counted once), the rim's speed reversing past
   20 degrees a second each way. */
typedef struct RimMeasure {
    double f[11], sum, abs, q, n, dmax, fmax;
    unsigned ms, knocks, rebounds;
    int side, k;
} RimMeasure;

static void rim_update(RimMeasure *m, const OrfWheel *wh, double t, double knock_nm) {
    double f = wh->force, r = wh->rate * 180.0 / 3.14159265, d;
    int side = r > 20.0 ? 1 : r < -20.0 ? -1 : 0;
    if (((long long)(t * 1e4 + 0.5)) % 10 != 0) return;
    m->f[m->ms % 11] = f;
    m->ms++;
    m->sum += f, m->abs += fabs(f), m->q += f * f, m->n += 1;
    if (fabs(f) > m->fmax) m->fmax = fabs(f);
    if (m->ms > 10) {
        d = fabs(f - m->f[(m->ms - 11) % 11]);
        if (d > m->dmax) m->dmax = d;
        if (d > knock_nm && !m->k) m->knocks++;
        m->k = d > knock_nm;
    }
    if (side && m->side && side != m->side) m->rebounds++;
    if (side) m->side = side;
}

static void rim_print(const RimMeasure *m, const char *what, double dev_asked, int fw_at, double knock_nm) {
    double span = m->n * 1e-3;
    if (!(m->n > 0)) return;
    printf("ffbloop rim: %s, the firmware's gain %.3f %s; the motor's mean %.3f N m, |mean| %.3f, rms %.3f, at most %.3f; the largest change over 10 ms "
           "%.3f N m, %.2f changes past %.2f N m a second; %.2f rebounds a second\n",
           what, dev_asked, fw_at == ORF_FW_GAIN_LEVEL ? "on the level" : fw_at == ORF_FW_GAIN_FORCE ? "on the force" : "ignored", m->sum / m->n, m->abs / m->n,
           sqrt(m->q / m->n), m->fmax, m->dmax, m->knocks / span, knock_nm, m->rebounds / span);
}

typedef struct RpLine {
    char kind;
    double t;
    int first, n; /* a frame's or a tick's values (rv) and, a frame's, its first step (rs); a text's (txt) */
} RpLine;

static float rp_kv(const char *text, const char *key, float def) {
    char k[48];
    const char *p;
    snprintf(k, sizeof(k), " %s=", key);
    p = strstr(text, k);
    if (!p && !strncmp(text, k + 1, strlen(k + 1))) p = text - 1;
    return p ? (float)atof(p + strlen(k)) : def;
}

/* The steps' band of the recording: its "settings" line's band (since 30 November 2026), else its "car" line's hop. */
static float rp_band;

/* The player's settings as ffb.c's out_settings gave them (its "settings" and "wheelcal" lines). */
static void rp_settings(FfbPlayer *pl, const char *s, const char *wcl, double gain_over, float *scale_out, float *half_out) {
    FfbWheelCal wc;
    float gain = gain_over > 0 ? (float)gain_over : rp_kv(s, "gain", 1), scale = rp_kv(s, "scale", 1);
    memset(&wc, 0, sizeof(wc));
    if (wcl) {
        const char *c = strstr(wcl, " curve=");
        wc.noise = rp_kv(wcl, "noise", 0), wc.quantum = rp_kv(wcl, "quantum", 0), wc.filter = rp_kv(wcl, "filter", 0);
        wc.res_hz = rp_kv(wcl, "res_hz", 0), wc.res_peak = rp_kv(wcl, "res_peak", 0), wc.dead = rp_kv(wcl, "dead", 0);
        wc.update = rp_kv(wcl, "update", 0), wc.sw_spring = rp_kv(wcl, "sw_spring", 0), wc.damp_comp = rp_kv(wcl, "damp_comp", 0);
        if (c) sscanf(c + 7, "%f,%f,%f,%f,%f", &wc.curve[0], &wc.curve[1], &wc.curve[2], &wc.curve[3], &wc.curve[4]);
    }
    pl->ref = rp_kv(s, "ref", 0);
    pl->wheel_nm = rp_kv(s, "wheel_nm", 0);
    pl->out_gain = rp_kv(s, "out_gain", 1);
    pl->min_force = rp_kv(s, "min_force", 0);
    pl->sign = rp_kv(s, "sign", 1);
    ffbp_wheel(pl, rp_kv(s, "accel", 0), rp_kv(s, "latency", 0), rp_kv(s, "half", 0), gain);
    ffbp_scale(pl, rp_kv(s, "full", 1), rp_kv(s, "strength", 1));
#ifdef FFBP_BAND
    ffbp_band(pl, rp_kv(s, "band", rp_band));
#endif
    ffbp_loop(pl, rp_kv(s, "loop_k", 0), rp_kv(s, "still", 0));
    ffbp_target(pl, &wc, scale);
    ffbp_damping(pl, rp_kv(s, "damper", 0), rp_kv(s, "damping_share", 1));
    ffbp_friction(pl, rp_kv(s, "friction", 0));
    ffbp_stop(pl, scale > 1.001f);
    ffbp_power(pl, rp_kv(s, "ps", 0) > 0.5f, rp_kv(s, "ps_assist", 0), rp_kv(s, "ps_speed", 0));
    *scale_out = scale > 0 ? scale : 1.0f;
    *half_out = rp_kv(s, "half", 2.35619449f);
}

static int ffbreplay_main(const char *path, const char *csv) {
    FILE *f = fopen(path, "r"), *o;
    static char line[4096];
    RpLine *ln = 0;
    FfbTorque *rs = 0;
    double *rp_t = 0;
    float *rp_x = 0; /* each step's bars' torque (N m), command, mean wheel ratio (-2: none recorded) */
    float *rv = 0;
    char *txt = 0;
    size_t nl = 0, cl = 0, ns = 0, cs = 0, nv = 0, cv = 0, nt = 0, ct = 0;
    int open_loop = (int)env_d("OPEN", 0), prof = (int)env_d("PROFILE", ORF_WHEEL_PXN_TESTER), fw_at = (int)env_d("FW_GAIN", ORF_FW_GAIN_LEVEL), i;
    double gain_over = env_d("GAIN", 0), hk = env_d("HK", 15), hc = env_d("HC", 0.3);
    const char *set_s = 0, *set_w = 0;
    FfbPlayer *pl = calloc(1, sizeof(FfbPlayer));
    OrfWheel *wh = calloc(1, sizeof(OrfWheel));
    float scale = 1, half = 2.35619449f;
    if (!f || !pl || !wh) {
        printf("ffbreplay: %s cannot be read\n", path);
        return 1;
    }
    /* the window's lines: E settings / wheelcal / mark..., S a step at the time it was queued, F a frame's ingestion, T a
       tick */
    while (fgets(line, sizeof(line), f)) {
        char *p = line;
        RpLine L;
        size_t l = strlen(line);
        while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = 0;
        if (!l || line[0] == '#') continue;
        memset(&L, 0, sizeof(L));
        if (!strncmp(p, "settings ", 9) || !strncmp(p, "wheelcal ", 9) || !strncmp(p, "E ", 2)) {
            /* the settings in force at the window's start ('s', 'w'), then the events inside it in their order ('e') */
            L.kind = p[0] == 'E' ? 'e' : !strncmp(p, "settings ", 9) ? 's' : 'w';
            if (p[0] == 'E') p += 2;
            L.t = -1;
            L.first = (int)nt;
            if (nt + l + 2 > ct) {
                ct = (nt + l + 2) * 2;
                txt = realloc(txt, ct);
            }
            memcpy(txt + nt, p, strlen(p) + 1);
            nt += strlen(p) + 1;
        } else if (p[0] == 'F' || p[0] == 'T') {
            /* F: its time, interval, own, mimic; T: its time, period, the wheel read, its command, past the lock, the level
               sent, the level x 10000 sent, the fade, the steps' clock played */
            double v[12];
            int k = sscanf(p + 2, "%lf %lf %lf %lf %lf %lf %lf %lf %lf", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8]);
            L.kind = p[0];
            L.t = v[0];
            L.first = (int)nv;
            L.n = k - 1;
            if (nv + 10 > cv) {
                cv = (nv + 10) * 2;
                rv = realloc(rv, cv * sizeof(float));
            }
            for (i = 1; i < k; i++) rv[nv++] = (float)v[i];
        } else if (p[0] == 'S') {
            /* when it was queued, its clock, its torque and its parts the player reads, its patches' twist laws */
            double v[28];
            int k = 0, n;
            char *s = p + 1;
            FfbTorque *q;
            while (k < 28 && sscanf(s, "%lf%n", &v[k], &n) == 1) s += n, k++;
            if (k < 26) continue;
            if (ns + 1 > cs) {
                cs = (ns + 1) * 2;
                rs = realloc(rs, cs * sizeof(FfbTorque));
                rp_t = realloc(rp_t, cs * sizeof(double));
                rp_x = realloc(rp_x, cs * 3 * sizeof(float));
            }
            rp_t[ns] = v[1];
            rp_x[3 * ns] = k >= 27 ? (float)v[26] : 0.0f;
            rp_x[3 * ns + 1] = k >= 28 ? (float)v[27] : 0.0f;
            rp_x[3 * ns + 2] = k >= 27 ? (float)(0.5 * (v[17] + v[25])) : -2.0f;
            q = &rs[ns];
            memset(q, 0, sizeof(*q));
            q->felt = (float)v[2], q->base = (float)v[3], q->u_f = (float)v[4], q->stiff_u = (float)v[5], q->rate_f = (float)v[6];
            q->stiff_rate = (float)v[7], q->speed = (float)v[8], q->assist_lost = (float)v[9];
            for (i = 0; i < 2; i++) {
                FfbTwist *w = &q->tw[i];
                const double *a = v + 10 + 8 * i;
                w->k = (float)a[0], w->cap = (float)a[1], w->relax = (float)a[2], w->damp = (float)a[3], w->n_axis = (float)a[4], w->body = (float)a[5],
                w->du = (float)a[6], w->r = (float)a[7];
            }
            L.kind = 'S';
            L.t = v[0];
            L.first = (int)ns++;
        } else {
            continue;
        }
        if (nl + 1 > cl) {
            cl = (nl + 1) * 2;
            ln = realloc(ln, cl * sizeof(RpLine));
        }
        ln[nl++] = L;
    }
    fclose(f);
    for (i = 0; i < (int)nl && !(set_s && set_w); i++) {
        if (ln[i].kind == 's' && !set_s) set_s = txt + ln[i].first + 9;
        if (ln[i].kind == 'w' && !set_w) set_w = txt + ln[i].first + 9;
    }
    if (!set_s) {
        printf("ffbreplay: no settings in %s\n", path);
        return 1;
    }
    ffbp_init(pl, 1);
    rp_settings(pl, set_s, set_w, gain_over, &scale, &half);
    pl->target = 1;
    pl->gain = 1;
    /* Real Feel on the same steps (RF 1) */
    int rf_on = (int)env_d("RF", 0), rf_drive = (int)env_d("RF_DRIVE", 0), rf_game = (int)env_d("RF_GAME", 0);
    unsigned rf_n = 0;
    float rf_bar = 0, rf_level = 0, rf_k = (float)env_d("RF_K", -5.6415), rf_gin = (float)env_d("RF_GIN", 11500);
    FfbRfSet rfs;
    FfbRf rf;
    ffbm_rf_defaults(&rfs);
    ffbm_rf_reset(&rf);
    rfs.max_force = (float)env_d("RF_MAX", 4500), rfs.damper = (float)env_d("RF_DAMP", 6450), rfs.smoothing = (int)env_d("RF_SMOOTH", 0);
    rfs.grip_effect = (float)env_d("RF_GRIP", 0), rfs.mix = (float)env_d("RF_MIX", 100), rfs.kf = (float)env_d("RF_KF", 4000);
    rfs.ks = (float)env_d("RF_KS", 7), rfs.a = (float)env_d("RF_A", 1.5), rfs.kr = (float)env_d("RF_KR", 3), rfs.input_max = (float)env_d("RF_IN", 11500);
    if (rf_on) printf("ffbreplay: Real Feel: MaxForceAtSteeringRack %.0f, SteeringDamper %.0f, SmoothingLevel %d, FrontGripEffect %.2f, mix %.0f, Kf %.0f, Ks %.2f, A %.2f, "
                      "Kr %.2f, SteerForceInputMax %.0f, the controller file's input max %.0f; the rack force %.4f x the bars' torque over the wheel's ratio\n",
                      rfs.max_force, rfs.damper, rfs.smoothing, rfs.grip_effect, rfs.mix, rfs.kf, rfs.ks, rfs.a, rfs.kr, rfs.input_max, rf_gin, rf_k);
    o = fopen(csv, "w");
    if (o) fprintf(o, "t,rec_out,rec_u,out,angle_deg,aim_deg,motor,hand,car,torque,k_u,u_r,u_live,level,full,rf_out,rf_rack,rf_still,rf_level,gain,bar\n");
    {
        int k;
        double t0 = 0, sum_d = 0, sum_q = 0, max_d = 0, n_d = 0, max_tp = 0, rec_u = 0, rec_ue = 0, rec_out = 0, rec_t = -1, half_w, dev_asked, t, next_tick, level = 0,
               u_read = 0, aim = 0;
        int have_t0 = 0;
        RimMeasure rm;
        memset(&rm, 0, sizeof(rm));
        for (k = 0; k < (int)nl; k++)
            if (ln[k].kind == 'F' || ln[k].kind == 'T' || ln[k].kind == 'S') {
                t0 = ln[k].t;
                have_t0 = 1;
                break;
            }
        if (!have_t0) {
            printf("ffbreplay: no frame nor tick\n");
            return 1;
        }
        if (!open_loop) {
            orf_wheel_profile(wh, prof);
            wheel_overrides(wh);
            /* the recording's wheel: its rotation (the car's driven half times the axis's scale), from the first settings
               with a car (before its load the player has no half rotation) */
            double rot = 0;
            for (k = 0; k < (int)nl && !(rot > 0); k++) {
                const char *e = ln[k].kind == 's' ? txt + ln[k].first + 9 : ln[k].kind == 'e' && !strncmp(txt + ln[k].first, "settings ", 9) ? txt + ln[k].first + 9 : 0;
                if (e && rp_kv(e, "half", 0) > 0) rot = 2.0 * rp_kv(e, "half", 0) * rp_kv(e, "scale", 1) * 180.0 / 3.14159265;
            }
            wh->rotation = (float)(env_d("ROT", 0) > 0 ? env_d("ROT", 0) : rot > 0 ? rot : 900.0);
            orf_wheel_reset(wh, 1e-4);
            dev_asked = HARNESS_DEVICE_GAIN(gain_over > 0 ? gain_over : rp_kv(set_s, "gain", 1));
            wh->fw_gain = (float)dev_asked;
            wh->fw_gain_at = fw_at;
            printf("ffbreplay: %s on the desk's %s, rotation %.0f deg, the game's gain %.3f (the device's %.3f, its firmware's: %s), hand %.1f N m/rad\n", path,
                   orf_wheel_profile(&(OrfWheel){0}, prof), wh->rotation, gain_over > 0 ? gain_over : rp_kv(set_s, "gain", 1), dev_asked,
                   fw_at == ORF_FW_GAIN_LEVEL ? "on the level" : fw_at == ORF_FW_GAIN_FORCE ? "on the force" : "ignored", hk);
        } else {
            dev_asked = 1;
            printf("ffbreplay: %s replayed at its own ticks, the wheel where the recording read it\n", path);
        }
        half_w = 0.5 * wh->rotation * 3.14159265 / 180.0;
        t = t0, next_tick = t0;
        for (k = 0; k < (int)nl || (!open_loop && t < rec_t); ) {
            RpLine *L = k < (int)nl ? &ln[k] : 0;
            if (L && (L->t < 0 || L->t <= t + 1e-9)) {
                /* the window's line at its time */
                if (L->kind == 'e') {
                    const char *e = txt + L->first;
                    if (!strncmp(e, "settings ", 9)) set_s = e + 9, rp_settings(pl, set_s, set_w, gain_over, &scale, &half);
                    else if (!strncmp(e, "wheelcal ", 9)) set_w = e + 9, rp_settings(pl, set_s, set_w, gain_over, &scale, &half);
                    else {
                        if (!strncmp(e, "car ", 4)) {
                            rp_band = rp_kv(e, "hop", 0);
#ifdef FFBP_BAND
                            ffbp_band(pl, rp_band);
#endif
                        }
                        /* a pause, the car no longer driven: the thread's fade to nothing (ffb.c), until a frame drives again */
                        if (!strncmp(e, "pause on", 8) || !strncmp(e, "drive off", 9)) pl->target = 0;
                        if (!strncmp(e, "reset ", 6) && rp_kv(e, "thread", 0) > 0.5f) {
                            /* the effects made again: ffb.c's thread started again with a new player (out_start) */
                            ffbp_init(pl, 1);
                            rp_settings(pl, set_s, set_w, gain_over, &scale, &half);
                        }
                        printf("ffbreplay: at %.3f s: %s\n", (rec_t >= 0 ? rec_t : t0) - t0, e);
                    }
                } else if (L->kind == 'S') {
                    ffbp_push(pl, &rs[L->first], rp_t[L->first]);
                    rf_bar = rp_x[3 * L->first];
                    if (rf_on && ++rf_n % 4u == 0) {
                        /* Real Feel's telemetry: the rack force from the bars' torque, the command, the speed */
                        const float *x = rp_x + 3 * L->first;
                        float gr[2] = {1, 1}, rack = x[2] > 0 ? rf_k * x[0] / x[2] : 0.0f;
                        int gd[2] = {0, 0};
                        ffbm_rf_telemetry(&rf, &rfs, rack, x[1], rs[L->first].speed, 4.0f / 360.0f, gr, gd);
                    }
                } else if (L->kind == 'F') {
                    /* its ingestion (interval, own, mimic) */
                    const float *v = rv + L->first;
                    if (v[0] > 0) ffbp_ingested(pl, v[0]);
                    pl->target = v[1] > 0.5f ? 1.0f : 0.0f;
                    pl->mimic = v[2];
                    if (rf_on) {
                        /* Real Feel's call once a frame while the player drives (the game's value: nothing, or the port's) */
                        float game = rf_game ? rf_gin * pl->tr.level : 0.0f, val;
                        if (v[1] > 0.5f) {
                            val = ffbm_rf_force(&rf, &rfs, game) / rf_gin;
                            rf_level = val > 1.0f ? 1.0f : val < -1.0f ? -1.0f : val;
                        } else {
                            rf_level = 0;
                        }
                    }
                } else if (L->kind == 'T') {
                    const float *v = rv + L->first;
                    rec_u = v[2], rec_ue = v[3], rec_out = v[4], rec_t = L->t;
                    if (open_loop) {
                        float out;
                        pl->u_ext = (float)rec_ue;
                        pl->ext = v[1] > 0.5f;
                        out = ffbp_tick(pl, v[0], v[1] > 0.5f, (float)rec_u);
                        if (L->t >= t0 + 0.5) {
                            double d = out - rec_out;
                            sum_d += d, sum_q += d * d, n_d += 1;
                            if (fabs(d) > max_d) max_d = fabs(d);
                            if (L->n >= 8 && fabs(pl->tp - v[7]) > max_tp) max_tp = fabs(pl->tp - v[7]);
                        }
                        if (o)
                            fprintf(o, "%.5f,%.5f,%.5f,%.5f,0,0,0,0,%.4f,%.4f,%.3f,%.5f,%.5f,%.5f,%.4f,%.5f,%.2f,%.5f,%.5f,%.5f,%.4f\n", L->t - t0, rec_out, rec_u,
                                    out, pl->tr.car, pl->tr.torque, pl->tr.k_u, pl->tr.u_r, pl->tr.u_live, pl->tr.level, pl->full, rf_level * pl->dev_gain,
                                    rf.f_rack, rf.f_still, rf_level, pl->dev_gain, rf_bar);
                    }
                }
                k++;
                continue;
            }
            if (open_loop) {
                t = L ? L->t : t + 1;
                continue;
            }
            /* the desk's wheel, every 0.1 ms, the thread's tick every 2.5 ms */
            {
                double hand, u_ext, u_cmd;
                aim = rec_ue / (scale > 0 ? scale : 1) * half_w;
                hand = hk > 0 ? -hk * (wh->angle - aim) - hc * wh->rate : 0.0;
                u_read = orf_wheel_step(wh, level, hand);
                u_ext = scale * u_read;
                u_cmd = u_ext > 1 ? 1 : u_ext < -1 ? -1 : u_ext;
                if (t >= next_tick) {
                    float lv;
                    pl->u_ext = (float)u_ext;
                    pl->ext = 1;
                    lv = ffbp_tick(pl, 0.0025, 1, (float)u_cmd);
                    /* Real Feel's level instead (the game's gain carried in it, as the port sends it) */
                    if (rf_on && rf_drive) lv = rf_level * pl->dev_gain;
                    level = -(double)(int)(10000.0f * lv) / 10000.0;
                    next_tick += 0.0025;
                }
                rim_update(&rm, wh, t - t0, env_d("KNOCK", 0.5));
                if (o && ((long long)((t - t0) * 1e4 + 0.5)) % 10 == 0)
                    fprintf(o, "%.4f,%.5f,%.5f,%.5f,%.3f,%.3f,%.4f,%.4f,%.4f,%.4f,%.3f,%.5f,%.5f,%.5f,%.4f,%.5f,%.2f,%.5f,%.5f,%.5f,%.4f\n", t - t0, rec_out,
                            rec_u, -level, wh->angle * 180.0 / 3.14159265, aim * 180.0 / 3.14159265, wh->force, hand, pl->tr.car, pl->tr.torque, pl->tr.k_u,
                            pl->tr.u_r, pl->tr.u_live, pl->tr.level, pl->full, rf_level * pl->dev_gain, rf.f_rack, rf.f_still, rf_level, pl->dev_gain, rf_bar);
                t += 1e-4;
            }
        }
        if (open_loop) {
            printf("ffbreplay open: %.0f ticks compared: the replayed level less the recorded one: mean %+.6f, rms %.6f, at most %.6f; the steps' clock "
                   "played at most %.6f s apart\n",
                   n_d, n_d > 0 ? sum_d / n_d : 0.0, n_d > 0 ? sqrt(sum_q / n_d) : 0.0, max_d, max_tp);
        } else {
            rim_print(&rm, "replay", dev_asked, fw_at, env_d("KNOCK", 0.5));
        }
    }
    if (o) fclose(o);
    free(ln);
    free(rs);
    free(rp_t);
    free(rp_x);
    free(rv);
    free(txt);
    free(pl);
    free(wh);
    return 0;
}

/* ---- the wheel's calibration on the wheels on the desk (orf_ffbcal.h; PC manual, "The wheel's calibration"): ffbcal
   [profile] ----
   Each profile of OrfWheel (or the one given): a hand turns the wheel by a quarter turn (90 degrees and ERR, 3 by
   default), holds it, brings it back straight and lets it go (OrfRot); then the calibration (OrfCal) drives it at
   1 kHz with its own forces; what it found against the model, and the settings it gives (the game's damper and
   friction coefficients 0.1, the peak torque known). */
static int ffbcal_one(int prof, double err_deg) {
    OrfWheel *w = calloc(1, sizeof(OrfWheel));
    OrfCal *c = calloc(1, sizeof(OrfCal));
    OrfCalResult r;
    OrfCalSettings st;
    const char *name;
    double t = 0, rot_deg, snap, ta, tf, ts, td, tk;
    int i, ok;
    if (!w || !c) return 1;
    name = orf_wheel_profile(w, prof);
    wheel_overrides(w);
    printf("== %s\n", name);
    ok = cal_passes(w, err_deg, c, &r, &st, w->peak, env_d("TUNE", 0) > 0, &snap, &rot_deg, &t) > 0;
    orf_wheel_truth(w, &ta, &tf, &ts, &td, &tk);
    printf("  rotation: turned %.0f deg read as %.1f, taken as %.0f (model %.0f)\n", 180.0 + err_deg, rot_deg, snap, w->rotation);
    if (!ok) {
        printf("  calibration: %s (why %d) after %.1f s: phase %d sub %d step %d level %.4f speed %.3f (limit %.3f) at %.4f, a %.1f, net %.4f, "
               "starts %.4f %.4f\n", c->state == ORF_CAL_DONE ? "no fit" : "stopped", c->why, t, c->phase, c->sub, c->step_i, c->level, c->v,
               c->lim_v, c->hist_u[(c->hist_n - 1) % ORF_CAL_HIST] - c->u_rest, c->a_quick, c->step_net, c->stiction[0], c->stiction[1]);
        free(w);
        free(c);
        return 1;
    }
    printf("  acceleration at level 1: %.1f units/s^2 (model %.1f, %+.1f %%)\n", r.accel, ta, 100.0 * (r.accel / ta - 1.0));
    printf("  delay: %.2f ms (model %.2f), filter %.2f ms (model %.2f)\n", 1000 * r.latency, 1000.0 * (w->lag_in + w->lag_out), 1000 * r.filter,
           1000.0 * w->filter);
    printf("  friction: %.4f (model %.4f), at rest %.4f (model %.4f), dead zone %.4f (model %.4f)\n", r.friction, tf, r.stiction, ts, r.dead, w->dead);
    printf("  damping: %.4f level per unit/s (model %.4f), spring %.4f level per unit (model %.4f)\n", r.damping, td, r.spring, tk);
    printf("  axis: noise %.2e (model %.2e), step %.2e (model %.2e), with its friction effect %.2e; fit residual %.4f, %.1f s with the forces, "
           "sign %+d\n",
           r.noise, w->noise, r.quantum, 1.0 / ((1 << (w->bits - 1)) - 1), r.noise_fx, r.fit_rms, r.duration, r.sign);
    printf("  force curve (model: dead %.3f, exponent %.2f): exponent %.2f, %d levels up to %.3f, %.1f %% from a line;", w->dead,
           w->curve > 0 ? w->curve : 1.0, r.curve_exp, r.n_curve, r.l_max, 100.0 * r.lin_rms);
    for (i = 0; i < r.n_curve; i++) printf(" %.3f:%.3f", r.curve_l[i], r.curve_f[i]);
    printf("\n  its inverse at 10 20 30 45 60 %%: %.3f %.3f %.3f %.3f %.3f\n", r.curve[0], r.curve[1], r.curve[2], r.curve[3], r.curve[4]);
    printf("  updates every 5 ms: %.1f %% of the force lost (model: cut %.1f ms, hold %.1f ms); interval %.1f ms\n", 100.0 * r.update_loss,
           1000.0 * w->upd_glitch, 1000.0 * w->upd_period, 1000.0 * r.update, 1000.0 * r.hold);
    printf("  sweep:");
    for (i = 0; i < r.n_freq; i++) printf(" %.0f Hz %.2f", r.freq[i], r.resp[i]);
    {
        double fr = w->motor_inertia > 0 && w->shaft > 0 ? sqrt(w->shaft * (1.0 / w->motor_inertia + 1.0 / w->inertia)) / (2.0 * 3.14159265358979) : 0;
        printf("\n  resonance %.1f Hz x %.2f (model %.1f Hz)\n", r.res_hz, r.res_peak, fr);
    }
    if (r.travel) {
        /* the travel: its friction and damping against the speed, a spring with its uncertainty, the cogging; the
           software's effects found (model: its software's spring, damping, smooth friction, simulated inertia) */
        double P = w->peak * (w->power > 0 ? w->power : 1.0), half = 0.5 * w->rotation * 3.14159265358979 / 180.0;
        printf("  travel: +-%.0f deg at", r.tr_span * 0.5 * snap);
        for (i = 0; i < ORF_CAL_SPEEDS; i++) printf(" %.0f deg/s %.4f", r.tr_speed[i] * 0.5 * snap, r.tr_fric[i]);
        printf("; friction %.4f, damping %.4f +- %.4f (model %.4f at speed), spring %.4f +- %.4f (model %.4f), cogging %.4f rms (model %.4f amplitude), "
               "offset %.4f\n",
               r.tr_fric0, r.tr_damp, r.tr_damp_sd, (w->viscous + w->sw_damp) * half / P, r.tr_spring, r.tr_spring_sd, w->spring * half / P, r.tr_cog,
               w->cogging / P, r.tr_offset);
    } else {
        printf("  travel: not read\n");
    }
    printf("  software: spring %.4f (retained), simulated inertia %.0f %% (acceleration at the top %.0f), dead zone %s (model inertia %.0f %%)\n",
           r.sw_spring, 100.0 * r.sw_inertia, r.accel_hf, r.dead_checked ? "kept" : "refused (past the start's level)",
           100.0 * w->sw_inertia / (w->inertia + w->motor_inertia + w->sw_inertia));
    printf("  settings: rotation %.0f, acceleration %.0f rad/s^2 (model %.0f), latency %.1f ms, minimum force %.3f, friction compensation %.3f, "
           "damping %.0f %%, torque %.1f N m, update %.1f ms, device friction %d, filter %.1f ms, resonance %.1f Hz x %.2f, warnings %d\n",
           st.rotation, st.accel, w->peak / (w->inertia + w->motor_inertia), st.latency_ms, st.min_force, st.friction_comp, 100.0 * st.damping, st.torque,
           st.update_ms, st.device_friction, st.filter_ms, st.res_hz, st.res_peak, st.warn);
    if (getenv("CURVES")) {
        /* CURVES=<prefix>: the report's graphs as numbers (orf_cal_force_curve, orf_cal_freq_resp), and the model's own:
           its force curve and its torque's response at the rim (its filter, its two bodies' resonance) */
        char path[600];
        FILE *f;
        snprintf(path, sizeof(path), "%s_p%d.csv", getenv("CURVES"), prof);
        f = fopen(path, "w");
        if (f) {
            fprintf(f, "kind,x,measured,target,corrected,model,model_corrected,rigid\n");
            for (i = 0; i <= 120; i++) {
                double x = 0.6 * i / 120.0, m, tg, cr, md = 0, mc = 0, L = orf_cal_inverse(&st, x);
                orf_cal_force_curve(&r, &st, x, &m, &tg, &cr);
                if (x > w->dead) md = pow((x - w->dead) / (1.0 - w->dead), w->curve > 0 ? w->curve : 1.0);
                if (L > w->dead) mc = pow((L - w->dead) / (1.0 - w->dead), w->curve > 0 ? w->curve : 1.0);
                fprintf(f, "force,%.4f,%.5f,%.5f,%.5f,%.5f,%.5f,%d\n", x, m, tg, cr, md, mc, r.rigid);
            }
            for (i = 0; i <= 120; i++) {
                double fr = 5.0 * pow(20.0, i / 120.0), m, tg, cr, wv = 2.0 * 3.14159265358979 * fr, md;
                orf_cal_freq_resp(&r, &st, fr, &m, &tg, &cr);
                md = 1.0 / sqrt(1.0 + wv * wv * w->filter * w->filter);
                if (w->motor_inertia > 0 && w->shaft > 0) {
                    /* the rim's torque over the motor's: k (+ i w c) through the two bodies, J_r over the whole at rest */
                    double J = w->motor_inertia + w->inertia, k = w->shaft, c = w->shaft_damp, Jm = w->motor_inertia, Jr = w->inertia;
                    double dr = J * k - Jm * Jr * wv * wv, di = J * c * wv, nr = k, ni = c * wv;
                    md *= J * sqrt((nr * nr + ni * ni) / (dr * dr + di * di));
                }
                fprintf(f, "freq,%.3f,%.5f,%.5f,%.5f,%.5f,%.5f,%d\n", fr, m, tg, cr, md, m > 1e-9 ? md * cr / m : md, r.rigid);
            }
            fclose(f);
        }
    }
    free(w);
    free(c);
    return 0;
}

/* ---- the calibration's scenarios (orf_ffbtune.h; PC manual, "The calibration that adapts to the wheel's software"):
   ffbtune [profile] ----
   Each wheel of the desk (or the one given) calibrated as ffbcal does, its model made from what was read
   (orf_tune_model), the scenarios replayed on that model to set the port's settings (orf_tune), then the scenarios on the
   desk's own wheel (the real one, as the model stands for it) with the calibration's settings alone and with the
   scenarios': each scenario's swing, crossings, buzz, clip, peak, lag, detail and parking effort. GAIN the game's force
   slider (1), STRENGTH the wheel's force (1), SHARE the car's share of the range (0.443, a car at the automatic scale's
   middle). */
static void tune_print(const char *what, const OrfTuneScore *sc) {
    static const char *const nm[ORF_SC_COUNT] = {"rest", "slow", "corner", "brake", "drift", "kerb", "hit", "letgo"};
    int k;
    double tot = 0;
    printf("  %s:", what);
    for (k = 0; k < ORF_SC_COUNT; k++) {
        tot += sc[k].cost;
        if (k == ORF_SC_REST) printf(" %s park %.2f;", nm[k], sc[k].still);
        else if (k == ORF_SC_LETGO) printf(" %s swing %.2f deg x%.0f;", nm[k], sc[k].swing, sc[k].cross);
        else if (k == ORF_SC_DRIFT) printf(" %s lag %.0f ms buzz %.3f peak %.2f;", nm[k], 1000.0 * sc[k].lag, sc[k].buzz, sc[k].peak);
        else if (k == ORF_SC_KERB) printf(" %s detail %.2f peak %.2f;", nm[k], sc[k].detail, sc[k].peak);
        else if (k != ORF_SC_SLOW) printf(" %s buzz %.3f clip %.0f%% peak %.2f;", nm[k], sc[k].buzz, 100.0 * sc[k].clip, sc[k].peak);
    }
    printf(" cost %.2f\n", tot);
}

static int ffbtune_one(int prof) {
    OrfWheel *w = calloc(1, sizeof(OrfWheel)), *m = calloc(1, sizeof(OrfWheel));
    OrfCal *c = calloc(1, sizeof(OrfCal));
    OrfCalResult r;
    OrfCalSettings st, tuned;
    OrfTuneIn in;
    OrfTuneOut out;
    OrfTuneScore sc[ORF_SC_COUNT];
    double rd, te, snap;
    int k;
    const char *name;
    if (!w || !m || !c) return 1;
    name = orf_wheel_profile(w, prof);
    wheel_overrides(w);
    printf("== %s\n", name);
    if (!cal_passes(w, 0.0, c, &r, &st, 0, 0, &snap, &rd, &te)) {
        printf("  calibration failed (why %d)\n", c->why);
        return 1;
    }
    memset(&in, 0, sizeof(in));
    in.rotation = snap, in.gain = env_d("GAIN", 1), in.strength = env_d("STRENGTH", 1), in.damper = env_d("CDAMP", 0.1), in.friction = env_d("CFRIC", 0.1), in.car_share = env_d("SHARE", 0.6);
    orf_tune_model(&r, snap, m);
    tuned = st;
    orf_tune(m, &tuned, &in, &out);
    printf("  calibration: accel %.0f rad/s^2, latency %.1f ms, min force %.3f, friction comp %.3f, damping %.0f %%, software spring %.3f (found %.3f), "
           "damping taken off %.3f (found %.3f), warnings %d\n",
           st.accel, st.latency_ms, st.min_force, st.friction_comp, 100.0 * st.damping, st.sw_spring, st.sw_spring_found, st.damp_comp, st.damp_found, st.warn);
    printf("  scenarios (%d runs on its model): loop stiffness %.2f, clip margin %.2f (without it the game's force would clip from %.0f %%), standstill %.2f, "
           "damping %.0f %%, min force %.3f, friction comp %.3f, spring %.3f, damping off %.3f; the model's cost %.2f -> %.2f\n",
           out.evaluations, out.loop_k, out.clip_margin, 100.0 * out.clip_gain, out.standstill, 100.0 * out.damping, out.min_force, out.friction_comp,
           out.sw_spring, out.damp_comp, out.cost_before, out.cost_after);
    /* on the desk's own wheel */
    {
        OrfTuneOut base;
        memset(&base, 0, sizeof(base));
        base.loop_k = 1, base.clip_margin = 1, base.damping = st.damping, base.min_force = st.min_force, base.friction_comp = st.friction_comp;
        base.sw_spring = st.sw_spring, base.damp_comp = st.damp_comp;
        if (env_d("RAW", 0) > 0) base.sw_spring = 0, base.damp_comp = 0;
        for (k = 0; k < ORF_SC_COUNT; k++) {
            orf_tune_run(w, &st, &in, k, &base, &sc[k]);
            sc[k].cost = 0;
        }
        {
            /* the costs as the search counts them: the same function, from its scores */
            extern double orf_tune_cost(int sc, const OrfTuneScore *r);
            for (k = 0; k < ORF_SC_COUNT; k++) sc[k].cost = orf_tune_cost(k, &sc[k]);
        }
        tune_print("the wheel, the calibration's settings", sc);
        for (k = 0; k < ORF_SC_COUNT; k++) {
            orf_tune_run(w, &tuned, &in, k, &out, &sc[k]);
            sc[k].cost = orf_tune_cost(k, &sc[k]);
        }
        tune_print("the wheel, the scenarios' settings  ", sc);
    }
    free(w), free(m), free(c);
    return 0;
}

static int ffbtune_main(int argc, char **argv) {
    int p, bad = 0;
    if (argc >= 3) return ffbtune_one(atoi(argv[2]));
    for (p = 0; p < ORF_WHEEL_PROFILES; p++) bad += ffbtune_one(p);
    return bad;
}

/* ---- the half turn's reading with an imprecise hand (30 November 2026, evening, the user's "it does not validate when I hold it
   at the half turn"): ffbrot [profile] ----
   The hand of cal_run turns the wheel by 180 degrees and ERR in 0.8 s and holds it there: on its way it may stop
   (PAUSE degrees for PAUSE_S seconds: the PXN tester's 153 degrees for 0.8 s), go OVER degrees past then back in 0.3 s,
   tremble (TREM degrees at TREM_HZ, from the start of its turn); the button is pressed 0.4 s after it got there (the
   rule "button"). Each case is read three ways: main's rule of 30 November 2026 (kept here for the comparison: still
   under 0.01 of the half travel a second for 1.2 s at 97 % of the farthest point), the new automatic rule
   (orf_rot_step: within ORF_ROT_BAND_DEG for ORF_ROT_HOLD_S) and the button (orf_rot_press, the automatic rule behind
   it). A case is read first time when the rule takes it within 6 s of the start and its reading agrees with the wheel's
   rotation (orf_rot_agrees); the grid: ERR -9 -4 0 4 9, no pause / 153 degrees 0.8 s / 120 degrees 0.7 s, no tremor /
   1 degree at 4 Hz / 1 degree at 9 Hz, no overshoot / 10 degrees back: 90 cases a wheel. */
#define ROT_PI 3.14159265358979
typedef struct RotMain {
    double u0, u_far, t_still, ht[ORF_ROT_HIST], hu[ORF_ROT_HIST], u_held;
    int hn, state;
} RotMain;

static double rotmain_line(const RotMain *r, double *mean) {
    double st = 0, su = 0, stt = 0, stu = 0, n = 0, tn = r->ht[(r->hn - 1) % ORF_ROT_HIST], d;
    int k;
    for (k = 0; k < ORF_ROT_HIST && k < r->hn; k++) {
        int i = (r->hn - 1 - k) % ORF_ROT_HIST;
        double tt = r->ht[i] - tn;
        if (tt < -0.1 && n >= 3) break;
        st += tt, su += r->hu[i], stt += tt * tt, stu += tt * r->hu[i], n += 1;
    }
    if (mean) *mean = n > 0 ? su / n : 0;
    if (n < 2) return 0;
    d = n * stt - st * st;
    return d > 1e-12 ? (n * stu - st * su) / d : 0.0;
}

static void rotmain_step(RotMain *r, double t, double u) {
    double v;
    if (r->state >= 2) return;
    r->ht[r->hn % ORF_ROT_HIST] = t, r->hu[r->hn % ORF_ROT_HIST] = u, r->hn++;
    v = rotmain_line(r, 0);
    if (fabs(u) >= 0.999) {
        r->state = 3;
        return;
    }
    if (fabs(u - r->u0) > fabs(r->u_far - r->u0)) r->u_far = u;
    if (r->state == 0 && fabs(u - r->u0) > 0.02) r->state = 1;
    if (r->state == 1) {
        if (fabs(v) < 0.01 && fabs(u - r->u0) > 0.05 && fabs(u - r->u0) >= 0.97 * fabs(r->u_far - r->u0)) {
            if (r->t_still < 0) r->t_still = t;
            if (t - r->t_still >= 1.2) {
                rotmain_line(r, &r->u_held);
                r->state = 2;
            }
        } else {
            r->t_still = -1;
        }
    }
}

/* One case: rule 0 main's, 1 the automatic, 2 the button; the degrees read (0 none) and when (s from the turn's start). */
static double rot_case(int prof, int rule, double err, double pause, double pause_s, double trem, double trem_hz, double over, double *t_taken) {
    OrfWheel *w = calloc(1, sizeof(OrfWheel));
    OrfRot rot;
    RotMain rm;
    double t = 0, u = 0, target = (180.0 + err) * ROT_PI / 180.0, ov = over * ROT_PI / 180.0, pd = pause * ROT_PI / 180.0, t_there = -1, deg = 0;
    int i, pressed = 0;
    if (!w) return 0;
    orf_wheel_profile(w, prof);
    orf_wheel_reset(w, 1e-4);
    for (i = 0; i < 1000; i++) u = orf_wheel_step(w, 0, -400.0 * w->angle - 8.0 * w->rate);
    t = 0;
    orf_rot_start(&rot, t, u);
    memset(&rm, 0, sizeof(rm));
    rm.u0 = rm.u_far = u, rm.t_still = -1;
    *t_taken = 0;
    for (i = 0; i < 70000; i++) {
        double tw = t < 0.1 ? 0 : t - 0.1, s, aim, peak = target + ov;
        /* the pause on the way, then the turn to the target and OVER past it; back to the target over 0.3 s */
        if (pd > 0 && pd < peak && tw > 0.8 * pd / peak) tw = tw < 0.8 * pd / peak + pause_s ? 0.8 * pd / peak : tw - pause_s;
        s = tw / 0.8;
        aim = peak * (s > 1 ? 1 : s);
        if (s > 1 && ov > 0) aim = peak - ov * ((s - 1) * 0.8 / 0.3 > 1 ? 1 : (s - 1) * 0.8 / 0.3);
        if (s >= 1 + (ov > 0 ? 0.3 / 0.8 : 0) && t_there < 0) t_there = t;
        if (trem > 0 && t > 0.1) aim += trem * ROT_PI / 180.0 * sin(2.0 * ROT_PI * trem_hz * (t - 0.1));
        u = orf_wheel_step(w, 0, 400.0 * (aim - w->angle) - 8.0 * w->rate);
        t += w->dt;
        if ((i % 10) == 0) {
            if (rule == 0) rotmain_step(&rm, t, u);
            else orf_rot_step(&rot, t, u);
            if (rule == 2 && !pressed && t_there >= 0 && t >= t_there + 0.4) pressed = 1, orf_rot_press(&rot, t);
        }
        if ((rule == 0 && rm.state >= 2) || (rule > 0 && rot.state >= 2)) break;
    }
    if (rule == 0 && rm.state == 2) deg = fabs(rm.u_held - rm.u0) > 0.01 ? 360.0 / fabs(rm.u_held - rm.u0) : 0;
    if (rule > 0 && rot.state == 2) deg = orf_rot_degrees(&rot, 180.0);
    *t_taken = t - 0.1;
    free(w);
    return deg;
}

static int ffbrot_main(int argc, char **argv) {
    static const double errs[] = {-9, -4, 0, 4, 9};
    static const double pauses[3][2] = {{0, 0}, {153, 0.8}, {120, 0.7}};
    static const double trems[3][2] = {{0, 0}, {1, 4}, {1, 9}};
    static const double overs[] = {0, 10};
    static const char *const rules[3] = {"main's rule (30 November)", "the automatic rule", "the button"};
    int profs[ORF_WHEEL_PROFILES], np = 0, p;
    if (argc >= 3) profs[np++] = atoi(argv[2]);
    else profs[np++] = ORF_WHEEL_G29, profs[np++] = ORF_WHEEL_DD15, profs[np++] = ORF_WHEEL_PXN_TESTER;
    for (p = 0; p < np; p++) {
        OrfWheel w0;
        const char *name = orf_wheel_profile(&w0, profs[p]);
        int rule;
        printf("== ffbrot: %s (rotation %.0f)\n", name, w0.rotation);
        for (rule = 0; rule < 3; rule++) {
            int a, b, c, d, n = 0, first = 0, wrong = 0, none = 0;
            double lo = 1e9, hi = 0, tsum = 0;
            for (a = 0; a < 5; a++)
                for (b = 0; b < 3; b++)
                    for (c = 0; c < 3; c++)
                        for (d = 0; d < 2; d++) {
                            double tk, deg = rot_case(profs[p], rule, errs[a], pauses[b][0], pauses[b][1], trems[c][0], trems[c][1], overs[d], &tk);
                            int ok = deg > 0 && tk <= 6.0 && orf_rot_agrees(w0.rotation, deg);
                            n++;
                            if (ok) first++, tsum += tk;
                            else if (deg > 0) wrong++;
                            else none++;
                            if (deg > 0 && deg < lo) lo = deg;
                            if (deg > hi) hi = deg;
                            if (getenv("ROTLOG"))
                                printf("  rule %d err %+.0f pause %.0f/%.1f trem %.0f@%.0f over %.0f: %s %.0f deg at %.2f s\n", rule, errs[a], pauses[b][0], pauses[b][1],
                                       trems[c][0], trems[c][1], overs[d], ok ? "read" : deg > 0 ? "WRONG" : "not taken", deg, tk);
                        }
            printf("  %s: %d of %d read first time (agreeing with %.0f), %d wrong, %d not taken in 6 s; readings %.0f to %.0f deg; taken %.2f s after "
                   "the start on average\n",
                   rules[rule], first, n, w0.rotation, wrong, none, lo < 1e8 ? lo : 0, hi, first ? tsum / first : 0);
        }
    }
    return 0;
}

static int ffbcal_main(int argc, char **argv) {
    double err = getenv("ERR") ? atof(getenv("ERR")) : 3.0;
    int p, bad = 0;
    if (argc >= 3) return ffbcal_one(atoi(argv[2]), err);
    for (p = 0; p < ORF_WHEEL_PROFILES; p++) bad += ffbcal_one(p, err);
    return bad;
}

/* ---- the pad's steering by the force feedback (padsteer.h; PORTING "The pad's steering by the force feedback"):
   padsteer <veh> <scenario> <csv> ----
   A pad's stick drives the car on the harness's road through the pad's column (GAME=1: the game's rule, the stick the
   steering command with Speed Sensitive Steering, SSS its key, 0.6), every pass of 1/360 s written to the CSV: the
   stick, the command, the car's torque on the column and its stiffness (levels of the car's reference R), the hands',
   the yaw's, the cut, the yaw rate, the path's angle to the nose (beta), the front tyres' share in use, the lock, the
   steering motor, the command left to the front tyres' peak, what the grip limit took off, the lateral acceleration
   (g, the speed times the yaw rate). FORCE and FEEDBACK: the launcher's two settings (1); GRIP ~Pad Grip Limit (1);
   DAMPER the controller file's FFB steer damper coefficient (0.1, the game's default); ROT the car's rotation (degrees,
   540: nothing in the column depends on it); PSA and PSV the car's power steering (steering.h steering_power: its share
   of the effort at the car's reference, 0 none, the default; the speed it halves at, km/h, 0 every speed), in the column
   as the game gives it (padsteer_power; the steering motor plays the car's torque as before). The runs up and the straight lines are the game's rule (the stick a heading hold), the speed held with an
   upshift at 85 % of the rev limit (ps_hold); the column takes over where the scenario starts, at the command the car
   had.
   Scenarios: rest (the brakes held, the stick full right 1.5 s, released 1 s, full left 1.5 s, released 1 s); corner
   (V km/h, 80: the stick at STICK, 0.3, for 4 s, then released 4 s: the steady command, yaw rate, lateral acceleration,
   front tyres' slip, slide and speed, the time to 90 % of the command); slalom (V, 80: the stick a sine of STICK, 0.5, at
   F Hz, 0.5, for 8 s); drift (V, 60: the game's rule, the stick at STICK, 0.5, 2 s, the rear broken loose by the
   handbrake and full throttle for KICK s, 0.5; then the column takes over and the stick is released, the throttle at
   0.3, 4 s: the same slide, then the column or, GAME=1, the game's straight wheels); stab (no car: the column against a
   spring of stiffness k, 1 to 1000 R, whose torque comes a pass late, at passes of 1/1000 to 1/20 s: its overshoot); kerb
   (V, 80: the harness's kerb under the left wheels, then the road and grass, the stick holding the heading through the
   column: the steering motor's level on each, as ffb.c plays it: padsteer_shock's peak over a frame, the soft clip); wall
   (V, 80: the car aimed 12 degrees into a wall 3 m ahead, the stick holding that heading: the steering motor before and
   at the hit); straight (V, 150: a flick, then the stick released or a simulated driver holding the lane, ps_straight).
   Each prints one line of measures, "padsteer <scenario> ...". */
static PadSteer g_ps;
static PadSteerSet g_pss;
static int g_ps_on;
static float g_ps_stick;
static const char *g_ps_phase = "";
static FILE *g_ps_csv;
static double g_ps_t;
/* the measures of a pass, read by the scenarios; the pad's steering motor as ffb.c plays it (padsteer_shock: its peak
   over a frame of 1/60 s, through the soft clip) */
static float g_ps_u, g_ps_beta, g_ps_yaw, g_ps_peak, g_ps_motor, g_ps_lat, g_ps_use;
static PadShock g_psh;

static void ps_pass(void *ctx, float h, PhysInput *out) {
    PhysPadStep st;
    int have = phys_pad_step(&st);
    (void)ctx;
    if (g_ps_on) {
        out->steer = padsteer_pass(&g_ps, &g_pss, g_ps_stick, h, &st, have);
        out->pad_column = 1;
    } else {
        out->steer = g_ps_stick;
        out->pad_column = 0;
        g_ps.u = g_ps_stick;
        g_ps.v = 0;
    }
    g_ps_u = out->steer;
    g_ps_beta = a_beta();
    g_ps_yaw = have ? st.yaw : 0;
    g_ps_lat = phys_speed() * g_ps_yaw / 9.81f;
    g_ps_use = have ? 0.5f * (st.use[0] + st.use[1]) : 0;
    g_ps_t += h;
    if (g_ps_on && g_ps.ref > 0 && g_ps.have) {
        float s = padsteer_shock(&g_psh, -g_ps.tq.felt / g_ps.full, g_ps.tq.stiff_u / g_ps.ref, PAD_DAMPING + g_pss.damper, h);
        if (fabsf(s) > g_ps_peak) g_ps_peak = fabsf(s);
    }
    if (g_ps_csv)
        fprintf(g_ps_csv, "%.5f,%s,%.3f,%.4f,%.4f,%.4f,%.3f,%.4f,%.4f,%.4f,%.4f,%.3f,%.3f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\n", g_ps_t, g_ps_phase,
                phys_speed() * 3.6f, g_ps_stick, out->steer, g_ps.q, g_ps.k, g_ps.hands, g_ps.gyro, g_ps.cut, g_ps_yaw, g_ps_beta * 57.29578f, g_ps.use,
                g_ps.lock, g_ps_motor, g_ps.room, g_ps.limit, g_ps_lat, g_ps.ps);
}

/* One frame of 1/60 s, its passes through ps_pass. */
static void ps_frame(PhysInput *in, const char *phase) {
    g_ps_phase = phase;
    in->pass = ps_pass;
    in->pass_ctx = 0;
    phys_step(in, 1 / 60.0f);
    g_ps_motor = ffbm_level(g_ps_peak, 1.0f, 1.0f, 0);
    g_ps_peak = 0;
}

/* The motor's level over a phase: its mean and its largest. */
typedef struct PsMotor {
    double sum;
    float max;
    int n;
} PsMotor;
static void ps_motor_add(PsMotor *m) {
    m->sum += g_ps_motor;
    if (g_ps_motor > m->max) m->max = g_ps_motor;
    m->n++;
}

/* The column against a spring of stiffness k (units of R) whose torque comes a pass late, the stick at x: the largest
   overshoot past the rest point (a share of the move; the rest point where it ends after 6 s), at passes of h. */
static float ps_stab(float k, float h, float x) {
    PadSteer p;
    PadSteerSet s = {1.0f, 1.0f, 0.1f};
    PhysPadStep st;
    float peak = 0, u0 = 0;
    int i, n = (int)(6.0f / h);
    memset(&p, 0, sizeof(p));
    memset(&st, 0, sizeof(st));
    p.ref = 1.0f;
    p.full = 2.0f;
    padsteer_reset(&p);
    for (i = 0; i < n; i++) {
        /* the car: a spring about 0, its torque from the last pass's command (the model's sign: + towards Steer Left) */
        p.seen = 0;
        p.have = 1;
        p.u_step = u0;
        p.v_step = 0;
        p.tq.total = k * u0;
        p.tq.stiff_u = k;
        p.tq.stiff_rate = 0;
        p.yaw = 0;
        p.use = 0;
        u0 = padsteer_pass(&p, &s, x, h, &st, 0);
        if (u0 != u0) return 1e9f;
        if (u0 > peak) peak = u0;
    }
    /* the rest point is where it ends */
    return u0 > 0 ? peak / u0 - 1.0f : 0;
}

/* The straight line (padsteer straight, V km/h, 150): after the run up, a flick of the stick (PULSE, 0.3, for 0.2 s),
   then 20 s (TDUR) either with the stick released (DRIVE=0) or with a simulated driver holding the lane (DRIVE=1, the
   default): a compensatory tracker after McRuer and Jex ("A review of quasi-linear pilot models", IEEE Trans. HFE-8,
   1967): the stick x = -K (psi + y / (V TP) + LEAD r), from what the driver saw TAU seconds before (0.2 s, their
   effective delay), psi the heading's error, y the offset from the lane (+ to the right), r the yaw rate, K (KGAIN, 1)
   in stick per radian, LEAD 0.3 s, TP 1 s (the aim point a second ahead); the stick's own error on top: OFFSET (0) and a
   band-limited noise of NOISE (0) rms (an AR(1) of uniform draws, 0.9 a frame: about 1 Hz). Measures over the 20 s: the
   heading's and the offset's rms and largest, the driver's corrections (the stick's reversals past 0.02), the
   command's rms and its crossings of the centre (past 0.002: the column's weave), the heading and offset at the end;
   released, the time the command is back under 0.005 for good. */
static unsigned g_ps_seed = 12345u;
static float ps_uniform(void) {
    g_ps_seed = g_ps_seed * 1664525u + 1013904223u;
    return (float)((g_ps_seed >> 8) & 0xFFFFu) / 32768.0f - 1.0f;
}

static float ps_env(const char *k, float d) {
    return getenv(k) ? (float)atof(getenv(k)) : d;
}

/* The speed held (ffb_hold) with an upshift at 85 % of the rev limit, one a second at most: the harness's automatic
   gearbox waits for the car's upshift point, which some cars never reach (the AE86 of AE86_N2 stays in second at its
   10,000 rpm until its engine gives up, at 123 km/h). */
static void ps_hold(PhysInput *in, float v) {
    static int frame, last = -100;
    ffb_hold(in, v);
    in->select_gear = PHYS_NO_GEAR;
    frame++;
    if (phys_gear() >= 1 && phys_gear() < phys_gear_count() && phys_rpm() > 0.85f * phys_rev_limit() && frame - last > 60) {
        in->select_gear = phys_gear() + 1;
        last = frame;
    }
}

static void ps_straight(PhysInput *in, float vt, int game) {
    float kg = ps_env("KGAIN", 1.0f), tau = ps_env("TAU", 0.2f), lead = ps_env("LEAD", 0.3f), tp = ps_env("TP", 1.0f);
    float noise = ps_env("NOISE", 0.0f), off = ps_env("OFFSET", 0.0f), pulse = ps_env("PULSE", 0.3f), dur = ps_env("TDUR", 20.0f);
    int drive = (int)ps_env("DRIVE", 1.0f), i, n = (int)(dur * 60.0f), nd, corr = 0, cross = 0, side = 0, uside = 0, diverged = 0;
    float ring_a[64], ring_r[64], w = 0, x0, pos[3], rot[9];
    double s_psi = 0, s_y = 0, s_x = 0, s_u = 0, s_r = 0;
    float psi_max = 0, y_max = 0, u_max = 0, t_settle = 0, psi = 0, y = 0;
    PhysProbe p;
    nd = (int)(tau * 60.0f + 0.5f);
    if (nd > 63) nd = 63;
    set_aid("Throttle Control", 3);
    for (i = 0; i < 60 * 40 && phys_speed() < vt; i++) {
        phys_probe(&p);
        ps_hold(in, vt);
        g_ps_stick = fmaxf(-1.0f, fminf(1.0f, -2.0f * (wrap_pi(a_yaw()) + 0.3f * p.local_rot[1])));
        ps_frame(in, "runup");
    }
    for (i = 0; i < 60; i++) {
        phys_probe(&p);
        ps_hold(in, vt);
        g_ps_stick = fmaxf(-1.0f, fminf(1.0f, -2.0f * (wrap_pi(a_yaw()) + 0.3f * p.local_rot[1])));
        ps_frame(in, "straight");
    }
    phys_probe(&p);
    printf("padsteer straight: run up to %.1f km/h, gear %d, %.0f rpm\n", phys_speed() * 3.6f, p.gear, p.rpm);
    phys_pose(pos, rot);
    x0 = pos[0];
    g_ps_on = !game;
    g_ps.u = g_ps_stick;
    g_ps.v = 0;
    for (i = 0; i < 12; i++) {
        ps_hold(in, vt);
        g_ps_stick = pulse;
        ps_frame(in, "flick");
    }
    for (i = 0; i < 64; i++) ring_a[i] = ring_r[i] = 0;
    for (i = 0; i < n; i++) {
        float xd = 0, aim, a, r;
        phys_probe(&p);
        phys_pose(pos, rot);
        psi = wrap_pi(a_yaw());
        y = -(pos[0] - x0);
        r = p.local_rot[1];
        aim = psi + y / (fmaxf(vt, 1.0f) * tp);
        ring_a[i & 63] = aim;
        ring_r[i & 63] = r;
        a = i >= nd ? ring_a[(i - nd) & 63] : 0;
        if (drive) {
            xd = i >= nd ? fmaxf(-1.0f, fminf(1.0f, -kg * (a + lead * ring_r[(i - nd) & 63]))) : 0;
            if (xd > 0.02f && side <= 0) {
                if (side < 0) corr++;
                side = 1;
            } else if (xd < -0.02f && side >= 0) {
                if (side > 0) corr++;
                side = -1;
            }
        }
        w = 0.9f * w + 0.755f * ps_uniform();
        ps_hold(in, vt);
        g_ps_stick = fmaxf(-1.0f, fminf(1.0f, xd + off + noise * w));
        ps_frame(in, drive ? "driver" : "released");
        s_psi += psi * psi;
        s_y += y * y;
        s_x += xd * xd;
        s_u += g_ps_u * g_ps_u;
        s_r += g_ps_yaw * g_ps_yaw;
        if (fabsf(psi) > psi_max) psi_max = fabsf(psi);
        if (fabsf(y) > y_max) y_max = fabsf(y);
        if (fabsf(g_ps_u) > u_max) u_max = fabsf(g_ps_u);
        if (fabsf(g_ps_u) > 0.005f) t_settle = (i + 1) / 60.0f;
        if (g_ps_u > 0.002f && uside <= 0) {
            if (uside < 0) cross++;
            uside = 1;
        } else if (g_ps_u < -0.002f && uside >= 0) {
            if (uside > 0) cross++;
            uside = -1;
        }
        if (fabsf(psi) > 0.5f) {
            diverged = 1;
            n = i + 1;
            break;
        }
    }
    set_aid("Throttle Control", 0);
    in->select_gear = PHYS_NO_GEAR;
    printf("padsteer straight %.0f km/h, %s K %.2f, noise %.3f, offset %.3f: heading rms %.3f deg (largest %.2f), lateral rms %.3f m (largest %.3f), "
           "%d corrections, stick rms %.4f, command rms %.4f (largest %.4f), %d crossings of the centre, yaw rate rms %.4f rad/s; at the end heading "
           "%.2f deg, lateral %.2f m; the command under 0.005 from %.2f s%s\n",
           vt * 3.6f, drive ? "driver" : "released", kg, noise, off, sqrt(s_psi / n) * 57.29578, psi_max * 57.29578f, sqrt(s_y / n), y_max, corr,
           sqrt(s_x / n), sqrt(s_u / n), u_max, cross, sqrt(s_r / n), psi * 57.29578f, y, t_settle, diverged ? ", diverged" : "");
}

static int padsteer_main(const char *veh, const char *scen, const char *csv) {
    float zero[3] = {0, 0, 0}, v = getenv("V") ? (float)atof(getenv("V")) / 3.6f : 0, stick = getenv("STICK") ? (float)atof(getenv("STICK")) : -1.0f;
    PhysInput in;
    PhysFfbRef ref;
    int i, game = getenv("GAME") && atoi(getenv("GAME")) != 0;
    static char key[64];
    if (strcmp(scen, "stab") == 0) {
        static const float ks[5] = {1, 10, 100, 300, 1000}, hs[4] = {1 / 1000.0f, 1 / 360.0f, 1 / 60.0f, 1 / 20.0f};
        int a, b;
        float worst = 0;
        for (a = 0; a < 5; a++) {
            for (b = 0; b < 4; b++) {
                float o = ps_stab(ks[a], hs[b], 1.0f);
                printf("padsteer stab: k %.0f R, pass 1/%.0f s: overshoot %.4f\n", ks[a], 1.0f / hs[b], o);
                if (o > worst) worst = o;
            }
        }
        printf("padsteer stab: the largest overshoot %.4f\n", worst);
        return 0;
    }
    if (!phys_load(veh)) {
        printf("load failed: %s\n", phys_status());
        return 1;
    }
    g_ps_csv = fopen(csv, "w");
    if (!g_ps_csv) return 1;
    g_pss.force = getenv("FORCE") ? (float)atof(getenv("FORCE")) : 1.0f;
    g_pss.feedback = getenv("FEEDBACK") ? (float)atof(getenv("FEEDBACK")) : 1.0f;
    /* the controller file's steering column damping (DAMPER): the game's registration default */
    g_pss.damper = getenv("DAMPER") ? (float)atof(getenv("DAMPER")) : 0.1f;
    /* the front's grip limit (~Pad Grip Limit, GRIP): the port's default, 1 */
    g_pss.grip = getenv("GRIP") ? (float)atof(getenv("GRIP")) : 1.0f;
    if (game && getenv("SSS")) {
        snprintf(key, sizeof(key), "KEY_Speed_Sensitive_Steering=%s", getenv("SSS"));
        putenv(key);
    }
    g_ffb_ground = strcmp(scen, "kerb") == 0;
    place(zero, 0);
    phys_pad_detail(1);
    phys_ffb_reference(&ref);
    padsteer_car(&g_ps, &ref, getenv("ROT") ? (float)atof(getenv("ROT")) : 540.0f);
    /* the car's power steering (PSA, PSV; none by default) */
    padsteer_power(&g_ps, ps_env("PSA", 0.0f), ps_env("PSV", 0.0f));
    printf("padsteer %s: %s; %s; reference R %.2f N m per unit of the command, rotation %.0f deg, lock %.2f deg; force %.2f, feedback %.2f, "
           "damper %.3f, grip limit %.2f; power steering %.2f, half at %.0f km/h\n", scen, veh, game ? "the game's rule (GAME=1)" : "the pad's column",
           g_ps.ref, g_ps.rotation, ref.lock_set * 57.29578f, g_pss.force, g_pss.feedback, g_pss.damper, g_pss.grip, g_ps.ps_assist, g_ps.ps_speed);
    fprintf(g_ps_csv, "t,phase,v,stick,u,q,k,hands,gyro,cut,yaw,beta,use,lock,motor,room,limit,lat,ps\n");
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    g_shift_mode = 3;
    g_ps_on = 0;
    if (strcmp(scen, "rest") == 0) {
        float t90 = -1, after, t90l = -1, afterl;
        in.brake = 1.0f;
        g_ps_stick = 0;
        for (i = 0; i < 60; i++) ps_frame(&in, "settle");
        g_ps_on = !game;
        padsteer_reset(&g_ps);
        for (i = 0; i < 90; i++) {
            g_ps_stick = 1.0f;
            ps_frame(&in, "right");
            if (t90 < 0 && g_ps_u >= 0.9f) t90 = (i + 1) / 60.0f;
        }
        for (i = 0; i < 60; i++) {
            g_ps_stick = 0;
            ps_frame(&in, "release");
        }
        after = g_ps_u;
        for (i = 0; i < 90; i++) {
            g_ps_stick = -1.0f;
            ps_frame(&in, "left");
            if (t90l < 0 && g_ps_u <= -0.9f) t90l = (i + 1) / 60.0f;
        }
        for (i = 0; i < 60; i++) {
            g_ps_stick = 0;
            ps_frame(&in, "release");
        }
        afterl = g_ps_u;
        printf("padsteer rest: full right reaches 0.9 of the lock in %.3f s, full left in %.3f s; 1 s after the stick released the command %.3f and %.3f\n",
               t90, t90l, after, afterl);
    } else if (strcmp(scen, "wall") == 0) {
        /* the car turned by 12 degrees into a wall 3 m ahead (the ffb mode's), the stick holding that heading through
           the column: the steering motor before and at the hit */
        float vt = v > 0 ? v : 80.0f / 3.6f, yaw = 12.0f * 3.14159265f / 180.0f;
        PsMotor before, hit;
        memset(&before, 0, sizeof(before));
        memset(&hit, 0, sizeof(hit));
        set_aid("Throttle Control", 3);
        for (i = 0; i < 60 * 30 && phys_speed() < vt; i++) {
            PhysProbe p;
            phys_probe(&p);
            in.throttle = 1.0f;
            g_ps_stick = fmaxf(-1.0f, fminf(1.0f, -2.0f * (wrap_pi(a_yaw()) + 0.3f * p.local_rot[1])));
            ps_frame(&in, "runup");
        }
        g_ps_on = !game;
        g_ps.u = g_ps_stick;
        g_ps.v = 0;
        for (i = 0; i < 30; i++) {
            PhysProbe p;
            phys_probe(&p);
            ps_hold(&in, vt);
            g_ps_stick = fmaxf(-1.0f, fminf(1.0f, -2.0f * (wrap_pi(a_yaw() - yaw) + 0.3f * p.local_rot[1])));
            ps_frame(&in, "aim");
            ps_motor_add(&before);
        }
        {
            float pos[3], rot[9], vel[3];
            phys_body(pos, rot, vel);
            g_wall_nx = vel[0] > 0 ? -1.0f : 1.0f;
            g_wall_x = pos[0] - 3.0f * g_wall_nx;
        }
        for (i = 0; i < 60 * 3; i++) {
            PhysProbe p;
            phys_probe(&p);
            ps_hold(&in, vt);
            g_ps_stick = fmaxf(-1.0f, fminf(1.0f, -2.0f * (wrap_pi(a_yaw() - yaw) + 0.3f * p.local_rot[1])));
            ps_frame(&in, "wall");
            ps_motor_add(&hit);
        }
        g_wall_x = 1e9f;
        printf("padsteer wall %.0f km/h at 12 deg: the steering motor before the wall %.3f (largest %.3f), the wall's 3 s %.3f (largest %.3f)\n",
               vt * 3.6f, before.n ? before.sum / before.n : 0, before.max, hit.n ? hit.sum / hit.n : 0, hit.max);
    } else if (strcmp(scen, "kerb") == 0) {
        /* the harness's ground (FFBGROUND's): the left wheels over a kerb from z -80 to -120, the road, grass from -160 to
           -220; the stick holds the heading through the column; the steering motor's level on each */
        float vt = v > 0 ? v : 80.0f / 3.6f;
        PsMotor m[4];
        static const char *const nm[4] = {"road", "kerb", "road after", "grass"};
        memset(m, 0, sizeof(m));
        set_aid("Throttle Control", 3);
        for (i = 0; i < 60 * 30 && phys_speed() < vt; i++) {
            PhysProbe p;
            phys_probe(&p);
            in.throttle = 1.0f;
            g_ps_stick = fmaxf(-1.0f, fminf(1.0f, -2.0f * (wrap_pi(a_yaw()) + 0.3f * p.local_rot[1])));
            ps_frame(&in, "runup");
        }
        g_ps_on = !game;
        g_ps.u = g_ps_stick;
        g_ps.v = 0;
        for (i = 0; i < 60 * 30; i++) {
            PhysProbe p;
            float pos[3], rot[9];
            int k;
            phys_pose(pos, rot);
            if (pos[2] < -240.0f) break;
            phys_probe(&p);
            ps_hold(&in, vt);
            g_ps_stick = fmaxf(-1.0f, fminf(1.0f, -2.0f * (wrap_pi(a_yaw()) + 0.3f * p.local_rot[1])));
            k = pos[2] < -160.0f ? 3 : pos[2] < -120.0f ? 2 : pos[2] < -80.0f ? 1 : 0;
            ps_frame(&in, nm[k]);
            ps_motor_add(&m[k]);
        }
        set_aid("Throttle Control", 0);
        printf("padsteer kerb %.0f km/h: the steering motor (mean, largest) on the road %.3f %.3f, on the kerb %.3f %.3f, on the road after %.3f %.3f, "
               "on the grass %.3f %.3f\n", vt * 3.6f, m[0].n ? m[0].sum / m[0].n : 0, m[0].max, m[1].n ? m[1].sum / m[1].n : 0, m[1].max,
               m[2].n ? m[2].sum / m[2].n : 0, m[2].max, m[3].n ? m[3].sum / m[3].n : 0, m[3].max);
    } else if (strcmp(scen, "corner") == 0 || strcmp(scen, "slalom") == 0 || strcmp(scen, "drift") == 0) {
        float vt = v > 0 ? v : (strcmp(scen, "drift") == 0 ? 60.0f : 80.0f) / 3.6f, yaw0 = 0;
        set_aid("Throttle Control", 3);
        for (i = 0; i < 60 * 40 && phys_speed() < vt; i++) {
            PhysProbe p;
            phys_probe(&p);
            ps_hold(&in, vt);
            g_ps_stick = fmaxf(-1.0f, fminf(1.0f, -2.0f * (wrap_pi(a_yaw() - yaw0) + 0.3f * p.local_rot[1])));
            ps_frame(&in, "runup");
        }
        for (i = 0; i < 60; i++) {
            PhysProbe p;
            phys_probe(&p);
            ps_hold(&in, vt);
            g_ps_stick = fmaxf(-1.0f, fminf(1.0f, -2.0f * (wrap_pi(a_yaw() - yaw0) + 0.3f * p.local_rot[1])));
            ps_frame(&in, "straight");
        }
        set_aid("Throttle Control", 0);
        /* the column takes the command the car has (the drift: at the stick's release, the slide made alike) */
        g_ps_on = !game && strcmp(scen, "drift") != 0;
        g_ps.u = g_ps_stick;
        g_ps.v = 0;
        if (strcmp(scen, "corner") == 0) {
            float x = stick >= 0 ? stick : 0.3f, uss = 0, yss = 0, umin = 1e9f, tback = -1, vss = 0, t90 = -1, u90, use = 0, bss = 0, trace[240];
            int n = 0, cross = 0, prev = 1;
            PsMotor mo;
            memset(&mo, 0, sizeof(mo));
            for (i = 0; i < 60 * 4; i++) {
                ps_hold(&in, vt);
                g_ps_stick = x;
                ps_frame(&in, "hold");
                trace[i] = g_ps_u;
                if (i >= 180) {
                    uss += g_ps_u;
                    yss += g_ps_yaw;
                    vss += phys_speed();
                    use += g_ps_use;
                    bss += g_ps_beta;
                    n++;
                    ps_motor_add(&mo);
                }
            }
            uss /= n;
            yss /= n;
            vss /= n;
            use /= n;
            bss /= n;
            /* the turn in: the command first at 90 % of its steady value */
            u90 = 0.9f * uss;
            for (i = 0; i < 240 && t90 < 0; i++)
                if ((uss > 0 && trace[i] >= u90) || (uss < 0 && trace[i] <= u90)) t90 = (i + 1) / 60.0f;
            for (i = 0; i < 60 * 4; i++) {
                int s;
                ps_hold(&in, vt);
                g_ps_stick = 0;
                ps_frame(&in, "release");
                if (g_ps_u < umin) umin = g_ps_u;
                s = g_ps_u > 0.01f ? 1 : g_ps_u < -0.01f ? -1 : 0;
                if (s != 0 && s != prev) {
                    cross++;
                    prev = s;
                }
                if (tback < 0 && fabsf(g_ps_u) < 0.1f * fabsf(uss)) tback = (i + 1) / 60.0f;
            }
            printf("padsteer corner %.0f km/h, stick %.2f: steady command %.4f (%.2f deg of the wheels), yaw rate %.3f rad/s, lateral %.2f g, the "
                   "front tyres' slip %.2f of their peak, the slide %.1f deg, %.1f km/h; 90 %% of the command in %.3f s; released: back under 10 %% in "
                   "%.3f s, lowest %.4f, %d crossings of the centre; the steering motor in the steady corner %.3f (largest %.3f)\n",
                   vt * 3.6f, x, uss, uss * g_ps.lock * 57.29578f, yss, vss * yss / 9.81f, use, bss * 57.29578f, vss * 3.6f, t90, tback, umin, cross,
                   mo.n ? mo.sum / mo.n : 0, mo.max);
        } else if (strcmp(scen, "slalom") == 0) {
            float x = stick >= 0 ? stick : 0.5f, f = getenv("F") ? (float)atof(getenv("F")) : 0.5f, umax = 0, ymax = 0, tu = -1, ty = -1, ts = -1;
            for (i = 0; i < 60 * 8; i++) {
                float t = (float)i / 60.0f, s = x * sinf(6.2831853f * f * t);
                ps_hold(&in, vt);
                g_ps_stick = s;
                ps_frame(&in, "slalom");
                if (t >= 8.0f - 1.0f / f) {
                    /* the last period: the stick's peak, then the command's and the yaw rate's */
                    if (ts < 0 && s > 0.999f * x) ts = t;
                    if (g_ps_u > umax) {
                        umax = g_ps_u;
                        tu = t;
                    }
                    if (g_ps_yaw > ymax) {
                        ymax = g_ps_yaw;
                        ty = t;
                    }
                }
            }
            {
                float per = 1.0f / f;
                float lu = fmodf(tu - ts + 10.0f * per, per), ly = fmodf(ty - ts + 10.0f * per, per);
                printf("padsteer slalom %.0f km/h, stick %.2f at %.2f Hz: command +-%.4f (%.2f deg of the wheels), %.0f ms after the stick; yaw rate "
                       "+-%.3f rad/s, %.0f ms after the stick\n",
                       vt * 3.6f, x, f, umax, umax * g_ps.lock * 57.29578f, lu * 1000.0f, ymax, ly * 1000.0f);
            }
        } else {
            float x = stick >= 0 ? stick : 0.5f, kick = getenv("KICK") ? (float)atof(getenv("KICK")) : 0.5f, bmax = 0, cs = 0, tcs = -1, tcaught = -1;
            float y0, ymax = 0;
            int spun = 0;
            for (i = 0; i < 60 * 2; i++) {
                ps_hold(&in, vt);
                g_ps_stick = x * fminf(1.0f, (float)i / 30.0f);
                ps_frame(&in, "corner");
            }
            for (i = 0; i < (int)(60.0f * kick); i++) {
                in.handbrake = 1.0f;
                in.throttle = 1.0f;
                in.brake = 0;
                g_ps_stick = x;
                ps_frame(&in, "kick");
            }
            in.handbrake = 0;
            y0 = a_yaw();
            g_ps_on = !game;
            g_ps.u = g_ps_stick;
            g_ps.v = 0;
            for (i = 0; i < 60 * 4; i++) {
                float b, dy;
                in.throttle = 0.3f;
                in.brake = 0;
                g_ps_stick = 0;
                ps_frame(&in, "released");
                b = g_ps_beta;
                if (fabsf(b) > fabsf(bmax)) bmax = b;
                /* the counter-steer: a command to the side the path is on (beta + to the right of the nose) */
                if (b * g_ps_u > 0 && fabsf(g_ps_u) > fabsf(cs)) {
                    cs = g_ps_u;
                    tcs = (i + 1) / 60.0f;
                }
                dy = wrap_pi(a_yaw() - y0);
                if (fabsf(dy) > fabsf(ymax)) ymax = dy;
                if (fabsf(dy) > 2.0f) spun = 1;
                if (tcaught < 0 && fabsf(bmax) > 0.1f && fabsf(b) < 0.0873f) tcaught = (i + 1) / 60.0f;
                if (tcaught >= 0 && fabsf(b) > 0.15f) tcaught = -1;
            }
            printf("padsteer drift %.0f km/h, stick %.2f then released: the slide's largest angle %.1f deg; counter-steer %.4f (%.2f deg of the "
                   "wheels) at %.2f s; the slide under 5 deg (caught) after %.2f s; the car turned by %.0f deg%s\n",
                   vt * 3.6f, x, bmax * 57.29578f, cs, cs * g_ps.lock * 57.29578f, tcs, tcaught, ymax * 57.29578f, spun ? ", spun" : "");
        }
    } else if (strcmp(scen, "straight") == 0) {
        ps_straight(&in, v > 0 ? v : 150.0f / 3.6f, game);
    } else {
        printf("unknown scenario %s\n", scen);
    }
    fclose(g_ps_csv);
    return 0;
}

int main(int argc, char **argv) {
    char veh[256];
    float zero[3] = {0, 0, 0};
    PhysInput in;
    int i;
    if (getenv("INTEGSTATS")) atexit(integ_report);
    /* ~Hub Damage (port.h): HUB=0 the game's rule, HUB=1 the port's (the PC's column, the default). */
    if (getenv("HUB")) port_override(PORT_HUB_DAMAGE, (float)atof(getenv("HUB")));
    /* ~Slicks In The Wet (port.h): SLICK=0 the game's tyre, SLICK=1 the port's (the PC's column, the default). */
    if (getenv("SLICK")) port_override(PORT_SLICKS_IN_THE_WET, (float)atof(getenv("SLICK")));
#ifndef BASE_SRC
    if (getenv("MBCHECK")) atexit(vcheck_report);
#endif
    setvbuf(stdout, NULL, _IONBF, 0);
    /* Every mode starts with a frozen weather: air 20, track 21.5, dry. */
    harness_dry();
    /* VehiclesDir of the installed game and its TBC registry (the inventory takes its own folder). */
    harness_mod(vehicles_dir());
    snprintf(veh, sizeof(veh), "%s/Hammer/SRGP/ImageSpace_Racing/rfactor_20.veh", vehicles_dir());
    if (!phys_load(veh)) {
        printf("load failed: %s\n", phys_status());
        return 1;
    }
    printf("%s\n", phys_status());
#ifndef BASE_SRC
    if (argc >= 2 && strcmp(argv[1], "inv") == 0) return inv_main(argc - 2, argv + 2);
#endif
    if (argc >= 5 && strcmp(argv[1], "ffb") == 0) return ffb_main(argv[2], argv[3], argv[4]);
    if (argc >= 5 && strcmp(argv[1], "ffbloop") == 0) return ffbloop_main(argv[2], (float)atof(argv[3]), argv[4]);
    if (argc >= 4 && strcmp(argv[1], "ffbreplay") == 0) return ffbreplay_main(argv[2], argv[3]);
    if (argc >= 3 && strcmp(argv[1], "rfini") == 0) {
        /* rfini <RealFeelPlugin.ini> [names...]: Real Feel's settings as the port reads them (ffbm_rf_general, ffbm_rf_car):
           [General], then the section of the first name the file has, else the defaults */
        FfbRfSet rs;
        FILE *f = fopen(argv[2], "rb");
        char *text = 0, found[96];
        long sz = 0;
        int have;
        if (f) {
            fseek(f, 0, SEEK_END);
            sz = ftell(f);
            fseek(f, 0, SEEK_SET);
            text = calloc(1, (size_t)sz + 1);
            if (text && fread(text, 1, (size_t)sz, f) != (size_t)sz) text[0] = 0;
            fclose(f);
        }
        ffbm_rf_general(&rs, text);
        have = ffbm_rf_car(&rs, text, (const char *const *)(argv + 3), argc - 3, found, sizeof(found));
        printf("rfini: %s: on %d, SteerForceInputMax %.0f, KeyRepeatDelay %.2f, MinSpeed %.1f, VehicleDelimiterSize %d; the car's section [%s]%s: "
               "MaxForceAtSteeringRack %.0f, SteeringDamper %.0f, SmoothingLevel %d, FrontGripEffect %.2f, FFBMixerRealFeelPercent %.0f, Kf %.0f, Ks %.2f, "
               "A %.2f, Kr %.2f\n",
               text ? argv[2] : "no file", rs.on, rs.input_max, rs.key_delay, rs.min_speed, rs.delimiter, found, have ? "" : " (none: the defaults)", rs.max_force,
               rs.damper, rs.smoothing, rs.grip_effect, rs.mix, rs.kf, rs.ks, rs.a, rs.kr);
        free(text);
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "ffbcal") == 0) return ffbcal_main(argc, argv);
    if (argc >= 2 && strcmp(argv[1], "ffbrot") == 0) return ffbrot_main(argc, argv);
    if (argc >= 2 && strcmp(argv[1], "ffbtune") == 0) return ffbtune_main(argc, argv);
    if (argc >= 5 && strcmp(argv[1], "padsteer") == 0) return padsteer_main(argv[2], argv[3], argv[4]);
    phys_harness_geometry();
    if (argc >= 3 && strcmp(argv[1], "upg") == 0) {
        /* Phase 0 reading: upg <veh> [gdb] [Type=level ...] (the player's installed levels). */
        const char *types[16];
        int levels[16], n = 0;
        for (i = 4; i < argc && n < 16; i++) {
            char *eq = strchr(argv[i], '=');
            if (!eq) continue;
            *eq = 0;
            types[n] = argv[i];
            levels[n++] = atoi(eq + 1);
        }
        phys_set_track(argc >= 4 ? argv[3] : "");
        phys_set_upgrades(types, levels, n);
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        printf("%s\n", phys_status());
        phys_harness_upgrades();
        printf("AI copy of it is the player's car: %d\n", phys_same_vehicle(argv[2]));
        if (getenv("AIVEH")) {
            /* An AI car of that .veh: its own definition with its AIUpgradeClass levels. */
            void *buf = malloc((size_t)phys_state_bytes());
            printf("AI %s: player's car %d\n", getenv("AIVEH"), phys_same_vehicle(getenv("AIVEH")));
            if (!phys_same_vehicle(getenv("AIVEH")) && phys_def_load(getenv("AIVEH"), 0, buf)) {
                phys_state_load(buf);
                phys_harness_upgrades();
            }
            free(buf);
        }
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "aero") == 0) {
        /* The player's aero (spec_aero_joueur 13): aero <veh> [gdb] [Type=level ...]; env POSE="rhf rhr;..." (posed on
           flat ground, 30/50/70 m/s), DIRECT="hf hr h4 hfw;..." (given heights, V m/s, 50 by default), YAW="deg,..."
           (with each DIRECT), MOTION="ux uy uz wx wy wz;..." (heights 0), REST=1 (settled without fuel). */
        const char *types[16];
        int levels[16], n = 0;
        float vlist[3] = {30, 50, 70};
        for (i = 4; i < argc && n < 16; i++) {
            char *eq = strchr(argv[i], '=');
            if (!eq) continue;
            *eq = 0;
            types[n] = argv[i];
            levels[n++] = atoi(eq + 1);
        }
        phys_set_track(argc >= 4 ? argv[3] : "");
        phys_set_upgrades(types, levels, n);
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        printf("%s\n", phys_status());
        phys_harness_aero_info();
        if (getenv("POSE")) {
            char buf[256], *tok, *save = 0;
            snprintf(buf, sizeof(buf), "%s", getenv("POSE"));
            for (tok = strtok_r(buf, ";", &save); tok; tok = strtok_r(0, ";", &save)) {
                float a = 0, b = 0;
                int k;
                if (sscanf(tok, "%f %f", &a, &b) != 2) continue;
                for (k = 0; k < 3; k++) phys_harness_aero_pose(a, b, vlist[k], 0);
            }
        }
        if (getenv("DIRECT")) {
            char buf[256], *tok, *save = 0;
            float v = getenv("V") ? (float)atof(getenv("V")) : 50.0f;
            snprintf(buf, sizeof(buf), "%s", getenv("DIRECT"));
            for (tok = strtok_r(buf, ";", &save); tok; tok = strtok_r(0, ";", &save)) {
                float a = 0, b = 0, c4 = 0, fw = 0;
                if (sscanf(tok, "%f %f %f %f", &a, &b, &c4, &fw) != 4) continue;
                phys_harness_aero_direct(a, b, c4, fw, v, 0);
                if (getenv("YAW")) {
                    char yb[128], *yt, *ys = 0;
                    snprintf(yb, sizeof(yb), "%s", getenv("YAW"));
                    for (yt = strtok_r(yb, ",", &ys); yt; yt = strtok_r(0, ",", &ys)) phys_harness_aero_direct(a, b, c4, fw, v, (float)atof(yt));
                }
            }
        }
        if (getenv("MOTION")) {
            char buf[256], *tok, *save = 0;
            snprintf(buf, sizeof(buf), "%s", getenv("MOTION"));
            for (tok = strtok_r(buf, ";", &save); tok; tok = strtok_r(0, ";", &save)) {
                float u[3], w[3];
                if (sscanf(tok, "%f %f %f %f %f %f", &u[0], &u[1], &u[2], &w[0], &w[1], &w[2]) != 6) continue;
                phys_harness_aero_motion(u, w, 0, 0, 0, 0);
            }
        }
        if (getenv("DRIVE")) {
            /* Engine started, first gear, full throttle with the automatic box for 30 s, then a steady steer (DRIVE
               value) for 15 s: speed and heights every 2.5 s. */
            float st = (float)atof(getenv("DRIVE"));
            g_shift_mode = 1;
            phys_place(zero, 0);
            phys_engine_start(1);
            phys_force_gear(1);
            memset(&in, 0, sizeof(in));
            in.select_gear = PHYS_NO_GEAR;
            in.throttle = 1;
            for (i = 0; i < 90 * 45; i++) {
                in.steer = i >= 90 * 30 ? st : 0;
                phys_step(&in, 1 / 90.0f);
                if (i % 225 == 224) {
                    printf("  t %.1f v %.1f km/h gear %d\n", (i + 1) / 90.0f, phys_speed() * 3.6f, phys_gear());
                    phys_harness_aero_state();
                }
            }
        }
        if (getenv("REST")) {
            /* Without fuel, pedal held, 10 s: the reference plane over the ground under each axle. */
            phys_set_fuel(0);
            phys_place(zero, 0);
            memset(&in, 0, sizeof(in));
            in.select_gear = PHYS_NO_GEAR;
            in.brake = 1;
            for (i = 0; i < 90 * 10; i++) phys_step(&in, 1 / 90.0f);
            phys_harness_aero_rest();
        }
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "fm") == 0) {
        /* Brakes and engine (spec_freins_moteur 8): fm <veh> [Type=level ...]; env PIT (km/h), BRAKE="v0 v1 t0;...",
           HEAT="rpm speed;...". */
        const char *types[16];
        int levels[16], n = 0;
        for (i = 3; i < argc && n < 16; i++) {
            char *eq = strchr(argv[i], '=');
            if (!eq) continue;
            *eq = 0;
            types[n] = argv[i];
            levels[n++] = atoi(eq + 1);
        }
        phys_set_track(getenv("GDB") ? getenv("GDB") : "");
        phys_set_upgrades(types, levels, n);
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        printf("%s\n", phys_status());
        phys_place(zero, 0);
        phys_harness_engine_brakes(getenv("PIT") ? (float)atof(getenv("PIT")) : 0);
        if (getenv("BRAKE")) {
            char buf[256], *tok, *save = 0;
            snprintf(buf, sizeof(buf), "%s", getenv("BRAKE"));
            for (tok = strtok_r(buf, ";", &save); tok; tok = strtok_r(0, ";", &save)) {
                float a = 0, b = 0, t0 = 20;
                if (sscanf(tok, "%f %f %f", &a, &b, &t0) >= 2) phys_harness_brake_run(a, b, t0);
            }
        }
        if (getenv("HEAT")) {
            char buf[256], *tok, *save = 0;
            snprintf(buf, sizeof(buf), "%s", getenv("HEAT"));
            for (tok = strtok_r(buf, ";", &save); tok; tok = strtok_r(0, ";", &save)) {
                float a = 0, b = 0;
                if (sscanf(tok, "%f %f", &a, &b) == 2) phys_harness_engine_heat(a, b);
            }
        }
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "draft") == 0) {
        /* Phase 4: drafting (spec_annexes_physique 4.7): draft <veh>; env DRAFT="b eL eF w side eSL eSF" (the rFm's
           Drafting{}), SPEEDS, DISTS. The leader goes straight along -z at V; the follower's sample 1 m ahead of its
           CG is put d metres behind the leader's CG (in line, then offset sideways at 10 m); the leader's sample 1 m
           behind its CG with a follower d metres behind. */
        float dv[7] = {0}, speeds[8] = {30, 50, 80}, dists[8] = {2, 5, 10, 20, 40, 60};
        int nd = 0, ns = 3, nds = 6, si, di;
        if (getenv("DRAFT")) nd = sscanf(getenv("DRAFT"), "%f %f %f %f %f %f %f", &dv[0], &dv[1], &dv[2], &dv[3], &dv[4], &dv[5], &dv[6]);
        phys_set_drafting(dv, nd > 0 ? (1u << nd) - 1u : 0);
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        if (getenv("SPEEDS")) ns = sscanf(getenv("SPEEDS"), "%f %f %f %f %f %f %f %f", &speeds[0], &speeds[1], &speeds[2], &speeds[3], &speeds[4], &speeds[5], &speeds[6], &speeds[7]);
        if (getenv("DISTS")) nds = sscanf(getenv("DISTS"), "%f %f %f %f %f %f %f %f", &dists[0], &dists[1], &dists[2], &dists[3], &dists[4], &dists[5], &dists[6], &dists[7]);
        for (si = 0; si < ns; si++) {
            float v = speeds[si];
            printf("V %4.0f m/s, follower in line:", v);
            for (di = 0; di < nds; di++) {
                PhysWakeCar c[2];
                memset(c, 0, sizeof(c));
                c[0].z[2] = c[1].z[2] = 1.0f;
                c[0].vel[2] = c[1].vel[2] = -v;
                c[1].cg[2] = dists[di] + 1.0f;
                c[0].def = c[1].def = 0;
                phys_wake(c, 2);
                printf("  %g m: %.2f", dists[di], -c[1].wake[0][2]);
            }
            printf("\n");
        }
        {
            static const float offs[6] = {0, 0.5f, 1.0f, 1.5f, 2.0f, 3.0f};
            static const float push[3] = {3, 5, 8};
            int k;
            printf("V 50, 10 m behind, offset:");
            for (k = 0; k < 6; k++) {
                PhysWakeCar c[2];
                memset(c, 0, sizeof(c));
                c[0].z[2] = c[1].z[2] = 1.0f;
                c[0].vel[2] = c[1].vel[2] = -50.0f;
                c[1].cg[2] = 11.0f;
                c[1].cg[0] = offs[k];
                phys_wake(c, 2);
                printf("  %g m: %.2f", offs[k], -c[1].wake[0][2]);
            }
            printf("\nV 50, leader with a follower at:");
            for (k = 0; k < 3; k++) {
                PhysWakeCar c[2];
                memset(c, 0, sizeof(c));
                c[0].z[2] = c[1].z[2] = 1.0f;
                c[0].vel[2] = c[1].vel[2] = -50.0f;
                c[1].cg[2] = push[k] + 1.0f;
                phys_wake(c, 2);
                printf("  %g m: %.2f", push[k], -c[0].wake[1][2]);
            }
            printf("\n");
        }
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "awd") == 0) {
        /* Phase 4: the four-wheel drive's law (spec_annexes_physique 5.6): awd <veh>; env AWD="A dc df dr a hb;..." (a in
           s, 0 = 1/360). */
        char buf[512], *tok, *save = 0;
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        phys_place(zero, 0);
        snprintf(buf, sizeof(buf), "%s", getenv("AWD") ? getenv("AWD") : "1000 0.5 0.5 0.5 0 0;1000 2 2 2 0 0");
        for (tok = strtok_r(buf, ";", &save); tok; tok = strtok_r(0, ";", &save)) {
            float A = 0, dc = 0, df = 0, dr = 0, a = 0, hb = 0;
            if (sscanf(tok, "%f %f %f %f %f %f", &A, &dc, &df, &dr, &a, &hb) >= 4) phys_harness_trans_4wd(A, dc, df, dr, a > 0 ? a : 1.0f / 360.0f, hb);
        }
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "launch") == 0) {
        /* Phase 4: boost, ram and launch control (spec_annexes_physique 3.8): launch <veh>; env FUEL (litres), RPM, RAM
           (km/h), SETTLE (s at rest before the launch values). */
        float fuel = getenv("FUEL") ? (float)atof(getenv("FUEL")) : 30.0f, settle = getenv("SETTLE") ? (float)atof(getenv("SETTLE")) : 2.0f;
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        phys_set_fuel(fuel);
        phys_place(zero, 0);
        memset(&in, 0, sizeof(in));
        in.brake = 1.0f;
        in.select_gear = PHYS_NO_GEAR;
        for (i = 0; i < (int)(settle * 90.0f); i++) phys_step(&in, 1.0f / 90.0f);
        phys_harness_boost(getenv("RPM") ? (float)atof(getenv("RPM")) : 18000.0f, getenv("RAM") ? (float)atof(getenv("RAM")) : 300.0f);
        phys_harness_launch();
        if (getenv("LAUNCHRUN")) {
            /* The command held 2 s at full throttle in neutral, then let go; the throttle held. */
            PhysProbe pr;
            void phys_launch_control(int held);
            in.brake = 0;
            in.throttle = 1.0f;
            for (i = 0; i <= 90 * 6; i++) {
                phys_launch_control(i < 90 * 2);
                phys_step(&in, 1.0f / 90.0f);
                if (i % 9 == 0) {
                    phys_probe(&pr);
                    printf("  t %.2f launch %d v %.2f km/h gear %d rpm %.0f wheels %.1f %.1f\n", i / 90.0f, i < 180, phys_speed() * 3.6f, pr.gear, pr.rpm,
                           pr.wheel_rot[2], pr.wheel_rot[3]);
                }
            }
        }
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "jacks") == 0) {
        /* Phase 4: pit jacks (spec_annexes_physique 7.1): jacks <veh>; at rest 2 s, then one side lifted 0 to 0.096 m in
           0.6 s and the other, held, let down at 4 s. Origin height and wheel loads every 0.25 s. */
        void phys_set_jacks(float left, float right);
        float pos[3], rot[9], l4[4];
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        place(zero, 0);
        memset(&in, 0, sizeof(in));
        in.brake = 1.0f;
        in.select_gear = PHYS_NO_GEAR;
        for (i = 0; i <= 90 * 7; i++) {
            float t = i / 90.0f - 2.0f;
            if (t >= 0 && t < 4.0f) phys_set_jacks(0.096f * fminf(1.0f, t / 0.6f), 0.096f * fminf(1.0f, fmaxf(0.0f, (t - 0.6f) / 0.6f)));
            else if (t >= 4.0f) phys_set_jacks(0, 0);
            phys_step(&in, 1.0f / 90.0f);
            if (i % 22 == 0) {
                phys_pose(pos, rot);
                phys_wheel_load(l4);
                printf("  t %5.2f origin y %.4f up %.4f loads %5.0f %5.0f %5.0f %5.0f\n", t, pos[1], rot[4], l4[0], l4[1], l4[2], l4[3]);
            }
        }
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "aifail") == 0) {
        /* Phase 4: AI failures (spec_annexes_physique 2.12): aifail <veh>; an AI car at 20 m/s, its once-a-second update
           run in steps of DT s (600) until 40 000 s: every change of its state, reason and engine. Env S, KEY_Failure_Rate. */
        void phys_ai_failures(float dt, int green);
        int phys_dnf_reason(void);
        float dt = getenv("DT") ? (float)atof(getenv("DT")) : 600.0f, t;
        int mech = -1, why = -1, dead = -1;
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        phys_set_failure_scale(getenv("S") ? (float)atof(getenv("S")) : 1.0f);
        ai_rates_from_hdv();
        phys_ai_launch(0.5f, 0.5f);
        place(zero, 0);
        for (t = 0; t <= 40000.0f; t += dt) {
            float dx;
            phys_harness_velocity(0, 0, -20.0f);
            phys_ai_failures(dt, 1);
            if (phys_ai_mech(&dx) != mech || phys_dnf_reason() != why || phys_engine_dead() != dead) {
                mech = phys_ai_mech(&dx);
                why = phys_dnf_reason();
                dead = phys_engine_dead();
                printf("  t %7.0f s: mechanical state %d, reason %d, engine dead %d\n", t, mech, why, dead);
            }
        }
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "aigrid") == 0) {
        /* Phase 4: an AI car revving on its grid slot (brake, neutral, throttle 0.5), stepped as ai.c's grid_rev
           (1/60 s calls), its collision pass testing the track at every pass (no waypoint): records per second, pose. */
        float pos[3], rot[9];
        int sec;
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        ai_rates_from_hdv();
        phys_ai_launch(0.5f, 0.5f);
        place(zero, 0);
        memset(&in, 0, sizeof(in));
        in.brake = 1.0f;
        in.select_gear = 0;
        for (sec = 0; sec < 4; sec++) {
            int p, t, r;
            unsigned us;
            for (i = 0; i < 60; i++) {
                in.throttle = getenv("THR") ? (float)atof(getenv("THR")) : 0.5f;
                phys_step_ai(&in, 1.0f / 60.0f, 2);
            }
            phys_ai_coll_stats(&p, &t, &r, &us);
            phys_pose(pos, rot);
            printf("  second %d: passes %d tests %d records %d, origin y %.4f up %.4f speed %.3f\n", sec, p, t, r, pos[1], rot[4], phys_speed());
        }
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "life") == 0) {
        /* Phase 4: engine life (spec_annexes_physique 2.15): life <veh> rpm oil [rpm oil ...]; env S (failure scale),
           LIVES (lives run at that point), HITS (hits that break the engine, spec 2.8), KEY_Failure_Rate. */
        phys_set_track(getenv("GDB") ? getenv("GDB") : "");
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        phys_set_failure_scale(getenv("S") ? (float)atof(getenv("S")) : 1.0f);
        phys_place(zero, 0);
        for (i = 3; i + 1 < argc; i += 2) {
            phys_harness_life((float)atof(argv[i]), (float)atof(argv[i + 1]), getenv("LIVES") ? atoi(getenv("LIVES")) : 0);
            if (getenv("HITS")) phys_harness_life_hit((float)atof(argv[i]), (float)atof(argv[i + 1]), atoi(getenv("HITS")));
        }
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "trans") == 0) {
        /* The player's transmission (spec_transmission_joueur 8): trans <veh> [gdb]; env SHIFT (Shift Mode, 0),
           AUTOCLUTCH, DIFF="A delta a;..." (a in s, 0 = 1/360), HELD="from to rpm pedal origin [steps];..." (wheels held). */
        g_shift_mode = getenv("SHIFT") ? (float)atof(getenv("SHIFT")) : 0;
        phys_set_track(argc >= 4 ? argv[3] : "");
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        printf("%s\n", phys_status());
        phys_place(zero, 0);
        phys_harness_trans_info();
        phys_harness_trans_oval(1);
        printf("on an oval:\n");
        phys_harness_trans_info();
        phys_harness_trans_oval(0);
        if (getenv("DIFF")) {
            char buf[512], *tok, *save = 0;
            snprintf(buf, sizeof(buf), "%s", getenv("DIFF"));
            for (tok = strtok_r(buf, ";", &save); tok; tok = strtok_r(0, ";", &save)) {
                float A = 0, d = 0, a = 0;
                if (sscanf(tok, "%f %f %f", &A, &d, &a) >= 2) {
                    if (!(a > 0)) a = 1.0f / 360.0f;
                    printf("diff: A %.1f  delta %.3f  a %.6f  ->  L/2 %.2f N m per wheel\n", A, d, a, phys_harness_trans_diff(A, d, a));
                }
            }
        }
        if (getenv("HELD")) {
            char buf[512], *tok, *save = 0;
            snprintf(buf, sizeof(buf), "%s", getenv("HELD"));
            for (tok = strtok_r(buf, ";", &save); tok; tok = strtok_r(0, ";", &save)) {
                int from = 1, to = 2, origin = 0, steps = 200;
                float rpm = 0, ped = 0;
                if (sscanf(tok, "%d %d %f %f %d %d", &from, &to, &rpm, &ped, &origin, &steps) >= 4) {
                    phys_place(zero, 0);
                    phys_harness_trans_held(from, to, rpm / 9.5492966f, origin, ped, steps);
                }
            }
        }
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "creep") == 0) {
        /* A start in first at a fixed pedal THR (0.35): every 0.1 s the speed, engine, clutch and shaft. */
        float st[16], thr = getenv("THR") ? (float)atof(getenv("THR")) : 0.35f;
        g_shift_mode = getenv("SHIFT") ? (float)atof(getenv("SHIFT")) : 0;
        if (!phys_load(argv[2])) return 1;
        place(zero, 0);
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        in.throttle = thr;
        for (i = 0; i <= 90 * 8; i++) {
            PhysProbe pr;
            phys_step(&in, 1 / 90.0f);
            phys_probe(&pr);
            phys_harness_trans_state(st);
            if (i % 9 == 0)
                printf("creep t=%5.2f v=%6.2f km/h rpm %6.0f c %.3f w_s %8.2f mesh %d stuck %d T_g %7.1f wheels %6.2f %6.2f\n", i / 90.0f,
                       phys_speed() * 3.6f, pr.rpm, st[1], st[0], (int)st[5], (int)st[11], st[8], pr.wheel_rot[2], pr.wheel_rot[3]);
        }
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "aids") == 0) return aids_main(argv[2], argc - 3, argv + 3);
    if (argc >= 2 && strcmp(argv[1], "weather") == 0) return weather_main(argc - 2, argv + 2);
    if (argc >= 3 && strcmp(argv[1], "tdrive") == 0) {
        /* Transmission runs on the plane (stability): tdrive <veh>; env SHIFT (Shift Mode, 3). A standing start at full
           throttle (automatic upshifts), full braking without ABS to a stop (wheels locking), a start again, then with
           Shift Mode 0 manual up and down shifts at speed. Flags a NaN and counts the lock changes of each wheel and
           of the clutch per second. */
        float st[16], c0[4] = {0, 0, 0, 0}, prev_t = -1, run = getenv("RUN") ? (float)atof(getenv("RUN")) : 25.0f;
        int phase, last_target = 99, flips[5] = {0, 0, 0, 0, 0}, was[5] = {0, 0, 0, 0, 0}, worst = 0, k;
        g_shift_mode = getenv("SHIFT") ? (float)atof(getenv("SHIFT")) : 3;
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        printf("%s\n", phys_status());
        place(zero, 0);
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        for (phase = 0; phase < 4; phase++) {
            float t0 = 0, dur = phase == 0 ? run : phase == 1 ? 15.0f : phase == 2 ? 6.0f : 24.0f;
            const char *name[4] = {"launch", "brake", "relaunch", "manual"};
            if (phase == 3) g_shift_mode = 0;
            for (i = 0; i < (int)(dur * 90); i++) {
                PhysProbe pr;
                float t = t0 + i / 90.0f;
                in.shift = 0;
                in.select_gear = PHYS_NO_GEAR;
                in.throttle = phase == 1 ? 0 : getenv("THR") && phase != 3 && i < 90 * 4 ? (float)atof(getenv("THR")) : 1.0f;
                in.brake = phase == 1 ? 1.0f : 0;
                if (phase == 3) {
                    /* Manual: up every 3 s from 1 s to 10 s, then down every 2 s with the throttle off from 13 s. */
                    int at = i;
                    if (at == 90 * 3 || at == 90 * 6 || at == 90 * 9) in.shift = 1;
                    if (at >= 90 * 12) in.throttle = 0;
                    if (at == 90 * 13 || at == 90 * 15 || at == 90 * 17) in.shift = -1;
                    if (at >= 90 * 19) in.throttle = 1.0f;
                }
                if (getenv("TRACEP")) {
                    /* TRACEP="phase t0 t1": every pass of the transmission in that window. */
                    extern int g_trans_trace;
                    int ph = -1;
                    float a0 = 0, a1 = 0;
                    sscanf(getenv("TRACEP"), "%d %f %f", &ph, &a0, &a1);
                    g_trans_trace = phase == ph && t >= a0 && t <= a1;
                }
                if (getenv("HOLD")) {
                    /* Heading held straight: steer against the yaw from the start and the yaw rate. */
                    float pp[3], rr[9], yaw, k = (float)atof(getenv("HOLD"));
                    PhysProbe p0;
                    phys_pose(pp, rr);
                    phys_probe(&p0);
                    yaw = atan2f(rr[6], rr[8]);
                    in.steer = k * (yaw + 0.3f * p0.local_rot[1]);
                    if (in.steer > 1.0f) in.steer = 1.0f;
                    if (in.steer < -1.0f) in.steer = -1.0f;
                }
                phys_step(&in, 1 / 90.0f);
                phys_probe(&pr);
                phys_harness_trans_state(st);
                for (k = 0; k < 16; k++) if (st[k] != st[k]) g_bad = 1;
                if (phys_speed() != phys_speed() || pr.rpm != pr.rpm) g_bad = 1;
                for (k = 0; k < 4; k++) {
                    int now = pr.wheel_rot[k] == 0;
                    if (pr.wheel_rot[k] != pr.wheel_rot[k]) g_bad = 1;
                    if (now != was[k]) flips[k]++;
                    was[k] = now;
                }
                {
                    int now = st[11] != 0;
                    if (now != was[4]) flips[4]++;
                    was[4] = now;
                }
                if ((int)st[7] != last_target) {
                    printf("  %-8s t=%6.3f gear asked %d (engaged %d) at %.0f rpm, %.1f km/h\n", name[phase], t, (int)st[7], (int)st[6], pr.rpm,
                           phys_speed() * 3.6f);
                    last_target = (int)st[7];
                }
                if (i % 23 == 0 || (getenv("FINE") && phase == atoi(getenv("FINE")))) {
                    printf("%-8s t=%6.2f v=%6.1f gear %d/%d rpm %5.0f  w_s %7.2f  c %.3f c_s %.3f dir %+d mesh %d stuck %d  T_g %8.1f  A %8.1f"
                           "  wheels %7.2f %7.2f %7.2f %7.2f\n", name[phase], t, phys_speed() * 3.6f, (int)st[6], (int)st[7], pr.rpm, st[0], st[1], st[2],
                           (int)st[3], (int)st[5], (int)st[11], st[8], st[9], pr.wheel_rot[0], pr.wheel_rot[1], pr.wheel_rot[2], pr.wheel_rot[3]);
                }
                if ((int)(t) != (int)(prev_t)) {
                    int m = 0;
                    if (st[12] - c0[0] > 20 || st[13] - c0[1] > 20)
                        printf("  %-8s in the second before t=%.0f: %.0f wheel releases, %.0f clutch releases, %.0f events, %.0f passes\n", name[phase], t,
                               st[12] - c0[0], st[13] - c0[1], st[14] - c0[2], st[15] - c0[3]);
                    for (k = 0; k < 4; k++) c0[k] = st[12 + k];
                    for (k = 0; k < 5; k++) if (flips[k] > m) m = flips[k];
                    if (m > worst) worst = m;
                    if (m > 4) printf("  %-8s lock changes in the second before t=%.0f: wheels %d %d %d %d clutch %d\n", name[phase], t, flips[0], flips[1],
                                      flips[2], flips[3], flips[4]);
                    memset(flips, 0, sizeof(flips));
                }
                prev_t = t;
                if (phase == 1 && phys_speed() < 0.05f && i > 90 * 3) break;
            }
            printf("end of %s: v %.2f km/h\n", name[phase], phys_speed() * 3.6f);
        }
        phys_harness_trans_state(st);
        printf("tdrive: %s, at most %d lock changes of one lock in a second; in all %.0f wheel releases, %.0f clutch releases, %.0f events in %.0f passes\n",
               g_bad ? "NaN seen" : "no NaN", worst, st[12], st[13], st[14], st[15]);
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "coastw") == 0) {
        /* Phase 2: coasting in neutral from V0 (m/s, 15) on the player's car; every step of 1/360 s from T0 (s, 20) for
           0.05 s, the car's speed and the wheel speeds. */
        float t0 = getenv("T0") ? (float)atof(getenv("T0")) : 20.0f, v0 = getenv("V0") ? (float)atof(getenv("V0")) : 15.0f;
        if (!phys_load(argv[2])) return 1;
        g_shift_mode = 1;
        phys_place(zero, 0);
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        for (i = 0; i < 90 * 3; i++) phys_step(&in, 1 / 90.0f);
        phys_force_gear(1);
        phys_step(&in, 1 / 90.0f);
        phys_force_gear(0);
        phys_harness_velocity(0, 0, -v0);
        phys_harness_roll_wheels();
        for (i = 0; i < 360 * 40; i++) {
            float t = i / 360.0f;
            PhysProbe p;
            phys_step(&in, 1 / 360.0f);
            phys_probe(&p);
            if (t >= t0 && t < t0 + (getenv("DT") ? (float)atof(getenv("DT")) : 0.05f)) {
                float s1[10], s2[10];
                phys_harness_tyre_state(1, s1);
                phys_harness_tyre_state(2, s2);
                printf("t %.4f v %.4f  w %+.4f %+.4f %+.4f %+.4f  FR g %.3f a%d %.4f  RL g %.3f a%d %.4f\n", t, phys_speed(), p.wheel_rot[0],
                       p.wheel_rot[1], p.wheel_rot[2], p.wheel_rot[3], s1[0], (int)s1[3], s1[4], s2[0], (int)s2[3], s2[4]);
            }
        }
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "burst") == 0) {
        if (argc >= 3 && !phys_load(argv[2])) return 1;
        burst_test();
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "slow") == 0) {
        if (argc >= 3 && !phys_load(argv[2])) return 1;
        slow_tests();
        return 0;
    }
#ifdef MB_GEN
    if (argc >= 3 && strcmp(argv[1], "mbgen") == 0) {
        /* The unrolled solvers of the distinct row patterns of the given vehicles (mbody.c), then their table. */
        const void *phys_harness_mb_sys(void);
        static MbSys seen[16];
        static char who[16][160];
        int ns = 0, a, m;
        FILE *f = fopen(getenv("OUT") ? getenv("OUT") : "mbody_gen.txt", "w");
        for (a = 2; a < argc; a++) {
            const MbSys *s;
            if (!phys_load(argv[a])) {
                fprintf(stderr, "load failed: %s (%s)\n", argv[a], phys_status());
                continue;
            }
            s = (const MbSys *)phys_harness_mb_sys();
            if (!s) {
                fprintf(stderr, "no multibody: %s\n", argv[a]);
                continue;
            }
            for (m = 0; m < ns; m++) {
                if (seen[m].n == s->n && seen[m].nnz == s->nnz && seen[m].npair == s->npair && seen[m].napair == s->napair &&
                    !memcmp(seen[m].pair, s->pair, sizeof(unsigned short) * 3 * (size_t)(s->npair + s->napair))) break;
            }
            fprintf(stderr, "%-70s rows %d nnz %d pairs %d+%d -> motif %d%s\n", argv[a], s->n, s->nnz, s->npair, s->napair, m, m == ns ? " (new)" : "");
            if (m == ns && ns < 16) {
                memcpy(&seen[ns], s, sizeof(MbSys));
                snprintf(who[ns], sizeof(who[ns]), "%s", strstr(argv[a], "Vehicles/") ? strstr(argv[a], "Vehicles/") + 9 : argv[a]);
                ns++;
            }
        }
        for (m = 0; m < ns; m++) {
            fprintf(f, "/* First met with %s. */\n", who[m]);
            mb_emit(&seen[m], m, f);
        }
        fprintf(f, "static const MbMotif mb_motifs[] = {\n");
        for (m = 0; m < ns; m++) {
            fprintf(f, "    {%d, %d, %d, %d, mb_m%d_pair, mb_m%d_a, mb_m%d_f},\n", seen[m].n, seen[m].nnz, seen[m].npair, seen[m].napair, m, m, m);
        }
        fprintf(f, "};\n");
        fclose(f);
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "mbpat") == 0) {
        /* The pattern of L (rows from the forward program), the rows' links and the slots' bodies. */
        const void *phys_harness_mb_sys(void);
        const MbSys *s;
        static char pat[MB_ROWS][MB_ROWS];
        int i, k, n, cnt, macs = 0;
        const unsigned short *p;
        if (!phys_load(argv[2])) return 1;
        s = (const MbSys *)phys_harness_mb_sys();
        n = s->n;
        memset(pat, '.', sizeof(pat));
        p = s->fwd;
        for (i = 0; i < n; i++) {
            cnt = *p++;
            while (cnt-- > 0) {
                pat[i][p[1]] = 'x';
                p += 2;
            }
            pat[i][i] = 'D';
        }
        printf("n %d nnz %d band %d motif %d nb %d nc %d\n", n, s->nnz, s->band, s->motif, s->nb, s->nc);
        for (i = 0; i < n; i++) {
            const MbCon *c = &s->c[s->row_con[i]];
            printf("%2d %c%-2d P%-2d N%-2d ", i, "BHR"[c->type], s->row_con[i], s->slot_body[2 * i], s->slot_body[2 * i + 1]);
            for (k = 0; k <= i; k++) putchar(pat[i][k]);
            putchar('\n');
        }
        for (p = s->fac, i = 0; i < n; i++) {
            int cj;
            cnt = *p++;
            macs += cnt;
            p += cnt;
            cj = *p++;
            while (cj-- > 0) {
                p++;
                cnt = *p++;
                macs += cnt;
                p += 2 * cnt;
            }
        }
        printf("factorisation MACs %d\n", macs);
        printf("vector form %d: D %d, stored rows %d (ld %d, block from %d), %d groups, %d batches, %d segments\n", s->vec, s->vD, s->vnst, s->vld,
               s->vds, s->ngrp, s->nbat, s->nseg);
        for (i = 0; i < s->ngrp; i++) printf("  group %d: col %d rows %d st %d bars %d+%d st %d\n", i, s->vgrp[i][0], s->vgrp[i][1], s->vgrp[i][2],
                                             s->vgrp[i][3], s->vgrp[i][4], s->vgrp[i][5]);
        for (i = 0; i < s->nbat; i++) printf("  batch %d: %d groups %d %d %d %d\n", i, s->vbat[i][0], s->vbat[i][1], s->vbat[i][2], s->vbat[i][3], s->vbat[i][4]);
        for (i = 0; i < s->nb; i++) printf("  body %d: soa %d..%d, %d slots\n", i, s->vbsoa[i][0], s->vbsoa[i][1], s->vbs0[i + 1] - s->vbs0[i]);
        return 0;
    }
#endif
    if (argc >= 3 && strcmp(argv[1], "mbsteer") == 0) {
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        printf("lock range top %.3f deg\n", phys_hdv("CONTROLS", "SteerLockRange", 0, 0) + phys_hdv("CONTROLS", "SteerLockRange", 1, 0) *
                                                      (phys_hdv("CONTROLS", "SteerLockRange", 2, 1) - 1));
        mb_steer();
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "aitime") == 0) {
        /* Cost of an AI car's physics: aitime <veh>: SECS (60) of 40 Hz ticks of PASSES (3) passes, a slow weave at 60 %
           throttle; the CPU time per pass, and where the car ends (the outputs to compare). */
        float secs = getenv("SECS") ? (float)atof(getenv("SECS")) : 60.0f, pos[3], rot[9];
        int passes = getenv("PASSES") ? atoi(getenv("PASSES")) : 3, n, k;
        clock_t t0;
        double ms;
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        ai_rates_from_hdv();
        phys_ai_launch(0.5f, 0.5f);
        place(zero, 0);
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        n = (int)(secs * 40);
        t0 = clock();
        for (k = 0; k < n; k++) {
            in.throttle = 0.6f;
            in.steer = 0.25f * sinf(k / 40.0f * 0.7f);
            phys_step_ai(&in, 0.025f, passes);
        }
        ms = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
        phys_pose(pos, rot);
        printf("aitime: %d ticks of %d passes in %.0f ms: %.4f ms per pass; v %.3f km/h pos %.4f %.4f %.4f gear %d rpm %.1f\n", n, passes, ms,
               ms / (n * passes), phys_speed() * 3.6f, pos[0], pos[1], pos[2], phys_gear(), phys_rpm());
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "mbtime") == 0) {
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        mb_time();
        return 0;
    }
    if (argc >= 3 && (strcmp(argv[1], "mbinfo") == 0 || strcmp(argv[1], "mbrest") == 0)) {
        phys_set_track(argc >= 4 ? argv[3] : "");
        phys_set_upgrades(0, 0, 0);
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        printf("%s\n", phys_status());
        phys_harness_mb();
        phys_harness_mb_kin();
        if (strcmp(argv[1], "mbrest") == 0) {
            mb_rest();
            phys_harness_aero_state();
        }
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "tyre") == 0) {
        phys_set_track(argc >= 4 ? argv[3] : "");
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        printf("%s\n", phys_status());
        harness_dry();
        phys_place(zero, 0);
        tyre_control();
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "starter") == 0) {
        /* Engine start and stall (spec_freins_moteur 2.6) on the Hammer: placement, a stall in first with the clutch
           in (AUTOCLUTCH=0 for that phase), then neutral; SHIFT sets Shift Mode for the stall. */
        const char *m;
        float t = 0;
        g_shift_mode = getenv("SHIFT") ? (float)atof(getenv("SHIFT")) : 0;
        phys_place(zero, 0);
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        for (i = 0; i < 90 * 14; i++, t += 1 / 90.0f) {
            if (i == 90 * 3) {
                phys_force_gear(1);
                in.brake = 1;
                putenv("AUTOCLUTCH=0");
                g_cenv_n = 0;
            }
            if (i == 90 * 9 && phys_gear() != 0) {
                in.select_gear = 0;
                putenv("AUTOCLUTCH=1");
                g_cenv_n = 0;
            } else {
                in.select_gear = PHYS_NO_GEAR;
            }
            phys_step(&in, 1 / 90.0f);
            if ((m = phys_take_message()) != 0) printf("  t=%.2f message: %s\n", t, m);
            if (i % 9 == 0) printf("t=%.2f rpm %.0f gear %d\n", t, phys_rpm(), phys_gear());
        }
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "lat") == 0) {
        lateral();
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "wall") == 0) {
        wall();
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "wear") == 0) {
        /* Player's car: 10 s of acceleration, then circles (throttle 0.5, steer from STEER, default 0.25) for
           WEAR_T s (120); tyre wear, grip and temperatures every 10 s. */
        float st = getenv("STEER") ? (float)atof(getenv("STEER")) : 0.25f, wr[4], wg[4], dur = getenv("WEAR_T") ? (float)atof(getenv("WEAR_T")) : 120.0f;
        PhysProbe pr;
        if (argc >= 3 && !phys_load(argv[2])) return 1;
        place(zero, 0);
        g_shift_mode = 3;
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        for (i = 0; i < (int)(90 * (10 + dur)); i++) {
            float t = i / 90.0f;
            in.throttle = t < 10 ? 0.7f : 0.5f;
            in.steer = t < 10 ? 0 : st;
            phys_step(&in, 1 / 90.0f);
            if (i % 900 == 0) {
                phys_tyre_wear(wr, wg);
                phys_probe(&pr);
                printf("t=%5.1f v=%5.1f km/h wear %.5f %.5f %.5f %.5f grip %.4f %.4f %.4f %.4f temp %.0f %.0f %.0f %.0f\n", t, phys_speed() * 3.6f,
                       wr[0], wr[1], wr[2], wr[3], wg[0], wg[1], wg[2], wg[3], pr.tread_temp[0], pr.tread_temp[1], pr.tread_temp[2], pr.tread_temp[3]);
            }
        }
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "head") == 0) {
        /* Player's car, head physics: 6 s full throttle, 3 s braking, then a steady left turn; offsets every 0.25 s. */
        float eye[3] = {-0.37f, 0.85f, 0.14f}, dp[3], dr[3];
        if (argc >= 3 && !phys_load(argv[2])) return 1;
        place(zero, 0);
        phys_head_setup(argc >= 3 ? argv[2] : veh, eye);
        phys_head_offset(dp, dr);
        printf("head at rest: dp %.4f %.4f %.4f  dr %.4f %.4f %.4f\n", dp[0], dp[1], dp[2], dr[0], dr[1], dr[2]);
        g_shift_mode = 1;
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        for (i = 0; i < 90 * 14; i++) {
            float t = i / 90.0f;
            in.throttle = t < 6 ? 1.0f : t < 9 ? 0 : 0.4f;
            in.brake = t >= 6 && t < 9 ? 1.0f : 0;
            in.steer = t >= 9 ? -0.5f : 0;
            phys_step(&in, 1 / 90.0f);
            if (i % 22 == 0) {
                phys_head_offset(dp, dr);
                printf("t=%5.2f v=%5.1f km/h  dp %+.4f %+.4f %+.4f m  dr %+.2f %+.2f %+.2f deg\n", t, phys_speed() * 3.6f, dp[0], dp[1], dp[2],
                       dr[0] * 57.3f, dr[1] * 57.3f, dr[2] * 57.3f);
            }
        }
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "pair") == 0) {
        pair();
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "drop") == 0) {
        /* drop <veh> [vy m/s] [roll deg]: the car posed, then given a fall speed (and a roll): the road as a collision
           surface must not throw it up. Prints the records and the highest / lowest origin over 2 s. */
        float pos[3], rot[9], vy = argc >= 4 ? (float)atof(argv[3]) : 8.0f, hi = -1e9f, lo = 1e9f;
        int k;
        if (argc >= 3 && argv[2][0] && !phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        place(zero, 0);
        phys_force_gear(0);
        phys_harness_velocity(0, -vy, 0);
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        phys_harness_coll_print(1);
        for (k = 0; k < 180; k++) {
            PhysImpact im;
            phys_step(&in, 1 / 90.0f);
            phys_pose(pos, rot);
            if (pos[1] > hi) hi = pos[1];
            if (pos[1] < lo) lo = pos[1];
            while (phys_take_impact(&im)) printf("   impact J %.0f at (%+.2f %+.2f %+.2f)\n", im.impulse, im.point[0], im.point[1], im.point[2]);
            if (k % 9 == 0 && k < 45) printf("    t %.2f y %.4f up.y %.4f v %.2f\n", k / 90.0f, pos[1], rot[4], phys_speed());
        }
        printf("drop %.1f m/s: origin y from %.4f to %.4f, end %.4f, up.y %.4f\n", vy, lo, hi, pos[1], rot[4]);
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "collide") == 0) {
        if (argc >= 3 && argv[2][0] && !phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        printf("%s\n", phys_status());
        collide(argc >= 4 ? (float)atof(argv[3]) : 90.0f);
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "aqua") == 0) {
        /* ~Aquaplaning (the port's, PORTING "Standing water, puddles and aquaplaning (port choices)"): aqua <veh>
           [compound]; env DEPTH (mm of standing water when full, 5), HALF (the puddles under the car's left wheels only),
           AI (the AI's body instead of the player's), RAINTYRE (every TBC without a Wet Compound gets one, the last).
           A straight paved road 12 m wide along -z with puddles 6 m long (a synthetic water map: depressions of DEPTH mm
           filled by the flood, full), one every 20 m up to 300 m, then every 100 m; the car at full throttle (automatic
           gears) between them, the throttle off in the water (PUSH: on), steering straight ahead, crosses each one faster
           than the last. Per crossing: the speed at the first
           wheel in; each wheel's water, its least share of the load left on the ground, its least Fmax against its Fmax
           on the dry road just before, the critical speed, the most drag; the speed lost while a wheel is in the water
           against the same time on the dry road before; the most yaw rate. */
        static int32_t tile_of[4 * 254];
        static float gy[4 * 254 * WATER_TILE_CELLS];
        static uint8_t gf[4 * 254 * WATER_TILE_CELLS];
        float depth = getenv("DEPTH") ? (float)atof(getenv("DEPTH")) : 5.0f, cell = 0.5f;
        int half = getenv("HALF") != 0, ai = getenv("AI") != 0, k, t, n = 0, wet_steps = 0;
        WaterBuildIn wb;
        WaterStats ws;
        float pre_f[4] = {0, 0, 0, 0}, pre_a = 0, in_v0 = 0, minc[4], minf[4], vp[4], drag[4], yawmax = 0, in_y[4], last_v = 0;
        int was_in = 0;
        if (getenv("RAINTYRE")) phys_test_rain_tyre(1);
        for (t = 0; t < 4 * 254; t++) tile_of[t] = t;
        for (t = 0; t < 4 * 254; t++) {
            for (k = 0; k < WATER_TILE_CELLS; k++) {
                int c = t * WATER_TILE_CELLS + k;
                float x = -16.0f + ((float)((t % 4) * WATER_TILE + k % WATER_TILE) + 0.5f) * cell;
                float z = -2016.0f + ((float)((t / 4) * WATER_TILE + k / WATER_TILE) + 0.5f) * cell, d = -z;
                float zz = d <= 310.0f ? fmodf(d, 20.0f) : fmodf(d, 100.0f), len = d <= 310.0f ? 20.0f : 100.0f;
                gy[c] = 0.0f;
                gf[c] = fabsf(x) < 14.0f ? WATER_IN : 0;
                if (fabsf(x) < 6.0f) gf[c] |= WATER_PAVED;
                if ((gf[c] & WATER_PAVED) && d > 10.0f && (zz < 3.0f || zz > len - 3.0f) && (!half || x > 0.0f)) gy[c] = -depth * 0.001f;
            }
        }
        wb.x0 = -16.0f;
        wb.z0 = -2016.0f;
        wb.cell = cell;
        wb.tw = 4;
        wb.th = 254;
        wb.tile_of = tile_of;
        wb.ntiles = 4 * 254;
        wb.y = gy;
        wb.flag = gf;
        wb.roof = 0;
        wb.pond_max = 0.0f;
        wb.ponds_off = 0;
        if (!water_build(&wb, &ws)) {
            printf("aqua: no water map\n");
            return 1;
        }
        water_restart(0.0f, 0.5f);
        {
            char line[400];
            water_line(line, sizeof(line));
            printf("%s\n", line);
        }
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        if (argc >= 4) {
            int cmp = atoi(argv[3]);
            if (cmp < 0) cmp = phys_compound_count() - 1;
            if (ai) {
                phys_ai_fit_compound(cmp);
            } else {
                PhysSetting *f = phys_setting_find("GENERAL.FrontTireCompound"), *r = phys_setting_find("GENERAL.RearTireCompound");
                if (f) f->setting = cmp;
                if (r) r->setting = cmp;
                phys_apply_settings();
            }
            printf("compound %d \"%s\" (WetWeather %d)\n", cmp, phys_compound_name(cmp), phys_compound_wet(cmp));
        }
        if (ai) {
            ai_rates_from_hdv();
            phys_ai_launch(0.5f, 0.5f);
        }
        g_shift_mode = 3;
        place(zero, 0);
        phys_force_gear(0);
        phys_halt();
        memset(&in, 0, sizeof(in));
        in.throttle = 1;
        in.select_gear = PHYS_NO_GEAR;
        for (i = 0; i < 60 * 80; i++) {
            float pos[3], rot[9], vel[3], wy[4], wc[4], wv[4], wd[4], v0 = phys_speed();
            PhysFx fx;
            PhysProbe pr;
            int inside = 0;
            /* the throttle off while a wheel is in the water (a crossing at the speed reached, no wheelspin), unless PUSH */
            in.throttle = was_in && !getenv("PUSH") ? 0.0f : 1.0f;
            if (ai) {
                in.select_gear = phys_ai_gear();
                phys_step_ai(&in, 1.0f / 60.0f, (int)phys_hdv("GENERAL", "AIMinPassesPerTick", 0, 3.0f));
            } else {
                phys_step(&in, 1.0f / 60.0f);
            }
            phys_body(pos, rot, vel);
            phys_fx(&fx);
            phys_probe(&pr);
            phys_water_state(wy, wc, wv, wd);
            for (k = 0; k < 4; k++) inside |= wy[k] > 0.0f;
            if (!inside) {
                /* the dry road: the grip of the last step before a wheel meets the water, the speed's change a step */
                if (!was_in) {
                    for (k = 0; k < 4; k++) pre_f[k] = fx.fmax[k];
                    pre_a = phys_speed() - v0;
                }
            }
            if (inside) {
                if (!was_in) {
                    in_v0 = v0;
                    yawmax = 0;
                    wet_steps = 0;
                    for (k = 0; k < 4; k++) minc[k] = 1, minf[k] = 1e9f, vp[k] = 0, drag[k] = 0, in_y[k] = 0;
                }
                wet_steps++;
                for (k = 0; k < 4; k++) {
                    if (wy[k] <= 0.0f) continue;
                    if (wc[k] < minc[k]) minc[k] = wc[k];
                    if (pre_f[k] > 0 && fx.fmax[k] / pre_f[k] < minf[k]) minf[k] = fx.fmax[k] / pre_f[k];
                    if (wv[k] > 0 && (vp[k] == 0 || wv[k] < vp[k])) vp[k] = wv[k];
                    if (wd[k] > drag[k]) drag[k] = wd[k];
                    if (wy[k] > in_y[k]) in_y[k] = wy[k];
                }
                if (fabsf(pr.local_rot[1]) > yawmax) yawmax = fabsf(pr.local_rot[1]);
                last_v = phys_speed();
            } else if (was_in) {
                printf("puddle %2d at %6.0f m: in at %5.1f km/h, %d steps in the water: %+.2f km/h (at the dry road's rate %+.2f), yaw rate up to %.3f rad/s\n",
                       n++, -pos[2], in_v0 * 3.6f, wet_steps, (last_v - in_v0) * 3.6f, pre_a * (float)wet_steps * 3.6f, yawmax);
                for (k = 0; k < 4; k++)
                    printf("   wheel %d: water %4.1f mm, load on the ground down to %.3f, Fmax down to %.3f of the dry road's, critical %5.1f km/h, drag up to %6.0f N\n",
                           k, in_y[k], minc[k], minf[k] > 1e8f ? 1.0f : minf[k], vp[k] * 3.6f, drag[k]);
            }
            was_in = inside;
            if (-pos[2] > 1990.0f) break;
        }
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "drive") == 0) {
        PhysProbe pr;
        if (argc >= 3 && !phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        if (!getenv("PLAYER")) {
            ai_rates_from_hdv();
            phys_ai_launch(0.5f, 0.5f);
        }
        place(zero, 0);
        phys_force_gear(0);
        phys_halt();
        memset(&in, 0, sizeof(in));
        in.throttle = 1;
        /* The AI tick: 1/40 s in AIMinPassesPerTick passes. */
        for (i = 0; i < 40 * 60; i++) {
            if (getenv("PRED") && i % 40 == 20) {
                float v0 = phys_speed(), v1, m = phys_ai_mass();
                float pred = phys_ai_engine_accel(v0) - (phys_ai_drag() * v0 * v0 + phys_ai_rolling()) / m;
                in.select_gear = phys_ai_gear();
                phys_step_ai(&in, 0.025f, (int)phys_hdv("GENERAL", "AIMinPassesPerTick", 0, 3.0f));
                v1 = phys_speed();
                printf("  v %5.1f  gear %d  accel %5.2f  table %5.2f\n", v0, phys_gear(), (v1 - v0) / 0.025f, pred);
                continue;
            }
            in.select_gear = phys_ai_gear();
            phys_step_ai(&in, 0.025f, (int)phys_hdv("GENERAL", "AIMinPassesPerTick", 0, 3.0f));
            if (i % 40 == 39 || (getenv("FINE") && i < 160 && i % 4 == 0)) {
                phys_probe(&pr);
                printf("t %5.2fs  v %5.1f  gear %d  rpm %5.0f  limit %.0f  wheels %.1f %.1f\n", (i + 1) / 40.0f, phys_speed(), pr.gear, pr.rpm, phys_rev_limit(),
                       pr.wheel_rot[2], pr.wheel_rot[3]);
            }
        }
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "aitrace") == 0) {
        /* AI body at V0 with a fixed steer STEER and the PI throttle: trace every 0.05 s. */
        float vt = getenv("V0") ? (float)atof(getenv("V0")) : 28.0f, st = getenv("STEER") ? (float)atof(getenv("STEER")) : 0.08f, integ = 0;
        int passes = getenv("PASSES") ? atoi(getenv("PASSES")) : 3;
        if (argc >= 3 && !phys_load(argv[2])) return 1;
        ai_rates_from_hdv();
        phys_ai_launch(0.5f, 0.5f);
        place(zero, 0);
        phys_halt();
        phys_force_gear(vt > 30 ? 4 : 3);
        phys_harness_velocity(0, 0, -vt);
                phys_harness_roll_wheels();
        memset(&in, 0, sizeof(in));
        for (i = 0; i < 40 * 10; i++) {
            float v = phys_speed(), e = vt - v, u4[4], l4[4];
            PhysProbe pr;
            in.steer = i < 40 ? 0 : (i < 120 ? st * (float)(i - 40) / 80.0f : st);
            ai_speed_hold(&in, e, &integ);
            phys_step_ai(&in, 0.025f, passes);
            phys_probe(&pr);
            phys_wheel_use(u4);
            phys_wheel_load(l4);
            if (i % 2 == 0)
                printf("t %.3f v %5.2f thr %.2f g %d rpm %5.0f yaw %6.3f roll %6.3f pitch %6.3f vlat %6.2f | L %5.0f %5.0f %5.0f %5.0f | u %5.2f %5.2f %5.2f %5.2f | w %6.1f %6.1f %6.1f %6.1f\n",
                       i * 0.025f, v, in.throttle, pr.gear, pr.rpm, pr.local_rot[1], pr.local_rot[2], pr.local_rot[0], pr.local_vel[0], l4[0], l4[1], l4[2], l4[3],
                       u4[0], u4[1], u4[2], u4[3], pr.wheel_rot[0], pr.wheel_rot[1], pr.wheel_rot[2], pr.wheel_rot[3]);
        }
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "aifuzz") == 0) {
        /* AI body, 3 x 60 s of random pedals and steering (held 0.2..1.5 s), walls 12 m either side:
           NaN, height, top speed, and any tick that gains speed with the throttle shut. */
        int run, bad = 0;
        if (argc >= 3 && !phys_load(argv[2])) return 1;
        ai_rates_from_hdv();
        srand(1234);
        for (run = 0; run < 3; run++) {
            float pos[3], rot[9], vmax = 0, ymax = 0, hold = 0, gain = 0;
            phys_ai_launch(0.5f, 0.5f);
            place(zero, 0);
            phys_halt();
            phys_force_gear(0);
            if (getenv("FAST")) {
                phys_force_gear(4);
                phys_harness_velocity(0, 0, -40.0f);
                phys_harness_roll_wheels();
            }
            g_wall_x = run == 1 ? -12.0f : 12.0f;
            memset(&in, 0, sizeof(in));
            for (i = 0; i < 40 * 60; i++) {
                float v0 = phys_speed(), v1;
                if (hold <= 0) {
                    float r = (float)rand() / RAND_MAX;
                    in.steer = 2.0f * (float)rand() / RAND_MAX - 1.0f;
                    in.throttle = r < (getenv("FAST") ? 0.85f : 0.6f) ? (float)rand() / RAND_MAX : 0;
                    in.brake = r >= (getenv("FAST") ? 0.93f : 0.75f) ? (float)rand() / RAND_MAX : 0;
                    if (getenv("FAST")) in.steer *= 0.3f;
                    hold = 0.2f + 1.3f * (float)rand() / RAND_MAX;
                }
                hold -= 0.025f;
                in.select_gear = phys_ai_gear();
                phys_step_ai(&in, 0.025f, 3 + (i / 100) % 2);
                phys_pose(pos, rot);
                v1 = phys_speed();
                if (!(v1 == v1) || !(pos[0] == pos[0]) || !(pos[1] == pos[1])) {
                    printf("  run %d NaN at %.2f s\n", run, i * 0.025f);
                    bad = 1;
                    break;
                }
                if (v1 > vmax) vmax = v1;
                if (pos[1] > ymax) ymax = pos[1];
                if (getenv("FTRACE") && atoi(getenv("FTRACE")) == run && (pos[1] > 0.3f || v1 > 45.0f || (i % 40 == 0))) {
                    PhysProbe pr;
                    int wr, wl;
                    phys_probe(&pr);
                    phys_wheel_contact(&wr, &wl);
                    printf("    t %6.3f v %7.2f pos %8.2f %7.2f %8.2f up %.2f rot %6.2f %6.2f %6.2f thr %.2f brk %.2f st %5.2f g %d loose %d\n", i * 0.025f, v1, pos[0], pos[1], pos[2],
                           rot[4], pr.local_rot[0], pr.local_rot[1], pr.local_rot[2], in.throttle, in.brake, in.steer, pr.gear, wl);
                    if (pos[1] > 3000.0f) break;
                }
                if (in.throttle == 0 && v1 - v0 > gain && v0 > 3.0f) gain = v1 - v0;
            }
            printf("  run %d  top %.1f m/s  highest %.2f m  biggest coasting gain %.3f m/s per tick  final v %.1f\n", run, vmax, ymax, gain, phys_speed());
            if (ymax > 1.5f || vmax > 120.0f) bad = 1;
        }
        printf("aifuzz %s\n", bad ? "FAILED" : "ok");
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "aibrake") == 0) {
        /* AI body at V0 (40), pedal BRK (1) to a stop, then 3 s held: deceleration against min(A, brake power). */
        float vt = getenv("V0") ? (float)atof(getenv("V0")) : 40.0f, prev, pos[3], rot[9], x0;
        if (argc >= 3 && !phys_load(argv[2])) return 1;
        ai_rates_from_hdv();
        phys_ai_launch(0.5f, 0.5f);
        place(zero, 0);
        phys_halt();
        phys_force_gear(vt > 30 ? 4 : 3);
        phys_harness_velocity(0, 0, -vt);
                phys_harness_roll_wheels();
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        for (i = 0; i < 40; i++) phys_step_ai(&in, 0.025f, 3); /* wheels up to speed, coasting */
        in.brake = getenv("BRK") ? (float)atof(getenv("BRK")) : 1.0f;
        prev = phys_speed();
        for (i = 0; i < 40 * 12; i++) {
            float v, A, B, D, m = phys_ai_mass(), se = phys_ai_se(), g4[4];
            in.select_gear = phys_ai_gear();
            phys_step_ai(&in, 0.025f, 3);
            v = phys_speed();
            if (i % 20 == 0 || (v < 0.05f && prev >= 0.05f)) {
                phys_ai_caps(m * 9.81f + phys_ai_lift() * v * v, &A, &B, &D);
                phys_wheel_grip(g4);
                {
                    float u4[4], l4[4];
                    PhysProbe pr;
                    phys_wheel_use(u4);
                    phys_wheel_load(l4);
                    phys_probe(&pr);
                    printf("t %5.2f v %6.2f  decel %6.2f  table A %6.2f  brake power %6.2f  gear %d rpm %.0f  use %.2f %.2f %.2f %.2f  load %.0f %.0f %.0f %.0f  w %.1f %.1f %.1f %.1f\n",
                           i * 0.025f, v, (prev - v) / 0.025f, A / m * se / (v + se), phys_ai_brake_power(v), phys_gear(), pr.rpm, u4[0], u4[1], u4[2], u4[3],
                           l4[0], l4[1], l4[2], l4[3], pr.wheel_rot[0], pr.wheel_rot[1], pr.wheel_rot[2], pr.wheel_rot[3]);
                    (void)g4;
                }
            }
            prev = v;
        }
        phys_pose(pos, rot);
        x0 = pos[2];
        for (i = 0; i < 120; i++) phys_step_ai(&in, 0.025f, 3);
        phys_pose(pos, rot);
        printf("held 3 s: moved %.4f m, speed %.4f\n", pos[2] - x0, phys_speed());
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "aistatic") == 0) {
        /* AI body at rest with the brakes on, then at a held 28 m/s straight: wheel loads. */
        float l4[4], vt = getenv("V0") ? (float)atof(getenv("V0")) : 28.0f, integ = 0;
        if (argc >= 3 && !phys_load(argv[2])) return 1;
        ai_rates_from_hdv();
        phys_ai_launch(0.5f, 0.5f);
        place(zero, 0);
        phys_halt();
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        in.brake = 1;
        for (i = 0; i < 160; i++) phys_step_ai(&in, 0.025f, 3);
        phys_wheel_load(l4);
        printf("rest  loads %.0f %.0f %.0f %.0f  sum %.0f  weight %.0f  speed %.3f\n", l4[0], l4[1], l4[2], l4[3], l4[0] + l4[1] + l4[2] + l4[3],
               phys_ai_mass() * 9.81f, phys_speed());
        phys_harness_ai_dump();
        phys_force_gear(vt > 30 ? 4 : 3);
        phys_harness_velocity(0, 0, -vt);
        in.brake = 0;
        for (i = 0; i < 40 * 8; i++) {
            float v = phys_speed(), e = vt - v, thr;
            integ += e * 0.025f;
            thr = 0.25f + 0.4f * e + 0.5f * integ;
            in.throttle = thr < 0 ? 0 : (thr > 1.0f ? 1.0f : thr);
            in.select_gear = phys_ai_gear();
            phys_step_ai(&in, 0.025f, 3);
        }
        phys_wheel_load(l4);
        printf("v %.1f loads %.0f %.0f %.0f %.0f  sum %.0f  thr %.2f gear %d rpm %.0f\n", phys_speed(), l4[0], l4[1], l4[2], l4[3], l4[0] + l4[1] + l4[2] + l4[3],
               in.throttle, phys_gear(), phys_rpm());
        phys_harness_ai_dump();
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "aicap") == 0 && !getenv("OLDCAP") && !getenv("SWEEP")) {
        /* AI body with the HDV's AI rates (as ai.c sets them), quasi-steady ramp: the speed is held (PI throttle
           with ai.c's rear grip factor, brakes), the steer follows a lateral acceleration target rising
           0.5 m/s2 per second, and the best ay (v x yaw rate, mean over 0.5 s) is kept while the speed stays
           within 1 m/s and the body slip angle under 0.12. Against the table B / m x SE / (v + SE). */
        static const float speeds[3] = {15.0f, 28.0f, 40.0f};
        int si;
        if (argc >= 3 && !phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        ai_rates_from_hdv();
        for (si = 0; si < 3; si++) {
            float vt = speeds[si], best = 0, best_st = 0, steer = 0, integ = 0, win[20] = {0}, sum = 0, bu[4] = {0}, bl[4] = {0};
            int k, wi = 0;
            phys_ai_launch(0.5f, 0.5f);
            place(zero, 0);
            phys_halt();
            phys_force_gear(vt > 30 ? 4 : 3);
            phys_harness_velocity(0, 0, -vt);
                phys_harness_roll_wheels();
            memset(&in, 0, sizeof(in));
            float vprev[3] = {0, 0, -vt};
            for (i = 0; i < 40 * 60; i++) {
                PhysProbe pr;
                float v = phys_speed(), e = vt - v, ay, target = 1.0f + 0.5f * (i - 40) * 0.025f, beta, vw[3], a[3], cr;
                phys_probe(&pr);
                phys_body(0, 0, vw);
                for (k = 0; k < 3; k++) a[k] = (vw[k] - vprev[k]) / 0.025f;
                memcpy(vprev, vw, sizeof(vw));
                /* path acceleration: the part of dv/dt across the velocity, horizontal */
                cr = vw[0] * a[2] - vw[2] * a[0];
                ay = v > 1.0f ? fabsf(cr) / v : 0;
                beta = v > 1.0f ? fabsf(pr.local_vel[0]) / v : 0;
                if (getenv("TRACE") && i % 20 == 0) {
                    float u4[4], l4[4];
                    phys_wheel_use(u4);
                    phys_wheel_load(l4);
                    printf("  t %5.2f target %5.2f ay %5.2f vyaw %5.2f beta %.3f steer %.3f v %5.2f thr %.2f | u %.2f %.2f %.2f %.2f | L %5.0f %5.0f %5.0f %5.0f\n",
                           i * 0.025f, target, ay, fabsf(v * pr.local_rot[1]), beta, steer, v, in.throttle, u4[0], u4[1], u4[2], u4[3], l4[0], l4[1], l4[2], l4[3]);
                }
                if (i >= 40) steer += 0.4f * (target - ay) / (v * v / 9.81f + 1.0f) * 0.025f * 9.81f / (v > 5.0f ? 1.0f : 1.0f);
                if (steer < 0) steer = 0;
                if (steer > 1.0f) steer = 1.0f;
                in.steer = steer;
                ai_speed_hold(&in, e, &integ);
                phys_step_ai(&in, 0.025f, 3);
                sum += ay - win[wi];
                win[wi] = ay;
                wi = (wi + 1) % 20;
                if (fabsf(e) > 1.0f || beta > 0.12f) {
                    if (i > 80) break;
                    continue;
                }
                if (i > 80 && sum / 20.0f > best) {
                    float u4[4], l4[4];
                    best = sum / 20.0f;
                    best_st = steer;
                    phys_wheel_use(u4);
                    phys_wheel_load(l4);
                    for (k = 0; k < 4; k++) {
                        bu[k] = u4[k];
                        bl[k] = l4[k];
                    }
                }
            }
            {
                float A, B, D, m = phys_ai_mass(), L = m * 9.81f + phys_ai_lift() * vt * vt, se = phys_ai_se();
                phys_ai_caps(L, &A, &B, &D);
                printf("v %4.0f  physics max ay %5.2f m/s2 (steer %.3f, broke at %.1f s)   table %5.2f m/s2   ratio %.3f\n", vt, best, best_st, i * 0.025f,
                       B / m * se / (vt + se), (B / m * se / (vt + se)) / (best > 0.01f ? best : 0.01f));
                if (getenv("DIAG")) {
                    for (k = 0; k < 4; k++) printf("   wheel %d  load %6.0f  use %.2f\n", k, bl[k], bu[k]);
                }
            }
        }
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "aicap") == 0 && !getenv("OLDCAP")) {
        /* AI body with the HDV's AI rates (as ai.c sets them): steady cornering at a speed held by a PI
           throttle, steer stepped by 0.01; ay = v x yaw rate averaged over the last 2 s of 8 s, kept when the
           speed stays within 0.5 m/s. Against the capacity table B / m x SE / (v + SE). */
        static const float speeds[3] = {15.0f, 28.0f, 40.0f};
        int si;
        if (argc >= 3 && !phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        ai_rates_from_hdv();
        for (si = 0; si < 3; si++) {
            float vt = speeds[si], best = 0, best_st = 0, st;
            float bl[4] = {0}, bu[4] = {0}, blat[4] = {0}, bslip[4] = {0};
            for (st = 0.01f; st <= 0.8f; st += 0.01f) {
                float ay = 0, vs = 0, vmin = 1e9f, vmax = 0, integ = 0, ld[4] = {0}, us[4] = {0}, lat[4] = {0}, slp[4] = {0};
                int n = 0, k;
                phys_ai_launch(0.5f, 0.5f);
                place(zero, 0);
                phys_halt();
                phys_force_gear(vt > 30 ? 4 : 3);
                phys_harness_velocity(0, 0, -vt);
                memset(&in, 0, sizeof(in));
                for (i = 0; i < 40 * 10; i++) {
                    float v = phys_speed(), e = vt - v;
                    /* 1 s straight to spin the wheels up, the steer ramped in over 2 s, then held. */
                    in.steer = i < 40 ? 0 : (i < 120 ? st * (float)(i - 40) / 80.0f : st);
                    ai_speed_hold(&in, e, &integ);
                    phys_step_ai(&in, 0.025f, 3);
                    if (i >= 40 * 8) {
                        PhysProbe pr;
                        float u4[4], l4[4];
                        phys_probe(&pr);
                        phys_wheel_use(u4);
                        phys_wheel_load(l4);
                        ay += fabsf(phys_speed() * pr.local_rot[1]);
                        vs += phys_speed();
                        if (phys_speed() < vmin) vmin = phys_speed();
                        if (phys_speed() > vmax) vmax = phys_speed();
                        for (k = 0; k < 4; k++) {
                            ld[k] += l4[k];
                            us[k] += u4[k];
                            lat[k] += pr.wheel_lat[k];
                            slp[k] += pr.wheel_slip[k];
                        }
                        n++;
                    }
                }
                ay /= (float)n;
                vs /= (float)n;
                if (getenv("VERB")) {
                    float u4[4];
                    phys_wheel_use(u4);
                    printf("  st %.2f  ay %6.2f  v %6.2f (%.2f..%.2f)  use %.2f %.2f %.2f %.2f  gear %d\n", st, ay, vs, vmin, vmax, us[0] / n, us[1] / n,
                           us[2] / n, us[3] / n, phys_gear());
                    (void)u4;
                }
                if (fabsf(vs - vt) < 0.5f && vmax - vmin < 1.0f && ay > best) {
                    best = ay;
                    best_st = st;
                    for (k = 0; k < 4; k++) {
                        bl[k] = ld[k] / n;
                        bu[k] = us[k] / n;
                        blat[k] = blat[k] * 0 + lat[k] / n;
                        bslip[k] = slp[k] / n;
                    }
                }
            }
            {
                float A, B, D, m = phys_ai_mass(), L = m * 9.81f + phys_ai_lift() * vt * vt, se = phys_ai_se();
                phys_ai_caps(L, &A, &B, &D);
                printf("v %4.0f  physics max ay %5.2f m/s2 (steer %.2f)   table %5.2f m/s2   ratio %.3f\n", vt, best, best_st,
                       B / m * se / (vt + se), (B / m * se / (vt + se)) / (best > 0.01f ? best : 0.01f));
                if (getenv("DIAG")) {
                    int k;
                    for (k = 0; k < 4; k++) printf("   wheel %d  load %6.0f  use %.2f  lat %7.0f  slip %.3f\n", k, bl[k], bu[k], blat[k], bslip[k]);
                    {
                        float integ = 0;
                        phys_ai_launch(0.5f, 0.5f);
                        place(zero, 0);
                        phys_halt();
                        phys_force_gear(vt > 30 ? 4 : 3);
                        phys_harness_velocity(0, 0, -vt);
                        memset(&in, 0, sizeof(in));
                        for (i = 0; i < 40 * 10; i++) {
                            float v = phys_speed(), e = vt - v;
                            in.steer = i < 40 ? 0 : (i < 120 ? best_st * (float)(i - 40) / 80.0f : best_st);
                            ai_speed_hold(&in, e, &integ);
                            phys_step_ai(&in, 0.025f, 3);
                        }
                        phys_harness_ai_dump();
                    }
                }
            }
        }
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "aicap") == 0) {
        /* AI body: steady cornering at a held speed, steer stepped up; the largest v x yaw rate against the
           capacity tables (lateral force at the static load plus downforce, x SE / (v + SE)) / mass. */
        static const float speeds[3] = {15.0f, 28.0f, 40.0f};
        int si;
        if (argc >= 3 && !phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        for (si = 0; si < 3; si++) {
            float vt = speeds[si], best = 0, best_st = 0, st;
            for (st = 0.02f; st <= 0.6f; st += 0.02f) {
                PhysProbe pr;
                float ay = 0;
                phys_ai_launch(0.5f, 0.5f);
                place(zero, 0);
                phys_halt();
                phys_force_gear(vt > 30 ? 4 : 3);
                phys_harness_velocity(0, 0, -vt);
                memset(&in, 0, sizeof(in));
                in.select_gear = PHYS_NO_GEAR;
                in.steer = st;
                for (i = 0; i < 40 * 4; i++) {
                    float v = phys_speed(), e = vt - v;
                    in.throttle = e > 0 ? fminf(1.0f, 0.3f + e * 0.3f) : 0.15f;
                    in.brake = e < -1.0f ? fminf(1.0f, -e * 0.1f) : 0;
                    phys_step_ai(&in, 0.025f, 3);
                }
                phys_probe(&pr);
                ay = fabsf(phys_speed() * pr.local_rot[1]);
                if (fabsf(phys_speed() - vt) < 2.0f && ay > best) {
                    best = ay;
                    best_st = st;
                }
            }
            {
                float A, B, D, m = phys_ai_mass(), L = m * 9.81f + phys_ai_lift() * vt * vt, se = phys_ai_se();
                phys_ai_caps(L, &A, &B, &D);
                printf("v %4.0f  physics max ay %5.2f m/s2 (steer %.2f)   table %5.2f m/s2   ratio %.2f\n", vt, best, best_st,
                       B / m * se / (vt + se), (B / m * se / (vt + se)) / (best > 0.01f ? best : 0.01f));
            }
        }
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "aispin") == 0) {
        /* AI body at 40 m/s, steering flicked to spin it, a wall 6 m to the side: speed must never grow. */
        float pos[3], rot[9], vmax = 0;
        int passes = argc >= 4 ? atoi(argv[3]) : 2;
        if (argc >= 3 && !phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        phys_ai_launch(0.5f, 0.5f);
        place(zero, 0);
        phys_halt();
        phys_force_gear(phys_gear_count() > 3 ? 4 : 2);
        phys_harness_velocity(0, 0, getenv("V0") ? -(float)atof(getenv("V0")) : -40.0f);
        g_wall_x = getenv("WALL_X") ? (float)atof(getenv("WALL_X")) : 6.0f;
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        for (i = 0; i < 60 * 12; i++) {
            float v;
            in.throttle = getenv("THR") ? (float)atof(getenv("THR")) : 0.6f;
            in.steer = i < 60 ? 0 : (i < 120 ? 1.0f : (i < 150 ? -1.0f : ((i / (getenv("FLICK") ? atoi(getenv("FLICK")) : 20)) & 1 ? 1.0f : -1.0f)));
            phys_step_ai(&in, 1.0f / 60.0f, passes);
            phys_pose(pos, rot);
            v = phys_speed();
            if (i > 60 && v > vmax) vmax = v;
            if (i % 6 == 0 || v > 45.0f) { int wr, wl; phys_wheel_contact(&wr, &wl); printf("t %.2f v %6.2f pos %7.2f %6.2f %7.2f  head %.2f %.2f  wheels %d loose %d\n", i / 60.0f, v, pos[0], pos[1], pos[2], -rot[6], -rot[8], wr, wl); }
            if (v > 80.0f) break;
        }
        printf("aispin passes %d  max speed after the flick %.2f m/s (start 40)\n", passes, vmax);
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "hit") == 0) {
        float pos[3], rot[9], vel[3];
        float max_y = 0, max_up = 0;
        int passes = argc >= 3 ? atoi(argv[2]) : 3;
        if (argc >= 4) {
            /* AI body of that vehicle */
            if (!phys_load(argv[3])) return 1;
            ai_rates_from_hdv();
            if (!getenv("NOAI")) phys_ai_launch(0.5f, 0.5f);
        }
        place(zero, 1.5707963f);
        phys_halt();
        phys_harness_velocity(-25.0f, 0, 0);
        g_wall_x = -12.0f;
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        for (i = 0; i < (getenv("DT40") ? 60 : 90); i++) {
            phys_step_ai(&in, getenv("DT40") ? 0.025f : 1.0f / 60.0f, passes);
            phys_pose(pos, rot);
            phys_body(0, 0, vel);
            if (getenv("TRACE")) {
                PhysProbe pr;
                phys_probe(&pr);
                printf("  i %2d  x %7.3f  vel %7.2f %6.2f %6.2f  rot %6.2f %6.2f %6.2f  head %.2f %.2f  gear %d rpm %.0f w %.1f %.1f %.1f %.1f\n", i, pos[0], vel[0], vel[1], vel[2],
                       pr.local_rot[0], pr.local_rot[1], pr.local_rot[2], -rot[6], -rot[8], pr.gear, pr.rpm, pr.wheel_rot[0], pr.wheel_rot[1], pr.wheel_rot[2], pr.wheel_rot[3]);
            }
            if (pos[1] > max_y) max_y = pos[1];
            if (vel[1] > max_up) max_up = vel[1];
        }
        printf("hit passes %d  y %.3f  vy %.2f  v %.2f  pos %.2f %.2f %.2f  dead %d\n",
               passes, max_y, max_up, phys_speed(), pos[0], pos[1], pos[2], phys_engine_dead());
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "pace") == 0) {
        float v, pos[3], rot[9];
        if (argc >= 3 && !phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        printf("%s\n", phys_status());
        printf("top %.2f m/s\n", phys_top_speed());
        for (v = 10.0f; v <= 70.0f; v += 10.0f) {
            float ay, ax, ab;
            phys_pace(v, 0, &ay, &ax, &ab);
            printf("pace v %5.1f  ay %5.2f  ax %5.2f  ab %5.2f\n", v, ay, ax, ab);
        }
        printf("with the corner's own lateral demand, kappa 0.02\n");
        for (v = 10.0f; v <= 40.0f; v += 10.0f) {
            float ay, ax, ab, need = v * v * 0.02f;
            phys_pace(v, need, &ay, &ax, &ab);
            printf("  v %5.1f  need %5.2f  ay %5.2f\n", v, need, ay);
        }
        place(zero, 0);
        phys_halt();
        phys_force_gear(phys_gear_count() > 3 ? 4 : 2);
        phys_harness_velocity(0, 0, -40.0f);
        memset(&in, 0, sizeof(in));
        in.select_gear = PHYS_NO_GEAR;
        in.brake = 1;
        for (i = 0; i < 60; i++) phys_step(&in, 1.0f / 60.0f);
        phys_pose(pos, rot);
        printf("brake 1s from 40 m/s -> %.2f m/s  y %.3f\n", phys_speed(), pos[1]);
        {
            PhysProbe pr;
            place(zero, 0);
            phys_halt();
            memset(&in, 0, sizeof(in));
            in.select_gear = PHYS_NO_GEAR;
            in.throttle = 1;
            for (i = 0; i < 480; i++) phys_step(&in, 1.0f / 60.0f);
            phys_probe(&pr);
            printf("straight 8s  v %.1f  gear %d  rpm %.0f  limit %.0f  logic %.0f  lat %.2f  yaw %.3f\n",
                   phys_speed(), pr.gear, pr.rpm, phys_rev_limit(), phys_rev_logic(), pr.local_vel[0], pr.local_rot[1]);
            in.steer = 0.1f;
            in.throttle = 0.6f;
            for (i = 0; i < 120; i++) phys_step(&in, 1.0f / 60.0f);
            phys_probe(&pr);
            printf("then steer 0.10  v %.1f  lat %.2f  yaw %.3f  slip %.3f\n", phys_speed(), pr.local_vel[0], pr.local_rot[1], pr.wheel_slip[0]);
        }
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "bench") == 0) {
        bench();
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "side") == 0) {
        side(argc >= 3 ? argv[2] : veh);
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "garagepage") == 0) {
        /* The monitor's garage pages of a vehicle (spec_garage_moniteur 11): garagepage <veh> [gdb] [svm-to-load];
           KEY_Measurement_Units=1, KEY_Damper_Units=1, KEY_Speed_Units=0 change the units; SVM=1 prints the .svm. */
        static const int setups[] = {0, 53, 54, 55, 56, 1, 2};
        static const int general[] = {46, 47, 48, 49, 50, 51, 52, 44, 45, 41, 30, 42, 43, 28, 29, 4, 3, 5, 35, 32, 31, 33, 34, 36, 37, 38, 39};
        static const int susp_k[] = {1, 4, 6, 8, 7, 9, 3, 2, 0};
        static const int adv[] = {17, 18, 20, 19, 21, 16, 22 + 1, 22 + 2, 22 + 4, 22 + 3, 22 + 5, 22, 10, 11, 12, 13, 40, 14, 15, 8, 9};
        static const char *const texts[] = {"APP_TEXTVALUE_CURRENTVEHICLESETUP", "APP_TEXTVALUE_FAVORITEGARAGESETUP",
                                            "APP_TEXTVALUE_GARAGETOPSPEEDHEADER", "APP_TEXTVALUE_GARAGETOPSPEED",
                                            "APP_TEXTVALUE_GARAGECORNERINGHEADER", "APP_TEXTVALUE_GARAGECORNERING",
                                            "APP_TEXTVALUE_GARAGEACCELHEADER", "APP_TEXTVALUE_GARAGEACCELERATION",
                                            "APP_TEXTVALUE_GARAGEFLTIRETEMPS", "APP_TEXTVALUE_GARAGEFLTIREPRESSURE"};
        char label[64], text[64];
        int live;
        size_t k;
        int w;
        phys_set_track(argc >= 4 ? argv[3] : "");
        phys_set_upgrades(0, 0, 0);
        if (!phys_load(argv[2])) {
            printf("load failed: %s\n", phys_status());
            return 1;
        }
        printf("%s\n", phys_status());
        garage_arrive();
        if (argc >= 5 && !garage_load_file(argv[4])) printf("svm refused: %s\n", argv[4]);
#define GLINE(i) do { garage_line((i), label, sizeof(label), text, sizeof(text), &live); printf("  %-24s %-22s%s\n", label, text, live ? "" : " (grey)"); } while (0)
        printf("SETUPS\n");
        for (k = 0; k < sizeof(setups) / sizeof(setups[0]); k++) GLINE(setups[k]);
        printf("GENERAL\n");
        for (k = 0; k < sizeof(general) / sizeof(general[0]); k++) GLINE(general[k]);
        printf("SUSPENSION (SYMMETRICAL %s)\n", (garage_spin_text("APP_SPINBOX_GARAGE_SYMMETRIC", text, sizeof(text)), text));
        GLINE(6);
        GLINE(7);
        for (k = 0; k < sizeof(susp_k) / sizeof(susp_k[0]); k++) {
            for (w = 0; w < 4; w++) {
                garage_line(57 + 12 * w + susp_k[k], label, sizeof(label), text, sizeof(text), &live);
                printf("  %-24s %-22s%s\n", label, text, live ? "" : " (grey)");
            }
        }
        printf("ADVANCED\n");
        for (k = 0; k < sizeof(adv) / sizeof(adv[0]); k++) GLINE(adv[k]);
        for (w = 0; w < 4; w++) GLINE(57 + 12 * w + 10);
        printf("TEXTS\n");
        for (k = 0; k < sizeof(texts) / sizeof(texts[0]); k++) {
            garage_text(texts[k], text, sizeof(text));
            printf("  %-40s %s\n", texts[k] + 14, text);
        }
#undef GLINE
        if (getenv("SVM")) {
            char *svm = garage_svm_text();
            printf("--- svm ---\n%s", svm);
            free(svm);
        }
        if (getenv("STEP")) {
            /* STEP="KIND dir;...": spinner steps, then the changed lines. */
            char buf[512], *tok;
            str_copy(buf, sizeof(buf), getenv("STEP"));
            for (tok = strtok(buf, ";"); tok; tok = strtok(0, ";")) {
                char kind[96];
                int dir = 1;
                if (sscanf(tok, "%95s %d", kind, &dir) < 1) continue;
                garage_spin_step(kind, dir);
                garage_spin_text(kind, text, sizeof(text));
                printf("step %s %+d -> %s (live %d)\n", kind, dir, text, garage_spin_live(kind));
            }
            for (k = 0; k < 105; k++) {
                garage_line((int)k, label, sizeof(label), text, sizeof(text), &live);
                printf("  [%3d] %-24s %-22s%s\n", (int)k, label, text, live ? "" : " (grey)");
            }
            garage_text("APP_TEXTVALUE_CURRENTVEHICLESETUP", text, sizeof(text));
            printf("  %s\n", text);
        }
        return 0;
    }
    if (argc >= 2) {
        return replay(argv[1], argc >= 3 ? argv[2] : "compare.csv");
    }
    garage_dump();
    printf("-- final drive +1, front spring +1 (symmetric)\n");
    garage_spin_step("APP_SPINBOX_GARAGE_GEARFINAL", 1);
    garage_spin_step("APP_SPINBOX_GARAGE_FLSPRING", 1);
    {
        char a[64], b[64];
        garage_spin_text("APP_SPINBOX_GARAGE_FLSPRING", a, sizeof(a));
        garage_spin_text("APP_SPINBOX_GARAGE_FRSPRING", b, sizeof(b));
        printf("  FL %s FR %s\n", a, b);
    }
    garage_dump();
    garage_factory_defaults();
    place(zero, 0);
    memset(&in, 0, sizeof(in));
    in.select_gear = PHYS_NO_GEAR;
    printf("-- settle 2 s\n");
    for (i = 0; i < 120; i++) { phys_step(&in, 1 / 60.0f); if (i % 30 == 29) report(i / 60.0f); }
    printf("-- full throttle 25 s (auto shift)\n");
    in.throttle = 1;
    for (i = 0; i < 1500; i++) {
        phys_step(&in, 1 / 60.0f);
        if (i % 60 == 59) report(i / 60.0f);
    }
    printf("-- brake\n");
    in.throttle = 0; in.brake = 1;
    for (i = 0; i < 600; i++) { phys_step(&in, 1 / 60.0f); if (i % 30 == 29) report(i / 60.0f); if (phys_speed() < 0.2f) { report(i/60.0f); break; } }
    printf("-- 80 km/h steady circle\n");
    in.brake = 0; in.throttle = 0.6f;
    for (i = 0; i < 400; i++) { phys_step(&in, 1 / 60.0f); }
    in.steer = 0.5f; in.throttle = 0.35f;
    for (i = 0; i < 600; i++) { phys_step(&in, 1 / 60.0f); if (i % 60 == 59) report(i / 60.0f); }
    printf("-- handbrake, then neutral and reverse\n");
    in.steer = 0; in.throttle = 0; in.handbrake = 1;
    for (i = 0; i < 300; i++) { phys_step(&in, 1 / 60.0f); if (i % 60 == 59) report(i / 60.0f); }
    in.handbrake = 0; in.select_gear = 0;
    phys_step(&in, 1 / 60.0f);
    in.select_gear = PHYS_NO_GEAR;
    printf("  gear after neutral %d\n", phys_gear());
    in.select_gear = -1;
    phys_step(&in, 1 / 60.0f);
    in.select_gear = PHYS_NO_GEAR;
    in.throttle = 0.5f;
    for (i = 0; i < 120; i++) phys_step(&in, 1 / 60.0f);
    printf("  gear %d speed %.1f m/s (reverse)\n", phys_gear(), phys_speed());
    return 0;
}
