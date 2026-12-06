/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The drone camera (port choice ~Drone Camera; drone.h, docs/PORTING_PC.md "The drone camera (the port's own)"). Not a
   camera of the game's: nothing here comes from the executable. Its angles are a heading (from the world's +z toward
   +x, the picture's right being up x forward as track_draw makes it), a pitch (up positive) and a bank, which only a
   start from a banked view has and which eases out: the horizon stays level, as under a real drone's stabilised gimbal. */
#include "drone.h"

#include "common.h"
#include "controls.h"
#include "glview.h"
#include "plat.h"
#include "port.h"
#include "porttext.h"
#include "replay.h"
#include "settings.h"
#include "textinput.h"
#include "track.h"
#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PI_F 3.14159265f

/* Coming back behind the car (drone_return): 7 m behind it and 2.2 m over it, looking 3 m ahead of it, 0.6 m high; a
   critically damped spring of 3 per second (about 1.5 s to settle), slower from far (1.5 s more per doubling of the
   distance past 50 m, 4 times at most) so that a long way back is never a jump. */
#define RET_BACK 7.0f
#define RET_HIGH 2.2f
#define RET_AHEAD 3.0f
#define RET_AIM_HIGH 0.6f
#define RET_OMEGA 3.0f
/* A watched car that moves more than this in a frame (5 m and 150 m/s) jumped: a new place, not a move. */
#define CAR_JUMP 5.0f
#define CAR_JUMP_SPEED 150.0f
/* The time constants (s), each times ~Drone Smoothing: the view's easing toward the angles asked, the velocity's toward
   the one asked (the inertia), the lens's, the bank's out (a start from a banked view), the floor's. */
#define TAU_LOOK 0.15f
#define TAU_MOVE 0.35f
#define TAU_FOV 0.25f
#define TAU_ROLL 0.5f
#define TAU_FLOOR 0.1f
/* The slow ramp (~Drone Slow Ramp): at the speed's step 0 the keys' velocity is itself eased in (and out) before the
   inertia, so that the drone has this share of its speed (or has stopped) after ~Drone Slow Ramp seconds (times
   ~Drone Smoothing), with no jolt at the start of a slow shot. The ramp's time constant shortens with the square root
   of the speed (as the look's easing does) and is 0 from step RAMP_LEVEL_END (8 m/s): the inertia alone from there,
   as before. */
#define RAMP_REACH 0.98
#define RAMP_LEVEL_END 10
/* Never under this over the ground, whatever ~Drone Min Height says (m). */
#define FLOOR_HARD 0.1f
/* A start's move kept only when it is a camera's move, not a cut (m/s). */
#define START_SPEED_MAX 120.0f
/* The speed's steps (~Drone Speed): 0.25 m/s at step 0, 1.41 times more at each (8 m/s at 10, 90 m/s at 17); Shift held
   three times more. */
#define SPEED_LEVELS 18
#define SPEED_BASE 0.25f
#define SPEED_SHIFT 3.0f
/* The mouse's look: radians per pixel at a 70 degrees lens (narrower lenses turn slower, as through a long lens); the
   pitch held within 85 degrees of the horizon (a gimbal never turns over). */
#define LOOK_RAD_PER_PX 0.0025f
#define PITCH_MAX 1.4835299f
/* The look follows the speed's step (~Drone Look Follows Speed): its turn per pixel times the square root of the speed
   over the default step's (8 m/s at step 10), 2 at most (0.18 at step 0, 0.5 at step 6, 1.41 at step 12, 2 from step
   14), and the view's easing divided by the square root of that (0.36 s at step 0, 0.11 s from step 14): a slow shot
   turns slowly and smoothly. Shift does not change it. */
#define LOOK_LEVEL_REF 10
#define LOOK_SCALE_MAX 2.0f
/* The wheel with the right button: the lens 0.87 times per notch forward (zoom in), from 4 to 100 degrees. */
#define ZOOM_STEP 0.87f
#define FOV_MIN 4.0f
#define FOV_MAX 100.0f
/* The XInput pads (drone_pad_allow): a stick's tilt or a trigger's press past its dead zone (XInput's own recommended
   ones: XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE 7849, RIGHT 8689, TRIGGER_THRESHOLD 30 of 255; the sticks' radial), then the
   square of what is left of it (0..1): a small tilt moves slowly, for a slow and precise shot, a full one at the step's
   speed. The right stick turns the view at PAD_LOOK_RATE at full tilt, at a 70 degrees lens and the speed's step 10,
   then as the mouse's turn (the lens, ~Drone Look Follows Speed, the view's easing). LB / RB held: the lens's field
   doubled (LB) or halved (RB) each PAD_ZOOM_TIME seconds, within FOV_MIN..FOV_MAX, eased as the wheel's. The cross pad's
   up / down: a speed's step at the press, again after 0.5 s held, then every 0.1 s (the game's keyboard repeat,
   controls.c). An axis back within PAD_REST of its rest (raw units: the left stick's dead zone) is at rest for the
   commands (controls_mask_joy). */
#define PAD_LEFT_DEAD (7849.0f / 32767.0f)
#define PAD_RIGHT_DEAD (8689.0f / 32767.0f)
#define PAD_TRIGGER_DEAD (30.0f / 255.0f)
#define PAD_LOOK_RATE 1.5f
#define PAD_ZOOM_TIME 1.0f
#define PAD_REPEAT_FIRST 0.5f
#define PAD_REPEAT 0.1f
#define PAD_REST 7849
/* The pad's inputs (Drone.pad_wait) */
enum { PIN_LSTICK = 1, PIN_RSTICK = 2, PIN_LT = 4, PIN_RT = 8, PIN_LB = 16, PIN_RB = 32, PIN_UP = 64, PIN_DOWN = 128 };
/* The help at the start: 6 s, then 1 s to fade; the notes (speed, lens, return): 2 s, then 0.5 s. */
#define HELP_TIME 6.0f
#define HELP_FADE 1.0f
#define NOTE_TIME 2.0f
#define NOTE_FADE 0.5f

