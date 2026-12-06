/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "plat.h"
#include "pc.h"
#include "controls.h"

#include <SDL3/SDL.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <xinput.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The XInput pads among the game's controllers (port choice ~XInput Pads, PC 1; docs/PORTING_PC.md, "XInput pads").

   DirectInput, which the game reads, shows an Xbox pad with both triggers on one axis Z (the limit of 2006: the two
   cannot be read apart) and without its motors. With the choice on, plat_pc_dinput.c puts such a pad, in the place
   DirectInput's order gives it, here instead: it is read through SDL's gamepads (XInput) and shown to the game as a
   DirectInput device with the same layout, plus what XInput adds:
     X, Y      the left stick (0 left / up .. 65535 right / down), as DirectInput gives it
     Z         LT and RT combined as DirectInput gives them (32767 at rest, LT towards 65535, RT towards 0): the
               controller files made with the pad as DirectInput shows it (a profile's "Z-" throttle) read the same
     RX, RY    the right stick
     RZ        none (DirectInput has none either)
     S0, S1    LT and RT, each on its own: 0 released .. 65535 fully pressed (the game's sliders, "JOY1 S0+" / "S1+")
     buttons   1..10 A, B, X, Y, LB, RB, Back, Start, LS, RS (DirectInput's order of an XInput pad), 11 Guide,
               12 Share, 13..16 the paddles P1..P4 (16 declared)
     hat 0     the cross pad
     force feedback: two actuators, X the left (low-frequency, heavy) motor and Y the right (light) one: the game's
               rumble pad (FFB Device Type 3 puts the steering's effects on Y, the engine's and the brakes' on X, the
               jolt on both). The effects the game makes are played here as a rumble pad's driver plays them: each one's
               force on each axis at this instant, its magnitude summed per motor (conditions have no force on a motor).
   Its name is "Xbox Controller (XInput)" whatever the model (XInput gives every pad the same layout). No controller
   file of the port goes with it (the user's choice, 15 November 2026): its bindings are made as in the game, on the
   controls page or by one of the game's presets; the menus' pad (plat_pc_input.c) is the port's only layout.

   Which SDL gamepad is which DirectInput device: the same HID path when SDL has it, else the same vendor and product,
   else the first one left, in XInput's user order (DirectInput and XInput say nothing that ties them: with two
   identical pads, their order may differ from DirectInput's). */

#define XPAD_NAME "Xbox Controller (XInput)"
#define XFX_MAX 32
#define XFX_BASE 1000

enum { XB_A, XB_B, XB_X, XB_Y, XB_LB, XB_RB, XB_BACK, XB_START, XB_LS, XB_RS, XB_GUIDE, XB_SHARE, XB_P1, XB_P2, XB_P3, XB_P4, XB_BUTTONS };
enum { XD_UP = 1, XD_RIGHT = 2, XD_DOWN = 4, XD_LEFT = 8 };

static const SDL_GamepadButton k_sdl_button[XB_BUTTONS] = {
    SDL_GAMEPAD_BUTTON_SOUTH,         SDL_GAMEPAD_BUTTON_EAST,           SDL_GAMEPAD_BUTTON_WEST,          SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_BACK,          SDL_GAMEPAD_BUTTON_START,
    SDL_GAMEPAD_BUTTON_LEFT_STICK,    SDL_GAMEPAD_BUTTON_RIGHT_STICK,    SDL_GAMEPAD_BUTTON_GUIDE,         SDL_GAMEPAD_BUTTON_MISC1,
    SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2,  SDL_GAMEPAD_BUTTON_LEFT_PADDLE1,  SDL_GAMEPAD_BUTTON_LEFT_PADDLE2,
};
static const char *const k_button_name[XB_BUTTONS] = {"A", "B", "X", "Y", "LB", "RB", "BACK", "START",
                                                     "LS", "RS", "GUIDE", "SHARE", "P1", "P2", "P3", "P4"};

typedef struct XRaw {
    int lx, ly, rx, ry; /* -32768..32767, right and down positive (SDL's gamepad) */
    int lt, rt;         /* 0..32767 */
    unsigned buttons;   /* bit XB_* */
    unsigned dpad;      /* XD_* */
} XRaw;

typedef struct XSlot {
    int on;                 /* the slot holds an XInput pad (pad 0: the test's simulated one alone) */
    int user;               /* its XInput user index (SDL's player index of an XInput pad), -1 unknown */
    SDL_Gamepad *pad;
    SDL_JoystickID id;
    char path[260], model[96];
    unsigned vendor, product;
    PlatJoyState state;
    int gain, prepared, actuators_off;
    uint16_t sent[2];
    uint64_t sent_us;
    int rumble_logged;
} XSlot;

static XSlot g_x[PLAT_JOY_SLOTS_MAX];

/* ---- the test's simulated pad (window.txt: "xpad ...") ---- */

static struct {
    int on, slot_only; /* slot_only: the menus keep the real pad (the test's command checks) */
    XRaw raw;
    int tap[XB_BUTTONS]; /* frames left before a tapped button is let go */
    int tap_dpad[4];
} g_sim;

/* ---- reading ---- */

static int clampi(int v, int lo, int hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

static void raw_of_pad(SDL_Gamepad *g, XRaw *r) {
    int b;
    memset(r, 0, sizeof(*r));
    r->lx = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX);
    r->ly = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY);
    r->rx = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHTX);
    r->ry = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHTY);
    r->lt = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    r->rt = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    for (b = 0; b < XB_BUTTONS; b++) {
        if (SDL_GetGamepadButton(g, k_sdl_button[b])) r->buttons |= 1u << b;
    }
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_UP)) r->dpad |= XD_UP;
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) r->dpad |= XD_RIGHT;
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_DOWN)) r->dpad |= XD_DOWN;
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) r->dpad |= XD_LEFT;
}