/* The keys by their place (DIK codes, the keyboard's scancodes): those of W, S, A, D, E, Q and the two Shifts on a QWERTY
   keyboard (Z, S, Q, D, E, A on an AZERTY one). */
enum { K_FWD = 17, K_BACK = 31, K_LEFT = 30, K_RIGHT = 32, K_UP = 18, K_DOWN = 16, K_LSHIFT = 42, K_RSHIFT = 54 };
static const unsigned char k_keys[] = {K_FWD, K_BACK, K_LEFT, K_RIGHT, K_UP, K_DOWN, K_LSHIFT, K_RSHIFT};

/* The frame's commands: the move asked (-1..1 along the heading, its right and up), Shift, the look's turn (rad), the
   wheel's notches for the speed and for the lens, the pad's zoom (the lens's field times 2 to this power). */
typedef struct DroneIn {
    float fwd, right, up;
    int fast;
    float dyaw, dpitch;
    int speed_notches, zoom_notches;
    float zoom_log;
} DroneIn;

typedef struct Drone {
    int on;
    float p[3], v[3];         /* place (m) and velocity (m/s) */
    float yaw, pitch, roll;   /* the view's angles now (rad) */
    float yaw_t, pitch_t;     /* the angles asked */
    float fov, fov_t;         /* vertical field of view (degrees) now and asked */
    int ret_ask, ret;         /* the return asked; following the car from behind */
    float ret_omega;          /* its spring's rate (1/s) */
    float rel[3], relv[3];    /* during the return: the place and velocity relative to the car */
    int car_id, car_seen;     /* the car of the frame before */
    float car_p[3], car_v[3]; /* where it was drawn, its velocity from the drawn places */
    int level, level_dirty;   /* the speed's step; changed since it was kept */
    int looking, rmb_was;     /* the right button holds the pointer: the mouse turns the view */
    float t;                  /* the drone's own clock (s) */
    float help_t, note_t;     /* when the help showed, when the note did */
    char note[96];
    float pic[4];             /* the picture it was last drawn in (pixels) */
    unsigned pic_frame;       /* and the frame */
    float smooth, min_height; /* ~Drone Smoothing, ~Drone Min Height */
    int look_follows;         /* ~Drone Look Follows Speed */
    float ramp_tau0;          /* the slow ramp's time constant at step 0 and smoothing 1 (s; ~Drone Slow Ramp) */
    float vr[3];              /* the keys' velocity eased in by the slow ramp, that the velocity follows (m/s) */
    float ground;             /* the ground under it last found */
    int ground_ok, floor;     /* found once; the floor held it at the last step */
    int pad_owned;            /* the pad was the drone's at the frame before */
    unsigned pad_wait;        /* its inputs held when it became the drone's, read once let go (PIN_*) */
    int pad_cross;            /* the cross pad's up (1) or down (-1) at the frame before */
    float pad_rep;            /* its repeat's timer (s) */
} Drone;

static Drone g_d;
/* The pad may be the drone's this frame (drone_pad_allow), an XInput pad was plugged in at the last frame, the slots
   whose elements are taken from the commands (bit s). */
static int g_pad_allow, g_pad_seen;
static unsigned g_pad_masked;

static void pad_release(unsigned keep);

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

/* The line of sight of a heading and a pitch. */
static void forward_of(float yaw, float pitch, float f[3]) {
    float cp = cosf(pitch);
    f[0] = sinf(yaw) * cp;
    f[1] = sinf(pitch);
    f[2] = cosf(yaw) * cp;
}

/* The heading's level right (up x forward) and the line of sight's level up (forward x right). */
static void level_axes(float yaw, float pitch, float r[3], float u[3]) {
    float f[3];
    forward_of(yaw, pitch, f);
    r[0] = cosf(yaw);
    r[1] = 0.0f;
    r[2] = -sinf(yaw);
    u[0] = f[1] * r[2] - f[2] * r[1];
    u[1] = f[2] * r[0] - f[0] * r[2];
    u[2] = f[0] * r[1] - f[1] * r[0];
}

/* The angle a, taken round by whole turns to the nearest of ref (a heading followed without its wrap). */
static float near_angle(float a, float ref) {
    while (a - ref > PI_F) a -= 2.0f * PI_F;
    while (a - ref < -PI_F) a += 2.0f * PI_F;
    return a;
}

/* The heading and pitch of a line of sight d (not normalised); 0 when it has none. */
static int angles_of(const float d[3], float *yaw, float *pitch) {
    float h = sqrtf(d[0] * d[0] + d[2] * d[2]), len = sqrtf(h * h + d[1] * d[1]);
    if (len < 1e-6f) return 0;
    *pitch = atan2f(d[1], h);
    if (h > 1e-6f) *yaw = atan2f(d[0], d[2]);
    return 1;
}

/* The share of a velocity asked that the ramp of time constant tr, then the inertia's tm, reach t seconds after a start
   from rest (two first-order lags in a row; tr 0: the inertia alone). */
static double ramp_share(double tr, double tm, double t) {
    if (tr <= 0) return 1.0 - exp(-t / tm);
    if (fabs(tr - tm) < 1e-6 * tm) return 1.0 - (1.0 + t / tm) * exp(-t / tm);
    return 1.0 - (tr * exp(-t / tr) - tm * exp(-t / tm)) / (tr - tm);
}

/* ~Drone Slow Ramp's time constant at step 0 and smoothing 1: the one for which the ramp then the inertia reach
   RAMP_REACH of the speed in t seconds (by halving; the share falls as the ramp lengthens); 0 when the inertia alone is
   not that quick. */
static float ramp_tau_for(float t) {
    double lo = 0.0, hi = t;
    int i;
    if (!(t > 0) || ramp_share(0.0, TAU_MOVE, t) <= RAMP_REACH) return 0.0f;
    for (i = 0; i < 50; i++) {
        double mid = 0.5 * (lo + hi);
        if (ramp_share(mid, TAU_MOVE, t) >= RAMP_REACH)
            lo = mid;
        else
            hi = mid;
    }
    return (float)lo;
}

/* The speed's step kept, written to the profile when it changed (at the note's end, or when the drone stops). */
static int g_fly, g_fly_log, g_fly_done;