/* The pad as the game's slot shows it (the layout at the top). */
static void present(const XRaw *r, PlatJoyState *st) {
    static const int hats[16] = {-1, 0, 9000, 4500, 18000, -1, 13500, 9000, 27000, 31500, -1, 0, 22500, 27000, 18000, -1};
    int lt = clampi(r->lt, 0, 32767), rt = clampi(r->rt, 0, 32767), h;
    st->axis[PLAT_AXIS_X] = clampi(r->lx + 32768, 0, 65535);
    st->axis[PLAT_AXIS_Y] = clampi(r->ly + 32768, 0, 65535);
    st->axis[PLAT_AXIS_RX] = clampi(r->rx + 32768, 0, 65535);
    st->axis[PLAT_AXIS_RY] = clampi(r->ry + 32768, 0, 65535);
    st->axis[PLAT_AXIS_Z] = clampi(32767 + (int)(((long long)lt * 32768) / 32767) - rt, 0, 65535);
    st->axis[PLAT_AXIS_RZ] = 0;
    st->axis[PLAT_AXIS_S0] = (int)(((long long)lt * 65535) / 32767);
    st->axis[PLAT_AXIS_S1] = (int)(((long long)rt * 65535) / 32767);
    st->hat[0] = hats[r->dpad & 15] < 0 ? PLAT_HAT_CENTRED : hats[r->dpad & 15];
    for (h = 1; h < PLAT_JOY_HATS; h++) st->hat[h] = PLAT_HAT_CENTRED;
    st->buttons = r->buttons;
}

void pc_xpad_rest(PlatJoyState *out) {
    XRaw r;
    memset(&r, 0, sizeof(r));
    memset(out, 0, sizeof(*out));
    present(&r, out);
}

void pc_xpad_info(int slot, PlatJoyInfo *ji) {
    int a;
    memset(ji, 0, sizeof(*ji));
    snprintf(ji->name, sizeof(ji->name), "%s", XPAD_NAME);
    ji->buttons = XB_BUTTONS;
    ji->hats = 1;
    ji->axes = (1u << PLAT_AXIS_X) | (1u << PLAT_AXIS_Y) | (1u << PLAT_AXIS_Z) | (1u << PLAT_AXIS_RX) | (1u << PLAT_AXIS_RY) |
               (1u << PLAT_AXIS_S0) | (1u << PLAT_AXIS_S1);
    for (a = 0; a < PLAT_JOY_AXES; a++) ji->range_max[a] = 65535;
    ji->ffb = 1;
    ji->actuators = 2;
    ji->actuator[0] = PLAT_AXIS_X;
    ji->actuator[1] = PLAT_AXIS_Y;
    (void)slot;
}

/* ---- which SDL gamepad ---- */

static int contains_ci(const char *s, const char *what) {
    size_t n = strlen(what);
    for (; s && *s; s++) {
        if (SDL_strncasecmp(s, what, n) == 0) return 1;
    }
    return 0;
}