static void keep_level(void) {
    if (!g_d.level_dirty || g_fly) return;
    g_d.level_dirty = 0;
    settings_put_port(port_key(PORT_DRONE_SPEED), (float)g_d.level);
}

static float speed_of(int level) {
    return SPEED_BASE * exp2f((float)level * 0.5f);
}

/* The look's factor at the speed's step now: 1 at step 10, and always 1 with ~Drone Look Follows Speed at 0. */
static float look_scale(void) {
    if (!g_d.look_follows) return 1.0f;
    return clampf(sqrtf(speed_of(g_d.level) / speed_of(LOOK_LEVEL_REF)), 0.0f, LOOK_SCALE_MAX);
}

/* The view's easing time (s), longer when the look is slower. */
static float look_tau(void) {
    return TAU_LOOK * g_d.smooth / sqrtf(look_scale());
}

/* The slow ramp's time constant at the speed's step now (s): ramp_tau0 at step 0, shorter with the square root of the
   speed, 0 from step RAMP_LEVEL_END; times ~Drone Smoothing. */
static float ramp_tau(void) {
    float k0 = sqrtf(speed_of(RAMP_LEVEL_END) / speed_of(0)) - 1.0f, k = sqrtf(speed_of(RAMP_LEVEL_END) / speed_of(g_d.level)) - 1.0f;
    return g_d.ramp_tau0 * clampf(k / k0, 0.0f, 1.0f) * g_d.smooth;
}

static void note(const char *text) {
    str_copy(g_d.note, sizeof(g_d.note), text);
    g_d.note_t = g_d.t;
}

void drone_start(const float eye[3], const float target[3], const float up[3], float fov, const float vel[3]) {
    float d[3], r[3], u[3];
    int k;
    if (g_d.on) keep_level();
    memset(&g_d, 0, sizeof(g_d));
    g_d.level = (int)clampf(floorf(port_value(PORT_DRONE_SPEED) + 0.5f), 0.0f, (float)(SPEED_LEVELS - 1));
    g_d.smooth = clampf(port_value(PORT_DRONE_SMOOTHING), 0.05f, 10.0f);
    g_d.min_height = clampf(port_value(PORT_DRONE_MIN_HEIGHT), FLOOR_HARD, 1000.0f);
    g_d.look_follows = port_value(PORT_DRONE_LOOK_FOLLOWS_SPEED) > 0.0f;
    g_d.ramp_tau0 = ramp_tau_for(clampf(port_value(PORT_DRONE_SLOW_RAMP), 0.0f, 60.0f));
    if (g_fly) g_d.level = 10;
    for (k = 0; k < 3; k++) d[k] = target[k] - eye[k];
    if (!angles_of(d, &g_d.yaw, &g_d.pitch)) g_d.yaw = g_d.pitch = 0.0f;
    if (sqrtf(d[0] * d[0] + d[2] * d[2]) < 1e-4f * sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) && up) {
        /* Straight up or down: the heading is the picture's up's (or its opposite looking up). */
        float s = g_d.pitch < 0 ? 1.0f : -1.0f;
        if (fabsf(up[0]) + fabsf(up[2]) > 1e-6f) g_d.yaw = atan2f(s * up[0], s * up[2]);
    }
    level_axes(g_d.yaw, g_d.pitch, r, u);
    if (up) g_d.roll = atan2f(up[0] * r[0] + up[1] * r[1] + up[2] * r[2], up[0] * u[0] + up[1] * u[1] + up[2] * u[2]);
    g_d.yaw_t = g_d.yaw;
    g_d.pitch_t = g_d.pitch;
    g_d.fov = g_d.fov_t = clampf(fov > 0 ? fov : 50.0f, 1.0f, 120.0f);
    memcpy(g_d.p, eye, sizeof(g_d.p));
    /* (the test's flight starts at rest: the same in every run, whatever the view's move at the press) */
    if (vel && !g_fly && sqrtf(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]) < START_SPEED_MAX) memcpy(g_d.v, vel, sizeof(g_d.v));
    memcpy(g_d.vr, g_d.v, sizeof(g_d.vr));
    g_d.car_id = -1;
    g_d.on = 1;
}

void drone_stop(void) {
    if (g_d.on) keep_level();
    if (g_d.looking) plat_mouse_capture(0);
    g_d.looking = 0;
    g_d.on = 0;
    controls_mask_keys(0);
    pad_release(0);
}

int drone_active(void) {
    return g_d.on;
}

void drone_return(float fov) {
    if (!g_d.on) return;
    g_d.ret_ask = 1;
    if (fov > 0) g_d.fov_t = clampf(fov, 1.0f, 120.0f);
    note(port_tr("Drone: back behind the car"));
}

/* The pointer over the picture the drone was drawn in at the frame before (a whole screen in the car). */
static int over_picture(const PlatMouse *m) {
    return m->present && m->inside && g_d.pic[2] > 0 && m->x >= g_d.pic[0] && m->y >= g_d.pic[1] && m->x < g_d.pic[0] + g_d.pic[2] &&
           m->y < g_d.pic[1] + g_d.pic[3];
}

/* The slots whose elements the drone took and does not keep (bit s of keep) given back to the commands. */
static void pad_release(unsigned keep) {
    int s;
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        if ((g_pad_masked & ~keep) & (1u << s)) controls_mask_joy(s, 0, 0, 0, 0);
    }
    g_pad_masked &= keep;
}

/* A stick's tilt (axes ax, ay of st against rest): past the radial dead zone dead, the square of what is left of it,
   added to x, y (right and down positive). */
static void pad_stick(const PlatJoyState *st, const PlatJoyState *rest, int ax, int ay, float dead, float *x, float *y) {
    float u = clampf((float)(st->axis[ax] - rest->axis[ax]) / 32767.0f, -1.0f, 1.0f);
    float v = clampf((float)(st->axis[ay] - rest->axis[ay]) / 32767.0f, -1.0f, 1.0f);
    float m = sqrtf(u * u + v * v), k;
    if (m <= dead) return;
    k = clampf((m - dead) / (1.0f - dead), 0.0f, 1.0f);
    k = k * k / m;
    *x += u * k;
    *y += v * k;
}