static int pad_taken(SDL_JoystickID id) {
    int s;
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        if (g_x[s].on && g_x[s].pad && g_x[s].id == id) return 1;
    }
    return 0;
}

/* An SDL gamepad of the XInput family: SDL's XInput driver ("XInput#n"), a HID path of an XInput device ("IG_"), or
   an Xbox pad by its vendor and product. */
static int xinput_family(SDL_JoystickID id) {
    const char *path = SDL_GetGamepadPathForID(id);
    SDL_GamepadType t = SDL_GetGamepadTypeForID(id);
    if (path && (strncmp(path, "XInput#", 7) == 0 || contains_ci(path, "IG_"))) return 1;
    return t == SDL_GAMEPAD_TYPE_XBOX360 || t == SDL_GAMEPAD_TYPE_XBOXONE;
}

static SDL_JoystickID find_pad(const char *path, unsigned vendor, unsigned product) {
    int n = 0, i, best = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n), pick = 0;
    for (i = 0; ids && i < n; i++) {
        const char *p;
        int score;
        if (pad_taken(ids[i]) || !xinput_family(ids[i])) continue;
        p = SDL_GetGamepadPathForID(ids[i]);
        score = p && path && path[0] && SDL_strcasecmp(p, path) == 0 ? 3
                : SDL_GetGamepadVendorForID(ids[i]) == vendor && SDL_GetGamepadProductForID(ids[i]) == product ? 2
                                                                                                                : 1;
        if (score > best) {
            best = score;
            pick = ids[i];
        }
    }
    SDL_free(ids);
    return pick;
}

/* XInput's own reading (the input thread of Fixed Rate Inputs reads the pad off the main thread, where SDL's gamepads
   are not renewed): XInputGetState from xinput1_4.dll (xinput9_1_0.dll before Windows 8). */
typedef DWORD(WINAPI *XGetState)(DWORD user, XINPUT_STATE *st);
static XGetState g_xget;
static int g_xget_tried;

static XGetState xinput_get(void) {
    if (!g_xget_tried) {
        HMODULE m = LoadLibraryW(L"xinput1_4.dll");
        g_xget_tried = 1;
        if (!m) m = LoadLibraryW(L"xinput9_1_0.dll");
        if (m) g_xget = (XGetState)(void *)GetProcAddress(m, "XInputGetState");
    }
    return g_xget;
}

static int open_pad(int slot) {
    XSlot *x = &g_x[slot];
    SDL_JoystickID id = find_pad(x->path, x->vendor, x->product);
    XINPUT_STATE xs;
    if (!id) return 0;
    x->pad = SDL_OpenGamepad(id);
    if (!x->pad) return 0;
    x->id = id;
    x->user = SDL_GetGamepadPlayerIndex(x->pad);
    if (x->user < 0 || x->user > 3 || !xinput_get() || xinput_get()((DWORD)x->user, &xs) != ERROR_SUCCESS) x->user = -1;
    snprintf(x->model, sizeof(x->model), "%s", SDL_GetGamepadName(x->pad) ? SDL_GetGamepadName(x->pad) : "?");
    return 1;
}

static void close_pad(XSlot *x) {
    if (x->pad) {
        SDL_RumbleGamepad(x->pad, 0, 0, 0);
        SDL_CloseGamepad(x->pad);
    }
    x->pad = 0;
    x->id = 0;
}

int pc_xpad_attach(int slot, const char *path, unsigned vendor, unsigned product, int quiet) {
    XSlot *x;
    if (slot < 0 || slot >= PLAT_JOY_SLOTS_MAX) return 0;
    x = &g_x[slot];
    pc_xpad_detach(slot);
    snprintf(x->path, sizeof(x->path), "%s", path ? path : "");
    x->vendor = vendor;
    x->product = product;
    if (!open_pad(slot) && !g_sim.on) return 0;
    x->on = 1;
    x->gain = 10000;
    present(&g_sim.raw, &x->state);
    if (x->pad && !g_sim.on) {
        XRaw r;
        raw_of_pad(x->pad, &r);
        present(&r, &x->state);
    }
    if (!quiet) {
        pc_log("rfpc: JOY%d \"%s\" (XInput through SDL: \"%s\", %s, vendor %04x product %04x; DirectInput's view left out): axes X Y Z RX "
               "RY S0 S1 (LT and RT on S0 and S1, both on Z as DirectInput shows them), %d buttons, 1 hat, force feedback on X Y (its motors)",
               slot + 1, XPAD_NAME, x->pad ? x->model : "simulated (test)", x->pad && SDL_GetGamepadPath(x->pad) ? SDL_GetGamepadPath(x->pad) : "-",
               vendor, product, XB_BUTTONS);
    }
    return 1;
}