/* A trigger's press (axis a, 0 released .. 65535): past its dead zone, the square of what is left of it. */
static float pad_trigger(const PlatJoyState *st, int a) {
    float t = clampf((float)st->axis[a] / 65535.0f, 0.0f, 1.0f), k;
    if (t <= PAD_TRIGGER_DEAD) return 0.0f;
    k = (t - PAD_TRIGGER_DEAD) / (1.0f - PAD_TRIGGER_DEAD);
    return k * k;
}

/* The cross pad's up (bit 0) and down (bit 1) in a hat's angle, their diagonals included. */
static unsigned pad_cross_of(int h) {
    if (h < 0 || h >= 36000) return 0;
    return (h >= 31500 || h <= 4500 ? 1u : 0u) | (h >= 13500 && h <= 22500 ? 2u : 0u);
}

/* The frame's commands from the XInput pads (plat_joy_xpad) while the pad is the drone's (owned), added to the
   keyboard's and the mouse's in: every pad flies it, their sticks and triggers summed and bounded, their buttons as one;
   their elements taken from the commands meanwhile (controls_mask_joy: a command bound to them reads at rest), but the
   one Spectator Cameras is bound to. An input held when the pad became the drone's is read once let go. dt: the frame's
   time (s). */
static void read_pad(DroneIn *in, float dt, int owned) {
    const ControlsJoyElems want = {(1u << PLAT_AXIS_X) | (1u << PLAT_AXIS_Y) | (1u << PLAT_AXIS_Z) | (1u << PLAT_AXIS_RX) | (1u << PLAT_AXIS_RY) |
                                       (1u << PLAT_AXIS_S0) | (1u << PLAT_AXIS_S1),
                                   (1u << PLAT_XPAD_LB) | (1u << PLAT_XPAD_RB), 1u | 4u};
    float lx = 0, ly = 0, rx = 0, ry = 0, lt = 0, rt = 0, m, sens;
    unsigned buttons = 0, cross = 0, active, masked = 0;
    int s, seen = 0, dir;
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        PlatJoyState rest, st;
        ControlsJoyElems t;
        const unsigned lstick = (1u << PLAT_AXIS_X) | (1u << PLAT_AXIS_Y), rstick = (1u << PLAT_AXIS_RX) | (1u << PLAT_AXIS_RY);
        if (!plat_joy_xpad(s, &rest)) continue;
        seen = 1;
        if (!owned) continue;
        controls_mask_joy(s, &want, &rest, PAD_REST, &t);
        masked |= 1u << s;
        /* (a pad gone away keeps its last values: none of them flies the drone) */
        if (!plat_joy_state(s, &st) || st.lost) continue;
        if ((t.axes & lstick) == lstick) pad_stick(&st, &rest, PLAT_AXIS_X, PLAT_AXIS_Y, PAD_LEFT_DEAD, &lx, &ly);
        if ((t.axes & rstick) == rstick) pad_stick(&st, &rest, PLAT_AXIS_RX, PLAT_AXIS_RY, PAD_RIGHT_DEAD, &rx, &ry);
        if ((t.axes & (1u << PLAT_AXIS_Z)) && (t.axes & (1u << PLAT_AXIS_S0))) lt += pad_trigger(&st, PLAT_AXIS_S0);
        if ((t.axes & (1u << PLAT_AXIS_Z)) && (t.axes & (1u << PLAT_AXIS_S1))) rt += pad_trigger(&st, PLAT_AXIS_S1);
        buttons |= st.buttons & t.buttons;
        cross |= pad_cross_of(st.hat[0]) & (((t.hat0 & 1u) ? 1u : 0u) | ((t.hat0 & 4u) ? 2u : 0u));
    }
    pad_release(masked);
    g_pad_masked |= masked;
    g_pad_seen = seen;
    if (!owned) {
        g_d.pad_owned = 0;
        return;
    }
    /* (the sums bounded: two pads never go faster than one) */
    m = sqrtf(lx * lx + ly * ly);
    if (m > 1.0f) lx /= m, ly /= m;
    m = sqrtf(rx * rx + ry * ry);
    if (m > 1.0f) rx /= m, ry /= m;
    lt = clampf(lt, 0.0f, 1.0f);
    rt = clampf(rt, 0.0f, 1.0f);
    active = (lx != 0 || ly != 0 ? PIN_LSTICK : 0u) | (rx != 0 || ry != 0 ? PIN_RSTICK : 0u) | (lt > 0 ? PIN_LT : 0u) | (rt > 0 ? PIN_RT : 0u) |
             ((buttons >> PLAT_XPAD_LB) & 1u ? PIN_LB : 0u) | ((buttons >> PLAT_XPAD_RB) & 1u ? PIN_RB : 0u) | ((cross & 1u) ? PIN_UP : 0u) |
             ((cross & 2u) ? PIN_DOWN : 0u);
    if (!g_d.pad_owned) g_d.pad_wait = active;
    g_d.pad_owned = 1;
    g_d.pad_wait &= active;
    active &= ~g_d.pad_wait;
    if (active & PIN_LSTICK) {
        in->fwd = clampf(in->fwd - ly, -1.0f, 1.0f);
        in->right = clampf(in->right + lx, -1.0f, 1.0f);
    }
    in->up = clampf(in->up + ((active & PIN_RT) ? rt : 0.0f) - ((active & PIN_LT) ? lt : 0.0f), -1.0f, 1.0f);
    if (active & PIN_RSTICK) {
        /* (the turn's rate, then the mouse's rule: narrower lenses turn slower, the speed's step through look_scale) */
        sens = PAD_LOOK_RATE * g_d.fov / 70.0f * look_scale() * dt;
        in->dyaw += rx * sens;
        in->dpitch -= ry * sens;
    }
    if (active & PIN_RB) in->zoom_log -= dt / PAD_ZOOM_TIME;
    if (active & PIN_LB) in->zoom_log += dt / PAD_ZOOM_TIME;
    dir = ((active & PIN_UP) ? 1 : 0) - ((active & PIN_DOWN) ? 1 : 0);
    if (dir == 0) {
        g_d.pad_cross = 0;
    } else if (dir != g_d.pad_cross) {
        g_d.pad_cross = dir;
        g_d.pad_rep = -PAD_REPEAT_FIRST;
        in->speed_notches += dir;
    } else {
        g_d.pad_rep += dt;
        if (g_d.pad_rep >= 0) {
            g_d.pad_rep = -PAD_REPEAT;
            in->speed_notches += dir;
        }
    }
    if (g_fly_log && (active || in->speed_notches)) {
        char line[200];
        snprintf(line, sizeof(line), "drone pad: fwd %.4f right %.4f up %.4f dyaw %.6f dpitch %.6f zoom %.4f notches %d wait %u", (double)in->fwd,
                 (double)in->right, (double)in->up, (double)in->dyaw, (double)in->dpitch, (double)in->zoom_log, in->speed_notches, g_d.pad_wait);
        glview_log(line);
    }
}