void pc_xpad_detach(int slot) {
    XSlot *x;
    if (slot < 0 || slot >= PLAT_JOY_SLOTS_MAX) return;
    x = &g_x[slot];
    pc_xpad_ffb_release(slot);
    close_pad(x);
    memset(x, 0, sizeof(*x));
}

int pc_xpad_in(int slot) {
    return slot >= 0 && slot < PLAT_JOY_SLOTS_MAX && g_x[slot].on;
}

/* Once a frame: the slot's state (1), or 0 when the pad went away (its last values kept, as the game keeps a lost
   device's). */
int pc_xpad_read(int slot, PlatJoyState *out) {
    XSlot *x = &g_x[slot];
    XRaw r;
    if (g_sim.on) {
        present(&g_sim.raw, &x->state);
    } else {
        if (!x->pad || !SDL_GamepadConnected(x->pad)) {
            *out = x->state;
            return 0;
        }
        raw_of_pad(x->pad, &r);
        present(&r, &x->state);
    }
    *out = x->state;
    return 1;
}

int pc_xpad_sample(int slot, PlatJoyState *out) {
    XSlot *x = &g_x[slot];
    XINPUT_STATE xs;
    XRaw r;
    static const struct { WORD bit; int b; } k_xb[10] = {
        {XINPUT_GAMEPAD_A, XB_A},          {XINPUT_GAMEPAD_B, XB_B},       {XINPUT_GAMEPAD_X, XB_X},
        {XINPUT_GAMEPAD_Y, XB_Y},          {XINPUT_GAMEPAD_LEFT_SHOULDER, XB_LB}, {XINPUT_GAMEPAD_RIGHT_SHOULDER, XB_RB},
        {XINPUT_GAMEPAD_BACK, XB_BACK},    {XINPUT_GAMEPAD_START, XB_START}, {XINPUT_GAMEPAD_LEFT_THUMB, XB_LS},
        {XINPUT_GAMEPAD_RIGHT_THUMB, XB_RS},
    };
    int k;
    if (g_sim.on) {
        present(&g_sim.raw, out);
        return 1;
    }
    if (!x->pad) {
        *out = x->state;
        return 0;
    }
    if (x->user < 0 || !g_xget || g_xget((DWORD)x->user, &xs) != ERROR_SUCCESS) {
        *out = x->state;
        return 1;
    }
    /* SDL's scales (its XInput driver): sticks with up negative, triggers 0..32767. */
    memset(&r, 0, sizeof(r));
    r.lx = xs.Gamepad.sThumbLX;
    r.ly = ~(int)xs.Gamepad.sThumbLY;
    r.rx = xs.Gamepad.sThumbRX;
    r.ry = ~(int)xs.Gamepad.sThumbRY;
    r.lt = (int)(((long long)xs.Gamepad.bLeftTrigger * 257 * 32767) / 65535);
    r.rt = (int)(((long long)xs.Gamepad.bRightTrigger * 257 * 32767) / 65535);
    for (k = 0; k < 10; k++) {
        if (xs.Gamepad.wButtons & k_xb[k].bit) r.buttons |= 1u << k_xb[k].b;
    }
    r.buttons |= x->state.buttons & ~((1u << XB_GUIDE) - 1);
    if (xs.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_UP) r.dpad |= XD_UP;
    if (xs.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) r.dpad |= XD_RIGHT;
    if (xs.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) r.dpad |= XD_DOWN;
    if (xs.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) r.dpad |= XD_LEFT;
    present(&r, out);
    out->lost = 0;
    return 1;
}

/* A lost pad found again (the 3 s timer of plat_pc_dinput.c): an SDL gamepad of the family not taken, the same
   vendor and product first. */
int pc_xpad_reattach(int slot) {
    XSlot *x = &g_x[slot];
    close_pad(x);
    if (!open_pad(slot)) return 0;
    x->prepared = 0;
    pc_log("rfpc: JOY%d: the XInput pad is back (\"%s\")", slot + 1, x->model);
    return 1;
}

/* ---- force feedback: the rumble pad's effects on the two motors ---- */