/* The frame's commands from the keyboard and the mouse; the drone's keys taken from the car's commands meanwhile. */
static void read_input(DroneIn *in, float dt) {
    unsigned char down[256], mask[256];
    PlatMouse m;
    int k, typing = textinput_active(), over;
    float sens = LOOK_RAD_PER_PX * g_d.fov / 70.0f * look_scale();
    memset(in, 0, sizeof(*in));
    memset(mask, 0, sizeof(mask));
    plat_keys(down);
    if (!typing) {
        for (k = 0; k < (int)sizeof(k_keys); k++) mask[k_keys[k]] = 1;
        in->fwd = (float)(down[K_FWD] - down[K_BACK]);
        in->right = (float)(down[K_RIGHT] - down[K_LEFT]);
        in->up = (float)(down[K_UP] - down[K_DOWN]);
        in->fast = down[K_LSHIFT] || down[K_RSHIFT];
    }
    controls_mask_keys(mask);
    plat_mouse(&m);
    over = over_picture(&m);
    if (m.buttons & PLAT_MOUSE_RIGHT) {
        /* Held from a press over the picture: the pointer held, the mouse turns the view. */
        if (!g_d.looking && !g_d.rmb_was && over) {
            g_d.looking = 1;
            plat_mouse_capture(1);
        }
    } else if (g_d.looking) {
        g_d.looking = 0;
        plat_mouse_capture(0);
    }
    g_d.rmb_was = (m.buttons & PLAT_MOUSE_RIGHT) != 0;
    if (g_d.looking) {
        in->dyaw = m.dx * sens;
        in->dpitch = -m.dy * sens;
    }
    if (m.wheel && (g_d.looking || over)) {
        if (g_d.looking) in->zoom_notches = m.wheel;
        else in->speed_notches = m.wheel;
    }
    read_pad(in, dt, g_pad_allow && !typing);
}

/* The commands' changes of the speed and the lens, said in a note. */
static void apply_notches(const DroneIn *in) {
    char text[96];
    if (in->speed_notches) {
        float v;
        g_d.level = (int)clampf((float)(g_d.level + in->speed_notches), 0.0f, (float)(SPEED_LEVELS - 1));
        g_d.level_dirty = 1;
        v = speed_of(g_d.level);
        snprintf(text, sizeof(text), port_tr("Drone speed: %.1f m/s (%.0f km/h)"), (double)v, (double)(v * 3.6f));
        note(text);
    }
    if (in->zoom_notches || in->zoom_log != 0) {
        g_d.fov_t = clampf(g_d.fov_t * powf(ZOOM_STEP, (float)in->zoom_notches) * exp2f(in->zoom_log), FOV_MIN, FOV_MAX);
        snprintf(text, sizeof(text), port_tr("Drone lens: %.0f degrees"), (double)g_d.fov_t);
        note(text);
    }
}

/* One axis of a critically damped spring of rate w toward 0 over dt, exactly: x the place, v the velocity. */
static void spring(float *x, float *v, float w, float dt) {
    float a = expf(-w * dt), c = *v + w * *x;
    *x = (*x + c * dt) * a;
    *v = (*v - w * dt * c) * a;
}

/* One axis of the flight over h with the slow ramp: the keys' velocity vt eased into vr by the ramp (tr), the velocity v
   following vr with the inertia (tm), the place p moved by the exact integral of v: the same path whatever the frames
   (two first-order lags in a row, solved in closed form; the double root when tr = tm). */
static void ramp_axis(float *p, float *v, float *vr, float vt, float tr, float tm, float h) {
    double er = (double)*vr - vt, e = (double)*v - vt, ar = exp(-h / (double)tr), am = exp(-h / (double)tm), x;
    if (fabs((double)tr - tm) < 1e-6 * tm) {
        x = e * tm * (1.0 - am) + er * tm * (1.0 - am * (1.0 + h / (double)tm));
        e = (e + er * h / tm) * am;
    } else {
        double c = er * tr / ((double)tr - tm), c2 = e - c;
        x = c * tr * (1.0 - ar) + c2 * tm * (1.0 - am);
        e = c * ar + c2 * am;
    }
    *p += (float)((double)vt * h + x);
    *v = (float)(vt + e);
    *vr = (float)(vt + er * ar);
}

/* The return's spring rate for a distance d: RET_OMEGA, slower from far. */
static float return_omega(float d) {
    float k = d > 50.0f ? 1.0f + 0.5f * log2f(d / 50.0f) : 1.0f;
    return RET_OMEGA / clampf(k, 1.0f, 4.0f);
}

/* The look's easing for a target moving evenly from t0 to t1 over the step h (the mouse's move spread over the frame it
   came in): the exact answer of the first-order lag, whatever the steps, so that no step of the mouse shows. */
static float ease_ramp(float y, float t0, float t1, float h, float tau) {
    float a, s;
    if (h <= 0) return y;
    a = expf(-h / tau);
    s = (t1 - t0) / h * tau;
    return t1 - s + (y - t0 + s) * a;
}

/* The floor under the drone (the ground the cars drive on, track_height_draw): never under its ~Drone Min Height over
   it, joined smoothly from above (it comes down at most that fraction of its height over the floor that the floor's time
   allows) and from under (it rises to it on the same time), never under 0.1 m over the ground. y0 its height before the
   step. 1 when the floor held it. */