typedef struct XFx {
    int used, slot, playing;
    PlatFfbEffect e;
    uint64_t t0;
    unsigned iterations;
} XFx;
static XFx g_xfx[XFX_MAX];

int pc_xpad_ffb_device(int slot, int gain) {
    XSlot *x = &g_x[slot];
    x->gain = clampi(gain, 0, 10000);
    x->prepared = 1;
    pc_log("rfpc: JOY%d force feedback: XInput pad, device gain %d, its motors as actuators X (left) and Y (right)", slot + 1, x->gain);
    return 1;
}

static XFx *xfx_of(int handle) {
    int k = handle - XFX_BASE;
    return k >= 0 && k < XFX_MAX && g_xfx[k].used ? &g_xfx[k] : 0;
}

int pc_xpad_ffb_create(const PlatFfbEffect *e) {
    int k;
    if (!pc_xpad_in(e->slot) || !g_x[e->slot].prepared) return -1;
    for (k = 0; k < XFX_MAX && g_xfx[k].used; k++) {
    }
    if (k == XFX_MAX) return -1;
    memset(&g_xfx[k], 0, sizeof(g_xfx[k]));
    g_xfx[k].used = 1;
    g_xfx[k].slot = e->slot;
    g_xfx[k].e = *e;
    return XFX_BASE + k;
}

/* As DirectInput's update without restart: the type's parameters (and the constant force's direction), the effect's
   time line kept. */
int pc_xpad_ffb_update(int handle, const PlatFfbEffect *e) {
    XFx *f = xfx_of(handle);
    int k;
    if (!f) return -1;
    f->e.wave = e->wave;
    f->e.magnitude = e->magnitude;
    f->e.offset = e->offset;
    f->e.period_us = e->period_us;
    f->e.level = e->level;
    f->e.attack_level = e->attack_level;
    f->e.fade_level = e->fade_level;
    for (k = 0; k < PLAT_JOY_AXES; k++) f->e.cond[k] = e->cond[k];
    if (e->type == PLAT_FFB_CONSTANT) {
        for (k = 0; k < PLAT_JOY_AXES; k++) f->e.dir[k] = e->dir[k];
    }
    return 0;
}

int pc_xpad_ffb_start(int handle, int iterations) {
    XFx *f = xfx_of(handle);
    if (!f) return -1;
    f->t0 = thread_now_us();
    f->iterations = iterations <= 0 ? 0u : (unsigned)iterations;
    f->playing = 1;
    return 0;
}

void pc_xpad_ffb_stop(int handle) {
    XFx *f = xfx_of(handle);
    if (f) f->playing = 0;
}

void pc_xpad_ffb_free(int handle) {
    XFx *f = xfx_of(handle);
    if (f) memset(f, 0, sizeof(*f));
}

int pc_xpad_ffb_handle(int handle) {
    return handle >= XFX_BASE && handle < XFX_BASE + XFX_MAX;
}

void pc_xpad_ffb_release(int slot) {
    int k;
    for (k = 0; k < XFX_MAX; k++) {
        if (g_xfx[k].used && g_xfx[k].slot == slot) memset(&g_xfx[k], 0, sizeof(g_xfx[k]));
    }
    if (slot >= 0 && slot < PLAT_JOY_SLOTS_MAX) g_x[slot].prepared = 0;
}

void pc_xpad_ffb_actuators(int slot, int on) {
    if (pc_xpad_in(slot)) g_x[slot].actuators_off = !on;
}

/* One effect's force now (DirectInput's units, before the gains): a periodic effect's offset plus its magnitude times
   its wave at this point of its period, a constant force's level through its envelope; 0 for a condition (a motor has
   no position to push against) and for an effect played out. */
static float fx_force(XFx *f, uint64_t now) {
    const PlatFfbEffect *e = &f->e;
    uint64_t t = now - f->t0;
    double dur = e->duration_us == PLAT_FFB_INFINITE ? -1.0 : (double)e->duration_us, tt;
    float level;
    if (dur > 0 && f->iterations > 0 && (double)t >= dur * f->iterations) {
        f->playing = 0;
        return 0;
    }
    tt = dur > 0 ? fmod((double)t, dur) : (double)t;
    if (e->type == PLAT_FFB_PERIODIC) {
        double per = e->period_us ? (double)e->period_us : 1e6, ph = fmod((double)t, per) / per;
        double w = e->wave == PLAT_WAVE_SQUARE ? (ph < 0.5 ? 1.0 : -1.0)
                   : e->wave == PLAT_WAVE_TRIANGLE ? (ph < 0.25 ? 4.0 * ph : ph < 0.75 ? 2.0 - 4.0 * ph : 4.0 * ph - 4.0)
                   : e->wave == PLAT_WAVE_SAW_UP   ? 2.0 * ph - 1.0
                   : e->wave == PLAT_WAVE_SAW_DOWN ? 1.0 - 2.0 * ph
                                                   : sin(2.0 * 3.14159265358979 * ph);
        return (float)e->offset + (float)e->magnitude * (float)w;
    }
    if (e->type != PLAT_FFB_CONSTANT) return 0;
    /* The constant force's envelope (the jolt: full at once, down to its fade level over the last fade_us). */
    level = (float)e->level;
    if (e->attack_us && tt < (double)e->attack_us) level = (float)e->attack_level + (level - (float)e->attack_level) * (float)(tt / e->attack_us);
    if (e->fade_us && dur > 0 && tt > dur - e->fade_us) {
        float k = (float)((dur - tt) / e->fade_us);
        level = (float)e->fade_level + (level - (float)e->fade_level) * k;
    }
    return level;
}

/* The two motors of a slot now: each effect's force times its gain and the device's, shared between its axes along its
   direction, its size summed on X (the left motor) and Y (the right one), 0..1. */
static void motors_of(int slot, uint64_t now, float out[2]) {
    int k, a;
    out[0] = out[1] = 0;
    if (g_x[slot].actuators_off) return;
    for (k = 0; k < XFX_MAX; k++) {
        XFx *f = &g_xfx[k];
        float force, norm = 0;
        if (!f->used || f->slot != slot || !f->playing) continue;
        force = fx_force(f, now) * ((float)f->e.gain / 10000.0f) * ((float)g_x[slot].gain / 10000.0f);
        if (force == 0) continue;
        for (a = 0; a < f->e.axes && a < PLAT_JOY_AXES; a++) norm += (float)f->e.dir[a] * (float)f->e.dir[a];
        for (a = 0; a < f->e.axes && a < PLAT_JOY_AXES; a++) {
            float share = f->e.axes == 1 || norm <= 0 ? 1.0f : fabsf((float)f->e.dir[a]) / sqrtf(norm);
            float v = fabsf(force) * share / 10000.0f;
            if (f->e.axis[a] == PLAT_AXIS_X) out[0] += v;
            else if (f->e.axis[a] == PLAT_AXIS_Y) out[1] += v;
        }
    }
    for (a = 0; a < 2; a++) out[a] = out[a] > 1.0f ? 1.0f : out[a];
}

/* Once a frame (plat_pad_read): the motors set from the effects, sent when they change (at most every 10 ms; again
   every 0.5 s while they run, SDL stopping them after a second without news). */
static void rumble_frame(void) {
    uint64_t now = thread_now_us();
    int s;
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        XSlot *x = &g_x[s];
        float m[2];
        uint16_t v[2];
        if (!x->on || !x->pad) continue;
        motors_of(s, now, m);
        v[0] = (uint16_t)(m[0] * 65535.0f + 0.5f);
        v[1] = (uint16_t)(m[1] * 65535.0f + 0.5f);
        if (v[0] == x->sent[0] && v[1] == x->sent[1] && (!(v[0] | v[1]) || now - x->sent_us < 500000u)) continue;
        if ((v[0] | v[1]) && (x->sent[0] | x->sent[1]) && now - x->sent_us < 10000u) continue;
        SDL_RumbleGamepad(x->pad, v[0], v[1], (v[0] | v[1]) ? 1000u : 0u);
        if ((v[0] | v[1]) && !x->rumble_logged) {
            x->rumble_logged = 1;
            pc_log("rfpc: JOY%d: the XInput pad's motors on (left %.3f, right %.3f)", s + 1, (double)m[0], (double)m[1]);
        }
        x->sent[0] = v[0];
        x->sent[1] = v[1];
        x->sent_us = now;
    }
}