static int floor_hold(float y0, float h) {
    float ground, n[3], lim, fl;
    int held = 0;
    if (track_height_draw(g_d.p[0], g_d.p[2], (g_d.p[1] > y0 ? g_d.p[1] : y0) + 1.5f, &ground, n)) {
        g_d.ground = ground;
        g_d.ground_ok = 1;
    }
    if (!g_d.ground_ok) return 0;
    fl = g_d.ground + g_d.min_height;
    lim = fl + (y0 - fl) * expf(-h / (TAU_FLOOR * g_d.smooth));
    if (g_d.p[1] < lim) {
        g_d.p[1] = lim;
        if (h > 0 && g_d.v[1] < (lim - y0) / h) g_d.v[1] = (lim - y0) / h;
        held = 1;
    }
    if (g_d.p[1] < g_d.ground + FLOOR_HARD) g_d.p[1] = g_d.ground + FLOOR_HARD;
    return held;
}

/* One step of h seconds with the commands in: the return behind the car or the flight, the view's easing, the floor.
   car and cv: the watched car where it is drawn at the frame's end and its velocity. */
static void step(float h, const DroneIn *in, const DroneCar *car, const float cv[3]) {
    float a, y0 = g_d.p[1], yaw0 = g_d.yaw_t, pitch0 = g_d.pitch_t;
    int k, moved = in->fwd != 0 || in->right != 0 || in->up != 0 || in->dyaw != 0 || in->dpitch != 0;
    apply_notches(in);
    if (g_d.ret && moved) {
        /* Flown again: on with the speed it had. */
        for (k = 0; k < 3; k++) g_d.vr[k] = g_d.v[k] = g_d.relv[k] + cv[k];
        g_d.ret = 0;
    }
    if (g_d.ret_ask && car && !moved) {
        float m = 0;
        for (k = 0; k < 3; k++) {
            g_d.rel[k] = g_d.p[k] - car->pos[k];
            g_d.relv[k] = g_d.v[k] - cv[k];
            m += g_d.rel[k] * g_d.rel[k];
        }
        g_d.ret_omega = return_omega(sqrtf(m)) / g_d.smooth;
        g_d.ret = 1;
    }
    g_d.ret_ask = 0;
    if (g_d.ret) {
        /* Behind the car along its rear (its +z), level, whatever its pitch or bank. */
        float b[3] = {car->rot[6], 0.0f, car->rot[8]}, len = sqrtf(b[0] * b[0] + b[2] * b[2]), e[3], aim[3], d[3], m = 0;
        if (len < 1e-4f) {
            b[0] = 0, b[2] = 1;
        } else {
            b[0] /= len, b[2] /= len;
        }
        for (k = 0; k < 3; k++) {
            float want = b[k] * RET_BACK + (k == 1 ? RET_HIGH : 0.0f);
            e[k] = g_d.rel[k] - want;
            spring(&e[k], &g_d.relv[k], g_d.ret_omega, h);
            g_d.rel[k] = want + e[k];
            g_d.p[k] = car->pos[k] + g_d.rel[k];
            g_d.vr[k] = g_d.v[k] = cv[k] + g_d.relv[k];
            m += e[k] * e[k];
        }
        /* Arrived: the usual rate from there (the car's turns followed closely). */
        if (m < 0.25f) g_d.ret_omega = RET_OMEGA / g_d.smooth;
        for (k = 0; k < 3; k++) aim[k] = car->pos[k] - b[k] * RET_AHEAD + (k == 1 ? RET_AIM_HIGH : 0.0f);
        for (k = 0; k < 3; k++) d[k] = aim[k] - g_d.p[k];
        if (angles_of(d, &g_d.yaw_t, &g_d.pitch_t)) g_d.yaw_t = near_angle(g_d.yaw_t, yaw0);
        g_d.pitch_t = clampf(g_d.pitch_t, -PITCH_MAX, PITCH_MAX);
    } else {
        /* Flown: the velocity asked along the heading (level: the gimbal's pitch does not climb), its right and up,
           reached with inertia, exactly for the step whatever its length; at the slow steps through the slow ramp. */
        float vt[3], r[3], u[3], len, sp = speed_of(g_d.level) * (in->fast ? SPEED_SHIFT : 1.0f), tau = TAU_MOVE * g_d.smooth;
        float tr = ramp_tau();
        /* (the heading at the step's middle, as the view turns) */
        float yaw = ease_ramp(g_d.yaw, yaw0, yaw0 + 0.5f * in->dyaw, 0.5f * h, look_tau());
        float fh[3] = {sinf(yaw), 0.0f, cosf(yaw)};
        level_axes(yaw, 0.0f, r, u);
        for (k = 0; k < 3; k++) vt[k] = fh[k] * in->fwd + r[k] * in->right + (k == 1 ? in->up : 0.0f);
        len = sqrtf(vt[0] * vt[0] + vt[1] * vt[1] + vt[2] * vt[2]);
        for (k = 0; k < 3; k++) vt[k] = len > 1.0f ? vt[k] / len * sp : vt[k] * sp;
        a = expf(-h / tau);
        for (k = 0; k < 3; k++) {
            if (tr > 0) {
                ramp_axis(&g_d.p[k], &g_d.v[k], &g_d.vr[k], vt[k], tr, tau, h);
                continue;
            }
            g_d.p[k] += vt[k] * h + (g_d.v[k] - vt[k]) * tau * (1.0f - a);
            g_d.v[k] = vt[k] + (g_d.v[k] - vt[k]) * a;
            g_d.vr[k] = vt[k];
        }
        g_d.yaw_t += in->dyaw;
        g_d.pitch_t = clampf(g_d.pitch_t + in->dpitch, -PITCH_MAX, PITCH_MAX);
    }
    g_d.floor = floor_hold(y0, h);
    if (g_d.ret && g_d.floor) {
        g_d.rel[1] = g_d.p[1] - car->pos[1];
        g_d.relv[1] = g_d.v[1] - cv[1];
    }
    /* The view: toward the angles asked, the mouse's turn spread over the step; the bank out; the lens in its ratio. */
    g_d.yaw = ease_ramp(g_d.yaw, yaw0, g_d.yaw_t, h, look_tau());
    g_d.pitch = ease_ramp(g_d.pitch, pitch0, g_d.pitch_t, h, look_tau());
    g_d.roll *= expf(-h / (TAU_ROLL * g_d.smooth));
    g_d.fov = expf(logf(g_d.fov_t) + (logf(g_d.fov) - logf(g_d.fov_t)) * expf(-h / (TAU_FOV * g_d.smooth)));
    g_d.t += h;
}