/* ---- the test's simulated pad and command checks (window.txt) ----
     xpad on [slot] | off   the simulated pad replaces the real one's readings (slot and menus; "slot": the slot
                            only, the menus keep the real pad); off gives them back
     xpad rest              everything let go, the sticks centred
     xpad press NAME        A B X Y LB RB BACK START LS RS GUIDE SHARE P1..P4, UP DOWN LEFT RIGHT (the cross pad)
     xpad release NAME
     xpad tap NAME          pressed for 3 frames
     xpad LX|LY|RX|RY V     a stick's axis, -1..1 (down and right positive)
     xpad LT|RT V           a trigger, 0..1
     xpad motors            the motors as the effects set them now (log)
     xpad rumble L R MS     the motors set by hand (a check by hand)
     command NAME [V]       the command as the game read it at the last frame ('_' for a space), checked against V
     presets                the controls page's PRESETS, scanned again, in their order (log)
     presetload NAME        PRESETS on NAME, then Load
   Without a slot holding an XInput pad, "xpad on" puts the simulated one in the first empty slot. */

static int dpad_bit(const char *name) {
    return SDL_strcasecmp(name, "UP") == 0      ? XD_UP
           : SDL_strcasecmp(name, "RIGHT") == 0 ? XD_RIGHT
           : SDL_strcasecmp(name, "DOWN") == 0  ? XD_DOWN
           : SDL_strcasecmp(name, "LEFT") == 0  ? XD_LEFT
                                                : 0;
}

static int button_of(const char *name) {
    int b;
    for (b = 0; b < XB_BUTTONS; b++) {
        if (SDL_strcasecmp(name, k_button_name[b]) == 0) return b;
    }
    return -1;
}

static int g_fails, g_checks;

int pc_xpad_test_command(const char *line) {
    char word[16] = {0}, a1[32] = {0}, a2[32] = {0}, a3[32] = {0};
    int n = sscanf(line, "%15s %31s %31s %31s", word, a1, a2, a3);
    if (n < 1) return 0;
    if (SDL_strcasecmp(word, "command") == 0) {
        int c = controls_find(a1);
        float v = c >= 0 ? controls_last()->value[c] : -1.0f;
        if (c < 0) {
            pc_log("rfpc: test: command %s not known", a1);
            g_fails++;
        } else if (n >= 3) {
            float want = (float)atof(a2);
            int ok = fabsf(v - want) < 0.02f;
            g_checks++;
            if (!ok) g_fails++;
            pc_log("rfpc: test: %s = %.3f (want %.3f) %s [%d checks, %d failed]", controls_name(c), (double)v, (double)want, ok ? "ok" : "FAIL", g_checks, g_fails);
        } else {
            pc_log("rfpc: test: %s = %.3f", controls_name(c), (double)v);
        }
        return 1;
    }
    if (SDL_strcasecmp(word, "presets") == 0) {
        /* The controls page's PRESETS as the game's path lists them (scanned again), in their order. */
        char first[300];
        int k = 0;
        controls_presets_scan();
        snprintf(first, sizeof(first), "%s", controls_preset_name());
        do {
            if (first[0]) pc_log("rfpc: test: preset %d: %s", k + 1, controls_preset_name());
            controls_preset_step(1);
        } while (++k < 1000 && first[0] && strcmp(controls_preset_name(), first) != 0);
        pc_log("rfpc: test: presets: %d", first[0] ? k : 0);
        return 1;
    }
    if (SDL_strcasecmp(word, "presetload") == 0) {
        /* PRESETS on the entry NAME ('_' for a space), then Load, as the controls page does. */
        char want[160], *c;
        int k;
        snprintf(want, sizeof(want), "%s", line + 10);
        while (want[0] == ' ') memmove(want, want + 1, strlen(want));
        for (c = want; *c; c++) {
            if (*c == '_') *c = ' ';
        }
        controls_presets_scan();
        for (k = 0; k < 1000 && SDL_strcasecmp(controls_preset_name(), want) != 0; k++) controls_preset_step(1);
        pc_log("rfpc: test: preset load \"%s\": %s", controls_preset_name(),
               SDL_strcasecmp(controls_preset_name(), want) == 0 && controls_preset_load() ? "loaded" : "FAILED");
        return 1;
    }
    if (SDL_strcasecmp(word, "xpad") != 0) return 0;
    if (SDL_strcasecmp(a1, "on") == 0) {
        int s, have = 0;
        g_sim.on = 1;
        g_sim.slot_only = SDL_strcasecmp(a2, "slot") == 0;
        for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) have |= g_x[s].on;
        if (!have) pc_joy_take_simulated();
    } else if (SDL_strcasecmp(a1, "off") == 0) {
        g_sim.on = 0;
    } else if (SDL_strcasecmp(a1, "rest") == 0) {
        memset(&g_sim.raw, 0, sizeof(g_sim.raw));
    } else if (SDL_strcasecmp(a1, "press") == 0 || SDL_strcasecmp(a1, "release") == 0 || SDL_strcasecmp(a1, "tap") == 0) {
        int b = button_of(a2), d = dpad_bit(a2), on = SDL_strcasecmp(a1, "release") != 0;
        if (b >= 0) {
            if (on) g_sim.raw.buttons |= 1u << b;
            else g_sim.raw.buttons &= ~(1u << b);
            if (SDL_strcasecmp(a1, "tap") == 0) g_sim.tap[b] = 3;
        } else if (d) {
            int k = d == XD_UP ? 0 : d == XD_RIGHT ? 1 : d == XD_DOWN ? 2 : 3;
            if (on) g_sim.raw.dpad |= (unsigned)d;
            else g_sim.raw.dpad &= ~(unsigned)d;
            if (SDL_strcasecmp(a1, "tap") == 0) g_sim.tap_dpad[k] = 3;
        } else {
            pc_log("rfpc: test: xpad: no button %s", a2);
        }
    } else if (SDL_strcasecmp(a1, "motors") == 0) {
        int s;
        for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
            float m[2];
            if (!g_x[s].on) continue;
            motors_of(s, thread_now_us(), m);
            pc_log("rfpc: test: JOY%d motors: left %.3f, right %.3f (actuators %s)", s + 1, (double)m[0], (double)m[1], g_x[s].actuators_off ? "off" : "on");
        }
    } else if (SDL_strcasecmp(a1, "rumble") == 0) {
        int s;
        for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
            if (g_x[s].on && g_x[s].pad)
                SDL_RumbleGamepad(g_x[s].pad, (Uint16)(atof(a2) * 65535.0), (Uint16)(atof(a3) * 65535.0), 500);
        }
    } else {
        double v = atof(a2);
        int iv = (int)(v * 32767.0 + (v < 0 ? -0.5 : 0.5));
        if (SDL_strcasecmp(a1, "LX") == 0) g_sim.raw.lx = clampi(iv, -32768, 32767);
        else if (SDL_strcasecmp(a1, "LY") == 0) g_sim.raw.ly = clampi(iv, -32768, 32767);
        else if (SDL_strcasecmp(a1, "RX") == 0) g_sim.raw.rx = clampi(iv, -32768, 32767);
        else if (SDL_strcasecmp(a1, "RY") == 0) g_sim.raw.ry = clampi(iv, -32768, 32767);
        else if (SDL_strcasecmp(a1, "LT") == 0) g_sim.raw.lt = clampi(iv, 0, 32767);
        else if (SDL_strcasecmp(a1, "RT") == 0) g_sim.raw.rt = clampi(iv, 0, 32767);
        else pc_log("rfpc: test: xpad: %s not known", a1);
    }
    return 1;
}