/* Test word "dronefly": the same flight whatever the frames, in the drone's own time from its start (s): the commands of
   each span (move, Shift, the look's turn in rad/s), the wheel's notches at their times; done at FLY_END. */
typedef struct FlySpan {
    float t0, t1;
    float fwd, right, up;
    int fast;
    float yaw_rate, pitch_rate;
} FlySpan;
static const FlySpan k_fly[] = {
    {1.0f, 4.0f, 1, 0, 0, 0, 0, 0},           /* forward */
    {2.0f, 3.5f, 0, 0, 0, 0, 0.6f, 0},        /* turning right meanwhile */
    {4.0f, 6.0f, 0, 1, 1, 0, 0, 0},           /* sideways to the right, climbing */
    {6.0f, 8.0f, 1, 0, 0, 1, 0, 0},           /* forward, Shift held */
    {7.0f, 9.0f, 0, 0, 0, 0, -0.4f, -0.2f},   /* turning left, looking down */
    {10.0f, 12.0f, -1, -1, 0, 0, 0, 0},       /* back and to the left */
    {12.0f, 13.5f, 0, 0, -1, 0, 0, 0.15f},    /* descending, looking up a little */
    {13.5f, 15.5f, 0, 0, -1, 1, 0, 0},        /* down to the floor, Shift held */
};
static const struct {
    float t;
    int speed, zoom;
} k_fly_wheel[] = {{5.0f, 2, 0}, {11.0f, -4, 0}, {14.0f, 0, 3}, {14.5f, 0, -1}};
#define FLY_END 16.0f

void drone_test(int fly, int log) {
    g_fly = fly;
    g_fly_log = log;
}

/* The script's commands over [t, t + h), a span with no change inside. */
static void fly_input(float t, float h, DroneIn *in) {
    int i;
    memset(in, 0, sizeof(*in));
    for (i = 0; i < (int)(sizeof(k_fly) / sizeof(k_fly[0])); i++) {
        const FlySpan *f = &k_fly[i];
        if (t + 0.5f * h < f->t0 || t + 0.5f * h >= f->t1) continue;
        in->fwd += f->fwd;
        in->right += f->right;
        in->up += f->up;
        in->fast |= f->fast;
        in->dyaw += f->yaw_rate * h;
        in->dpitch += f->pitch_rate * h;
    }
    for (i = 0; i < (int)(sizeof(k_fly_wheel) / sizeof(k_fly_wheel[0])); i++) {
        if (k_fly_wheel[i].t >= t && k_fly_wheel[i].t < t + h * 0.5f) {
            in->speed_notches += k_fly_wheel[i].speed;
            in->zoom_notches += k_fly_wheel[i].zoom;
        }
    }
}

/* The script's next change after t (a span's start or end, a notch), FLY_END at the latest. */
static float fly_next(float t) {
    float n = FLY_END;
    int i;
    for (i = 0; i < (int)(sizeof(k_fly) / sizeof(k_fly[0])); i++) {
        if (k_fly[i].t0 > t + 1e-5f && k_fly[i].t0 < n) n = k_fly[i].t0;
        if (k_fly[i].t1 > t + 1e-5f && k_fly[i].t1 < n) n = k_fly[i].t1;
    }
    for (i = 0; i < (int)(sizeof(k_fly_wheel) / sizeof(k_fly_wheel[0])); i++) {
        if (k_fly_wheel[i].t > t + 1e-5f && k_fly_wheel[i].t < n) n = k_fly_wheel[i].t;
    }
    return n;
}

void drone_frame(float dt, const DroneCar *car) {
    float cv[3] = {0, 0, 0};
    int k, jumped = 0, other;
    DroneIn in;
    if (!g_d.on) return;
    dt = clampf(dt, 0.0f, 0.25f);
    other = !car || car->id != g_d.car_id || !g_d.car_seen;
    if (car && !other && dt > 0) {
        float m = 0;
        for (k = 0; k < 3; k++) {
            cv[k] = (car->pos[k] - g_d.car_p[k]) / dt;
            m += (car->pos[k] - g_d.car_p[k]) * (car->pos[k] - g_d.car_p[k]);
        }
        jumped = sqrtf(m) > CAR_JUMP + CAR_JUMP_SPEED * dt;
        if (jumped) memset(cv, 0, sizeof(cv));
    } else if (car && !other) {
        memcpy(cv, g_d.car_v, sizeof(cv));
    }
    if (g_d.ret && (!car || other || jumped)) {
        /* Another car, or this one put elsewhere (a replay's jump, a reset): the drone flies on by itself. */
        for (k = 0; k < 3; k++) g_d.vr[k] = g_d.v[k] = g_d.relv[k] + g_d.car_v[k];
        g_d.ret = 0;
    }
    if (g_fly) {
        /* The script: one step per span without a change, so that any frames give the same flight. */
        float left = dt;
        while (left > 0 && g_d.t < FLY_END) {
            float h = fly_next(g_d.t) - g_d.t;
            if (h > left) h = left;
            if (h < 1e-6f) h = left < 1e-6f ? left : 1e-6f;
            fly_input(g_d.t, h, &in);
            step(h, &in, car, cv);
            left -= h;
        }
        if (left > 0) {
            memset(&in, 0, sizeof(in));
            step(left, &in, car, cv);
        }
        if (g_d.t >= FLY_END && !g_fly_done) {
            g_fly_done = 1;
            glview_log("dronefly: done");
        }
    } else {
        read_input(&in, dt);
        step(dt, &in, car, cv);
    }
    if (g_d.note[0] && g_d.t - g_d.note_t > NOTE_TIME + NOTE_FADE) {
        g_d.note[0] = 0;
        keep_level();
    }
    if (car) {
        g_d.car_id = car->id;
        memcpy(g_d.car_p, car->pos, sizeof(g_d.car_p));
        memcpy(g_d.car_v, cv, sizeof(g_d.car_v));
        g_d.car_seen = 1;
    }
    if (g_fly_log) {
        char line[320];
        snprintf(line, sizeof(line),
                 "drone: t %.6f dt %.6f p %.5f %.5f %.5f v %.5f %.5f %.5f yaw %.7f pitch %.7f roll %.7f fov %.5f ret %d floor %d ground %.3f level %d",
                 (double)g_d.t, (double)dt, (double)g_d.p[0], (double)g_d.p[1], (double)g_d.p[2], (double)g_d.v[0], (double)g_d.v[1],
                 (double)g_d.v[2], (double)g_d.yaw, (double)g_d.pitch, (double)g_d.roll, (double)g_d.fov, g_d.ret, g_d.floor,
                 (double)(g_d.ground_ok ? g_d.ground : 0.0f), g_d.level);
        glview_log(line);
    }
}