/* The simulated pad for the menus' pad (plat_pc_input.c): 1 while it stands for the real one. */
int pc_xpad_sim_menu(unsigned *buttons, unsigned *dpad, short axes[6]) {
    if (!g_sim.on || g_sim.slot_only) return 0;
    *buttons = g_sim.raw.buttons;
    *dpad = g_sim.raw.dpad;
    axes[0] = (short)g_sim.raw.lx;
    axes[1] = (short)g_sim.raw.ly;
    axes[2] = (short)g_sim.raw.rx;
    axes[3] = (short)g_sim.raw.ry;
    axes[4] = (short)g_sim.raw.lt;
    axes[5] = (short)g_sim.raw.rt;
    return 1;
}

/* Once a frame, after the slots are read (plat_pc_dinput.c): the motors, and the simulated taps let go. */
void pc_xpad_frame(void) {
    int b;
    rumble_frame();
    for (b = 0; b < XB_BUTTONS; b++) {
        if (g_sim.tap[b] > 0 && --g_sim.tap[b] == 0) g_sim.raw.buttons &= ~(1u << b);
    }
    for (b = 0; b < 4; b++) {
        if (g_sim.tap_dpad[b] > 0 && --g_sim.tap_dpad[b] == 0) g_sim.raw.dpad &= ~(unsigned)(1 << b);
    }
}

void pc_xpad_shutdown(void) {
    int s;
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) pc_xpad_detach(s);
}