void drone_view(float eye[3], float target[3], float up[3], float *fov, float vel[3]) {
    float f[3], r[3], u[3], cr = cosf(g_d.roll), sr = sinf(g_d.roll);
    int k;
    forward_of(g_d.yaw, g_d.pitch, f);
    level_axes(g_d.yaw, g_d.pitch, r, u);
    for (k = 0; k < 3; k++) {
        eye[k] = g_d.p[k];
        target[k] = g_d.p[k] + f[k] * 10.0f;
        up[k] = u[k] * cr + r[k] * sr;
        if (vel) vel[k] = g_d.v[k];
    }
    if (fov) *fov = g_d.fov;
}

void drone_picture(float x, float y, float w, float h) {
    g_d.pic[0] = x;
    g_d.pic[1] = y;
    g_d.pic[2] = w;
    g_d.pic[3] = h;
    g_d.pic_frame = glview_frame_number();
}

void drone_pad_allow(int on) {
    g_pad_allow = on != 0;
    if (!g_pad_allow) {
        pad_release(0);
        g_d.pad_owned = 0;
    }
}

int drone_pad_owned(void) {
    return g_d.on && g_pad_allow && g_pad_seen && !g_fly && !textinput_active() && glview_frame_number() - g_d.pic_frame <= 1u;
}

int drone_wheel_owned(int x, int y) {
    if (!g_d.on || glview_frame_number() - g_d.pic_frame > 1u) return 0;
    return g_d.looking ||
           (g_d.pic[2] > 0 && x >= g_d.pic[0] && y >= g_d.pic[1] && x < g_d.pic[0] + g_d.pic[2] && y < g_d.pic[1] + g_d.pic[3]);
}

/* A key's letter on this keyboard (its layout's), else the QWERTY one. */
static void key_label(int dik, char fallback, char out[2]) {
    int c = plat_key_char((unsigned)dik, 0);
    if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    out[0] = (char)((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ? c : fallback);
    out[1] = 0;
}

/* A line of text centred over the picture at y (its top), on a dark band, faded by alpha (0..1). */
static void band_line(float y, float scale, float alpha, const char *text) {
    float w, h, x;
    int a = (int)(alpha * 255.0f + 0.5f);
    if (a <= 0 || !text[0]) return;
    w = ui_font_px("12fonttest", 0, 0, scale, 0, text, 0, &h);
    x = g_d.pic[0] + (g_d.pic[2] - w) * 0.5f;
    glview_rect(x - 8.0f * scale, y - 2.0f * scale, w + 16.0f * scale, h + 4.0f * scale, RGBA8(0, 0, 0, a * 150 / 255));
    ui_font_px("12fonttest", x, y, scale, RGBA8(255, 255, 255, a), text, 1, &h);
}

static float fade(float age, float time, float out) {
    return age < time ? 1.0f : age < time + out ? 1.0f - (age - time) / out : 0.0f;
}

void drone_draw(void) {
    float scale, line, y, help;
    if (!g_d.on || glview_frame_number() - g_d.pic_frame > 1u || g_d.pic[3] <= 0) return;
    scale = g_d.pic[3] / 600.0f;
    line = 20.0f * scale;
    /* Above the replay's letterbox band when it is shown (a tenth of the picture, as hud.c draws it): its bar and its keys
       stay readable. */
    y = g_d.pic[1] + g_d.pic[3] * (1.0f - 0.1f * replay_letterbox()) - 3.0f * line;
    help = fade(g_d.t - g_d.help_t, HELP_TIME, HELP_FADE);
    if (help > 0) {
        char text[200], w[2], a[2], s[2], d[2], e[2], q[2], key[32];
        /* (a third line, the pad's, under them while an XInput pad is the drone's) */
        int pad = drone_pad_owned();
        if (pad) y -= line;
        key_label(K_FWD, 'W', w);
        key_label(K_LEFT, 'A', a);
        key_label(K_BACK, 'S', s);
        key_label(K_RIGHT, 'D', d);
        key_label(K_UP, 'E', e);
        key_label(K_DOWN, 'Q', q);
        snprintf(text, sizeof(text), port_tr("Drone camera: %s %s %s %s to fly, %s and %s to climb and descend, Shift held: faster"), w, a,
                 s, d, e, q);
        band_line(y - line, scale, help, text);
        controls_binding_text(CTL_SPECTATOR_CAMERAS, key, sizeof(key));
        snprintf(text, sizeof(text),
                 port_tr("Right mouse button held: look around; the wheel: speed, with the right button: zoom; %s: back behind the car"),
                 key[0] ? key : "END");
        band_line(y, scale, help, text);
        if (pad)
            band_line(y + line, scale, help, port_tr("Pad: left stick: fly, right stick: look, RT / LT: up / down, RB / LB: zoom, cross pad up / down: speed"));
        y -= 2.5f * line;
    }
    if (g_d.note[0]) band_line(y, scale, fade(g_d.t - g_d.note_t, NOTE_TIME, NOTE_FADE), g_d.note);
}
